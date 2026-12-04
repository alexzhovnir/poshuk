/* Poisk-1 emulator: unit tests for the INT E0h services (core/svc.c, the
 * ports E0h-E3h in core/machine.c and the ROM image core/svcrom.h).
 * A fake backend records what reaches it; bad guest input must never get
 * there. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "machine.h"
#include "svc.h"
#include "svcrom.h"

static int g_fail, g_pass;

#define CHECK(cond) do { if (cond) g_pass++; else { g_fail++; \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_EQ(a, b) do { long long _a = (long long)(a), _b = (long long)(b); \
    if (_a == _b) g_pass++; else { g_fail++; \
    printf("FAIL %s:%d: %s = %lld, want %lld\n", __FILE__, __LINE__, #a, _a, _b); } } while (0)

/* ---------------- machine ---------------- */

static uint8_t fake_rom[8192];

static Machine *make_machine(int no_xv)
{
    memset(fake_rom, 0x90, sizeof fake_rom);
    fake_rom[0x1FF0] = 0xFA;           /* FFFF0: CLI; HLT; JMP $-1 */
    fake_rom[0x1FF1] = 0xF4;
    fake_rom[0x1FF2] = 0xEB; fake_rom[0x1FF3] = 0xFD;
    MachineConfig cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.bios = fake_rom;
    cfg.bios_len = sizeof fake_rom;
    cfg.ram_kb = 640;
    cfg.no_xv = no_xv;
    return machine_create(&cfg);
}

static uint32_t lin(uint16_t seg, uint16_t off) { return (((uint32_t)seg << 4) + off) & 0xFFFFF; }

static void poke8(Machine *m, uint32_t a, uint8_t v) { bus_wr8(machine_bus(m), a & 0xFFFFF, v); }
static uint8_t peek8(Machine *m, uint32_t a) { return machine_peek(m, a & 0xFFFFF); }
static void wr16(Machine *m, uint16_t seg, uint16_t off, uint16_t v)
{
    poke8(m, lin(seg, off), (uint8_t)v);
    poke8(m, lin(seg, (uint16_t)(off + 1)), (uint8_t)(v >> 8));
}
static uint16_t rd16(Machine *m, uint16_t seg, uint16_t off)
{
    return (uint16_t)(peek8(m, lin(seg, off)) | peek8(m, lin(seg, (uint16_t)(off + 1))) << 8);
}
static void put_str(Machine *m, uint16_t seg, uint16_t off, const char *s)
{
    do poke8(m, lin(seg, off++), (uint8_t)*s); while (*s++);
}

typedef struct R { uint16_t fl, ax, bx, cx, dx, bp, si, di, ds, es; } R;

/* Write the block at seg:off, run the call through the ports, read it back. */
static R call_at(Machine *m, uint16_t seg, uint16_t off, R in)
{
    uint16_t *w = &in.fl;
    for (int i = 0; i < 10; i++) wr16(m, seg, (uint16_t)(off + 2 * i), w[i]);
    void *ctx = machine_bus(m)->ctx;
    bus_io_out8(ctx, 0xE0, (uint8_t)off);
    bus_io_out8(ctx, 0xE1, (uint8_t)(off >> 8));
    bus_io_out8(ctx, 0xE2, (uint8_t)seg);
    bus_io_out8(ctx, 0xE3, (uint8_t)(seg >> 8));
    R out;
    uint16_t *o = &out.fl;
    for (int i = 0; i < 10; i++) o[i] = rd16(m, seg, (uint16_t)(off + 2 * i));
    return out;
}

static R call(Machine *m, R in) { return call_at(m, 0x0700, 0x0100, in); }

static R regs(uint16_t ax)
{
    R r;
    memset(&r, 0, sizeof r);
    r.fl = 0xF002;                     /* reserved bits as an 8088 pushes them */
    r.ax = ax;
    r.ds = 0x2000;
    r.es = 0x3000;
    r.bp = 0xBEEF;
    return r;
}

