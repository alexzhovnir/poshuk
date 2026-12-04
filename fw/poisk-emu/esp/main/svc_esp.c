/* Poisk-1 ESP port: INT E0h services backend. See svc_esp.h.
 *
 * Who runs what:
 *   core 1, emulator task: the b_* functions below (via core/svc.c). They
 *       copy snapshots under s_mux, move bytes through SPSC rings, and post
 *       to queues with a zero timeout. Nothing here waits.
 *   core 0, "svc_net" (internal stack: it writes NVS): Wi-Fi control and
 *       events, RSSI, battery ADC, RTC (I2C), time snapshot, backlight, and
 *       the non-blocking I/O pump of open TCP/TLS connections.
 *   core 0, 3 x "svc_job" (stacks in PSRAM, never touch flash): DNS +
 *       connect + TLS handshake (esp-tls, blocking), whole HTTP(S) GETs
 *       (esp_http_client, streaming into the handle's ring).
 *
 * Connection slot life cycle (fields under s_mux):
 *   FREE -> ACTIVE (guest open, owner = JOB, queued to a worker)
 *   owner JOB -> NET (connected TCP/TLS, the pump moves the data)
 *   owner JOB/NET -> NONE when the connection ends (objects freed at once;
 *        unread data stays in the ring)
 *   guest close: owner NONE -> FREE at once; otherwise -> ZOMBIE, and the
 *        owner frees its objects and then makes the slot FREE.
 * Rings: rx = worker/pump produces, guest consumes; tx = guest produces,
 * pump consumes. Indices are free-running uint32 with acquire/release. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <time.h>
#include <sys/time.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/idf_additions.h"
#include "esp_log.h"
#include "esp_err.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "driver/i2c.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_event.h"
#include "esp_wifi.h"
#include "esp_tls.h"
#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "mbedtls/ssl.h"
#include "lwip/sockets.h"
#include "lwip/netdb.h"
#include "svc_esp.h"

static const char *TAG = "svc";

/* ---------------- board facts and tuning ---------------- */
#define RTC_ADDR        0x51        /* PCF85063 on the board I2C bus (with TCA9554 0x20) */
#define VBAT_GPIO       4           /* BAT_ADC, ADC1 */
#ifndef SVC_VBAT_DIV
#define SVC_VBAT_DIV    3           /* VBAT/3 divider (Waveshare schematic, not measured) */
#endif
#define VBAT_ABSENT_MV  2500        /* below this: no battery */

#define RX_SIZE         (16u * 1024u)   /* per handle, PSRAM, power of two */
#define TX_SIZE         (4u * 1024u)
#define JOB_TASKS       3
#define JOB_STACK       12288           /* PSRAM: TLS handshake + HTTP client */
#define NET_STACK       6144            /* internal: NVS writes need it */
#define NET_RESERVE     (32u * 1024u)   /* internal RAM left for lwIP, esp-tls, HTTP buffers */
#define CONNECT_MS      15000
#define HTTP_MS         10000
#define JOIN_TRIES      5

#define NVS_NS          "poisk_svc"

/* ---------------- shared state ---------------- */
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
#define LOCK()   taskENTER_CRITICAL(&s_mux)
#define UNLOCK() taskEXIT_CRITICAL(&s_mux)

typedef struct Ring {
    uint8_t  *buf;
    uint32_t  size;                 /* power of two */
    uint32_t  rd, wr;               /* free-running; fill = wr - rd */
} Ring;

enum { PH_FREE, PH_ACTIVE, PH_ZOMBIE };
enum { OW_NONE, OW_JOB, OW_NET };
enum { K_TCP, K_TLS, K_TLS_NV, K_HTTP };

typedef struct Slot {
    uint8_t   phase, owner, kind, state, err, hdr_done;
    uint16_t  code, port;
    int64_t   clen;                 /* -1 = unknown */
    char     *target;               /* host or URL, PSRAM */
    Ring      rx, tx;
    esp_tls_t *tls;                 /* owner's */
    int       is_tls;
} Slot;

static Slot s_slot[SVC_HANDLES + 1];        /* index = handle */

static struct {                             /* guest-visible snapshots (s_mux) */
    SvcWifiState wf;
    uint8_t      scanning;
    int          scan_n;
    SvcWifiAp    scan[SVC_SCAN_MAX];
    /* time: local = (unix_us + now_mono - mono_us) / 1e6 + off */
    uint8_t      t_valid, t_src;            /* src 0 none, 1 RTC, 2 SNTP */
    int64_t      unix_us, mono_us;
    int32_t      off;
    uint8_t      p_have, p_percent;
    uint16_t     p_mv;
} G;

static volatile uint8_t s_bl_level, s_bl_dirty;
static volatile uint8_t s_sntp_synced;
static int s_wifi_ok, s_bufs_ok, s_rtc_ok;
static char s_tz[64], s_ntp[64];

static TaskHandle_t s_net;
static QueueHandle_t s_cmd_q, s_ev_q, s_job_q;
static SvcBackend s_be;

typedef struct Cmd { uint8_t op; char ssid[SVC_SSID_MAX + 1]; char pass[SVC_PASS_MAX + 1]; } Cmd;
enum { CMD_JOIN = 1, CMD_OFF, CMD_SCAN };

typedef struct WfEv { uint8_t kind, reason; uint8_t ip[4]; } WfEv;
enum { EV_ASSOC = 1, EV_DISC, EV_GOTIP, EV_LOSTIP, EV_SCAN };

static void notify_net(void)
{
    if (s_net) xTaskNotifyGive(s_net);
}

/* ---------------- SPSC rings ---------------- */
static inline uint32_t ld32(const uint32_t *p) { return __atomic_load_n(p, __ATOMIC_ACQUIRE); }
static inline void st32(uint32_t *p, uint32_t v) { __atomic_store_n(p, v, __ATOMIC_RELEASE); }

static uint32_t ring_fill(const Ring *r) { return ld32(&r->wr) - ld32(&r->rd); }

/* producer side */
static uint8_t *ring_wspan(Ring *r, uint32_t *n)
{
    uint32_t wr = r->wr, fre = r->size - (wr - ld32(&r->rd)), off = wr & (r->size - 1);
    *n = fre < r->size - off ? fre : r->size - off;
    return r->buf + off;
}
static void ring_commit(Ring *r, uint32_t n) { st32(&r->wr, r->wr + n); }

/* consumer side */
static uint8_t *ring_rspan(Ring *r, uint32_t *n)
{
    uint32_t rd = r->rd, fill = ld32(&r->wr) - rd, off = rd & (r->size - 1);
    *n = fill < r->size - off ? fill : r->size - off;
    return r->buf + off;
}
static void ring_consume(Ring *r, uint32_t n) { st32(&r->rd, r->rd + n); }

static uint32_t ring_put(Ring *r, const uint8_t *p, uint32_t len)
{
    uint32_t done = 0, n;
    while (done < len) {
        uint8_t *d = ring_wspan(r, &n);
        if (!n) break;
        if (n > len - done) n = len - done;
        memcpy(d, p + done, n);
        ring_commit(r, n);
        done += n;
    }
    return done;
}

