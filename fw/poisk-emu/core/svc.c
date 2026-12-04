/* Poisk-1 emulator: INT E0h services v1.1. See svc.h and docs/services.md.
 * Every guest value is checked here; a guest must never crash the host. */
#include <stdlib.h>
#include <string.h>
#include "svc.h"

#define CF 0x0001u
#define CHUNK 256               /* host bounce buffer for send/recv */

typedef struct Regs {
    uint16_t fl, ax, bx, cx, dx, bp, si, di, ds, es;
} Regs;

/* ---------- guest memory (8086 wrap: offset within the segment, 20-bit) ---------- */

P_INLINE uint32_t lin(uint16_t seg, uint16_t off)
{
    return (((uint32_t)seg << 4) + off) & 0xFFFFFu;
}

static uint8_t g_rd8(const Svc *s, uint16_t seg, uint16_t off)
{
    return s->mem.rd ? s->mem.rd(s->mem.ctx, lin(seg, off)) : 0xFF;
}

static void g_wr8(const Svc *s, uint16_t seg, uint16_t off, uint8_t v)
{
    if (s->mem.wr) s->mem.wr(s->mem.ctx, lin(seg, off), v);
}

static uint16_t g_rd16(const Svc *s, uint16_t seg, uint16_t off)
{
    return (uint16_t)(g_rd8(s, seg, off) | (g_rd8(s, seg, (uint16_t)(off + 1)) << 8));
}

static void g_wr16(const Svc *s, uint16_t seg, uint16_t off, uint16_t v)
{
    g_wr8(s, seg, off, (uint8_t)v);
    g_wr8(s, seg, (uint16_t)(off + 1), (uint8_t)(v >> 8));
}

/* ASCIIZ at seg:off into out[max+1]. SVC_E_TOOLONG if no NUL within max. */
static int g_str(const Svc *s, uint16_t seg, uint16_t off, char *out, int max)
{
    for (int i = 0; i <= max; i++) {
        uint8_t c = g_rd8(s, seg, (uint16_t)(off + i));
        out[i] = (char)c;
        if (!c) return SVC_OK;
    }
    out[max] = 0;
    return SVC_E_TOOLONG;
}

static void g_put(const Svc *s, uint16_t seg, uint16_t off, const void *src, uint16_t n)
{
    const uint8_t *p = (const uint8_t *)src;
    for (uint16_t i = 0; i < n; i++) g_wr8(s, seg, (uint16_t)(off + i), p[i]);
}

/* ---------- functions ---------- */

#define HAVE(fn) (s->be && s->be->fn)

static int valid_handle(uint16_t h) { return h >= 1 && h <= SVC_HANDLES; }

static int f_rtc(Svc *s, Regs *r)
{
    SvcTime t;
    if (!HAVE(rtc)) return SVC_E_NOTREADY;
    memset(&t, 0, sizeof t);
    int e = s->be->rtc(s->be->ctx, &t);
    if (e) return e;
    if (t.month < 1 || t.month > 12 || t.day < 1 || t.day > 31 ||
        t.hour > 23 || t.minute > 59 || t.second > 59) return SVC_E_NOTREADY;
    r->cx = t.year;
    r->dx = (uint16_t)(t.month << 8 | t.day);
    r->bx = (uint16_t)(t.hour << 8 | t.minute);
    r->ax = t.second;
    return SVC_OK;
}

static int f_power(Svc *s, Regs *r)
{
    SvcPower p;
    if (!HAVE(power)) return SVC_E_NOFUNC;
    memset(&p, 0, sizeof p);
    int e = s->be->power(s->be->ctx, &p);
    if (e) return e;
    r->ax = (uint16_t)(p.flags << 8 | p.percent);
    r->bx = p.mv;
    return SVC_OK;
}

