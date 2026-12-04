/* Poisk-1 emulator: INT E0h services backend for the host. See svc_host.h.
 *
 * Connections (handles 1..8) each have a receive ring:
 *  - TCP / TLS: CURLOPT_CONNECT_ONLY, the connect (and TLS handshake) runs in
 *    the multi handle; once it is DONE, curl_easy_send / curl_easy_recv move
 *    the data (non-blocking). The handle stays in the multi handle until it
 *    is closed: removing it drops the connection ("Failed to get recent
 *    socket", libcurl 8.12).
 *  - HTTP(S) GET: a normal multi transfer; the write callback fills the ring
 *    and pauses the transfer when the ring is full. Redirects are followed
 *    (http and https only).
 *  - agent: an HTTP POST whose write callback decodes the answer (core/agent.c).
 *  - SSH: a thread of its own (ssh_host.c); this file only passes calls on.
 * Nothing here blocks except the optional short wait (wait_ms). */
#define _POSIX_C_SOURCE 200112L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <poll.h>
#include <curl/curl.h>
#include "svc_host.h"
#include "ssh_host.h"
#include "agent.h"

#define RING_SIZE (64u * 1024u)        /* > CURL_MAX_WRITE_SIZE, power of two */

typedef struct Conn {
    int       used, http;
    CURL     *e;
    int       in_multi;
    int       state;                    /* SVC_ST_* */
    int       err;                      /* SVC_E_* when state == SVC_ST_ERROR */
    uint8_t  *ring;
    uint32_t  rd, wr;                   /* fill = wr - rd */
    int       paused;
    int       expect;                   /* reply expected: opened or sent, nothing read since */
    int       hdr_done;                 /* final response headers seen */
    long      code;
    curl_off_t clen;
    char      errbuf[CURL_ERROR_SIZE];
    SshHost  *ssh;                      /* SSH connections: nothing else is used */
    AgentChat *chat;                    /* agent questions (http is set too) */
    char     *body;
    struct curl_slist *hdrs;
} Conn;

struct SvcHost {
    SvcBackend be;
    int        net, wait_ms;
    int        reply_ms;                /* longer wait while a reply is expected (0 = off) */
    CURLM     *multi;
    Conn       c[SVC_HANDLES + 1];      /* index = handle, 0 unused */
    int        wf_state;
    char       ssid[SVC_SSID_MAX + 1];
    uint8_t    backlight;
    AgentChat  chat;
    char       dir[512];                /* settings: POISK_HOME or ~/.poisk */
};

/* ---------------- helpers ---------------- */

static uint32_t ring_fill(const Conn *c) { return c->wr - c->rd; }
static uint32_t ring_free(const Conn *c) { return RING_SIZE - ring_fill(c); }

static void ring_put(Conn *c, const uint8_t *p, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) c->ring[(c->wr + i) & (RING_SIZE - 1)] = p[i];
    c->wr += n;
}

static uint32_t ring_get(Conn *c, uint8_t *p, uint32_t n)
{
    uint32_t k = ring_fill(c);
    if (n > k) n = k;
    for (uint32_t i = 0; i < n; i++) p[i] = c->ring[(c->rd + i) & (RING_SIZE - 1)];
    c->rd += n;
    return n;
}

static int map_curl(CURLcode r)
{
    switch (r) {
    case CURLE_OK: return SVC_OK;
    case CURLE_COULDNT_RESOLVE_HOST:
    case CURLE_COULDNT_RESOLVE_PROXY: return SVC_E_DNS;
    case CURLE_COULDNT_CONNECT:
    case CURLE_OPERATION_TIMEDOUT:
    case CURLE_GOT_NOTHING: return SVC_E_REFUSED;
    case CURLE_SSL_CONNECT_ERROR:
    case CURLE_PEER_FAILED_VERIFICATION:
    case CURLE_SSL_CERTPROBLEM:
    case CURLE_SSL_CIPHER:
    case CURLE_SSL_CACERT_BADFILE:
    case CURLE_SSL_ISSUER_ERROR:
    case CURLE_SSL_INVALIDCERTSTATUS:
    case CURLE_SSL_PINNEDPUBKEYNOTMATCH: return SVC_E_TLS;
    case CURLE_OUT_OF_MEMORY: return SVC_E_NOMEM;
    case CURLE_UNSUPPORTED_PROTOCOL:
    case CURLE_URL_MALFORMAT: return SVC_E_BADARG;
    default: return SVC_E_CLOSED;
    }
}

