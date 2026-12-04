/* Poisk-1 emulator: real-time tests (cassette load, speaker pitch, timer
 * tick, keyboard autorepeat) against the real 1991 ROM.
 *
 *   make -f tests/tape.mk run
 *
 * Env: POISK_BIOS = 1991 ROM (default: archive copy)
 *      POISK_TAPE = WAV to load through the F1 menu (default: SYSTEM/JOYCAS.WAV)
 *      POISK_TAPE_SPEED = WAV playback speed in % (default 100), to probe margins
 *      POISK_TAPE_HYST = comparator hysteresis in 8-bit sample steps (default 4)
 *
 * Cassette path (1991 ROM, ref/dis/p1991.s):
 *   F1 -> "Имя файла:" (E1DC, name to 40:B2, 8 chars, space padded) -> Enter ->
 *   "Вкл. магнитофон" -> Enter -> INT 15h AH=4 (FILE_READ FF29, ES = 0060h):
 *   AH=2 reads a 12-byte header block, checks A5h and the name, then AH=2
 *   reads es:[0Ah] bytes to 0060:0000. Success prints "Запуск (ВК)".
 *   READ_HALF_BIT (F95A) latches PIT ch0 and subtracts readings. READ_BYTE
 *   (F92C) calls a bit "1" when two half periods sum to >= 06F0h counts.
 *   The leader needs 512 half periods > 0378h counts (F8AA).
 * The tape level is fed through machine_tape_in() at the exact CPU clock of
 * each edge (the run is cut into slices that end on tape edges).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hostcommon.h"

#define DATA "../../../poisk-1/archive/refs/koshovyi_Poisk1/Data"

static int g_fail, g_pass;
#define CHECK(cond, ...) do { if (cond) { g_pass++; } else { g_fail++; \
    printf("FAIL %s:%d: %s: ", __FILE__, __LINE__, #cond); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---------------- tape signal: list of edge times ---------------- */

typedef struct Tape {
    uint64_t *edge;          /* CPU clock of each level change, relative to start */
    size_t    n, cap;
    uint64_t  start;         /* absolute CPU clock of the first sample, 0 = not started */
    size_t    pos;           /* next edge to apply */
    int       level;         /* current level */
    int       level0;        /* level before the first edge */
} Tape;

static void tape_push(Tape *t, uint64_t clk)
{
    if (t->n == t->cap) {
        t->cap = t->cap ? t->cap * 2 : 4096;
        t->edge = realloc(t->edge, t->cap * sizeof *t->edge);
    }
    t->edge[t->n++] = clk;
}

static double g_speed = 100.0;
static int g_hyst = 1024;        /* comparator hysteresis, 16-bit units */