/* ---------------- fake backend ---------------- */

static struct {
    int calls, last_handle;
    char host[300], url[300], ssid[64], pass[80];
    uint16_t port; uint8_t flags;
    uint8_t sent[70000]; uint32_t nsent;
    uint16_t send_limit;               /* accept at most this per call */
    uint32_t recv_left;                /* bytes the fake connection still has */
    int bad_got;                       /* return got > len (backend bug) */
    int open_handle;                   /* handle returned by conn_open/http_get */
    uint8_t backlight;
} F;

static int f_rtc(void *c, SvcTime *t)
{
    (void)c; F.calls++;
    t->year = 2026; t->month = 11; t->day = 29; t->hour = 13; t->minute = 45; t->second = 7;
    return 0;
}
static int f_power(void *c, SvcPower *p) { (void)c; F.calls++; p->percent = 0xFF; p->flags = 2; p->mv = 0; return 0; }
static int f_backlight(void *c, int set, uint8_t *lv)
{
    (void)c; F.calls++;
    if (set) F.backlight = *lv; else *lv = F.backlight;
    return 0;
}
static int f_wifi_state(void *c, SvcWifiState *s)
{
    (void)c; F.calls++;
    s->state = SVC_WF_UP; s->bars = 9; s->rssi = -45;
    s->ip[0] = 10; s->ip[1] = 0; s->ip[2] = 2; s->ip[3] = 15;
    memset(s->ssid, 'x', sizeof s->ssid);      /* not terminated: core must clip */
    return 0;
}
static int f_scan_start(void *c) { (void)c; F.calls++; return 0; }
static int f_scan_read(void *c, SvcWifiAp *ap, int max, int *n)
{
    (void)c; F.calls++;
    for (int i = 0; i < max; i++) {
        snprintf(ap[i].ssid, sizeof ap[i].ssid, "net%d", i);
        ap[i].rssi = (int8_t)(-40 - i); ap[i].security = 3; ap[i].channel = (uint8_t)(i + 1);
    }
    *n = max + 5;                              /* lies: core must clamp */
    return 0;
}
static int f_join(void *c, const char *ssid, const char *pass)
{
    (void)c; F.calls++;
    snprintf(F.ssid, sizeof F.ssid, "%s", ssid);
    snprintf(F.pass, sizeof F.pass, "%s", pass);
    return 0;
}
static int f_off(void *c) { (void)c; F.calls++; return 0; }
static int f_open(void *c, const char *host, uint16_t port, uint8_t flags, int *h)
{
    (void)c; F.calls++;
    snprintf(F.host, sizeof F.host, "%s", host);
    F.port = port; F.flags = flags;
    *h = F.open_handle;
    return 0;
}
static int f_send(void *c, int h, const uint8_t *buf, uint16_t len, uint16_t *sent)
{
    (void)c; F.calls++; F.last_handle = h;
    uint16_t n = len < F.send_limit ? len : F.send_limit;
    memcpy(F.sent + F.nsent, buf, n);
    F.nsent += n;
    F.send_limit = (uint16_t)(F.send_limit - n);
    *sent = n;
    return 0;
}
static int f_recv(void *c, int h, uint8_t *buf, uint16_t len, uint16_t *got)
{
    (void)c; F.calls++; F.last_handle = h;
    if (F.bad_got) { memset(buf, 0xAB, len); *got = (uint16_t)(len + 100); return 0; }
    uint16_t n = len < F.recv_left ? len : (uint16_t)F.recv_left;
    for (uint16_t i = 0; i < n; i++) buf[i] = (uint8_t)('a' + (i % 26));
    F.recv_left -= n;
    *got = n;
    return 0;
}
static int f_status(void *c, int h, SvcConnStatus *st)
{
    (void)c; F.calls++; F.last_handle = h;
    st->state = 9; st->avail = 100000; st->http_code = 200;
    return 0;
}
static int f_close(void *c, int h) { (void)c; F.calls++; F.last_handle = h; return h == 5 ? SVC_E_NOHANDLE : 0; }
static int f_http_get(void *c, const char *url, int *h)
{
    (void)c; F.calls++;
    snprintf(F.url, sizeof F.url, "%s", url);
    *h = F.open_handle;
    return 0;
}
static int f_http_info(void *c, int h, uint16_t *code, uint32_t *len)
{
    (void)c; F.calls++; F.last_handle = h;
    *code = 404; *len = 0x00012345u;
    return 0;
}