static int f_backlight(Svc *s, Regs *r)
{
    uint8_t al = (uint8_t)r->ax, lv = (uint8_t)r->bx;
    if (!HAVE(backlight)) return SVC_E_NOFUNC;
    if (al > 1 || (al == 1 && lv > 100)) return SVC_E_BADARG;
    int e = s->be->backlight(s->be->ctx, al, &lv);
    if (e) return e;
    if (al == 0) r->bx = (uint16_t)((r->bx & 0xFF00u) | (lv > 100 ? 100 : lv));
    return SVC_OK;
}

static int f_wifi_state(Svc *s, Regs *r)
{
    SvcWifiState w;
    if (!HAVE(wifi_state)) return SVC_E_NOFUNC;
    memset(&w, 0, sizeof w);
    int e = s->be->wifi_state(s->be->ctx, &w);
    if (e) return e;
    w.ssid[SVC_SSID_MAX] = 0;
    r->ax = (uint16_t)((w.bars > 4 ? 4 : w.bars) << 8 | w.state);
    r->bx = (uint16_t)((r->bx & 0xFF00u) | (uint8_t)w.rssi);
    r->cx = (uint16_t)(w.ip[0] << 8 | w.ip[1]);
    r->dx = (uint16_t)(w.ip[2] << 8 | w.ip[3]);
    if (r->di != 0xFFFF) g_put(s, r->es, r->di, w.ssid, (uint16_t)(strlen(w.ssid) + 1));
    return SVC_OK;
}

static int f_wifi_scan(Svc *s, Regs *r)
{
    uint8_t al = (uint8_t)r->ax;
    if (al == 0) {
        if (!HAVE(wifi_scan_start)) return SVC_E_NOFUNC;
        return s->be->wifi_scan_start(s->be->ctx);
    }
    if (al != 1) return SVC_E_BADARG;
    if (!HAVE(wifi_scan_read)) return SVC_E_NOFUNC;
    SvcWifiAp ap[SVC_SCAN_MAX];
    int max = r->cx > SVC_SCAN_MAX ? SVC_SCAN_MAX : r->cx, n = 0;
    memset(ap, 0, sizeof ap);
    int e = s->be->wifi_scan_read(s->be->ctx, ap, max, &n);
    if (e) return e;
    if (n < 0) n = 0;
    if (n > max) n = max;
    for (int i = 0; i < n; i++) {
        uint16_t o = (uint16_t)(r->di + i * SVC_AP_SIZE);
        uint8_t rec[SVC_AP_SIZE];
        memset(rec, 0, sizeof rec);
        ap[i].ssid[SVC_SSID_MAX] = 0;
        memcpy(rec, ap[i].ssid, strlen(ap[i].ssid));
        rec[33] = (uint8_t)ap[i].rssi;
        rec[34] = ap[i].security;
        rec[35] = ap[i].channel;
        g_put(s, r->es, o, rec, SVC_AP_SIZE);
    }
    r->cx = (uint16_t)n;
    return SVC_OK;
}

static int f_wifi_join(Svc *s, Regs *r)
{
    char ssid[SVC_SSID_MAX + 1], pass[SVC_PASS_MAX + 1];
    if (!HAVE(wifi_join)) return SVC_E_NOFUNC;
    int e = g_str(s, r->ds, r->si, ssid, SVC_SSID_MAX);
    if (!e) e = g_str(s, r->es, r->di, pass, SVC_PASS_MAX);
    if (e) return e;
    if (!ssid[0]) return SVC_E_BADARG;
    return s->be->wifi_join(s->be->ctx, ssid, pass);
}

static int f_open(Svc *s, Regs *r)
{
    char host[SVC_HOST_MAX + 1];
    uint8_t flags = (uint8_t)r->ax;
    int h = 0;
    if (!HAVE(conn_open)) return SVC_E_NONET;
    int e = g_str(s, r->ds, r->si, host, SVC_HOST_MAX);
    if (e) return e;
    if (!host[0] || r->bx == 0 || (flags & ~(SVC_OPEN_TLS | SVC_OPEN_TLS_NOVERIFY)))
        return SVC_E_BADARG;
    e = s->be->conn_open(s->be->ctx, host, r->bx, flags, &h);
    if (e) return e;
    if (h < 1 || h > SVC_HANDLES) return SVC_E_NOMEM;   /* backend bug: never hand it out */
    r->ax = (uint16_t)h;
    return SVC_OK;
}