/* 8-bit or 16-bit PCM mono/stereo WAV, level = sample above midpoint. */
static int tape_load_wav(Tape *t, const char *path)
{
    size_t len;
    uint8_t *d = host_load_file(path, &len);
    if (!d) return -1;
    if (len < 12 || memcmp(d, "RIFF", 4) || memcmp(d + 8, "WAVE", 4)) { free(d); return -1; }
    unsigned ch = 0, rate = 0, bits = 0;
    const uint8_t *pcm = NULL; size_t pcm_len = 0;
    for (size_t o = 12; o + 8 <= len;) {
        uint32_t sz = d[o + 4] | d[o + 5] << 8 | d[o + 6] << 16 | (uint32_t)d[o + 7] << 24;
        if (!memcmp(d + o, "fmt ", 4) && sz >= 16) {
            ch = d[o + 10] | d[o + 11] << 8;
            rate = d[o + 12] | d[o + 13] << 8 | d[o + 14] << 16 | (uint32_t)d[o + 15] << 24;
            bits = d[o + 22] | d[o + 23] << 8;
        } else if (!memcmp(d + o, "data", 4)) {
            pcm = d + o + 8;
            pcm_len = sz <= len - o - 8 ? sz : len - o - 8;
            break;
        }
        o += 8 + sz + (sz & 1);
    }
    if (!pcm || !rate || !ch || (bits != 8 && bits != 16)) { free(d); return -1; }
    size_t frame = ch * (bits / 8), n = pcm_len / frame;
    int prev = -1;
    for (size_t i = 0; i < n; i++) {
        const uint8_t *s = pcm + i * frame;
        /* comparator with hysteresis (+-4 of 255): real recordings such as
         * SYSTEM/DEMO.WAV idle at 80h with 1-sample noise spikes */
        int v = bits == 8 ? (s[0] - 128) * 256 : (int16_t)(s[0] | s[1] << 8);
        int lv = v > g_hyst ? 1 : v < -g_hyst ? 0 : (prev < 0 ? 1 : prev);
        if (prev < 0) t->level0 = lv;
        else if (lv != prev) tape_push(t, (uint64_t)((double)i * POISK_CPU_HZ / rate * 100.0 / g_speed));
        prev = lv;
    }
    /* End of the recording: some images stop right after the last data half
     * period with no closing edge (GAMES/CAS03/TETRIS.WAV lacks the final
     * edge of its last CRC bit, so the BIOS times out and says "Ошибка
     * чтения!"). A real deck goes silent and the input level falls back once;
     * model that with one closing edge, as a host tape player should. */
    tape_push(t, (uint64_t)((double)n * POISK_CPU_HZ / rate * 100.0 / g_speed));
    printf("tape %s: %u Hz %u-bit, %.2f s, %zu edges, played at %.0f%%\n", path, rate, bits,
           (double)n / rate, t->n, g_speed);
    free(d);
    return 0;
}

/* Synthetic tape exactly as the BIOS writes it (WRITE_BLOCK F982): PIT ch2
 * mode 3 at 1.25 MHz, "1" = 1184 PIT clocks, "0" = 592, so a half period is
 * 2368 / 1184 CPU clocks. Leader 2048 x "1", one "0", 16h, 256-byte blocks
 * each followed by ~CRC (high byte first), trailer 32 x "1". */
typedef struct Gen { Tape *t; uint64_t clk; uint16_t crc; } Gen;

static void gen_bit(Gen *g, int b)
{
    uint64_t half = b ? 2368 : 1184;
    g->clk += half; tape_push(g->t, g->clk);
    g->clk += half; tape_push(g->t, g->clk);
}

static void gen_byte(Gen *g, uint8_t v)
{
    for (int i = 7; i >= 0; i--) {
        int b = (v >> i) & 1;
        gen_bit(g, b);
        int fb = ((g->crc >> 15) & 1) ^ b;    /* CRC-16/CCITT, as CRC_GEN FA23 */
        g->crc = (uint16_t)(g->crc << 1);
        if (fb) g->crc ^= 0x1021;
    }
}

static void gen_record(Gen *g, const uint8_t *p, size_t n)
{
    for (int i = 0; i < 2048; i++) gen_bit(g, 1);
    gen_bit(g, 0);
    gen_byte(g, 0x16);
    size_t o = 0;
    do {
        g->crc = 0xFFFF;
        for (int i = 0; i < 256; i++) gen_byte(g, o < n ? p[o++] : 0);
        uint16_t c = (uint16_t)~g->crc;
        gen_byte(g, (uint8_t)(c >> 8));
        gen_byte(g, (uint8_t)c);
    } while (o < n);
    for (int i = 0; i < 32; i++) gen_bit(g, 1);
    g->clk += 2368 * 20;                        /* gap */
}