static Conn *conn_get(SvcHost *h, int handle)
{
    if (handle < 1 || handle > SVC_HANDLES || !h->c[handle].used) return NULL;
    return &h->c[handle];
}

static void conn_free(SvcHost *h, Conn *c)
{
    if (c->ssh) ssh_host_close(c->ssh);
    if (c->e) {
        if (c->in_multi) curl_multi_remove_handle(h->multi, c->e);
        curl_easy_cleanup(c->e);
    }
    if (c->chat && c->chat->busy) agent_end(c->chat);      /* given up: forget the question */
    curl_slist_free_all(c->hdrs);
    free(c->body);
    free(c->ring);
    memset(c, 0, sizeof *c);
}

static int g_debug = -1;                /* POISK_SVC_DEBUG=1: log network errors */

static void conn_fail_curl(Conn *c, CURLcode r, const char *where);

static void conn_fail(Conn *c, int err)
{
    c->state = SVC_ST_ERROR;
    c->err = err ? err : SVC_E_CLOSED;
}

static void conn_fail_curl(Conn *c, CURLcode r, const char *where)
{
    if (g_debug < 0) g_debug = getenv("POISK_SVC_DEBUG") != NULL;
    if (g_debug)
        fprintf(stderr, "services: %s: curl %d %s (%s)\n", where, (int)r,
                curl_easy_strerror(r), c->errbuf);
    conn_fail(c, map_curl(r));
}

/* The answer has ended. */
static void agent_done(Conn *c)
{
    int good = agent_end(c->chat);
    if (c->code == 401 || c->code == 403) conn_fail(c, SVC_E_AUTH);
    else if (c->code == 429 || c->code >= 500) conn_fail(c, SVC_E_BUSY);
    else if (c->code != 200) conn_fail(c, SVC_E_BADARG);
    else if (!good) conn_fail(c, SVC_E_CLOSED);
    else c->state = SVC_ST_EOF;
}

/* Run the multi handle and collect finished transfers. */
static void pump(SvcHost *h)
{
    int running = 0;
    CURLMsg *msg;
    int left;
    curl_multi_perform(h->multi, &running);
    while ((msg = curl_multi_info_read(h->multi, &left)) != NULL) {
        if (msg->msg != CURLMSG_DONE) continue;
        Conn *c = NULL;
        curl_easy_getinfo(msg->easy_handle, CURLINFO_PRIVATE, (char **)&c);
        if (!c) continue;
        CURLcode r = msg->data.result;
        if (c->http || r != CURLE_OK) {
            curl_multi_remove_handle(h->multi, c->e);
            c->in_multi = 0;
        }
        if (c->http) {
            long code = 0;
            curl_easy_getinfo(c->e, CURLINFO_RESPONSE_CODE, &code);
            c->code = code;
            c->hdr_done = 1;
            if (r != CURLE_OK) conn_fail_curl(c, r, "http");
            else if (c->chat) agent_done(c);
            else c->state = SVC_ST_EOF;
        } else {
            if (r == CURLE_OK) c->state = SVC_ST_OPEN;
            else conn_fail_curl(c, r, "connect");
        }
    }
}

/* TCP: move what the socket has into the ring. */
static void tcp_fill(Conn *c)
{
    uint8_t buf[4096];
    while (c->state == SVC_ST_OPEN && ring_free(c) > 0) {
        size_t want = ring_free(c) < sizeof buf ? ring_free(c) : sizeof buf, n = 0;
        CURLcode r = curl_easy_recv(c->e, buf, want, &n);
        if (r == CURLE_AGAIN) break;
        if (r != CURLE_OK) { conn_fail_curl(c, r, "recv"); break; }
        if (n == 0) { c->state = SVC_ST_EOF; break; }
        ring_put(c, buf, (uint32_t)n);
    }
}

