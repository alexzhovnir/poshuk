/* Poisk-1 emulator: headless runner for tests and benchmarks. */
#define _POSIX_C_SOURCE 199309L
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "hostcommon.h"

static void usage(const char *prog)
{
    fprintf(stderr, "usage: %s [options]\n%s"
            "  --frames N      frames to run (default 600)\n"
            "  --type TEXT     type TEXT (\\n = Enter, \\e = Esc, \\\\ = \\)\n"
            "  --type-at F     frame to start typing (default 300)\n"
            "  --screenshot F  write the last frame as PPM P6 640x400\n"
            "  --text          print the decoded screen text\n"
            "  --trace-ints    log INT instructions and hardware interrupts\n"
            "  --key F:CODE    press set-1 scancode CODE (hex, E0xx = extended) at frame F\n"
            "                  for 8 frames; repeatable (e.g. --key 300:3C = F2)\n"
            "  --profile FILE  sample CS:IP between --profile-from and --profile-to,\n"
            "                  write a histogram (H cs ip count) to FILE\n"
            "  --profile-from F, --profile-to F  frame range (default 0 .. --frames)\n"
            "  --profile-every N  CPU clocks between samples (default 40)\n"
            "  --profile-stack also write each busy (not HLT) sample with 64 stack\n"
            "                  words (S cs ip ss sp w0..w63) for call-chain attribution\n",
            prog, host_usage());
}

static char *unescape(const char *s)
{
    char *o = malloc(strlen(s) + 1), *p = o;
    for (; *s; s++) {
        if (*s == '\\' && s[1]) {
            s++;
            *p++ = *s == 'n' ? '\n' : *s == 'r' ? '\r' : *s == 't' ? '\t' :
                   *s == 'e' ? 27 : *s == 'b' ? '\b' : *s;
        } else *p++ = *s;
    }
    *p = 0;
    return o;
}

static double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

static uint32_t ivt(Machine *m, int v)
{
    uint32_t a = (uint32_t)v * 4;
    uint32_t off = machine_peek(m, a) | (machine_peek(m, a + 1) << 8);
    uint32_t seg = machine_peek(m, a + 2) | (machine_peek(m, a + 3) << 8);
    return ((seg << 4) + off) & 0xFFFFF;
}

/* ---------------- sampling profiler ----------------
 * One frame in slices of `every` clocks (same as machine_run_frame: the
 * raster position is kept across machine_run_clocks calls; a REP split by
 * a slice end is restarted transparently). After each slice CS:IP goes
 * into a hash histogram; with stacks, the raw sample too. */
#define PROF_STACK 64            /* stack words per S line */
typedef struct ProfEnt { uint32_t key, n; } ProfEnt;
typedef struct Prof {
    FILE    *f;                  /* output (stack samples are streamed) */
    int      stack;
    long     from, to;
    int32_t  every;
    ProfEnt *tab;                /* open addressing, key = cs << 16 | ip, +1 */
    uint32_t cap, used;
    uint64_t samples;
} Prof;

static void prof_add(Prof *p, uint32_t key)
{
    if (p->used * 2 >= p->cap) {
        uint32_t ocap = p->cap;
        ProfEnt *old = p->tab;
        p->cap = ocap ? ocap * 2 : 4096;
        p->tab = calloc(p->cap, sizeof *p->tab);
        p->used = 0;
        for (uint32_t i = 0; i < ocap; i++)
            if (old[i].key) {
                uint32_t j = (old[i].key * 2654435761u) & (p->cap - 1);
                while (p->tab[j].key) j = (j + 1) & (p->cap - 1);
                p->tab[j] = old[i];
                p->used++;
            }
        free(old);
    }
    uint32_t k = key + 1, j = (k * 2654435761u) & (p->cap - 1);
    while (p->tab[j].key && p->tab[j].key != k) j = (j + 1) & (p->cap - 1);
    if (!p->tab[j].key) { p->tab[j].key = k; p->used++; }
    p->tab[j].n++;
}