static void tape_make(Tape *t, const char *name, const uint8_t *data, uint16_t len)
{
    uint8_t hdr[17];
    memset(hdr, 0, sizeof hdr);
    hdr[0] = 0xA5;
    memset(hdr + 1, ' ', 8);
    memcpy(hdr + 1, name, strlen(name) < 8 ? strlen(name) : 8);
    hdr[9] = 0x80;
    hdr[10] = (uint8_t)len; hdr[11] = (uint8_t)(len >> 8);
    hdr[12] = 0x60;                              /* seg 0060h, ofs 0 */
    Gen g = { t, 2368 * 50, 0 };
    t->level0 = 1;
    tape_push(t, g.clk);                         /* edges then fall on bit boundaries */
    gen_record(&g, hdr, sizeof hdr);
    gen_record(&g, data, len);
}

/* Independent decoder of a tape signal, in half periods like the BIOS (so
 * the edge phase does not matter): a leader is >= 512 long halves, the bits
 * after it are pairs of halves, "1" = longer than 3/4 of the "1" period.
 * Returns the data bytes (CRC stripped) of record `want` (0 = header), which
 * has `nblk` 256-byte blocks; other records are taken as 1 block. */
static size_t tape_decode(const Tape *t, int want, int nblk, uint8_t *out, size_t max)
{
    if (t->n < 3) return 0;
    size_t nh = t->n - 1;
    uint32_t *h = malloc(nh * sizeof *h);
    for (size_t i = 0; i < nh; i++) {
        uint64_t d = t->edge[i + 1] - t->edge[i];
        h[i] = d > 0xFFFFFFu ? 0xFFFFFFu : (uint32_t)d;
    }
    /* "1" period = most common sum of two halves between 700 and 1400 us */
    uint32_t hist[28] = { 0 };
    for (size_t i = 0; i + 1 < nh; i++) {
        uint32_t per = h[i] + h[i + 1];
        if (per >= 3500 && per < 7000) hist[(per - 3500) / 125]++;
    }
    int hb = 0;
    for (int k = 1; k < 28; k++) if (hist[k] > hist[hb]) hb = k;
    uint32_t lim = (3500 + 125 * (uint32_t)hb + 62) * 3 / 4;   /* full period limit */
    int rec = -1;
    size_t got = 0;
    for (size_t i = 0; i < nh;) {
        size_t j = i;
        while (j < nh && h[j] * 2 > lim) j++;
        if (j - i < 512) { i = j + 1; continue; }
        /* j = first short half = first half of the start "0" */
        if (j + 2 + 16 > nh) break;
        j += 2;
        uint8_t v = 0;
        for (int k = 0; k < 8; k++, j += 2) v = (uint8_t)(v << 1 | (h[j] + h[j + 1] > lim));
        if (v != 0x16) { i = j; continue; }
        rec++;
        size_t nbytes = (size_t)(rec == want ? nblk : 1) * 258;
        for (size_t bb = 0; bb < nbytes && j + 16 <= nh; bb++) {
            v = 0;
            for (int k = 0; k < 8; k++, j += 2) v = (uint8_t)(v << 1 | (h[j] + h[j + 1] > lim));
            if (rec == want && bb % 258 < 256 && got < max) out[got++] = v;
        }
        if (rec == want) break;
        i = j;
    }
    free(h);
    return got;
}

/* ---------------- running the machine ---------------- */

static Tape *g_tape;

static void tape_apply(Machine *m, Tape *t)
{
    uint64_t now = machine_clock(m);
    if (!t->start || now < t->start) { machine_tape_in(m, t->level0); return; }
    while (t->pos < t->n && t->start + t->edge[t->pos] <= now) t->pos++;
    t->level = (t->level0 ^ (int)(t->pos & 1));
    machine_tape_in(m, t->level);
}

/* One frame: key events, then the raster frame cut at tape edges. */
static void frame(Host *h)
{
    host_pre_frame(h);
    Machine *m = h->m;
    uint64_t end = machine_clock(m) + POISK_CLK_PER_FRAME;
    while (machine_clock(m) < end) {
        uint64_t stop = end;
        if (g_tape && g_tape->start) {
            tape_apply(m, g_tape);
            if (g_tape->pos < g_tape->n) {
                uint64_t e = g_tape->start + g_tape->edge[g_tape->pos];
                if (e > machine_clock(m) && e < stop) stop = e;
            }
        } else if (g_tape) tape_apply(m, g_tape);
        int32_t n = (int32_t)(stop - machine_clock(m));
        machine_run_clocks(m, n > 0 ? n : 1);
    }
    h->frame++;
}