static int f_send(Svc *s, Regs *r)
{
    uint8_t buf[CHUNK];
    uint16_t total = 0, left = r->cx;
    if (!valid_handle(r->bx)) return SVC_E_NOHANDLE;
    if (!HAVE(conn_send)) return SVC_E_NOHANDLE;
    do {
        uint16_t n = left > CHUNK ? CHUNK : left, sent = 0;
        for (uint16_t i = 0; i < n; i++) buf[i] = g_rd8(s, r->ds, (uint16_t)(r->si + total + i));
        int e = s->be->conn_send(s->be->ctx, r->bx, buf, n, &sent);
        if (e) {
            if (total) break;                   /* report what went out */
            return e;
        }
        if (sent > n) sent = n;
        total = (uint16_t)(total + sent);
        left = (uint16_t)(left - sent);
        if (sent < n) break;
    } while (left);
    r->cx = total;
    return SVC_OK;
}

static int f_recv(Svc *s, Regs *r)
{
    uint8_t buf[CHUNK];
    uint16_t total = 0, left = r->cx;
    if (!valid_handle(r->bx)) return SVC_E_NOHANDLE;
    if (!HAVE(conn_recv)) return SVC_E_NOHANDLE;
    do {
        uint16_t n = left > CHUNK ? CHUNK : left, got = 0;
        int e = s->be->conn_recv(s->be->ctx, r->bx, buf, n, &got);
        if (e) {
            if (total) break;
            return e;
        }
        if (got > n) got = n;
        g_put(s, r->es, (uint16_t)(r->di + total), buf, got);
        total = (uint16_t)(total + got);
        left = (uint16_t)(left - got);
        if (got < n) break;
    } while (left);
    r->cx = total;
    return SVC_OK;
}

static int f_status(Svc *s, Regs *r)
{
    SvcConnStatus st;
    if (!valid_handle(r->bx)) return SVC_E_NOHANDLE;
    if (!HAVE(conn_status)) return SVC_E_NOHANDLE;
    memset(&st, 0, sizeof st);
    int e = s->be->conn_status(s->be->ctx, r->bx, &st);
    if (e) return e;
    r->ax = st.state > SVC_ST_HOSTKEY ? SVC_ST_ERROR : st.state;
    r->cx = st.avail > 0xFFFFu ? 0xFFFFu : (uint16_t)st.avail;
    r->dx = st.http_code;
    return SVC_OK;
}

static int f_close(Svc *s, Regs *r)
{
    if (!valid_handle(r->bx)) return SVC_E_NOHANDLE;
    if (!HAVE(conn_close)) return SVC_E_NOHANDLE;
    return s->be->conn_close(s->be->ctx, r->bx);
}

static int prefix(const char *s, const char *p)
{
    for (; *p; s++, p++) {
        char c = *s;
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        if (c != *p) return 0;
    }
    return 1;
}

static int f_http_get(Svc *s, Regs *r)
{
    char url[SVC_URL_MAX + 1];
    int h = 0;
    if (!HAVE(http_get)) return SVC_E_NONET;
    int e = g_str(s, r->ds, r->si, url, SVC_URL_MAX);
    if (e) return e;
    if (!(prefix(url, "http://") && url[7]) && !(prefix(url, "https://") && url[8]))
        return SVC_E_BADARG;
    e = s->be->http_get(s->be->ctx, url, &h);
    if (e) return e;
    if (h < 1 || h > SVC_HANDLES) return SVC_E_NOMEM;
    r->ax = (uint16_t)h;
    return SVC_OK;
}