static uint32_t ring_get(Ring *r, uint8_t *p, uint32_t len)
{
    uint32_t done = 0, n;
    while (done < len) {
        const uint8_t *s = ring_rspan(r, &n);
        if (!n) break;
        if (n > len - done) n = len - done;
        memcpy(p + done, s, n);
        ring_consume(r, n);
        done += n;
    }
    return done;
}

/* ---------------- calendar (no locks, no newlib) ---------------- */
static int64_t days_from_civil(int y, unsigned m, unsigned d)
{
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int64_t)doe - 719468;
}

static void civil_from_days(int64_t z, int *y, unsigned *m, unsigned *d)
{
    z += 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    unsigned doe = (unsigned)(z - era * 146097);
    unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    unsigned mp = (5 * doy + 2) / 153;
    *d = doy - (153 * mp + 2) / 5 + 1;
    *m = mp < 10 ? mp + 3 : mp - 9;
    *y = (int)((int64_t)yoe + era * 400 + (*m <= 2));
}

static int64_t floor_div(int64_t a, int64_t b) { int64_t q = a / b; return (a % b < 0) ? q - 1 : q; }

/* ---------------- PCF85063 (UTC) ---------------- */
static int bcd(uint8_t v) { return (v >> 4) * 10 + (v & 15); }
static uint8_t tobcd(int v) { return (uint8_t)(((v / 10) << 4) | (v % 10)); }

static int rtc_read(int64_t *unix_s)
{
    uint8_t reg = 0x00, b[11];
    if (i2c_master_write_read_device(POISK_I2C_PORT, RTC_ADDR, &reg, 1, b, sizeof b, pdMS_TO_TICKS(50)) != ESP_OK)
        return -1;                                  /* no chip */
    if ((b[0] & 0x20) || (b[4] & 0x80)) return -2;  /* STOP, or OS: oscillator stopped (no backup cell) */
    int h;
    if (b[0] & 0x02) {                              /* 12-hour mode */
        h = bcd(b[6] & 0x1F) % 12 + ((b[6] & 0x20) ? 12 : 0);
    } else {
        h = bcd(b[6] & 0x3F);
    }
    int s = bcd(b[4] & 0x7F), mi = bcd(b[5] & 0x7F), d = bcd(b[7] & 0x3F), mo = bcd(b[9] & 0x1F);
    int y = 2000 + bcd(b[10]);
    if (y < 2024 || mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59 || s > 59) return -3;
    *unix_s = days_from_civil(y, (unsigned)mo, (unsigned)d) * 86400 + h * 3600 + mi * 60 + s;
    return 0;
}

static int rtc_write(int64_t unix_s)
{
    int64_t days = floor_div(unix_s, 86400), sod = unix_s - days * 86400;
    int y;
    unsigned mo, d;
    civil_from_days(days, &y, &mo, &d);
    if (y < 2000 || y > 2099) return -1;
    uint8_t reg = 0x00, c1;
    if (i2c_master_write_read_device(POISK_I2C_PORT, RTC_ADDR, &reg, 1, &c1, 1, pdMS_TO_TICKS(50)) != ESP_OK)
        return -1;
    if (c1 & 0x22) {                                /* run, 24-hour mode */
        uint8_t w[2] = { 0x00, (uint8_t)(c1 & ~0x22) };
        i2c_master_write_to_device(POISK_I2C_PORT, RTC_ADDR, w, 2, pdMS_TO_TICKS(50));
    }
    uint8_t b[8] = {
        0x04, tobcd((int)(sod % 60)), tobcd((int)(sod / 60 % 60)), tobcd((int)(sod / 3600)),
        tobcd((int)d), (uint8_t)(((days + 4) % 7 + 7) % 7),         /* weekday, 0 = Sunday */
        tobcd((int)mo), tobcd(y - 2000),
    };
    return i2c_master_write_to_device(POISK_I2C_PORT, RTC_ADDR, b, sizeof b, pdMS_TO_TICKS(50)) == ESP_OK ? 0 : -1;
}

/* System time -> guest snapshot, with the current UTC offset of s_tz. */
static void time_snapshot(void)
{
    struct timeval tv;
    struct tm lt;
    gettimeofday(&tv, NULL);
    int64_t mono = esp_timer_get_time();
    time_t t = tv.tv_sec;
    localtime_r(&t, &lt);
    int64_t loc = days_from_civil(lt.tm_year + 1900, (unsigned)lt.tm_mon + 1, (unsigned)lt.tm_mday) * 86400 +
                  lt.tm_hour * 3600 + lt.tm_min * 60 + lt.tm_sec;
    int32_t off = (int32_t)(loc - (int64_t)t);
    LOCK();
    G.unix_us = (int64_t)tv.tv_sec * 1000000 + tv.tv_usec;
    G.mono_us = mono;
    G.off = off;
    UNLOCK();
}

static void on_sntp(struct timeval *tv)
{
    s_sntp_synced = 1;                              /* lwIP context: the net task does the I2C */
    notify_net();
}

static void sntp_done(void)
{
    s_sntp_synced = 0;
    LOCK();
    G.t_valid = 1;
    G.t_src = 2;
    UNLOCK();
    time_snapshot();
    struct timeval tv;
    gettimeofday(&tv, NULL);
    int r = rtc_write(tv.tv_sec);
    ESP_LOGI(TAG, "SNTP time set%s", r ? ", PCF85063 write failed" : ", PCF85063 updated");
}

/* ---------------- battery ---------------- */
static adc_oneshot_unit_handle_t s_adc;
static adc_cali_handle_t s_cali;
static adc_channel_t s_adc_ch;

static void adc_start(void)
{
    adc_unit_t unit;
    if (adc_oneshot_io_to_channel(VBAT_GPIO, &unit, &s_adc_ch) != ESP_OK) return;
    adc_oneshot_unit_init_cfg_t uc = { .unit_id = unit, .ulp_mode = ADC_ULP_MODE_DISABLE };
    if (adc_oneshot_new_unit(&uc, &s_adc) != ESP_OK) { s_adc = NULL; return; }
    adc_oneshot_chan_cfg_t cc = { .atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_DEFAULT };
    if (adc_oneshot_config_channel(s_adc, s_adc_ch, &cc) != ESP_OK) {
        adc_oneshot_del_unit(s_adc);
        s_adc = NULL;
        return;
    }
#if ADC_CALI_SCHEME_CURVE_FITTING_SUPPORTED
    adc_cali_curve_fitting_config_t kc = { .unit_id = unit, .chan = s_adc_ch, .atten = ADC_ATTEN_DB_12,
                                           .bitwidth = ADC_BITWIDTH_DEFAULT };
    if (adc_cali_create_scheme_curve_fitting(&kc, &s_cali) != ESP_OK) s_cali = NULL;
#endif
}