static char g_scr[4096];
static const char *screen(Host *h) { host_screen_text(h, g_scr, sizeof g_scr); return g_scr; }

/* The screen decoder cannot tell Cyrillic letters from Latin ones with the
 * same glyph ("Заnуск", "магнuтофон"). Fold both to one form, then search. */
static void fold(const char *in, char *out, size_t n)
{
    static const struct { const char *cyr; char lat; } map[] = {
        {"А",'A'},{"В",'B'},{"Е",'E'},{"К",'K'},{"М",'M'},{"Н",'H'},{"О",'O'},{"Р",'P'},
        {"С",'C'},{"Т",'T'},{"Х",'X'},{"а",'a'},{"е",'e'},{"о",'o'},{"р",'p'},{"с",'c'},
        {"у",'y'},{"х",'x'},{"п",'n'},{"и",'u'},{"д",'g'},{"т",'m'},
    };
    size_t o = 0;
    while (*in && o + 4 < n) {
        size_t k;
        for (k = 0; k < sizeof map / sizeof map[0]; k++)
            if (!strncmp(in, map[k].cyr, 2)) break;
        if (k < sizeof map / sizeof map[0]) { out[o++] = map[k].lat; in += 2; }
        else out[o++] = *in++;
    }
    out[o] = 0;
}

static int has(const char *scr, const char *pat)
{
    static char a[4096], b[256];
    fold(scr, a, sizeof a);
    fold(pat, b, sizeof b);
    return strstr(a, b) != NULL;
}

/* Run until the screen shows `s` or `max` frames pass. Returns frames run, -1 on timeout. */
static int run_until(Host *h, const char *s, int max)
{
    for (int i = 0; i < max; i++) {
        frame(h);
        if ((i & 7) == 7 && has(screen(h), s)) return i;
    }
    return -1;
}

static void run_frames(Host *h, int n) { while (n--) frame(h); }

static int open_host(Host *h, const char *bios)
{
    HostOpts o;
    host_opts_default(&o);
    o.bios = bios;
    o.speed = 0;
    return host_init(h, &o);
}

static void press(Host *h, uint16_t code, int frames)
{
    KeyPos p = keymap_lookup(&h->km, code);
    machine_key(h->m, p.row, p.col, 1);
    run_frames(h, frames);
    machine_key(h->m, p.row, p.col, 0);
}

/* ---------------- (1) cassette load ---------------- */