static const SvcBackend fake_be = {
    NULL, SVC_PLAT_EMU, 0x3F,
    f_rtc, f_power, f_backlight, f_wifi_state, f_scan_start, f_scan_read, f_join, f_off,
    f_open, f_send, f_recv, f_status, f_close, f_http_get, f_http_info
};

/* ---------------- tests ---------------- */

static void test_ports_rom(void)
{
    Machine *m = make_machine(0);
    void *ctx = machine_bus(m)->ctx;
    CHECK(machine_svc_enabled(m));
    CHECK_EQ(bus_io_in8(ctx, 0xE0), 0x53);
    for (int p = 0xE1; p <= 0xE7; p++) CHECK_EQ(bus_io_in8(ctx, (uint16_t)p), 0xFF);
    CHECK_EQ(bus_io_in8(ctx, 0xE8), 0x50);        /* HD extension still there */

    /* ROM at E4000: header, size, checksum, read-only, 'P0SV' before the handler */
    CHECK_EQ(svcrom_bin_len, 2048);
    CHECK_EQ(peek8(m, 0xE4000), 0x55);
    CHECK_EQ(peek8(m, 0xE4001), 0xAA);
    CHECK_EQ(peek8(m, 0xE4002), 4);
    unsigned sum = 0;
    for (uint32_t i = 0; i < 2048; i++) sum += peek8(m, 0xE4000 + i);
    CHECK_EQ(sum & 0xFF, 0);
    poke8(m, 0xE4000, 0x00);
    CHECK_EQ(peek8(m, 0xE4000), 0x55);
    CHECK_EQ(peek8(m, 0xE4800), 0xFF);            /* only 2 KB */
    machine_destroy(m);

    /* strict Poisk-1: no ports, no ROM, calls do nothing */
    m = make_machine(1);
    ctx = machine_bus(m)->ctx;
    CHECK(!machine_svc_enabled(m));
    for (int p = 0xE0; p <= 0xE9; p++) CHECK_EQ(bus_io_in8(ctx, (uint16_t)p), 0xFF);
    CHECK_EQ(peek8(m, 0xE4000), 0xFF);
    machine_set_svc_backend(m, &fake_be);
    R r = call(m, regs(0x0000));
    CHECK_EQ(r.ax, 0x0000);                       /* block untouched */
    CHECK_EQ(r.fl, 0xF002);
    machine_destroy(m);
}

static void test_no_backend(void)
{
    Machine *m = make_machine(0);
    R r = call(m, regs(0x0000));
    CHECK_EQ(r.ax, 0x5053);
    CHECK_EQ(r.bx, 0x0101);
    CHECK_EQ(r.cx, 0);
    CHECK_EQ(r.dx, 0);
    CHECK_EQ(r.fl, 0xF002);
    CHECK_EQ(r.bp, 0xBEEF);
    CHECK_EQ(r.ds, 0x2000);

    R in = regs(0x0100); in.fl |= 1;              /* CF in, still errors */
    r = call(m, in);
    CHECK_EQ(r.fl & 1, 1);
    CHECK_EQ(r.ax, 0x0102);                       /* RTC: NOTREADY, AH kept */
    in = regs(0x0000); in.fl |= 1;
    r = call(m, in);
    CHECK_EQ(r.fl & 1, 0);                        /* success clears CF */
    r = call(m, regs(0x0200)); CHECK_EQ(r.ax, 0x0201); CHECK_EQ(r.fl & 1, 1);
    r = call(m, regs(0x1000)); CHECK_EQ(r.ax, 0x1001);
    r = call(m, regs(0x2000)); CHECK_EQ(r.ax, 0x2006);   /* NONET */
    r = call(m, regs(0x2800)); CHECK_EQ(r.ax, 0x2806);
    in = regs(0x2300); in.bx = 1;
    r = call(m, in); CHECK_EQ(r.ax, 0x2305);      /* NOHANDLE */
    r = call(m, regs(0x5500)); CHECK_EQ(r.ax, 0x5501);
    r = call(m, regs(0xFF00)); CHECK_EQ(r.ax, 0xFF01);
    r = call(m, regs(0x3000)); CHECK_EQ(r.ax, 0x3001);   /* reserved = NOFUNC */
    CHECK_EQ(r.fl, 0xF003);                       /* only CF changed */
    machine_destroy(m);
}