/* Resting Li-ion cell, mV -> %. */
static uint8_t liion_percent(int mv)
{
    static const int16_t t[][2] = {
        { 4200, 100 }, { 4100, 90 }, { 4000, 79 }, { 3900, 66 }, { 3800, 50 },
        { 3700, 32 }, { 3600, 15 }, { 3500, 6 }, { 3400, 2 }, { 3300, 0 },
    };
    if (mv >= t[0][0]) return 100;
    for (unsigned i = 1; i < sizeof t / sizeof t[0]; i++)
        if (mv >= t[i][0])
            return (uint8_t)(t[i][1] + (mv - t[i][0]) * (t[i - 1][1] - t[i][1]) / (t[i - 1][0] - t[i][0]));
    return 0;
}

static void battery_read(void)
{
    if (!s_adc) return;
    int sum = 0, n = 0, raw;
    for (int i = 0; i < 16; i++)
        if (adc_oneshot_read(s_adc, s_adc_ch, &raw) == ESP_OK) { sum += raw; n++; }
    if (!n) return;
    raw = sum / n;
    int mv = 0;
    if (!s_cali || adc_cali_raw_to_voltage(s_cali, raw, &mv) != ESP_OK) mv = raw * 3100 / 4095;
    mv *= SVC_VBAT_DIV;
    LOCK();
    G.p_have = mv >= VBAT_ABSENT_MV;
    G.p_mv = G.p_have ? (uint16_t)mv : 0;
    G.p_percent = G.p_have ? liion_percent(mv) : 0xFF;
    UNLOCK();
}

/* ---------------- Wi-Fi (net task only, except the event handler) ---------------- */
static struct {
    int     started, user_off, want, connected, assoc, ignore_leave, retries;
    int64_t retry_at, backoff_us;
    int     scan_pending;
    int64_t scan_next, scan_until;
    char    ssid[SVC_SSID_MAX + 1], pass[SVC_PASS_MAX + 1];
    int     creds_dirty;
} W;
static wifi_ap_record_t *s_aprec;                   /* SVC_SCAN_MAX, PSRAM */

static void wf_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    WfEv e = { 0 };
    if (base == WIFI_EVENT) {
        if (id == WIFI_EVENT_STA_CONNECTED) e.kind = EV_ASSOC;
        else if (id == WIFI_EVENT_STA_DISCONNECTED) {
            e.kind = EV_DISC;
            e.reason = (uint8_t)((wifi_event_sta_disconnected_t *)data)->reason;
        } else if (id == WIFI_EVENT_SCAN_DONE) e.kind = EV_SCAN;
        else return;
    } else if (base == IP_EVENT) {
        if (id == IP_EVENT_STA_GOT_IP) {
            const esp_ip4_addr_t *a = &((ip_event_got_ip_t *)data)->ip_info.ip;
            e.kind = EV_GOTIP;
            e.ip[0] = (uint8_t)esp_ip4_addr1(a); e.ip[1] = (uint8_t)esp_ip4_addr2(a);
            e.ip[2] = (uint8_t)esp_ip4_addr3(a); e.ip[3] = (uint8_t)esp_ip4_addr4(a);
        } else if (id == IP_EVENT_STA_LOST_IP) e.kind = EV_LOSTIP;
        else return;
    } else {
        return;
    }
    xQueueSend(s_ev_q, &e, 0);
    notify_net();
}

static void wf_set(int state)
{
    LOCK();
    G.wf.state = (uint8_t)state;
    if (state != SVC_WF_UP) {
        G.wf.bars = 0;
        G.wf.rssi = 0;
        memset(G.wf.ip, 0, sizeof G.wf.ip);
    }
    if (state == SVC_WF_OFF) G.wf.ssid[0] = 0;
    else strlcpy(G.wf.ssid, W.ssid, sizeof G.wf.ssid);
    UNLOCK();
}

static void creds_save(void)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_str(h, "ssid", W.ssid);
    nvs_set_str(h, "pass", W.pass);
    nvs_commit(h);
    nvs_close(h);
}

static void nvs_str(nvs_handle_t h, const char *key, char *out, size_t n)
{
    size_t len = n;
    if (nvs_get_str(h, key, out, &len) != ESP_OK) out[0] = 0;
}

/* NVS holds the last joined network. poisk.ini wifi_ssid/wifi_pass are the
 * initial values: they win only when they changed since the last boot. */
static void creds_load(const PoiskIni *ini)
{
    nvs_handle_t h;
    char seen_s[SVC_SSID_MAX + 1], seen_p[SVC_PASS_MAX + 1];
    W.ssid[0] = W.pass[0] = 0;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_str(h, "ssid", W.ssid, sizeof W.ssid);
        nvs_str(h, "pass", W.pass, sizeof W.pass);
        nvs_str(h, "ini_ssid", seen_s, sizeof seen_s);
        nvs_str(h, "ini_pass", seen_p, sizeof seen_p);
        if (ini->wifi_ssid[0] && (strcmp(ini->wifi_ssid, seen_s) || strcmp(ini->wifi_pass, seen_p))) {
            strlcpy(W.ssid, ini->wifi_ssid, sizeof W.ssid);
            strlcpy(W.pass, ini->wifi_pass, sizeof W.pass);
            nvs_set_str(h, "ssid", W.ssid);
            nvs_set_str(h, "pass", W.pass);
            nvs_set_str(h, "ini_ssid", ini->wifi_ssid);
            nvs_set_str(h, "ini_pass", ini->wifi_pass);
            nvs_commit(h);
            ESP_LOGI(TAG, "Wi-Fi network from poisk.ini: %s", W.ssid);
        }
        nvs_close(h);
    } else if (ini->wifi_ssid[0]) {
        strlcpy(W.ssid, ini->wifi_ssid, sizeof W.ssid);
        strlcpy(W.pass, ini->wifi_pass, sizeof W.pass);
    }
    W.want = W.ssid[0] != 0;
}

static void wf_connect(void)
{
    wifi_config_t wc;
    memset(&wc, 0, sizeof wc);
    memcpy(wc.sta.ssid, W.ssid, strlen(W.ssid));
    memcpy(wc.sta.password, W.pass, strlen(W.pass));
    wc.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    wc.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    W.want = 1;
    W.retry_at = 0;
    if (esp_wifi_set_config(WIFI_IF_STA, &wc) != ESP_OK) {
        ESP_LOGW(TAG, "Wi-Fi: cannot join '%s' (bad SSID or password length?)", W.ssid);
        W.want = 0;
        wf_set(SVC_WF_FAIL);
        return;
    }
    if (esp_wifi_connect() != ESP_OK) W.retry_at = esp_timer_get_time() + 500000;   /* driver not ready yet */
    wf_set(SVC_WF_JOINING);
}

static int wf_ensure_started(void)
{
    if (W.started) return 1;
    if (esp_wifi_start() != ESP_OK) return 0;
    W.started = 1;
    return 1;
}