static void test_load(const char *bios, Tape *t, const char *name, const uint8_t *want,
                      size_t want_len, const char *label)
{
    Host h;
    if (open_host(&h, bios)) { CHECK(0, "cannot open %s", bios); return; }
    g_tape = t;
    t->start = 0; t->pos = 0;
    printf("--- load %s (name \"%s\", %zu bytes expected)\n", label, name, want_len);
    CHECK(run_until(&h, "F1", 600) >= 0, "no menu");
    press(&h, 0x3B, 8);                                     /* F1 */
    CHECK(run_until(&h, "Имя файла", 200) >= 0, "no name prompt");
    char typed[16];
    snprintf(typed, sizeof typed, "%s\n", name);
    host_type(&h, typed);
    CHECK(run_until(&h, "магнитофон", 400) >= 0, "no tape prompt:\n%s", screen(&h));
    host_type(&h, "\n");
    run_frames(&h, 3 * HOST_KEY_HOLD);
    uint64_t c0 = machine_clock(h.m);
    t->start = c0 + POISK_CPU_HZ / 4;                       /* tape starts 0.25 s later */
    double secs = (double)(t->edge[t->n - 1]) / POISK_CPU_HZ + 3.0;
    int frames_max = (int)(secs * POISK_CPU_HZ / POISK_CLK_PER_FRAME);
    int ok = -1, i;
    for (i = 0; i < frames_max; i++) {
        frame(&h);
        if ((i & 15) == 15) {
            const char *s = screen(&h);
            if (has(s, "Запуск")) { ok = 1; break; }
            if (has(s, "Ошибка") || has(s, "прервано")) { ok = 0; break; }
        }
    }
    double el = (double)(machine_clock(h.m) - c0) / POISK_CPU_HZ;
    printf("result after %.2f emulated s (tape %.2f s): %s\n", el,
           (double)t->edge[t->n - 1] / POISK_CPU_HZ,
           ok == 1 ? "Запуск (loaded)" : ok == 0 ? "error message" : "no result");
    printf("%s\n", screen(&h));
    CHECK(ok == 1, "load %s failed", label);
    if (ok == 1 && want_len) {
        size_t bad = 0, first = 0;
        for (size_t k = 0; k < want_len; k++)
            if (machine_peek(h.m, 0x600 + (uint32_t)k) != want[k]) { if (!bad++) first = k; }
        printf("RAM 0060:0000 vs tape data: %zu of %zu bytes differ\n", bad, want_len);
        CHECK(bad == 0, "%zu bytes differ, first at %zu", bad, first);
    }
    g_tape = NULL;
    host_free(&h);
}

/* ---------------- (2) speaker pitch ---------------- */

static void test_beep(const char *bios)
{
    Host h;
    if (open_host(&h, bios)) { CHECK(0, "cannot open %s", bios); return; }
    CHECK(run_until(&h, "F1", 600) >= 0, "no menu");
    Machine *m = h.m;
    /* Stub at 1000:0000: MOV AX,0E07h; MOV BX,0; INT 10h; JMP $ (BEL via TTY). */
    static const uint8_t stub[] = { 0xB8, 0x07, 0x0E, 0xBB, 0x00, 0x00, 0xCD, 0x10, 0xEB, 0xFE };
    Bus *b = machine_bus(m);
    for (unsigned i = 0; i < sizeof stub; i++) bus_wr8(b, 0x10000u + i, stub[i]);
    Cpu *c = machine_cpu(m);
    uint32_t rd = machine_spk_events(m, 0, NULL, 0, NULL);
    { SpkEvent tmp[1]; uint32_t cnt; do rd = machine_spk_events(m, rd, tmp, 1, &cnt); while (cnt); }
    cpu_set_sreg(c, S_CS, 0x1000);
    c->ip = 0;
    c->halted = 0;
    uint64_t t0 = machine_clock(m);
    static SpkEvent ev[SPK_RING];
    uint32_t n = 0, cnt;
    for (int f = 0; f < 40; f++) {
        frame(&h);
        rd = machine_spk_events(m, rd, ev + n, SPK_RING - n, &cnt);
        n += cnt;
    }
    uint64_t first = 0, last = 0, prev = 0, pmin = UINT64_MAX, pmax = 0;
    int rises = 0;
    for (uint32_t i = 0; i < n; i++) {
        if (!ev[i].level) continue;
        if (rises) {
            uint64_t p = ev[i].clock - prev;
            if (p < pmin) pmin = p;
            if (p > pmax) pmax = p;
        } else first = ev[i].clock;
        prev = last = ev[i].clock;
        rises++;
    }
    uint64_t on_end = 0;
    for (uint32_t i = 0; i < n; i++) if (!ev[i].level) on_end = ev[i].clock;
    double f = rises > 1 ? (double)(rises - 1) * POISK_CPU_HZ / (double)(last - first) : 0;
    double dur = (double)(on_end - first) / POISK_CPU_HZ;
    printf("--- BEL beep (INT 10h AH=0Eh AL=07, BIOS BEEP FEA8, count 0633h)\n");
    printf("events %u, rising edges %d, period %llu..%llu CPU clocks, %.1f Hz, length %.3f s, "
           "starts %.3f s after the stub\n", n, rises, (unsigned long long)pmin,
           (unsigned long long)pmax, f, dur, (double)(first - t0) / POISK_CPU_HZ);
    /* 1587 PIT clocks at 1.25 MHz = 787.6 Hz; 6348 CPU clocks */
    CHECK(f > 780 && f < 795, "beep %.1f Hz, want 787.6", f);
    CHECK(pmin >= 6344 && pmax <= 6352, "period %llu..%llu", (unsigned long long)pmin, (unsigned long long)pmax);
    /* 256 + 65536 LOOP iterations at 17 clocks = 0.224 s */
    CHECK(dur > 0.20 && dur < 0.25, "length %.3f s", dur);
    host_free(&h);
}