static int f_http_info(Svc *s, Regs *r)
{
    uint16_t code = 0;
    uint32_t len = 0xFFFFFFFFu;
    if (!valid_handle(r->bx)) return SVC_E_NOHANDLE;
    if (!HAVE(http_info)) return SVC_E_NOHANDLE;
    int e = s->be->http_info(s->be->ctx, r->bx, &code, &len);
    if (e) return e;
    r->dx = code;
    r->cx = (uint16_t)(len >> 16);
    r->ax = (uint16_t)len;
    return SVC_OK;
}

/* memset that the compiler may not drop: the password must not stay behind */
static void wipe(void *p, size_t n)
{
    volatile uint8_t *v = (volatile uint8_t *)p;
    while (n--) *v++ = 0;
}

static int f_ssh_open(Svc *s, Regs *r)
{
    char host[SVC_HOST_MAX + 1], user[SVC_USER_MAX + 1], pass[SVC_SSHPASS_MAX + 1];
    uint8_t cols = (uint8_t)r->cx, rows = (uint8_t)(r->cx >> 8);
    int h = 0;
    if (!HAVE(ssh_open)) return SVC_E_NOFUNC;
    int e = g_str(s, r->ds, r->si, host, SVC_HOST_MAX);
    if (!e) e = g_str(s, r->es, r->di, user, SVC_USER_MAX);
    if (e) return e;
    if (!host[0] || !user[0] || r->bx == 0 || !cols || !rows) return SVC_E_BADARG;
    e = g_str(s, r->es, (uint16_t)(r->di + strlen(user) + 1), pass, SVC_SSHPASS_MAX);
    if (!e) e = s->be->ssh_open(s->be->ctx, host, r->bx, user, pass, cols, rows, &h);
    wipe(pass, sizeof pass);
    if (e) return e;
    if (h < 1 || h > SVC_HANDLES) return SVC_E_NOMEM;
    r->ax = (uint16_t)h;
    return SVC_OK;
}

static int f_ssh_key(Svc *s, Regs *r)
{
    char fp[SVC_INFO_SIZE];
    uint8_t op = (uint8_t)r->ax, st = 0;
    if (!valid_handle(r->bx)) return SVC_E_NOHANDLE;
    if (!HAVE(ssh_key)) return SVC_E_NOFUNC;
    if (op > SVC_KEYOP_REJECT) return SVC_E_BADARG;
    memset(fp, 0, sizeof fp);
    int e = s->be->ssh_key(s->be->ctx, r->bx, op, fp, &st);
    if (e) return e;
    if (op == SVC_KEYOP_READ) {
        fp[sizeof fp - 1] = 0;
        g_put(s, r->es, r->di, fp, (uint16_t)(strlen(fp) + 1));
        r->ax = st;
    }
    return SVC_OK;
}

static int f_agent_info(Svc *s, Regs *r)
{
    char name[SVC_INFO_SIZE];
    uint8_t ready = 0;
    if (!HAVE(agent_info)) return SVC_E_NOFUNC;
    memset(name, 0, sizeof name);
    int e = s->be->agent_info(s->be->ctx, name, &ready);
    if (e) return e;
    name[sizeof name - 1] = 0;
    g_put(s, r->es, r->di, name, (uint16_t)(strlen(name) + 1));
    r->ax = ready ? 1 : 0;
    return SVC_OK;
}

static int f_agent_ask(Svc *s, Regs *r)
{
    int h = 0;
    if (!HAVE(agent_ask)) return SVC_E_NOFUNC;
    if (r->cx == 0) return SVC_E_BADARG;
    if (r->cx > SVC_ASK_MAX) return SVC_E_TOOLONG;
    uint8_t *t = (uint8_t *)malloc(r->cx);
    if (!t) return SVC_E_NOMEM;
    for (uint16_t i = 0; i < r->cx; i++) t[i] = g_rd8(s, r->ds, (uint16_t)(r->si + i));
    int e = s->be->agent_ask(s->be->ctx, t, r->cx, r->ax & 1, &h);
    free(t);
    if (e) return e;
    if (h < 1 || h > SVC_HANDLES) return SVC_E_NOMEM;
    r->ax = (uint16_t)h;
    return SVC_OK;
}