static void scan_try(int64_t now)
{
    wifi_scan_config_t sc;
    memset(&sc, 0, sizeof sc);
    esp_err_t r = esp_wifi_scan_start(&sc, false);
    if (r == ESP_OK) { W.scan_pending = 0; return; }
    if (r == ESP_ERR_WIFI_STATE && now < W.scan_until) {    /* busy connecting: retry */
        W.scan_pending = 1;
        W.scan_next = now + 300000;
        return;
    }
    W.scan_pending = 0;
    LOCK();
    G.scanning = 0;
    G.scan_n = 0;
    UNLOCK();
}

static void do_cmd(const Cmd *c, int64_t now)
{
    switch (c->op) {
    case CMD_JOIN:
        W.user_off = 0;
        strlcpy(W.ssid, c->ssid, sizeof W.ssid);
        strlcpy(W.pass, c->pass, sizeof W.pass);
        W.creds_dirty = 1;
        W.retries = 0;
        W.connected = 0;
        W.backoff_us = 2000000;
        if (!wf_ensure_started()) { wf_set(SVC_WF_FAIL); break; }
        if (W.assoc || W.want) {                    /* drop the old network first */
            W.ignore_leave = W.assoc;
            esp_wifi_disconnect();
        }
        wf_connect();
        break;
    case CMD_OFF:
        W.user_off = 1;
        W.want = 0;
        W.scan_pending = 0;
        if (W.started) {
            esp_wifi_disconnect();
            esp_wifi_stop();
            W.started = 0;
        }
        W.assoc = 0;
        wf_set(SVC_WF_OFF);
        LOCK();
        G.scanning = 0;
        UNLOCK();
        break;
    case CMD_SCAN:
        if (!W.started) {
            LOCK();
            G.scanning = 0;
            UNLOCK();
            break;
        }
        W.scan_until = now + 10000000;
        scan_try(now);
        break;
    }
}

static uint8_t sec_of(wifi_auth_mode_t a)
{
    switch (a) {
    case WIFI_AUTH_OPEN: return 0;
    case WIFI_AUTH_WEP: return 1;
    case WIFI_AUTH_WPA_PSK: return 2;
    default: return 3;
    }
}

static void do_ev(const WfEv *e, int64_t now)
{
    switch (e->kind) {
    case EV_ASSOC:
        W.assoc = 1;
        break;
    case EV_DISC:
        W.assoc = 0;
        if (W.ignore_leave && e->reason == WIFI_REASON_ASSOC_LEAVE) { W.ignore_leave = 0; break; }
        if (W.user_off || !W.started) break;
        if (!W.want) { wf_set(SVC_WF_IDLE); break; }
        if (W.connected) {                          /* dropped: reconnect for ever, backing off */
            wf_set(SVC_WF_JOINING);
            W.retry_at = now + W.backoff_us;
            if (W.backoff_us < 30000000) W.backoff_us *= 2;
        } else if (++W.retries < JOIN_TRIES) {
            W.retry_at = now + 1000000;
        } else {
            ESP_LOGW(TAG, "Wi-Fi: '%s' failed (reason %u)", W.ssid, e->reason);
            W.want = 0;
            wf_set(SVC_WF_FAIL);
        }
        break;
    case EV_GOTIP:
        W.connected = 1;
        W.retries = 0;
        W.backoff_us = 2000000;
        wf_set(SVC_WF_UP);
        LOCK();
        memcpy(G.wf.ip, e->ip, 4);
        UNLOCK();
        ESP_LOGI(TAG, "Wi-Fi: '%s' up, %u.%u.%u.%u", W.ssid, e->ip[0], e->ip[1], e->ip[2], e->ip[3]);
        if (W.creds_dirty) { creds_save(); W.creds_dirty = 0; }
        break;
    case EV_LOSTIP:
        LOCK();
        memset(G.wf.ip, 0, sizeof G.wf.ip);
        if (G.wf.state == SVC_WF_UP) G.wf.state = SVC_WF_JOINING;
        UNLOCK();
        break;
    case EV_SCAN: {
        uint16_t n = SVC_SCAN_MAX;
        if (!s_aprec || esp_wifi_scan_get_ap_records(&n, s_aprec) != ESP_OK) n = 0;
        if (!s_aprec) esp_wifi_clear_ap_list();
        LOCK();
        for (int i = 0; i < n; i++) {
            SvcWifiAp *a = &G.scan[i];
            memset(a, 0, sizeof *a);
            memcpy(a->ssid, s_aprec[i].ssid, SVC_SSID_MAX);
            a->ssid[SVC_SSID_MAX] = 0;
            a->rssi = s_aprec[i].rssi;
            a->security = sec_of(s_aprec[i].authmode);
            a->channel = s_aprec[i].primary;
        }
        G.scan_n = n;
        G.scanning = 0;
        UNLOCK();
        break;
    }
    }
}

static void wf_timers(int64_t now)
{
    if (W.want && W.started && W.retry_at && now >= W.retry_at) {
        W.retry_at = 0;
        esp_wifi_connect();
    }
    if (W.scan_pending && now >= W.scan_next) scan_try(now);
}

static void rssi_update(void)
{
    wifi_ap_record_t ap;
    if (G.wf.state != SVC_WF_UP || esp_wifi_sta_get_ap_info(&ap) != ESP_OK) return;
    int r = ap.rssi;
    uint8_t bars = r >= -55 ? 4 : r >= -66 ? 3 : r >= -77 ? 2 : r >= -88 ? 1 : 0;
    LOCK();
    if (G.wf.state == SVC_WF_UP) { G.wf.rssi = (int8_t)r; G.wf.bars = bars; }
    UNLOCK();
}