/* ---------------- (3) time of day, autorepeat ---------------- */

static uint16_t peekw(Machine *m, uint32_t a) { return (uint16_t)(machine_peek(m, a) | machine_peek(m, a + 1) << 8); }

static void test_tod(const char *bios)
{
    Host h;
    if (open_host(&h, bios)) { CHECK(0, "cannot open %s", bios); return; }
    CHECK(run_until(&h, "F1", 600) >= 0, "no menu");
    Machine *m = h.m;
    /* clock of the first 40:6C change, then of the change 400 ticks later */
    uint16_t v = peekw(m, 0x46C);
    while (peekw(m, 0x46C) == v) machine_run_clocks(m, 200);
    uint16_t t0 = peekw(m, 0x46C);
    uint64_t c0 = machine_clock(m);
    uint32_t i0 = machine_irq0_count(m);
    while ((uint16_t)(peekw(m, 0x46C) - t0) < 400) machine_run_clocks(m, 200);
    double s = (double)(machine_clock(m) - c0) / POISK_CPU_HZ;
    double rate = 400 / s;
    printf("--- time of day: 400 ticks of 40:6C in %.4f emulated s = %.4f ticks/s "
           "(IRQ0 accepted %u). Expected 1.25 MHz / 65536 = 19.0735/s.\n"
           "    BIOS day = 1800B0h ticks (IBM constant) = %.0f s = %.2f h: the BIOS clock "
           "gains %.1f%% (%.0f min/day)\n",
           s, rate, machine_irq0_count(m) - i0, 0x1800B0 / rate, 0x1800B0 / rate / 3600,
           (86400.0 / (0x1800B0 / rate) - 1) * 100, (86400.0 - 0x1800B0 / rate) / 60);
    CHECK(rate > 19.06 && rate < 19.09, "tick rate %.4f, want 19.0735", rate);
    host_free(&h);
}

static void test_repeat(const char *bios)
{
    Host h;
    if (open_host(&h, bios)) { CHECK(0, "cannot open %s", bios); return; }
    CHECK(run_until(&h, "F1", 600) >= 0, "no menu");
    Machine *m = h.m;
    KeyPos p = keymap_lookup(&h.km, 0x1E);                /* 'A' */
    uint16_t tail = peekw(m, 0x41C);
    uint64_t c0 = machine_clock(m), tk[64];
    int nk = 0;
    machine_key(m, p.row, p.col, 1);
    while (machine_clock(m) - c0 < (uint64_t)POISK_CPU_HZ * 2 && nk < 64) {
        machine_run_clocks(m, 500);
        uint16_t t = peekw(m, 0x41C);
        if (t != tail) { tk[nk++] = machine_clock(m) - c0; tail = t; }
    }
    machine_key(m, p.row, p.col, 0);
    printf("--- autorepeat ('A' held 2 s in the menu): %d codes queued; times (ms):", nk);
    for (int i = 0; i < nk; i++) printf(" %.0f", tk[i] * 1000.0 / POISK_CPU_HZ);
    printf("\n");
    if (nk >= 4) {
        double d1 = (tk[1] - tk[0]) * 1000.0 / POISK_CPU_HZ;
        double d2 = (tk[nk - 1] - tk[1]) * 1000.0 / POISK_CPU_HZ / (nk - 2);
        printf("first repeat after %.1f ms (%.2f ticks of 52.43 ms), then every %.1f ms "
               "(%.2f ticks, %.1f chars/s)\n", d1, d1 / 52.4288, d2, d2 / 52.4288, 1000.0 / d2);
        /* 1991 SCANINT (EC4D): a press sets 40:BD = 6 (ED2C) and the same scan
         * already decrements it (ECD2), so the first repeat comes 5 scans later. */
        CHECK(d1 > 250 && d1 < 275, "first repeat %.1f ms, want 5 scans = 262 ms", d1);
        CHECK(d2 > 100 && d2 < 110, "repeat %.1f ms, want 2 scans = 105 ms", d2);
    } else CHECK(0, "only %d codes", nk);
    host_free(&h);
}