static void conn_update(SvcHost *h, Conn *c)
{
    pump(h);
    if (!c->http) tcp_fill(c);
}

static int conn_busy(const Conn *c)
{
    return c->state == SVC_ST_CONNECT || c->state == SVC_ST_OPEN;
}

/* Nothing to read on a busy connection: wait a little for the network.
 * After an open or a send (c->expect) wait up to reply_ms once, so a turbo
 * guest does not run far ahead of a slow peer; otherwise up to wait_ms. */
static void conn_wait(SvcHost *h, Conn *c)
{
    int ms = (c->expect && h->reply_ms > 0) ? h->reply_ms : h->wait_ms;
    if (ms <= 0 || !conn_busy(c)) return;
    if (ring_fill(c)) { c->expect = 0; return; }
    if (!c->http && c->state == SVC_ST_OPEN) {
        curl_socket_t s = CURL_SOCKET_BAD;
        if (curl_easy_getinfo(c->e, CURLINFO_ACTIVESOCKET, &s) == CURLE_OK && s != CURL_SOCKET_BAD) {
            struct pollfd p = { s, POLLIN, 0 };
            poll(&p, 1, ms);
        }
    } else if (c->in_multi) {
        curl_multi_poll(h->multi, NULL, 0, ms, NULL);
    } else {
        return;                                   /* paused HTTP: the guest must read */
    }
    conn_update(h, c);
    if (c->state != SVC_ST_CONNECT) c->expect = 0;   /* one long wait per request */
}

static int conn_slot(SvcHost *h)
{
    for (int i = 1; i <= SVC_HANDLES; i++) if (!h->c[i].used) return i;
    return 0;
}