static int wifi_init(const PoiskIni *ini)
{
    int nvs_ok = 1;
    esp_err_t r = nvs_flash_init();
    if (r == ESP_ERR_NVS_NO_FREE_PAGES || r == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        nvs_flash_erase();
        r = nvs_flash_init();
    }
    if (r != ESP_OK) { ESP_LOGW(TAG, "NVS: %s, Wi-Fi network not remembered", esp_err_to_name(r)); nvs_ok = 0; }
    if (esp_netif_init() != ESP_OK) return -1;
    r = esp_event_loop_create_default();
    if (r != ESP_OK && r != ESP_ERR_INVALID_STATE) return -1;
    if (!esp_netif_create_default_wifi_sta()) return -1;
    wifi_init_config_t wc = WIFI_INIT_CONFIG_DEFAULT();
    if (!nvs_ok) wc.nvs_enable = 0;
    r = esp_wifi_init(&wc);
    if (r != ESP_OK) { ESP_LOGE(TAG, "esp_wifi_init: %s", esp_err_to_name(r)); return -1; }
    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    esp_wifi_set_mode(WIFI_MODE_STA);
    esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wf_event, NULL, NULL);
    esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wf_event, NULL, NULL);
    esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_LOST_IP, wf_event, NULL, NULL);
    s_aprec = heap_caps_calloc(SVC_SCAN_MAX, sizeof(wifi_ap_record_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (nvs_ok) creds_load(ini);
    else if (ini->wifi_ssid[0]) {
        strlcpy(W.ssid, ini->wifi_ssid, sizeof W.ssid);
        strlcpy(W.pass, ini->wifi_pass, sizeof W.pass);
        W.want = 1;
    }
    W.backoff_us = 2000000;
    /* start now so its buffers are taken before app_main maps guest RAM onto internal SRAM */
    if (!wf_ensure_started()) { ESP_LOGE(TAG, "esp_wifi_start failed"); return -1; }
    wf_set(SVC_WF_IDLE);

    esp_sntp_config_t sc = ESP_NETIF_SNTP_DEFAULT_CONFIG(s_ntp);
    sc.sync_cb = on_sntp;
    if (esp_netif_sntp_init(&sc) != ESP_OK) ESP_LOGW(TAG, "SNTP init failed");
    return 0;
}

/* ---------------- connections: helpers ---------------- */
static void slot_fail(Slot *s, int err)
{
    LOCK();
    if (s->state == SVC_ST_CONNECT || s->state == SVC_ST_OPEN) {
        s->state = SVC_ST_ERROR;
        s->err = (uint8_t)(err ? err : SVC_E_CLOSED);
    }
    UNLOCK();
}

static void ring_reset(Slot *s)
{
    s->rx.rd = s->rx.wr = 0;
    s->tx.rd = s->tx.wr = 0;
}

/* The network owner is done (its objects are freed). */
static void slot_release(Slot *s)
{
    LOCK();
    s->owner = OW_NONE;
    if (s->phase == PH_ZOMBIE) {
        ring_reset(s);
        s->phase = PH_FREE;
    }
    UNLOCK();
}

static int slot_zombie(Slot *s)
{
    LOCK();
    int z = s->phase == PH_ZOMBIE;
    UNLOCK();
    return z;
}

static int map_tls_err(esp_tls_t *tls, int is_tls)
{
    esp_tls_error_handle_t eh = NULL;
    int code = 0, flags = 0;
    if (esp_tls_get_error_handle(tls, &eh) != ESP_OK || !eh) return SVC_E_REFUSED;
    esp_err_t e = esp_tls_get_and_clear_last_error(eh, &code, &flags);
    switch (e) {
    case ESP_ERR_ESP_TLS_CANNOT_RESOLVE_HOSTNAME: return SVC_E_DNS;
    case ESP_ERR_ESP_TLS_CANNOT_CREATE_SOCKET: return SVC_E_NOMEM;
    case ESP_ERR_ESP_TLS_FAILED_CONNECT_TO_HOST:
    case ESP_ERR_ESP_TLS_CONNECTION_TIMEOUT:
    case ESP_ERR_ESP_TLS_UNSUPPORTED_PROTOCOL_FAMILY:
    case ESP_ERR_ESP_TLS_SOCKET_SETOPT_FAILED: return SVC_E_REFUSED;
    default: break;
    }
    if (e >= ESP_ERR_MBEDTLS_CERT_PARTLY_OK || code || flags) return SVC_E_TLS;
    return is_tls ? SVC_E_TLS : SVC_E_REFUSED;
}

/* Host name of an http(s) URL, resolved once to tell DNS errors apart
 * (esp_http_client reports every connect failure the same way). */
static int url_predns(const char *url)
{
    const char *p = strstr(url, "://");
    char host[SVC_URL_MAX + 1];
    if (!p) return SVC_E_BADARG;
    p += 3;
    size_t n = strcspn(p, "/?#");
    if (n >= sizeof host) return SVC_E_TOOLONG;
    memcpy(host, p, n);
    host[n] = 0;
    char *h = strrchr(host, '@');
    h = h ? h + 1 : host;
    if (*h == '[') return SVC_OK;                    /* IPv6 literal: let the client try */
    char *colon = strchr(h, ':');
    if (colon) *colon = 0;
    if (!*h) return SVC_E_BADARG;
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(h, NULL, &hints, &res) != 0 || !res) return SVC_E_DNS;
    freeaddrinfo(res);
    return SVC_OK;
}

/* ---------------- job workers (core 0, PSRAM stacks) ---------------- */
static void job_connect(Slot *s)
{
    if (slot_zombie(s)) { slot_release(s); return; }
    int is_tls = s->kind != K_TCP;
    esp_tls_cfg_t cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.timeout_ms = CONNECT_MS;
    cfg.is_plain_tcp = !is_tls;
    if (s->kind == K_TLS) cfg.crt_bundle_attach = esp_crt_bundle_attach;
    /* K_TLS_NV: no CA and no bundle = no verification (CONFIG_ESP_TLS_SKIP_SERVER_CERT_VERIFY) */
    esp_tls_t *tls = esp_tls_init();
    if (!tls) { slot_fail(s, SVC_E_NOMEM); slot_release(s); return; }
    if (esp_tls_conn_new_sync(s->target, (int)strlen(s->target), s->port, &cfg, tls) != 1) {
        int e = map_tls_err(tls, is_tls);
        ESP_LOGW(TAG, "connect %s:%u failed (error %02Xh)", s->target, s->port, e);
        esp_tls_conn_destroy(tls);
        slot_fail(s, e);
        slot_release(s);
        return;
    }
    int fd = -1;
    if (esp_tls_get_conn_sockfd(tls, &fd) == ESP_OK && fd >= 0)
        fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
    LOCK();
    if (s->phase == PH_ACTIVE) {
        s->tls = tls;
        s->is_tls = is_tls;
        s->state = SVC_ST_OPEN;
        s->owner = OW_NET;
        tls = NULL;
    }
    UNLOCK();
    if (tls) {                                      /* closed by the guest meanwhile */
        esp_tls_conn_destroy(tls);
        slot_release(s);
    }
}

static int is_redirect(int code)
{
    return code == 301 || code == 302 || code == 303 || code == 307 || code == 308;
}