static void run_frame_profiled(Host *h, Prof *p)
{
    Machine *m = h->m;
    Cpu *c = machine_cpu(m);
    uint64_t end = machine_clock(m) + POISK_CLK_PER_FRAME;
    host_pre_frame(h);
    while (machine_clock(m) < end) {
        uint64_t left = end - machine_clock(m);
        machine_run_clocks(m, left < (uint64_t)p->every ? (int32_t)left : p->every);
        uint16_t cs = c->sreg[S_CS], ip = c->ip;
        prof_add(p, ((uint32_t)cs << 16) | ip);
        p->samples++;
        if (p->stack && !c->halted) {   /* idle HLT: histogram only */
            uint16_t ss = c->sreg[S_SS], sp = c->r.w[R_SP];
            fprintf(p->f, "S %04X %04X %04X %04X", cs, ip, ss, sp);
            for (int i = 0; i < PROF_STACK; i++) {
                uint32_t a = ((uint32_t)ss << 4) + (uint16_t)(sp + 2 * i);
                fprintf(p->f, " %04X", machine_peek(m, a & 0xFFFFF) |
                        (machine_peek(m, (a + 1) & 0xFFFFF) << 8));
            }
            fputc('\n', p->f);
        }
    }
    h->frame++;
}

static int prof_cmp(const void *a, const void *b)
{
    const ProfEnt *x = a, *y = b;
    return x->n < y->n ? 1 : x->n > y->n ? -1 : (x->key > y->key) - (x->key < y->key);
}

static void prof_finish(Prof *p)
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < p->cap; i++)
        if (p->tab[i].key) p->tab[n++] = p->tab[i];
    qsort(p->tab, n, sizeof *p->tab, prof_cmp);
    fprintf(p->f, "# profile frames %ld..%ld every %d clocks, %llu samples\n",
            p->from, p->to, p->every, (unsigned long long)p->samples);
    for (uint32_t i = 0; i < n; i++) {
        uint32_t k = p->tab[i].key - 1;
        fprintf(p->f, "H %04X %04X %u\n", k >> 16, k & 0xFFFF, p->tab[i].n);
    }
    fclose(p->f);
    free(p->tab);
}

/* One frame, instruction by instruction, logging interrupts. */
static void run_frame_traced(Host *h)
{
    Machine *m = h->m;
    Cpu *c = machine_cpu(m);
    uint64_t end = machine_clock(m) + POISK_CLK_PER_FRAME;
    static const int hw[] = { 2, 8, 9, 0x0D, 0x0E, 0x0F };
    uint32_t hwa[6];
    for (int i = 0; i < 6; i++) hwa[i] = ivt(m, hw[i]);
    while (machine_clock(m) < end) {
        uint32_t pc = (((uint32_t)c->sreg[S_CS] << 4) + c->ip) & 0xFFFFF;
        uint8_t op = machine_peek(m, pc);
        int soft = -1;
        if (op == 0xCD) soft = machine_peek(m, (pc + 1) & 0xFFFFF);
        else if (op == 0xCC) soft = 3;
        if (soft >= 0)
            printf("[f%llu] INT %02Xh AX=%04X at %04X:%04X\n", (unsigned long long)h->frame,
                   soft, c->r.w[R_AX], c->sreg[S_CS], c->ip);
        machine_run_clocks(m, 1);
        uint32_t npc = (((uint32_t)c->sreg[S_CS] << 4) + c->ip) & 0xFFFFF;
        if (npc != pc)
            for (int i = 0; i < 6; i++)
                if (npc == hwa[i] && soft != hw[i]) {
                    printf("[f%llu] HW  %02Xh from %05X\n", (unsigned long long)h->frame, hw[i], pc);
                    break;
                }
    }
    h->frame++;
}