static int alloc_conn(SvcHost *h, int http, int *handle, Conn **out)
{
    for (int i = 1; i <= SVC_HANDLES; i++) {
        if (h->c[i].used) continue;
        Conn *c = &h->c[i];
        memset(c, 0, sizeof *c);
        c->ring = malloc(RING_SIZE);
        c->e = curl_easy_init();
        if (!c->ring || !c->e) {
            if (c->e) curl_easy_cleanup(c->e);
            free(c->ring);
            memset(c, 0, sizeof *c);
            return SVC_E_NOMEM;
        }
        c->used = 1;
        c->http = http;
        c->state = SVC_ST_CONNECT;
        c->clen = -1;
        curl_easy_setopt(c->e, CURLOPT_PRIVATE, (char *)c);
        curl_easy_setopt(c->e, CURLOPT_ERRORBUFFER, c->errbuf);
        curl_easy_setopt(c->e, CURLOPT_NOSIGNAL, 1L);
        curl_easy_setopt(c->e, CURLOPT_CONNECTTIMEOUT, 20L);
        curl_easy_setopt(c->e, CURLOPT_PROTOCOLS_STR, "http,https");
        curl_easy_setopt(c->e, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
        *handle = i;
        *out = c;
        return SVC_OK;
    }
    return SVC_E_NOHANDLE;
}

static int start(SvcHost *h, Conn *c)
{
    if (curl_multi_add_handle(h->multi, c->e) != CURLM_OK) return SVC_E_NOMEM;
    c->in_multi = 1;
    pump(h);
    return SVC_OK;
}

/* Host names: letters, digits, '.', '-' (no URL syntax can sneak in). */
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

/* ---------------- backend functions ---------------- */

static int b_rtc(void *ctx, SvcTime *t)
{
    time_t now = time(NULL);
    struct tm tm;
    (void)ctx;
    if (!localtime_r(&now, &tm)) return SVC_E_NOTREADY;
    t->year = (uint16_t)(tm.tm_year + 1900);
    t->month = (uint8_t)(tm.tm_mon + 1);
    t->day = (uint8_t)tm.tm_mday;
    t->hour = (uint8_t)tm.tm_hour;
    t->minute = (uint8_t)tm.tm_min;
    t->second = (uint8_t)(tm.tm_sec > 59 ? 59 : tm.tm_sec);
    return SVC_OK;
}

static int b_power(void *ctx, SvcPower *p)
{
    (void)ctx;
    p->percent = 0xFF;                  /* no battery */
    p->flags = 0x02;                    /* external power */
    p->mv = 0;
    return SVC_OK;
}

static int b_backlight(void *ctx, int set, uint8_t *level)
{
    SvcHost *h = ctx;
    if (set) h->backlight = *level;
    else *level = h->backlight;
    return SVC_OK;
}

static int b_wifi_state(void *ctx, SvcWifiState *s)
{
    SvcHost *h = ctx;
    if (h->wf_state == SVC_WF_JOINING) h->wf_state = SVC_WF_UP;   /* joins take one poll */
    s->state = (uint8_t)h->wf_state;
    if (h->wf_state == SVC_WF_UP) {
        s->bars = 4;
        s->rssi = -45;
        s->ip[0] = 127; s->ip[1] = 0; s->ip[2] = 0; s->ip[3] = 1;
        memcpy(s->ssid, h->ssid, sizeof h->ssid);
    }
    return SVC_OK;
}

static int b_scan_start(void *ctx)
{
    SvcHost *h = ctx;
    return h->wf_state == SVC_WF_OFF ? SVC_E_NONET : SVC_OK;
}

static int b_scan_read(void *ctx, SvcWifiAp *ap, int max, int *n)
{
    SvcHost *h = ctx;
    if (h->wf_state == SVC_WF_OFF) return SVC_E_NONET;
    *n = 0;
    if (max < 1) return SVC_OK;
    strcpy(ap[0].ssid, "host");
    ap[0].rssi = -45;
    ap[0].security = 3;
    ap[0].channel = 6;
    *n = 1;
    return SVC_OK;
}

static int b_wifi_join(void *ctx, const char *ssid, const char *pass)
{
    SvcHost *h = ctx;
    (void)pass;
    snprintf(h->ssid, sizeof h->ssid, "%s", ssid);
    h->wf_state = SVC_WF_JOINING;
    return SVC_OK;
}

static int b_wifi_off(void *ctx)
{
    SvcHost *h = ctx;
    h->wf_state = SVC_WF_OFF;
    h->ssid[0] = 0;
    return SVC_OK;
}

static int net_up(const SvcHost *h)
{
    return h->wf_state == SVC_WF_UP || h->wf_state == SVC_WF_JOINING;
}

static int b_open(void *ctx, const char *host, uint16_t port, uint8_t flags, int *handle)
{
    SvcHost *h = ctx;
    Conn *c;
    char url[SVC_HOST_MAX + 32];
    if (!net_up(h)) return SVC_E_NONET;
    if (!host_ok(host)) return SVC_E_BADARG;
    int tls = flags & (SVC_OPEN_TLS | SVC_OPEN_TLS_NOVERIFY);
    int e = alloc_conn(h, 0, handle, &c);
    if (e) return e;
    snprintf(url, sizeof url, "%s://%s:%u", tls ? "https" : "http", host, (unsigned)port);
    curl_easy_setopt(c->e, CURLOPT_URL, url);
    curl_easy_setopt(c->e, CURLOPT_CONNECT_ONLY, 1L);
    /* raw stream: no ALPN, or libcurl would route the bytes through HTTP/2 */
    curl_easy_setopt(c->e, CURLOPT_SSL_ENABLE_ALPN, 0L);
    curl_easy_setopt(c->e, CURLOPT_HTTP_VERSION, (long)CURL_HTTP_VERSION_1_1);
    if (flags & SVC_OPEN_TLS_NOVERIFY) {
        curl_easy_setopt(c->e, CURLOPT_SSL_VERIFYPEER, 0L);
        curl_easy_setopt(c->e, CURLOPT_SSL_VERIFYHOST, 0L);
    }
    e = start(h, c);
    if (e) conn_free(h, c);
    else c->expect = 1;
    return e;
}

static int b_send(void *ctx, int handle, const uint8_t *buf, uint16_t len, uint16_t *sent)
{
    SvcHost *h = ctx;
    Conn *c = conn_get(h, handle);
    *sent = 0;
    if (!c) return SVC_E_NOHANDLE;
    if (c->http) return SVC_E_BADARG;
    if (!net_up(h)) return SVC_E_NONET;
    if (c->ssh) {
        int st, err;
        uint32_t av;
        ssh_host_status(c->ssh, &st, &err, &av);
        if (st == SVC_ST_ERROR) return err;
        if (st == SVC_ST_EOF) return SVC_E_CLOSED;
        *sent = ssh_host_send(c->ssh, buf, len);
        if (*sent) c->expect = 1;
        return SVC_OK;
    }
    conn_update(h, c);
    if (c->state == SVC_ST_CONNECT || len == 0) return SVC_OK;
    if (c->state == SVC_ST_ERROR) return c->err;
    if (c->state != SVC_ST_OPEN) return SVC_E_CLOSED;
    size_t n = 0;
    CURLcode r = curl_easy_send(c->e, buf, len, &n);
    if (r == CURLE_AGAIN) return SVC_OK;
    if (r != CURLE_OK) { conn_fail_curl(c, r, "send"); return c->err; }
    *sent = (uint16_t)n;
    if (n) c->expect = 1;
    return SVC_OK;
}

/* SSH state after a short wait for news (as conn_wait does for the others) */
static void ssh_poll(SvcHost *h, Conn *c, int *state, int *err, uint32_t *avail)
{
    int ms = (c->expect && h->reply_ms > 0) ? h->reply_ms : h->wait_ms;
    ssh_host_status(c->ssh, state, err, avail);
    if (*avail) c->expect = 0;
    if (*avail || ms <= 0 || (*state != SVC_ST_CONNECT && *state != SVC_ST_OPEN)) return;
    ssh_host_wait(c->ssh, ms);
    ssh_host_status(c->ssh, state, err, avail);
    if (*state != SVC_ST_CONNECT) c->expect = 0;
}

static int b_recv(void *ctx, int handle, uint8_t *buf, uint16_t len, uint16_t *got)
{
    SvcHost *h = ctx;
    Conn *c = conn_get(h, handle);
    *got = 0;
    if (!c) return SVC_E_NOHANDLE;
    if (!net_up(h)) return SVC_E_NONET;
    if (c->ssh) {
        int st, err;
        uint32_t av;
        ssh_poll(h, c, &st, &err, &av);
        *got = ssh_host_recv(c->ssh, buf, len);
        return *got == 0 && st == SVC_ST_ERROR ? err : SVC_OK;
    }
    conn_update(h, c);
    conn_wait(h, c);
    *got = (uint16_t)ring_get(c, buf, len);
    if (c->http && c->paused && ring_free(c) >= CURL_MAX_WRITE_SIZE + AGENT_NOTE_MAX) {
        c->paused = 0;
        curl_easy_pause(c->e, CURLPAUSE_CONT);   /* may refill the ring now */
    }
    if (!c->http) tcp_fill(c);
    if (*got == 0 && c->state == SVC_ST_ERROR) return c->err;
    return SVC_OK;
}

static int b_status(void *ctx, int handle, SvcConnStatus *st)
{
    SvcHost *h = ctx;
    Conn *c = conn_get(h, handle);
    if (!c) return SVC_E_NOHANDLE;
    if (c->ssh) {
        int state, err;
        ssh_poll(h, c, &state, &err, &st->avail);
        st->state = (uint8_t)state;
        return SVC_OK;
    }
    conn_update(h, c);
    conn_wait(h, c);
    st->state = (uint8_t)c->state;
    if (c->http && c->state == SVC_ST_CONNECT && c->hdr_done) st->state = SVC_ST_OPEN;
    st->avail = ring_fill(c);
    st->http_code = c->http && c->hdr_done ? (uint16_t)c->code : 0;
    return SVC_OK;
}

static int b_close(void *ctx, int handle)
{
    SvcHost *h = ctx;
    Conn *c = conn_get(h, handle);
    if (!c) return SVC_E_NOHANDLE;
    conn_free(h, c);
    return SVC_OK;
}

static size_t http_write(char *p, size_t sz, size_t nm, void *ud)
{
    Conn *c = ud;
    size_t n = sz * nm;
    if (n > ring_free(c)) { c->paused = 1; return CURL_WRITEFUNC_PAUSE; }
    ring_put(c, (const uint8_t *)p, (uint32_t)n);
    if (c->state == SVC_ST_CONNECT) c->state = SVC_ST_OPEN;
    return n;
}

/* The blank line ends a header block; the block of the final response
 * (not 1xx, not a followed 3xx) gives the code and the length. */
static size_t http_header(char *p, size_t sz, size_t nm, void *ud)
{
    Conn *c = ud;
    size_t n = sz * nm;
    if ((n == 2 && p[0] == '\r' && p[1] == '\n') || (n == 1 && p[0] == '\n')) {
        long code = 0;
        char *loc = NULL;
        curl_easy_getinfo(c->e, CURLINFO_RESPONSE_CODE, &code);
        curl_easy_getinfo(c->e, CURLINFO_REDIRECT_URL, &loc);
        if (code >= 200 && !(code >= 300 && code < 400 && loc)) {
            curl_off_t len = -1;
            curl_easy_getinfo(c->e, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &len);
            c->code = code;
            c->clen = len;
            c->hdr_done = 1;
            if (c->state == SVC_ST_CONNECT) c->state = SVC_ST_OPEN;
        }
    }
    return n;
}

static int b_http_get(void *ctx, const char *url, int *handle)
{
    SvcHost *h = ctx;
    Conn *c;
    if (!net_up(h)) return SVC_E_NONET;
    if (!url_ok(url)) return SVC_E_BADARG;
    int e = alloc_conn(h, 1, handle, &c);
    if (e) return e;
    curl_easy_setopt(c->e, CURLOPT_URL, url);
    curl_easy_setopt(c->e, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c->e, CURLOPT_MAXREDIRS, 10L);
    curl_easy_setopt(c->e, CURLOPT_USERAGENT, "Poisk-1-emulator/1.0");
    curl_easy_setopt(c->e, CURLOPT_WRITEFUNCTION, http_write);
    curl_easy_setopt(c->e, CURLOPT_WRITEDATA, c);
    curl_easy_setopt(c->e, CURLOPT_HEADERFUNCTION, http_header);
    curl_easy_setopt(c->e, CURLOPT_HEADERDATA, c);
    e = start(h, c);
    if (e) conn_free(h, c);
    else c->expect = 1;
    return e;
}

static int b_http_info(void *ctx, int handle, uint16_t *code, uint32_t *len)
{
    SvcHost *h = ctx;
    Conn *c = conn_get(h, handle);
    if (!c) return SVC_E_NOHANDLE;
    if (!c->http) return SVC_E_BADARG;
    conn_update(h, c);
    conn_wait(h, c);
    *code = c->hdr_done ? (uint16_t)c->code : 0;
    *len = (c->hdr_done && c->clen >= 0 && c->clen < 0xFFFFFFFF) ? (uint32_t)c->clen : 0xFFFFFFFFu;
    return SVC_OK;
}

/* ---------------- SSH ---------------- */

static int b_ssh_open(void *ctx, const char *host, uint16_t port, const char *user,
                      const char *pass, uint8_t cols, uint8_t rows, int *handle)
{
    SvcHost *h = ctx;
    if (!net_up(h)) return SVC_E_NONET;
    if (!host_ok(host) || host[0] == '-') return SVC_E_BADARG;
    int i = conn_slot(h);
    if (!i) return SVC_E_NOHANDLE;
    Conn *c = &h->c[i];
    memset(c, 0, sizeof *c);
    if (!(c->ssh = ssh_host_open(h->dir, host, port, user, pass, cols, rows))) return SVC_E_NOMEM;
    c->used = 1;
    c->expect = 1;
    *handle = i;
    return SVC_OK;
}

static int b_ssh_key(void *ctx, int handle, int op, char *fp, uint8_t *status)
{
    Conn *c = conn_get(ctx, handle);
    if (!c) return SVC_E_NOHANDLE;
    if (!c->ssh) return SVC_E_BADARG;
    return ssh_host_key(c->ssh, op, fp, status);
}

/* ---------------- agent ---------------- */

typedef struct AgentConf { char key[256], model[SVC_INFO_SIZE], url[256]; } AgentConf;

/* DIR/agent.conf: lines key=, model=, url=. Returns 1 if it has a key. The key is
 * read only from this file: a guest program must not spend the money behind a key
 * that happens to be in the user's environment. */
static int agent_conf(const SvcHost *h, AgentConf *a)
{
    char path[sizeof h->dir + 16], line[512];
    memset(a, 0, sizeof *a);
    strcpy(a->model, AGENT_MODEL);
    strcpy(a->url, AGENT_URL);
    snprintf(path, sizeof path, "%s/agent.conf", h->dir);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (!strncmp(line, "key=", 4)) snprintf(a->key, sizeof a->key, "%s", line + 4);
        else if (!strncmp(line, "model=", 6)) snprintf(a->model, sizeof a->model, "%s", line + 6);
        else if (!strncmp(line, "url=", 4)) snprintf(a->url, sizeof a->url, "%s", line + 4);
    }
    fclose(f);
    memset(line, 0, sizeof line);
    /* the model goes into JSON as is; plain HTTP only to this machine (tests) */
    if (strpbrk(a->model, "\"\\") || !url_ok(a->key)) return 0;
    if (strncmp(a->url, "https://", 8) && strncmp(a->url, "http://127.0.0.1:", 17)) return 0;
    return a->key[0] != 0;
}