static void test_wrap(void)
{
    Machine *m = make_machine(0);
    /* FFFF:0010 = linear 0 (20-bit wrap) */
    R r = call_at(m, 0xFFFF, 0x0010, regs(0x0000));
    CHECK_EQ(r.ax, 0x5053);
    CHECK_EQ(rd16(m, 0, 2), 0x5053);
    /* block across offset FFFFh wraps inside the segment */
    r = call_at(m, 0x1000, 0xFFF8, regs(0x0000));
    CHECK_EQ(r.ax, 0x5053);
    CHECK_EQ(rd16(m, 0x1000, 0xFFFA), 0x5053);
    CHECK_EQ(rd16(m, 0x1000, 0xFFFC), SVC_VERSION); /* BX */
    CHECK_EQ(rd16(m, 0x1000, 0x0002), 0xBEEF);    /* BP: past FFFFh, at offset 0002 */
    CHECK_EQ(peek8(m, 0x20000), 0x00);            /* nothing past the segment */
    /* block in ROM: outputs are dropped, nothing breaks */
    void *ctx = machine_bus(m)->ctx;
    bus_io_out8(ctx, 0xE0, 0); bus_io_out8(ctx, 0xE1, 0);
    bus_io_out8(ctx, 0xE2, 0x00); bus_io_out8(ctx, 0xE3, 0xFE);
    CHECK_EQ(peek8(m, 0xFE000), 0x90);
    /* half a request: no call before E3h */
    machine_set_svc_backend(m, &fake_be);
    F.calls = 0;
    wr16(m, 0x0700, 0x0102, 0x0100);
    bus_io_out8(ctx, 0xE0, 0x00); bus_io_out8(ctx, 0xE1, 0x01);
    bus_io_out8(ctx, 0xE2, 0x00);
    CHECK_EQ(F.calls, 0);
    bus_io_out8(ctx, 0xE3, 0x07);
    CHECK_EQ(F.calls, 1);
    machine_destroy(m);
}