/* ---------------- main ---------------- */

int main(void)
{
    const char *bios = getenv("POISK_BIOS");
    if (!bios) bios = DATA "/poisk1_1991.BIN";
    const char *wav = getenv("POISK_TAPE");
    if (!wav) wav = DATA "/tapes/SYSTEM/JOYCAS.WAV";
    if (getenv("POISK_TAPE_SPEED")) g_speed = atof(getenv("POISK_TAPE_SPEED"));
    if (g_speed < 10) g_speed = 100;
    if (getenv("POISK_TAPE_HYST")) g_hyst = atoi(getenv("POISK_TAPE_HYST")) * 256;
    FILE *f = fopen(bios, "rb");
    if (!f) { printf("SKIP test-tape: %s not found\n", bios); return 0; }
    fclose(f);

    /* (1a) synthetic tape in the BIOS write format */
    {
        enum { N = 700 };
        static uint8_t data[N];
        uint32_t x = 12345;
        for (int i = 0; i < N; i++) { x = x * 1103515245u + 12345u; data[i] = (uint8_t)(x >> 16); }
        Tape t; memset(&t, 0, sizeof t);
        tape_make(&t, "SYNTH", data, N);
        uint8_t dec[N + 600];
        size_t dn = tape_decode(&t, 1, (N + 255) / 256, dec, sizeof dec);
        CHECK(dn >= N && !memcmp(dec, data, N), "synthetic tape self-decode (%zu)", dn);
        test_load(bios, &t, "SYNTH", data, N, "synthetic (BIOS write timing)");
        free(t.edge);
    }
    /* (1b) a real tape image */
    {
        Tape t; memset(&t, 0, sizeof t);
        if (tape_load_wav(&t, wav) == 0) {
            static uint8_t hdr[600], dat[70000];
            size_t hn = tape_decode(&t, 0, 1, hdr, sizeof hdr), dn = 0;
            char name[9] = { 0 };
            uint16_t len = 0;
            if (hn >= 12 && hdr[0] == 0xA5) {
                memcpy(name, hdr + 1, 8);
                for (int i = 7; i >= 0 && name[i] == ' '; i--) name[i] = 0;
                len = (uint16_t)(hdr[10] | hdr[11] << 8);
                dn = tape_decode(&t, 1, (len + 255) / 256, dat, sizeof dat);
            }
            printf("decoded header: name \"%s\" type %02X length %u; data record %zu bytes\n",
                   name, hn > 9 ? hdr[9] : 0, len, dn);
            CHECK(hn >= 12 && hdr[0] == 0xA5 && dn >= len, "cannot decode %s", wav);
            if (len && dn >= len) test_load(bios, &t, name, dat, len, wav);
            free(t.edge);
        } else printf("SKIP real tape: cannot read %s\n", wav);
    }
    test_beep(bios);
    test_tod(bios);
    test_repeat(bios);

    printf("test-tape: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail != 0;
}