static int dispatch(Svc *s, Regs *r)
{
    switch (r->ax >> 8) {
    case SVC_F_INFO:
        r->ax = SVC_MAGIC;
        r->bx = SVC_VERSION;
        r->cx = s->be ? s->be->caps : 0;
        r->dx = s->be ? s->be->platform : SVC_PLAT_NONE;
        return SVC_OK;
    case SVC_F_RTC:        return f_rtc(s, r);
    case SVC_F_POWER:      return f_power(s, r);
    case SVC_F_BACKLIGHT:  return f_backlight(s, r);
    case SVC_F_WIFI_STATE: return f_wifi_state(s, r);
    case SVC_F_WIFI_SCAN:  return f_wifi_scan(s, r);
    case SVC_F_WIFI_JOIN:  return f_wifi_join(s, r);
    case SVC_F_WIFI_OFF:
        if (!HAVE(wifi_off)) return SVC_E_NOFUNC;
        return s->be->wifi_off(s->be->ctx);
    case SVC_F_OPEN:       return f_open(s, r);
    case SVC_F_SEND:       return f_send(s, r);
    case SVC_F_RECV:       return f_recv(s, r);
    case SVC_F_STATUS:     return f_status(s, r);
    case SVC_F_CLOSE:      return f_close(s, r);
    case SVC_F_HTTP_GET:   return f_http_get(s, r);
    case SVC_F_HTTP_INFO:  return f_http_info(s, r);
    case SVC_F_SSH_OPEN:   return f_ssh_open(s, r);
    case SVC_F_SSH_KEY:    return f_ssh_key(s, r);
    case SVC_F_AGENT_INFO: return f_agent_info(s, r);
    case SVC_F_AGENT_ASK:  return f_agent_ask(s, r);
    default:               return SVC_E_NOFUNC;
    }
}

/* ---------- public ---------- */

void svc_init(Svc *s, int enabled, const SvcMem *mem)
{
    memset(s, 0, sizeof *s);
    s->enabled = enabled ? 1 : 0;
    if (mem) s->mem = *mem;
}

void svc_set_backend(Svc *s, const SvcBackend *be) { s->be = be; }

void svc_call(Svc *s, uint16_t seg, uint16_t off)
{
    Regs r, in;
    uint16_t *regs[10] = { &r.fl, &r.ax, &r.bx, &r.cx, &r.dx, &r.bp, &r.si, &r.di, &r.ds, &r.es };
    for (int i = 0; i < 10; i++) *regs[i] = g_rd16(s, seg, (uint16_t)(off + 2 * i));
    in = r;
    s->calls++;
    int e = dispatch(s, &r);
    if (e) {
        r = in;                                  /* outputs only on success */
        r.ax = (uint16_t)((r.ax & 0xFF00u) | (uint8_t)e);
        r.fl |= CF;
    } else {
        r.fl &= (uint16_t)~CF;
    }
    for (int i = 0; i < 10; i++) g_wr16(s, seg, (uint16_t)(off + 2 * i), *regs[i]);
}

int svc_in(Svc *s, uint16_t port, uint8_t *v)
{
    if (!s->enabled || port < SVC_PORT_BASE || port > SVC_PORT_LAST) return 0;
    *v = port == SVC_PORT_BASE ? SVC_ID : 0xFF;
    return 1;
}

int svc_out(Svc *s, uint16_t port, uint8_t v)
{
    if (!s->enabled || port < SVC_PORT_BASE || port > SVC_PORT_LAST) return 0;
    unsigned i = port - SVC_PORT_BASE;
    if (i < 4) s->latch[i] = v;
    if (i == 3)
        svc_call(s, (uint16_t)(s->latch[2] | s->latch[3] << 8),
                 (uint16_t)(s->latch[0] | s->latch[1] << 8));
    return 1;
}