int main(int argc, char **argv)
{
    HostOpts o;
    host_opts_default(&o);
    o.net_wait_ms = 1;           /* turbo guest: give the network a moment per idle poll */
    o.net_reply_ms = 300;        /* ...and up to 300 ms for the reply to an open or a send */
    long frames = 600, type_at = 300;
    const char *shot = NULL;
    char *text = NULL;
    int print_text = 0, trace = 0;
    struct { long f; unsigned code; } keys[64];
    int nkeys = 0;
    const char *prof_path = NULL;
    static Prof prof = { .from = 0, .to = -1, .every = 40 };

    for (int i = 1; i < argc;) {
        int r = host_parse_opt(&o, argc, argv, &i);
        if (r < 0) return 2;
        if (r > 0) continue;
        const char *a = argv[i];
        const char *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "--frames") && v) { frames = atol(v); i += 2; }
        else if (!strcmp(a, "--type") && v) { text = unescape(v); i += 2; }
        else if (!strcmp(a, "--type-at") && v) { type_at = atol(v); i += 2; }
        else if (!strcmp(a, "--screenshot") && v) { shot = v; i += 2; }
        else if (!strcmp(a, "--text")) { print_text = 1; i++; }
        else if (!strcmp(a, "--trace-ints")) { trace = 1; i++; }
        else if (!strcmp(a, "--profile") && v) { prof_path = v; i += 2; }
        else if (!strcmp(a, "--profile-from") && v) { prof.from = atol(v); i += 2; }
        else if (!strcmp(a, "--profile-to") && v) { prof.to = atol(v); i += 2; }
        else if (!strcmp(a, "--profile-every") && v) { prof.every = atoi(v); i += 2; }
        else if (!strcmp(a, "--profile-stack")) { prof.stack = 1; i++; }
        else if (!strcmp(a, "--key") && v && nkeys < 64) {
            char *e;
            keys[nkeys].f = strtol(v, &e, 10);
            if (*e != ':') { usage(argv[0]); return 2; }
            keys[nkeys++].code = (unsigned)strtoul(e + 1, NULL, 16);
            i += 2;
        }
        else { usage(argv[0]); return 2; }
    }

    if (prof_path) {
        if (prof.every < 1) prof.every = 1;
        if (prof.to < 0) prof.to = frames;
        prof.f = fopen(prof_path, "w");
        if (!prof.f) { perror(prof_path); return 2; }
    }

    static Host h;
    if (host_init(&h, &o)) return 1;
    fprintf(stderr, "ROM %s (keyboard %d)\n", o.bios, h.rom_version);

    double t0 = now_s();
    uint64_t c0 = machine_clock(h.m);
    for (long f = 0; f < frames; f++) {
        if (text && f == type_at) host_type(&h, text);
        for (int k = 0; k < nkeys; k++) {
            uint16_t code = (uint16_t)keys[k].code;
            if (f == keys[k].f) host_key(&h, code, 1);
            if (f == keys[k].f + 8) host_key(&h, code, 0);
        }
        if (trace) {
            host_pre_frame(&h);
            run_frame_traced(&h);
        } else if (prof_path && f >= prof.from && f < prof.to) {
            run_frame_profiled(&h, &prof);
        } else {
            host_run_frame(&h);
        }
    }
    double dt = now_s() - t0;
    if (prof_path) prof_finish(&prof);
    uint64_t clk = machine_clock(h.m) - c0;

    if (shot) {
        static VideoLut lut;
        static uint16_t fb[VID_W * VID_OUT_H];
        host_render(&h, &lut, fb);
        if (host_save_ppm(shot, fb) == 0) fprintf(stderr, "wrote %s\n", shot);
    }
    if (print_text) {
        static char buf[25 * 81 * 2 + 64];
        if (host_screen_text(&h, buf, sizeof buf)) fputs(buf, stdout);
        else puts("(no text)");
    }
    printf("frames %ld  clocks %llu  host %.3f s  emulated %.2f MHz (%.0f%% of 5 MHz)  IRQ0 %u  port68 %02X 6A %02X\n",
           frames, (unsigned long long)clk, dt, dt > 0 ? clk / dt / 1e6 : 0.0,
           dt > 0 ? clk / dt / 5e4 : 0.0, machine_irq0_count(h.m),
           machine_port68(h.m), machine_port6a(h.m));
    free(text);
    host_free(&h);
    return 0;
}