static void job_http(Slot *s)
{
    if (slot_zombie(s)) { slot_release(s); return; }
    int e = url_predns(s->target);
    if (e) { slot_fail(s, e); slot_release(s); return; }

    esp_http_client_config_t cfg = {
        .url = s->target,
        .timeout_ms = HTTP_MS,
        .buffer_size = 2048,
        .buffer_size_tx = 1024,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .max_redirection_count = 10,
        .user_agent = "Poisk-1/1.0 (ESP32-S3)",
        .keep_alive_enable = false,
    };
    esp_http_client_handle_t c = esp_http_client_init(&cfg);
    if (!c) { slot_fail(s, SVC_E_NOMEM); slot_release(s); return; }

    int code = 0, eof = 0, err = 0;
    for (;;) {
        if (slot_zombie(s)) goto done;
        esp_err_t r = esp_http_client_open(c, 0);
        if (r != ESP_OK) {
            /* DNS was checked above; a failed TCP connect and a failed TLS
             * handshake look the same here, both are REFUSED */
            err = r == ESP_ERR_HTTP_INVALID_TRANSPORT ? SVC_E_BADARG : SVC_E_REFUSED;
            ESP_LOGW(TAG, "GET %s: open %s", s->target, esp_err_to_name(r));
            goto done;
        }
        if (esp_http_client_fetch_headers(c) < 0) { err = SVC_E_CLOSED; goto done; }
        code = esp_http_client_get_status_code(c);
        if (is_redirect(code) && esp_http_client_set_redirection(c) == ESP_OK) {
            esp_http_client_flush_response(c, NULL);
            esp_http_client_close(c);
            continue;
        }
        break;
    }
    int64_t clen = esp_http_client_get_content_length(c);
    if (esp_http_client_is_chunked_response(c) || clen < 0) clen = -1;
    LOCK();
    s->code = (uint16_t)code;
    s->clen = clen;
    s->hdr_done = 1;
    if (s->state == SVC_ST_CONNECT) s->state = SVC_ST_OPEN;
    UNLOCK();

    for (;;) {
        if (slot_zombie(s)) goto done;
        uint32_t n;
        uint8_t *p = ring_wspan(&s->rx, &n);
        if (!n) { vTaskDelay(pdMS_TO_TICKS(5)); continue; }   /* ring full: the guest reads */
        if (n > 1024) n = 1024;
        int r = esp_http_client_read(c, (char *)p, (int)n);
        if (r > 0) { ring_commit(&s->rx, (uint32_t)r); continue; }
        if (r == -ESP_ERR_HTTP_EAGAIN) continue;
        if (r == 0 && (clen < 0 || esp_http_client_is_complete_data_received(c))) eof = 1;
        else err = SVC_E_CLOSED;
        break;
    }
done:
    esp_http_client_close(c);
    esp_http_client_cleanup(c);
    LOCK();
    if (s->state == SVC_ST_CONNECT || s->state == SVC_ST_OPEN) {
        s->state = eof ? SVC_ST_EOF : SVC_ST_ERROR;
        s->err = (uint8_t)(eof ? 0 : (err ? err : SVC_E_CLOSED));
    }
    UNLOCK();
    slot_release(s);
}

static void job_task(void *arg)
{
    uint8_t h;
    for (;;) {
        if (xQueueReceive(s_job_q, &h, portMAX_DELAY) != pdTRUE || h < 1 || h > SVC_HANDLES) continue;
        Slot *s = &s_slot[h];
        if (s->kind == K_HTTP) job_http(s);
        else job_connect(s);
        notify_net();
    }
}

/* ---------------- net task: TCP/TLS pump ---------------- */
static void net_end(Slot *s, int state, int err)
{
    LOCK();
    if (s->state == SVC_ST_OPEN) {
        s->state = (uint8_t)state;
        s->err = (uint8_t)err;
    }
    UNLOCK();
    esp_tls_conn_destroy(s->tls);
    s->tls = NULL;
    slot_release(s);
}

static int would_block(const Slot *s, ssize_t r)
{
    if (s->is_tls) return r == ESP_TLS_ERR_SSL_WANT_READ || r == ESP_TLS_ERR_SSL_WANT_WRITE;
    return r < 0 && (errno == EAGAIN || errno == EWOULDBLOCK);
}

static void net_io(Slot *s)
{
    uint32_t n;
    for (;;) {                                      /* guest -> socket */
        const uint8_t *p = ring_rspan(&s->tx, &n);
        if (!n) break;
        if (n > 4096) n = 4096;
        ssize_t w = esp_tls_conn_write(s->tls, p, n);
        if (w > 0) { ring_consume(&s->tx, (uint32_t)w); continue; }
        if (would_block(s, w)) break;
        net_end(s, SVC_ST_ERROR, SVC_E_CLOSED);
        return;
    }
    for (;;) {                                      /* socket -> guest */
        uint8_t *p = ring_wspan(&s->rx, &n);
        if (!n) break;
        if (n > 4096) n = 4096;
        ssize_t r = esp_tls_conn_read(s->tls, p, n);
        if (r > 0) { ring_commit(&s->rx, (uint32_t)r); continue; }
        if (r == 0 || (s->is_tls && r == MBEDTLS_ERR_SSL_CONN_EOF)) { net_end(s, SVC_ST_EOF, 0); return; }
        if (would_block(s, r)) break;
        net_end(s, SVC_ST_ERROR, s->is_tls ? SVC_E_TLS : SVC_E_CLOSED);
        return;
    }
}

/* Returns 1 while any handle is in use (poll faster). */
static int net_pump(void)
{
    int active = 0;
    for (int i = 1; i <= SVC_HANDLES; i++) {
        Slot *s = &s_slot[i];
        LOCK();
        int ph = s->phase, ow = s->owner;
        UNLOCK();
        if (ph != PH_FREE) active = 1;
        if (ow != OW_NET) continue;
        if (ph == PH_ZOMBIE) {
            esp_tls_conn_destroy(s->tls);
            s->tls = NULL;
            slot_release(s);
        } else {
            net_io(s);
        }
    }
    return active;
}

static void net_task(void *arg)
{
    int64_t next_sec = 0, next_bat = 0;
    int active = 0;
    if (s_wifi_ok && W.want) wf_connect();
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(active ? 2 : 20));
        int64_t now = esp_timer_get_time();
        if (s_wifi_ok) {
            Cmd c;
            WfEv e;
            while (xQueueReceive(s_cmd_q, &c, 0) == pdTRUE) do_cmd(&c, now);
            while (xQueueReceive(s_ev_q, &e, 0) == pdTRUE) do_ev(&e, now);
            wf_timers(now);
        }
        if (s_bl_dirty) { s_bl_dirty = 0; board_backlight(s_bl_level); }
        if (s_sntp_synced) sntp_done();
        if (now >= next_sec) {
            time_snapshot();
            if (s_wifi_ok) rssi_update();
            next_sec = now + 1000000;
        }
        if (now >= next_bat) { battery_read(); next_bat = now + 10000000; }
        active = s_wifi_ok ? net_pump() : 0;
    }
}

/* ---------------- backend functions (core 1: memory only) ---------------- */
static int wf_up(void)
{
    LOCK();
    int up = G.wf.state == SVC_WF_UP;
    UNLOCK();
    return up;
}

static int b_rtc(void *ctx, SvcTime *t)
{
    LOCK();
    int valid = G.t_valid;
    int64_t us = G.unix_us, mono = G.mono_us;
    int32_t off = G.off;
    UNLOCK();
    if (!valid) return SVC_E_NOTREADY;
    int64_t s = floor_div(us + (esp_timer_get_time() - mono), 1000000) + off;
    int64_t days = floor_div(s, 86400), sod = s - days * 86400;
    int y;
    unsigned m, d;
    civil_from_days(days, &y, &m, &d);
    t->year = (uint16_t)y;
    t->month = (uint8_t)m;
    t->day = (uint8_t)d;
    t->hour = (uint8_t)(sod / 3600);
    t->minute = (uint8_t)(sod / 60 % 60);
    t->second = (uint8_t)(sod % 60);
    return SVC_OK;
}