static int b_agent_info(void *ctx, char *name, uint8_t *ready)
{
    AgentConf a;
    *ready = (uint8_t)agent_conf(ctx, &a);
    memcpy(name, a.model, SVC_INFO_SIZE);
    memset(&a, 0, sizeof a);
    return SVC_OK;
}

static void agent_out(void *ctx, const uint8_t *p, size_t n)
{
    Conn *c = ctx;
    ring_put(c, p, (uint32_t)n);
}

static size_t agent_write(char *p, size_t sz, size_t nm, void *ud)
{
    Conn *c = ud;
    size_t n = sz * nm;
    if (c->code != 200) {                   /* an error message, not an answer */
        if (getenv("POISK_SVC_DEBUG")) fprintf(stderr, "services: agent: HTTP %ld %.*s\n", c->code, (int)n, p);
        return n;
    }
    if (c->state == SVC_ST_CONNECT) c->state = SVC_ST_OPEN;
    if (n + AGENT_NOTE_MAX > ring_free(c)) { c->paused = 1; return CURL_WRITEFUNC_PAUSE; }
    agent_feed(c->chat, p, n, agent_out, c);
    return n;
}

static int b_agent_ask(void *ctx, const uint8_t *text, uint16_t len, int fresh, int *handle)
{
    SvcHost *h = ctx;
    AgentConf a;
    Conn *c;
    char auth[sizeof a.key + 16];
    if (!net_up(h)) return SVC_E_NONET;
    if (h->chat.busy) return SVC_E_BUSY;
    if (!agent_conf(h, &a)) return SVC_E_NOCONF;
    int e = alloc_conn(h, 1, handle, &c);
    if (e) return e;
    c->chat = &h->chat;
    c->body = agent_begin(&h->chat, a.model, text, len, fresh);
    snprintf(auth, sizeof auth, "x-api-key: %s", a.key);
    c->hdrs = curl_slist_append(NULL, auth);
    c->hdrs = curl_slist_append(c->hdrs, AGENT_VERSION);
    c->hdrs = curl_slist_append(c->hdrs, "content-type: application/json");
    if (agent_has_fallback(a.model)) c->hdrs = curl_slist_append(c->hdrs, AGENT_BETA);
    curl_easy_setopt(c->e, CURLOPT_URL, a.url);
    curl_easy_setopt(c->e, CURLOPT_HTTPHEADER, c->hdrs);
    curl_easy_setopt(c->e, CURLOPT_POSTFIELDS, c->body);
    curl_easy_setopt(c->e, CURLOPT_USERAGENT, "Poisk-1-emulator/1.1");
    curl_easy_setopt(c->e, CURLOPT_WRITEFUNCTION, agent_write);
    curl_easy_setopt(c->e, CURLOPT_WRITEDATA, c);
    curl_easy_setopt(c->e, CURLOPT_HEADERFUNCTION, http_header);
    curl_easy_setopt(c->e, CURLOPT_HEADERDATA, c);
    memset(&a, 0, sizeof a);
    memset(auth, 0, sizeof auth);
    e = c->body && c->hdrs ? start(h, c) : SVC_E_NOMEM;
    if (e) conn_free(h, c);
    else c->expect = 1;
    return e;
}