static void test_backend(void)
{
    Machine *m = make_machine(0);
    machine_set_svc_backend(m, &fake_be);
    memset(&F, 0, sizeof F);
    R in, r;

    r = call(m, regs(0x0000));
    CHECK_EQ(r.cx, 0x3F); CHECK_EQ(r.dx, 1);

    r = call(m, regs(0x0100));
    CHECK_EQ(r.fl & 1, 0);
    CHECK_EQ(r.cx, 2026); CHECK_EQ(r.dx, 0x0B1D); CHECK_EQ(r.bx, 0x0D2D); CHECK_EQ(r.ax, 7);

    r = call(m, regs(0x0200));
    CHECK_EQ(r.ax, 0x02FF); CHECK_EQ(r.bx, 0);

    in = regs(0x0301); in.bx = 101;
    r = call(m, in); CHECK_EQ(r.ax, 0x0304);      /* BADARG, backend not called */
    in.bx = 0x1234 & 0xFF00; in.bx |= 60;
    r = call(m, in); CHECK_EQ(r.fl & 1, 0); CHECK_EQ(F.backlight, 60);
    in = regs(0x0300); in.bx = 0x7700;
    r = call(m, in); CHECK_EQ(r.bx, 0x773C);
    r = call(m, regs(0x0302)); CHECK_EQ(r.ax, 0x0304);

    /* Wi-Fi state: name clipped to 32 chars + NUL, DI=FFFF writes nothing */
    for (int i = 0; i < 40; i++) poke8(m, lin(0x3000, (uint16_t)(0x200 + i)), 0xEE);
    in = regs(0x1000); in.di = 0x200;
    r = call(m, in);
    CHECK_EQ(r.ax, 0x0403); CHECK_EQ(r.bx & 0xFF, 0xD3);
    CHECK_EQ(r.cx, 0x0A00); CHECK_EQ(r.dx, 0x020F);
    CHECK_EQ(peek8(m, lin(0x3000, 0x200 + 31)), 'x');
    CHECK_EQ(peek8(m, lin(0x3000, 0x200 + 32)), 0);
    CHECK_EQ(peek8(m, lin(0x3000, 0x200 + 33)), 0xEE);
    poke8(m, lin(0x3000, 0xFFFF), 0xEE);
    in.di = 0xFFFF;
    r = call(m, in);
    CHECK_EQ(peek8(m, lin(0x3000, 0xFFFF)), 0xEE);

    /* scan: CX=2 room, backend claims more: exactly 2 records */
    r = call(m, regs(0x1100)); CHECK_EQ(r.fl & 1, 0);
    for (int i = 0; i < 80; i++) poke8(m, lin(0x3000, (uint16_t)(0x400 + i)), 0xEE);
    in = regs(0x1101); in.cx = 2; in.di = 0x400;
    r = call(m, in);
    CHECK_EQ(r.cx, 2);
    CHECK_EQ(peek8(m, lin(0x3000, 0x400)), 'n');
    CHECK_EQ(peek8(m, lin(0x3000, 0x403)), '0');
    CHECK_EQ(peek8(m, lin(0x3000, 0x404)), 0);
    CHECK_EQ(peek8(m, lin(0x3000, 0x400 + 33)), (uint8_t)-40);
    CHECK_EQ(peek8(m, lin(0x3000, 0x400 + 34)), 3);
    CHECK_EQ(peek8(m, lin(0x3000, 0x400 + 35)), 1);
    CHECK_EQ(peek8(m, lin(0x3000, 0x400 + 36 + 3)), '1');
    CHECK_EQ(peek8(m, lin(0x3000, 0x400 + 72)), 0xEE);
    in.cx = 0;
    r = call(m, in); CHECK_EQ(r.cx, 0);
    in.cx = 1000;                                 /* more than SVC_SCAN_MAX */
    r = call(m, in); CHECK_EQ(r.cx, SVC_SCAN_MAX);
    r = call(m, regs(0x1102)); CHECK_EQ(r.ax, 0x1104);

    /* join: limits */
    put_str(m, 0x2000, 0x10, "home");
    put_str(m, 0x3000, 0x10, "secret");
    in = regs(0x1200); in.si = 0x10; in.di = 0x10;
    r = call(m, in);
    CHECK_EQ(r.fl & 1, 0);
    CHECK(!strcmp(F.ssid, "home")); CHECK(!strcmp(F.pass, "secret"));
    char big[300];
    memset(big, 'A', sizeof big); big[33] = 0;
    put_str(m, 0x2000, 0x10, big);                /* 33 chars > 32 */
    F.calls = 0;
    r = call(m, in); CHECK_EQ(r.ax, 0x120B); CHECK_EQ(F.calls, 0);
    big[32] = 0;
    put_str(m, 0x2000, 0x10, big);                /* exactly 32: ok */
    r = call(m, in); CHECK_EQ(r.fl & 1, 0); CHECK_EQ(strlen(F.ssid), 32);
    put_str(m, 0x2000, 0x10, "");
    r = call(m, in); CHECK_EQ(r.ax, 0x1204);
    /* a string with no NUL that runs to the end of the segment wraps, then stops */
    for (uint32_t i = 0; i < 0x10000; i++) poke8(m, 0x40000 + i, 'B');
    in.ds = 0x4000;
    F.calls = 0;
    r = call(m, in); CHECK_EQ(r.ax, 0x120B); CHECK_EQ(F.calls, 0);
    r = call(m, regs(0x1300)); CHECK_EQ(r.fl & 1, 0);

    /* open */
    put_str(m, 0x2000, 0x20, "example.org");
    F.open_handle = 3;
    in = regs(0x2001); in.si = 0x20; in.bx = 443;
    r = call(m, in);
    CHECK_EQ(r.ax, 3); CHECK(!strcmp(F.host, "example.org")); CHECK_EQ(F.port, 443); CHECK_EQ(F.flags, 1);
    in.bx = 0; F.calls = 0;
    r = call(m, in); CHECK_EQ(r.ax, 0x2004); CHECK_EQ(F.calls, 0);
    in.bx = 80; in.ax = 0x2004;
    r = call(m, in); CHECK_EQ(r.ax, 0x2004); CHECK_EQ(F.calls, 0);
    in.ax = 0x2000; F.open_handle = 9;            /* backend hands out a bad handle */
    r = call(m, in); CHECK_EQ(r.ax, 0x200C);
    F.open_handle = 0;
    r = call(m, in); CHECK_EQ(r.ax, 0x200C);
    memset(big, 'h', sizeof big); big[256] = 0;
    put_str(m, 0x2000, 0x20, big);
    F.calls = 0;
    r = call(m, in); CHECK_EQ(r.ax, 0x200B); CHECK_EQ(F.calls, 0);

    /* handles 0 and 9..FFFF never reach the backend */
    static const uint16_t fn[] = { 0x2100, 0x2200, 0x2300, 0x2400, 0x2900 };
    static const uint16_t bad[] = { 0, 9, 0xFFFF };
    F.calls = 0;
    for (int i = 0; i < 5; i++)
        for (int j = 0; j < 3; j++) {
            in = regs(fn[i]); in.bx = bad[j]; in.cx = 10;
            r = call(m, in);
            CHECK_EQ(r.ax, (fn[i] & 0xFF00) | 0x05);
            CHECK_EQ(r.fl & 1, 1);
        }
    CHECK_EQ(F.calls, 0);

    /* send 1000 bytes in chunks; a short accept stops at the limit */
    for (int i = 0; i < 1000; i++) poke8(m, lin(0x2000, (uint16_t)(0x1000 + i)), (uint8_t)i);
    F.nsent = 0; F.send_limit = 0xFFFF;
    in = regs(0x2100); in.bx = 2; in.si = 0x1000; in.cx = 1000;
    r = call(m, in);
    CHECK_EQ(r.cx, 1000); CHECK_EQ(F.nsent, 1000); CHECK_EQ(F.last_handle, 2);
    int same = 1;
    for (int i = 0; i < 1000; i++) same &= F.sent[i] == (uint8_t)i;
    CHECK(same);
    F.nsent = 0; F.send_limit = 300;
    r = call(m, in); CHECK_EQ(r.cx, 300); CHECK_EQ(F.nsent, 300);
    /* source across offset FFFFh wraps inside DS */
    poke8(m, lin(0x2000, 0xFFFF), 0x77);
    poke8(m, lin(0x2000, 0x0000), 0x88);
    F.nsent = 0; F.send_limit = 0xFFFF;
    in.si = 0xFFFF; in.cx = 2;
    r = call(m, in); CHECK_EQ(F.sent[0], 0x77); CHECK_EQ(F.sent[1], 0x88);
    /* the full 64 KB */
    F.nsent = 0; F.send_limit = 0xFFFF;
    in.si = 0; in.cx = 0xFFFF;
    r = call(m, in); CHECK_EQ(r.cx, 0xFFFF); CHECK_EQ(F.nsent, 0xFFFF);

    /* recv: chunks, short data, wrap at the end of ES, bad backend count */
    F.recv_left = 600;
    in = regs(0x2200); in.bx = 4; in.di = 0x2000; in.cx = 1000;
    poke8(m, lin(0x3000, 0x2000 + 600), 0xEE);
    r = call(m, in);
    CHECK_EQ(r.cx, 600);
    CHECK_EQ(peek8(m, lin(0x3000, 0x2000)), 'a');
    CHECK_EQ(peek8(m, lin(0x3000, 0x2000 + 599)), 'a' + (599 % 256) % 26);
    CHECK_EQ(peek8(m, lin(0x3000, 0x2000 + 600)), 0xEE);
    F.recv_left = 0x20;
    in.di = 0xFFF0; in.cx = 0x20;
    poke8(m, 0x40000, 0x55);                      /* 3000:FFF0+0x10 must NOT land here */
    r = call(m, in);
    CHECK_EQ(r.cx, 0x20);
    CHECK_EQ(peek8(m, lin(0x3000, 0xFFF0)), 'a');
    CHECK_EQ(peek8(m, lin(0x3000, 0x0000)), 'a' + 16);
    CHECK_EQ(peek8(m, 0x40000), 0x55);
    F.bad_got = 1;
    in.di = 0x5000; in.cx = 10;
    poke8(m, lin(0x3000, 0x5000 + 10), 0xEE);
    r = call(m, in);
    CHECK_EQ(r.cx, 10);
    CHECK_EQ(peek8(m, lin(0x3000, 0x5000 + 10)), 0xEE);
    F.bad_got = 0;

    /* status: clamped */
    in = regs(0x2300); in.bx = 8;
    r = call(m, in);
    CHECK_EQ(r.ax, 0x0004); CHECK_EQ(r.cx, 0xFFFF); CHECK_EQ(r.dx, 200); CHECK_EQ(F.last_handle, 8);
    in = regs(0x2400); in.bx = 5;
    r = call(m, in); CHECK_EQ(r.ax, 0x2405);      /* backend error passes through */
    in.bx = 1;
    r = call(m, in); CHECK_EQ(r.fl & 1, 0);

    /* HTTP GET: scheme, length */
    F.open_handle = 7;
    put_str(m, 0x2000, 0x30, "HTTPS://example.org/x");
    in = regs(0x2800); in.si = 0x30;
    r = call(m, in); CHECK_EQ(r.ax, 7); CHECK(!strcmp(F.url, "HTTPS://example.org/x"));
    static const char *badurl[] = { "ftp://x/", "http://", "file:///etc/passwd", "", "https:/x" };
    F.calls = 0;
    for (int i = 0; i < 5; i++) {
        put_str(m, 0x2000, 0x30, badurl[i]);
        r = call(m, in); CHECK_EQ(r.ax, 0x2804);
    }
    CHECK_EQ(F.calls, 0);
    memcpy(big, "http://", 7); memset(big + 7, 'u', 248); big[255] = 0;
    put_str(m, 0x2000, 0x30, big);                /* 255: ok */
    r = call(m, in); CHECK_EQ(r.fl & 1, 0);
    big[255] = 'u'; big[256] = 0;
    put_str(m, 0x2000, 0x30, big);                /* 256: too long */
    r = call(m, in); CHECK_EQ(r.ax, 0x280B);

    in = regs(0x2900); in.bx = 7;
    r = call(m, in);
    CHECK_EQ(r.dx, 404); CHECK_EQ(r.cx, 0x0001); CHECK_EQ(r.ax, 0x2345);

    /* registers that are not outputs survive every call */
    in = regs(0x0100); in.si = 0x1111; in.di = 0x2222;
    r = call(m, in);
    CHECK_EQ(r.si, 0x1111); CHECK_EQ(r.di, 0x2222); CHECK_EQ(r.bp, 0xBEEF);
    CHECK_EQ(r.ds, 0x2000); CHECK_EQ(r.es, 0x3000);

    machine_set_svc_backend(m, NULL);
    r = call(m, regs(0x0000)); CHECK_EQ(r.cx, 0);
    machine_destroy(m);
}