static int b_power(void *ctx, SvcPower *p)
{
    LOCK();
    int have = G.p_have;
    p->percent = have ? G.p_percent : 0xFF;
    p->mv = have ? G.p_mv : 0;
    UNLOCK();
    p->flags = 0;                   /* charging / external power: not wired to a GPIO on this board */
    return SVC_OK;
}

static int b_backlight(void *ctx, int set, uint8_t *level)
{
    if (set) {
        s_bl_level = *level;
        s_bl_dirty = 1;
        notify_net();
    } else {
        *level = s_bl_level;
    }
    return SVC_OK;
}

static int b_wifi_state(void *ctx, SvcWifiState *s)
{
    LOCK();
    *s = G.wf;
    UNLOCK();
    return SVC_OK;
}

static int b_scan_start(void *ctx)
{
    LOCK();
    int off = G.wf.state == SVC_WF_OFF, busy = G.scanning;
    if (!off) G.scanning = 1;
    UNLOCK();
    if (off) return SVC_E_NONET;
    if (busy) return SVC_OK;
    Cmd c = { .op = CMD_SCAN };
    if (xQueueSend(s_cmd_q, &c, 0) != pdTRUE) {
        LOCK();
        G.scanning = 0;
        UNLOCK();
        return SVC_E_BUSY;
    }
    notify_net();
    return SVC_OK;
}

static int b_scan_read(void *ctx, SvcWifiAp *ap, int max, int *n)
{
    *n = 0;
    LOCK();
    int off = G.wf.state == SVC_WF_OFF, busy = G.scanning, k = G.scan_n < max ? G.scan_n : max;
    if (!off && !busy) memcpy(ap, G.scan, (size_t)k * sizeof *ap);
    UNLOCK();
    if (off) return SVC_E_NONET;
    if (busy) return SVC_E_BUSY;
    *n = k;
    return SVC_OK;
}

static int b_wifi_join(void *ctx, const char *ssid, const char *pass)
{
    Cmd c = { .op = CMD_JOIN };
    strlcpy(c.ssid, ssid, sizeof c.ssid);
    strlcpy(c.pass, pass, sizeof c.pass);
    if (xQueueSend(s_cmd_q, &c, 0) != pdTRUE) return SVC_E_BUSY;
    LOCK();
    G.wf.state = SVC_WF_JOINING;
    G.wf.bars = 0;
    G.wf.rssi = 0;
    memset(G.wf.ip, 0, sizeof G.wf.ip);
    strlcpy(G.wf.ssid, ssid, sizeof G.wf.ssid);
    UNLOCK();
    notify_net();
    return SVC_OK;
}

static int b_wifi_off(void *ctx)
{
    Cmd c = { .op = CMD_OFF };
    if (xQueueSend(s_cmd_q, &c, 0) != pdTRUE) return SVC_E_BUSY;
    LOCK();
    memset(&G.wf, 0, sizeof G.wf);
    G.wf.state = SVC_WF_OFF;
    G.scanning = 0;
    UNLOCK();
    notify_net();
    return SVC_OK;
}

static int claim(uint8_t kind, const char *target, uint16_t port, int *handle)
{
    int h = 0;
    LOCK();
    for (int i = 1; i <= SVC_HANDLES; i++) {
        Slot *s = &s_slot[i];
        if (s->phase != PH_FREE) continue;
        s->phase = PH_ACTIVE;
        s->owner = OW_JOB;
        s->kind = kind;
        s->state = SVC_ST_CONNECT;
        s->err = 0;
        s->hdr_done = 0;
        s->code = 0;
        s->clen = -1;
        h = i;
        break;
    }
    UNLOCK();
    if (!h) return SVC_E_NOHANDLE;
    strlcpy(s_slot[h].target, target, SVC_URL_MAX + 1);
    s_slot[h].port = port;
    uint8_t hb = (uint8_t)h;
    if (xQueueSend(s_job_q, &hb, 0) != pdTRUE) {
        LOCK();
        s_slot[h].phase = PH_FREE;
        s_slot[h].owner = OW_NONE;
        UNLOCK();
        return SVC_E_BUSY;
    }
    *handle = h;
    return SVC_OK;
}

static Slot *active_slot(int h)
{
    if (h < 1 || h > SVC_HANDLES) return NULL;
    Slot *s = &s_slot[h];
    LOCK();
    int ok = s->phase == PH_ACTIVE;
    UNLOCK();
    return ok ? s : NULL;
}

/* Host names: letters, digits, '.', '-' (same rule as the host backend). */
static int host_ok(const char *s)
{
    for (; *s; s++)
        if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') ||
              (*s >= '0' && *s <= '9') || *s == '.' || *s == '-')) return 0;
    return 1;
}

static int url_ok(const char *s)
{
    for (; *s; s++) if ((unsigned char)*s <= 0x20 || (unsigned char)*s >= 0x7F) return 0;
    return 1;
}

static int b_open(void *ctx, const char *host, uint16_t port, uint8_t flags, int *handle)
{
    if (!wf_up()) return SVC_E_NONET;
    if (!host_ok(host) || port == 0) return SVC_E_BADARG;
    uint8_t kind = (flags & SVC_OPEN_TLS_NOVERIFY) ? K_TLS_NV : (flags & SVC_OPEN_TLS) ? K_TLS : K_TCP;
    return claim(kind, host, port, handle);
}

static int b_send(void *ctx, int h, const uint8_t *buf, uint16_t len, uint16_t *sent)
{
    Slot *s = active_slot(h);
    *sent = 0;
    if (!s) return SVC_E_NOHANDLE;
    if (s->kind == K_HTTP) return SVC_E_BADARG;
    LOCK();
    int st = s->state, er = s->err;
    UNLOCK();
    if (st == SVC_ST_ERROR) return er;
    if (st != SVC_ST_CONNECT && st != SVC_ST_OPEN) return SVC_E_CLOSED;
    if (!wf_up()) return SVC_E_NONET;
    *sent = (uint16_t)ring_put(&s->tx, buf, len);   /* buffered; the pump sends it once open */
    if (*sent) notify_net();
    return SVC_OK;
}

static int b_recv(void *ctx, int h, uint8_t *buf, uint16_t len, uint16_t *got)
{
    Slot *s = active_slot(h);
    *got = 0;
    if (!s) return SVC_E_NOHANDLE;
    *got = (uint16_t)ring_get(&s->rx, buf, len);
    if (*got) return SVC_OK;
    LOCK();
    int st = s->state, er = s->err;
    UNLOCK();
    if (st == SVC_ST_ERROR) return er;
    if ((st == SVC_ST_CONNECT || st == SVC_ST_OPEN) && !wf_up()) return SVC_E_NONET;
    return SVC_OK;
}

static int b_status(void *ctx, int h, SvcConnStatus *st)
{
    Slot *s = active_slot(h);
    if (!s) return SVC_E_NOHANDLE;
    LOCK();
    st->state = s->state;
    st->http_code = (s->kind == K_HTTP && s->hdr_done) ? s->code : 0;
    UNLOCK();
    st->avail = ring_fill(&s->rx);
    return SVC_OK;
}