/* ---------------- public ---------------- */

void svc_host_set_reply_wait(SvcHost *h, int ms) { if (h) h->reply_ms = ms; }

SvcHost *svc_host_create(int net, int wait_ms)
{
    SvcHost *h = calloc(1, sizeof *h);
    if (!h) return NULL;
    h->net = net;
    h->wait_ms = wait_ms;
    h->backlight = 100;
    SvcBackend *b = &h->be;
    b->ctx = h;
    b->platform = SVC_PLAT_EMU;
    b->caps = SVC_CAP_RTC | SVC_CAP_POWER;
    b->rtc = b_rtc;
    b->power = b_power;
    b->backlight = b_backlight;
    if (net) {
        if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK || !(h->multi = curl_multi_init())) {
            fprintf(stderr, "services: libcurl init failed, network off\n");
            h->net = 0;
            return h;
        }
        b->caps |= SVC_CAP_WIFI | SVC_CAP_TCP | SVC_CAP_TLS | SVC_CAP_HTTP;
        h->wf_state = SVC_WF_UP;
        strcpy(h->ssid, "host");
        b->wifi_state = b_wifi_state;
        b->wifi_scan_start = b_scan_start;
        b->wifi_scan_read = b_scan_read;
        b->wifi_join = b_wifi_join;
        b->wifi_off = b_wifi_off;
        b->conn_open = b_open;
        b->conn_send = b_send;
        b->conn_recv = b_recv;
        b->conn_status = b_status;
        b->conn_close = b_close;
        b->http_get = b_http_get;
        b->http_info = b_http_info;
        const char *d = getenv("POISK_HOME"), *home = getenv("HOME");
        if (d && *d) snprintf(h->dir, sizeof h->dir, "%s", d);
        else snprintf(h->dir, sizeof h->dir, "%s/.poisk", home ? home : ".");
#ifdef HAVE_LIBSSH
        b->caps |= SVC_CAP_SSH;
        b->ssh_open = b_ssh_open;
        b->ssh_key = b_ssh_key;
#endif
        b->caps |= SVC_CAP_AGENT;
        b->agent_info = b_agent_info;
        b->agent_ask = b_agent_ask;
    }
    return h;
}

const SvcBackend *svc_host_backend(SvcHost *h) { return h ? &h->be : NULL; }

void svc_host_destroy(SvcHost *h)
{
    if (!h) return;
    for (int i = 1; i <= SVC_HANDLES; i++) if (h->c[i].used) conn_free(h, &h->c[i]);
    agent_free(&h->chat);
    if (h->multi) {
        curl_multi_cleanup(h->multi);
        curl_global_cleanup();
    }
    free(h);
}