/* Run real 8088 code: the ROM's init installs INT E0h, then INT E0h calls
 * go through the ROM handler (push block, OUT, pop, IRET with CF). */
static void test_rom_handler(void)
{
    Machine *m = make_machine(0);
    machine_set_svc_backend(m, &fake_be);
    Cpu *c = machine_cpu(m);
    static const uint8_t prog[] = {
        0x9A, 0x03, 0x00, 0x00, 0xE4,             /* call far E400:0003 (ROM init) */
        0xBE, 0x34, 0x12,                         /* mov si, 1234h */
        0xBD, 0x78, 0x56,                         /* mov bp, 5678h */
        0xF9,                                     /* stc */
        0xB4, 0x00,                               /* mov ah, 0 */
        0xCD, 0xE0,                               /* int E0h */
        0x9C,                                     /* pushf */
        0x89, 0xC7,                               /* mov di, ax  (5053h) */
        0x89, 0xCA,                               /* mov dx, cx  (caps) */
        0xF8,                                     /* clc */
        0xB4, 0x55,                               /* mov ah, 55h */
        0xCD, 0xE0,                               /* int E0h -> CF=1 AL=01 */
        0xF4                                      /* hlt */
    };
    for (unsigned i = 0; i < sizeof prog; i++) poke8(m, 0x500 + i, prog[i]);
    cpu_set_sreg(c, S_CS, 0x0050); c->ip = 0;
    cpu_set_sreg(c, S_SS, 0x0900); c->r.w[R_SP] = 0x0200;
    cpu_set_sreg(c, S_DS, 0x0000); cpu_set_sreg(c, S_ES, 0x0000);
    cpu_set_flags(c, 0x0002);                     /* IF=0 */
    c->halted = 0; c->intr = 0;
    for (int i = 0; i < 100 && !c->halted; i++) cpu_run(c, 1000);
    CHECK(c->halted);
    CHECK_EQ(rd16(m, 0, 0x380 + 2), 0xE400);      /* vector set by init */
    uint16_t hoff = rd16(m, 0, 0x380);
    CHECK_EQ(peek8(m, lin(0xE400, (uint16_t)(hoff - 4))), 'P');
    CHECK_EQ(peek8(m, lin(0xE400, (uint16_t)(hoff - 3))), '0');
    CHECK_EQ(peek8(m, lin(0xE400, (uint16_t)(hoff - 2))), 'S');
    CHECK_EQ(peek8(m, lin(0xE400, (uint16_t)(hoff - 1))), 'V');
    CHECK_EQ(c->r.w[R_DI], 0x5053);
    CHECK_EQ(c->r.w[R_DX], 0x3F);
    CHECK_EQ(rd16(m, 0x0900, 0x01FE) & 1, 0);     /* pushf after the first call: CF=0 */
    CHECK_EQ(c->r.w[R_AX], 0x5501);
    CHECK_EQ(cpu_get_flags(c) & 1, 1);            /* second call: CF=1 */
    CHECK_EQ(c->r.w[R_SI], 0x1234);
    CHECK_EQ(c->r.w[R_BP], 0x5678);
    CHECK_EQ(c->r.w[R_SP], 0x01FE);               /* stack balanced (one pushf) */
    CHECK_EQ(c->sreg[S_CS], 0x0050);
    machine_destroy(m);
}

int main(void)
{
    printf("test-svc\n");
    test_ports_rom();
    test_no_backend();
    test_wrap();
    test_backend();
    test_rom_handler();
    printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