static int b_close(void *ctx, int h)
{
    if (h < 1 || h > SVC_HANDLES) return SVC_E_NOHANDLE;
    Slot *s = &s_slot[h];
    LOCK();
    int ok = s->phase == PH_ACTIVE;
    if (ok) {
        if (s->owner == OW_NONE) {
            ring_reset(s);
            s->phase = PH_FREE;
        } else {
            s->phase = PH_ZOMBIE;               /* the owner frees it */
        }
    }
    UNLOCK();
    if (!ok) return SVC_E_NOHANDLE;
    notify_net();
    return SVC_OK;
}

static int b_http_get(void *ctx, const char *url, int *handle)
{
    if (!wf_up()) return SVC_E_NONET;
    if (!url_ok(url)) return SVC_E_BADARG;
    return claim(K_HTTP, url, 0, handle);
}

static int b_http_info(void *ctx, int h, uint16_t *code, uint32_t *len)
{
    Slot *s = active_slot(h);
    if (!s) return SVC_E_NOHANDLE;
    if (s->kind != K_HTTP) return SVC_E_BADARG;
    LOCK();
    int hd = s->hdr_done;
    *code = hd ? s->code : 0;
    *len = (hd && s->clen >= 0 && s->clen < 0xFFFFFFFFLL) ? (uint32_t)s->clen : 0xFFFFFFFFu;
    UNLOCK();
    return SVC_OK;
}

/* ---------------- public ---------------- */
void svc_esp_start(const PoiskIni *ini)
{
    strlcpy(s_tz, ini->tz[0] ? ini->tz : "CET-1CEST,M3.5.0,M10.5.0/3", sizeof s_tz);
    strlcpy(s_ntp, ini->ntp[0] ? ini->ntp : "pool.ntp.org", sizeof s_ntp);
    setenv("TZ", s_tz, 1);
    tzset();
    s_bl_level = (uint8_t)ini->backlight;

    int64_t u;
    int rr = rtc_read(&u);
    s_rtc_ok = rr != -1;
    if (rr == 0) {
        struct timeval tv = { .tv_sec = (time_t)u, .tv_usec = 0 };
        settimeofday(&tv, NULL);
        G.t_valid = 1;
        G.t_src = 1;
    }
    ESP_LOGI(TAG, "PCF85063: %s, TZ %s", rr == 0 ? "time valid" : rr == -1 ? "no answer at 0x51" :
             "time not set (oscillator stopped)", s_tz);
    time_snapshot();
    adc_start();
    battery_read();
    ESP_LOGI(TAG, "VBAT ADC on GPIO%d: %s, %u mV", VBAT_GPIO, s_adc ? (s_cali ? "calibrated" : "raw") : "absent",
             (unsigned)G.p_mv);

    s_bufs_ok = 1;
    for (int i = 1; i <= SVC_HANDLES; i++) {
        Slot *s = &s_slot[i];
        s->target = heap_caps_malloc(SVC_URL_MAX + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        s->rx.buf = heap_caps_malloc(RX_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        s->tx.buf = heap_caps_malloc(TX_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        s->rx.size = RX_SIZE;
        s->tx.size = TX_SIZE;
        if (!s->target || !s->rx.buf || !s->tx.buf) s_bufs_ok = 0;
    }
    s_cmd_q = xQueueCreate(4, sizeof(Cmd));
    s_ev_q = xQueueCreate(16, sizeof(WfEv));
    s_job_q = xQueueCreate(2 * SVC_HANDLES, sizeof(uint8_t));
    if (!s_cmd_q || !s_ev_q || !s_job_q) s_bufs_ok = 0;

    SvcBackend *b = &s_be;
    b->ctx = NULL;
    b->platform = SVC_PLAT_P0;
    b->caps = SVC_CAP_RTC | SVC_CAP_POWER;
    b->rtc = b_rtc;
    b->power = b_power;
    b->backlight = b_backlight;

    if (ini->wifi && s_bufs_ok) {
        size_t before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
        s_wifi_ok = wifi_init(ini) == 0;
        ESP_LOGI(TAG, "Wi-Fi %s, took %u KB internal RAM", s_wifi_ok ? "on" : "FAILED",
                 (unsigned)((before - heap_caps_get_free_size(MALLOC_CAP_INTERNAL)) / 1024));
    } else if (ini->wifi) {
        ESP_LOGE(TAG, "no PSRAM for connection buffers: network off");
    }

    if (xTaskCreatePinnedToCore(net_task, "svc_net", NET_STACK, NULL, 4, &s_net, 0) != pdPASS) {
        ESP_LOGE(TAG, "svc_net task not created: services frozen");
        s_wifi_ok = 0;
    }
    int jobs = 0;
    if (s_wifi_ok)
        for (int i = 0; i < JOB_TASKS; i++)
            if (xTaskCreatePinnedToCoreWithCaps(job_task, "svc_job", JOB_STACK, NULL, 3, NULL, 0,
                                                MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS) jobs++;
    if (s_wifi_ok && jobs) {
        b->caps |= SVC_CAP_WIFI | SVC_CAP_TCP | SVC_CAP_TLS | SVC_CAP_HTTP;
        b->conn_open = b_open;
        b->conn_send = b_send;
        b->conn_recv = b_recv;
        b->conn_status = b_status;
        b->conn_close = b_close;
        b->http_get = b_http_get;
        b->http_info = b_http_info;
    }
    if (s_wifi_ok) {
        b->wifi_state = b_wifi_state;
        b->wifi_scan_start = b_scan_start;
        b->wifi_scan_read = b_scan_read;
        b->wifi_join = b_wifi_join;
        b->wifi_off = b_wifi_off;
    }
    ESP_LOGI(TAG, "INT E0h services: caps %04X, %d workers, network %s%s", b->caps, jobs,
             s_wifi_ok ? "on" : "off", s_wifi_ok && W.want ? ", auto-connect" : "");
}

const SvcBackend *svc_esp_backend(void) { return &s_be; }

size_t svc_esp_int_reserve(void) { return s_wifi_ok ? NET_RESERVE : 0; }

void svc_esp_status(char *buf, size_t n)
{
    static const char *const names[] = { "off", "idle", "join", "up", "fail" };
    LOCK();
    SvcWifiState w = G.wf;
    int tv = G.t_valid, src = G.t_src;
    int conns = 0;
    for (int i = 1; i <= SVC_HANDLES; i++) conns += s_slot[i].phase != PH_FREE;
    UNLOCK();
    snprintf(buf, n, "wifi=%s,rssi=%d,ip=%u.%u.%u.%u,conns=%d,time=%s,rtc=%s",
             s_wifi_ok ? names[w.state < 5 ? w.state : 4] : "none", w.rssi, w.ip[0], w.ip[1], w.ip[2], w.ip[3],
             conns, !tv ? "none" : src == 2 ? "sntp" : "rtc", s_rtc_ok ? "ok" : "none");
}
