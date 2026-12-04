/* Poisk-1 emulator: shared host code. See hostcommon.h. */
#include <stdlib.h>
#include <string.h>
#include "hostcommon.h"

#define FONT_OFF 0x1A6E           /* F000:FA6E in both ROMs (mov si,0xfa6e in p1989.s/p1991.s) */

/* ---------------- options ---------------- */

void host_opts_default(HostOpts *o)
{
    memset(o, 0, sizeof *o);
    o->bios = HOST_DEFAULT_BIOS;
    o->ram_kb = 0;               /* 640 with the extension, 96 without (host_init) */
    o->mem_kb = 2048;
    o->speed = 100;
}

const char *host_usage(void)
{
    return "  --bios FILE     8 KB system ROM (default: 1991 ROM)\n"
           "  --ram KB        conventional RAM, 16-640 (default 640; 96 with --no-xv\n"
           "                  or --mem 0)\n"
           "  --mem SIZE      memory extension, total RAM: 1M, 2M or 4M (default 2M):\n"
           "                  640 KB + UMB B0000/F0000 (80 KB) + EMS pages at A0000,\n"
           "                  ports 208h-20Ch (docs/memory.md); 0 = none\n"
           "  --cart FILE     B003 cartridge ROM at C0000\n"
           "  --fdc-rom FILE  B504 floppy controller ROM (E0000)\n"
           "  --fdd0 IMG      floppy image, drive A (needs --fdc-rom)\n"
           "  --fdd1 IMG      floppy image, drive B\n"
           "  --fdd1-empty    drive B connected, no disk (default: no drive B)\n"
           "  --hdc-rom FILE  B942 hard disk controller ROM (E2000)\n"
           "  --hdd IMG       hard disk image (needs --hdc-rom)\n"
           "  --speed N       speed in % of real time, 0 = unlimited (default 100)\n"
           "  --no-xv         strict Poisk-1: no HD extension (E8h/E9h), no INT E0h\n"
           "                  services (ports E0h-E7h, ROM at E4000h), no EMS/UMB\n"
           "  --no-net        INT E0h services without network (RTC and power only)\n";
}

int host_parse_opt(HostOpts *o, int argc, char **argv, int *i)
{
    static const char *names[] = { "--bios", "--ram", "--cart", "--fdc-rom", "--fdd0",
                                   "--fdd1", "--hdc-rom", "--hdd", "--speed", "--mem" };
    const char *a = argv[*i];
    int k;
    if (!strcmp(a, "--fdd1-empty")) { o->fdd1_empty = 1; ++*i; return 1; }
    if (!strcmp(a, "--no-xv")) { o->no_xv = 1; ++*i; return 1; }
    if (!strcmp(a, "--no-net")) { o->no_net = 1; ++*i; return 1; }
    for (k = 0; k < 10; k++) if (!strcmp(a, names[k])) break;
    if (k == 10) return 0;
    if (*i + 1 >= argc) { fprintf(stderr, "%s needs a value\n", a); return -1; }
    const char *v = argv[++*i];
    switch (k) {
    case 0: o->bios = v; break;
    case 1: o->ram_kb = atoi(v); break;
    case 2: o->cart = v; break;
    case 3: o->fdc_rom = v; break;
    case 4: o->fdd[0] = v; break;
    case 5: o->fdd[1] = v; break;
    case 6: o->hdc_rom = v; break;
    case 7: o->hdd = v; break;
    case 8: o->speed = atoi(v); break;
    case 9: {
        char *end;
        long n = strtol(v, &end, 10);
        if (*end == 'M' || *end == 'm') { n *= 1024; end++; }
        else if (*end == 'K' || *end == 'k') end++;
        if (*end || (n != 0 && n != 1024 && n != 2048 && n != 4096)) {
            fprintf(stderr, "--mem: want 1M, 2M, 4M or 0, got '%s'\n", v);
            return -1;
        }
        o->mem_kb = (int)n;
        break;
    }
    }
    ++*i;
    return 1;
}

uint8_t *host_load_file(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); return NULL; }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *p = n > 0 ? malloc((size_t)n) : NULL;
    if (!p || fread(p, 1, (size_t)n, f) != (size_t)n) {
        fprintf(stderr, "%s: read error\n", path);
        free(p); fclose(f); return NULL;
    }
    fclose(f);
    *len = (size_t)n;
    return p;
}

static FILE *open_img(const char *path, int *ro)
{
    FILE *f = fopen(path, "r+b");
    *ro = 0;
    if (!f) { f = fopen(path, "rb"); *ro = 1; }
    if (!f) perror(path);
    return f;
}

/* ---------------- init ---------------- */

int host_init(Host *h, const HostOpts *o)
{
    memset(h, 0, sizeof *h);
    h->o = *o;
    h->force = -1;
    h->type_force = -1;
    for (int i = 0; i < 512; i++) h->live[i].row = -1;

    h->bios = host_load_file(o->bios, &h->bios_len);
    if (!h->bios) return -1;
    if (h->bios_len != 0x2000)
        fprintf(stderr, "warning: %s is %zu bytes, expected 8192\n", o->bios, h->bios_len);
    if (o->cart && !(h->cart = host_load_file(o->cart, &h->cart_len))) return -1;
    if (o->fdc_rom && !(h->fdc_rom = host_load_file(o->fdc_rom, &h->fdc_rom_len))) return -1;
    if (o->hdc_rom && !(h->hdc_rom = host_load_file(o->hdc_rom, &h->hdc_rom_len))) return -1;

    MachineConfig cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.bios = h->bios;       cfg.bios_len = h->bios_len;
    cfg.mem_kb = o->no_xv ? 0 : o->mem_kb;
    cfg.ram_kb = o->ram_kb > 0 ? o->ram_kb : cfg.mem_kb ? 640 : 96;
    cfg.cart = h->cart;       cfg.cart_len = h->cart_len;
    cfg.fdc_rom = h->fdc_rom; cfg.fdc_rom_len = h->fdc_rom_len;
    cfg.hdc_rom = h->hdc_rom; cfg.hdc_rom_len = h->hdc_rom_len;
    cfg.cpu_mhz_x10 = o->speed > 0 ? 50 * o->speed / 100 : 50;
    cfg.no_xv = o->no_xv;
    h->m = machine_create(&cfg);
    if (!h->m) { fprintf(stderr, "machine_create failed\n"); return -1; }
    if (machine_svc_enabled(h->m)) {
        h->svc = svc_host_create(!o->no_net, o->net_wait_ms);
        if (h->svc) {
            svc_host_set_reply_wait(h->svc, o->net_reply_ms);
            machine_set_svc_backend(h->m, svc_host_backend(h->svc));
        }
    }

    for (int d = 0; d < 2; d++) if (o->fdd[d]) {
        int ro;
        if (!(h->fdd[d] = open_img(o->fdd[d], &ro))) return -1;
        if (machine_fdd_insert(h->m, d, h->fdd[d], ro))
            fprintf(stderr, "warning: cannot insert %s (no --fdc-rom?)\n", o->fdd[d]);
    }
    if (o->fdd1_empty && !o->fdd[1] && machine_fdd_connect(h->m, 1, 1))
        fprintf(stderr, "warning: --fdd1-empty needs --fdc-rom\n");
    if (o->hdd) {
        int ro;
        if (!(h->hdd = open_img(o->hdd, &ro))) return -1;
        if (machine_hdd_attach(h->m, h->hdd))
            fprintf(stderr, "warning: cannot attach %s (no --hdc-rom?)\n", o->hdd);
    }

    h->rom_version = keymap_build(&h->km, h->bios, h->bios_len);
    keymap_chars_build(&h->kc, h->bios, h->bios_len);
    h->shift_pos[0] = keymap_lookup(&h->km, 0x2A);
    h->shift_pos[1] = keymap_lookup(&h->km, 0x36);

    if (h->bios_len >= 0x2000) {
        const uint8_t *f = h->bios + h->bios_len - 0x2000 + FONT_OFF;
        int ok = 1;
        for (int i = 0; i < 8; i++) ok &= f[0x20 * 8 + i] == 0;
        int a = 0;
        for (int i = 0; i < 8; i++) a |= f['A' * 8 + i];
        if (ok && a) h->font = f;
    }
    return 0;
}

void host_free(Host *h)
{
    if (h->m) machine_destroy(h->m);
    svc_host_destroy(h->svc);
    for (int d = 0; d < 2; d++) if (h->fdd[d]) fclose(h->fdd[d]);
    if (h->hdd) fclose(h->hdd);
    free(h->bios); free(h->cart); free(h->fdc_rom); free(h->hdc_rom);
    memset(h, 0, sizeof *h);
}

/* ---------------- keyboard ---------------- */

static int is_shift(const Host *h, int row, int col, int *primary)
{
    for (int i = 0; i < 2; i++)
        if (h->shift_pos[i].row == row && h->shift_pos[i].col == col) {
            *primary = row == h->kc.shift.row && col == h->kc.shift.col;
            return 1;
        }
    return 0;
}

static void key_update(Host *h, int row, int col)
{
    if (row < 0 || row > 7 || col < 0 || col > 11) return;
    int down = h->cnt[row][col] > 0, primary;
    if (h->force >= 0 && is_shift(h, row, col, &primary))
        down = h->force ? (primary ? 1 : down) : 0;
    machine_key(h->m, row, col, down);
}

static void key_ref(Host *h, int row, int col, int down)
{
    if (row < 0 || row > 7 || col < 0 || col > 11) return;
    if (down) { if (h->cnt[row][col] < 255) h->cnt[row][col]++; }
    else if (h->cnt[row][col]) h->cnt[row][col]--;
    key_update(h, row, col);
}

static void set_force(Host *h, int v)
{
    h->force = (int8_t)v;
    key_update(h, h->kc.shift.row, h->kc.shift.col);
    for (int i = 0; i < 2; i++) key_update(h, h->shift_pos[i].row, h->shift_pos[i].col);
}

static void push(Host *h, uint64_t frame, int row, int col, int val)
{
    if (h->qn >= HOST_QLEN) return;
    HostEv *e = &h->q[h->qn++];
    e->frame = frame; e->row = (int8_t)row; e->col = (int8_t)col; e->val = (int8_t)val;
    e->typed = 0;
}

/* The BIOS scans the matrix from IRQ6 (~19 Hz). While a program runs with
 * interrupts off (disk transfers), a short tap can be missed, as on the real
 * machine. Typed text therefore holds each key until the BIOS key buffer tail
 * (40:1Ch) moves, up to HOST_ACK_MAX frames, and delays the rest of the queue. */
#define HOST_ACK_MAX 120
static uint16_t kb_tail(Host *h)
{
    return (uint16_t)(machine_peek(h->m, 0x41C) | machine_peek(h->m, 0x41D) << 8);
}

static void apply_events(Host *h)
{
    if (h->ack_wait > 0) {
        if (kb_tail(h) != h->ack_tail || --h->ack_wait == 0) h->ack_wait = 0;
        else {                                  /* not buffered yet: hold, shift the queue */
            for (int i = 0; i < h->qn; i++) h->q[i].frame++;
            h->q_end++;
            return;
        }
    }
    int j = 0;
    for (int i = 0; i < h->qn; i++) {
        HostEv e = h->q[i];
        if (e.frame > h->frame || h->ack_wait) { h->q[j++] = e; continue; }
        if (e.row < 0) set_force(h, e.val);
        else key_ref(h, e.row, e.col, e.val);
        if (e.typed) { h->ack_tail = kb_tail(h); h->ack_wait = HOST_ACK_MAX; }
    }
    h->qn = j;
}

void host_type(Host *h, const char *text)
{
    uint64_t t = h->frame > h->q_end ? h->frame : h->q_end;
    for (; *text; text++) {
        unsigned char c = (unsigned char)*text;
        if (c >= 128) continue;
        KeyChord k = h->kc.ch[c];
        if (k.row < 0) { fprintf(stderr, "type: no key for 0x%02X\n", c); continue; }
        if (h->qn + 4 > HOST_QLEN) break;
        if (k.shift != h->type_force) {
            push(h, t, -1, -1, k.shift);
            h->type_force = k.shift;
            t += HOST_KEY_HOLD;
        }
        push(h, t, k.row, k.col, 1); h->q[h->qn - 1].typed = 1; t += HOST_KEY_HOLD;
        push(h, t, k.row, k.col, 0); t += HOST_KEY_HOLD;
    }
    if (h->type_force >= 0) { push(h, t, -1, -1, -1); h->type_force = -1; }
    h->q_end = t;
}

int host_busy(const Host *h) { return h->qn > 0; }

void host_key(Host *h, uint16_t set1, int down)
{
    unsigned idx = set1 >= 0xE000 ? (0x100u | (set1 & 0xFF)) : (set1 & 0x1FFu);
    if (down) {
        if (h->live[idx].row >= 0) return;                    /* host autorepeat */
        KeyPos p = keymap_lookup(&h->km, set1);
        int hs = 0;
        for (int i = 0; i < 2; i++)
            if (h->shift_pos[i].row >= 0 && h->cnt[h->shift_pos[i].row][h->shift_pos[i].col]) hs = 1;
        char a = (idx < 0x80 && set1 != 0x2A && set1 != 0x36) ? keymap_set1_ascii((uint8_t)idx, hs) : 0;
        KeyChord k = { -1, -1, 0 };
        if (a > 0) k = h->kc.ch[(unsigned char)a];
        if (k.row >= 0 && (k.row != p.row || k.col != p.col || k.shift != hs)) {
            /* The matrix key for this character differs (1989 GOST keys):
             * force Shift first, press the key one scan later. */
            set_force(h, k.shift);
            push(h, h->frame + HOST_KEY_HOLD, k.row, k.col, 1);
            h->live[idx].row = k.row; h->live[idx].col = k.col;
            h->live[idx].chord = 1; h->live[idx].t = h->frame + HOST_KEY_HOLD;
        } else if (p.row >= 0) {
            key_ref(h, p.row, p.col, 1);
            h->live[idx].row = p.row; h->live[idx].col = p.col;
            h->live[idx].chord = 0; h->live[idx].t = h->frame;
        }
    } else {
        if (h->live[idx].row < 0) return;
        int row = h->live[idx].row, col = h->live[idx].col;
        if (h->live[idx].chord) {
            uint64_t t = h->live[idx].t + HOST_KEY_HOLD;
            if (t < h->frame) t = h->frame;
            push(h, t, row, col, 0);
            push(h, t + HOST_KEY_HOLD, -1, -1, -1);
        } else {
            key_ref(h, row, col, 0);
        }
        h->live[idx].row = -1;
    }
}

void host_keys_release(Host *h)
{
    memset(h->cnt, 0, sizeof h->cnt);
    for (int i = 0; i < 512; i++) h->live[i].row = -1;
    h->qn = 0;
    h->force = h->type_force = -1;
    h->ack_wait = 0;
    h->q_end = h->frame;
    machine_keys_clear(h->m);
}

void host_pre_frame(Host *h)
{
    if (h->qn) apply_events(h);
}

void host_run_frame(Host *h)
{
    host_pre_frame(h);
    machine_run_frame(h->m);
    h->frame++;
}

/* ---------------- screen ---------------- */

/* Characters 80h-FFh: the INT 1Fh table (0000:007C). NULL if there is none. */
static const uint8_t *font_high(Host *h)
{
    static uint8_t hi[1024];
    uint32_t off = machine_peek(h->m, 0x7C) | (machine_peek(h->m, 0x7D) << 8);
    uint32_t seg = machine_peek(h->m, 0x7E) | (machine_peek(h->m, 0x7F) << 8);
    uint32_t a = (seg << 4) + off, any = 0, all = 0xFF;
    if (!(seg | off)) return NULL;
    for (int i = 0; i < 1024; i++) {
        hi[i] = machine_peek(h->m, (a + i) & 0xFFFFF);
        any |= hi[i]; all &= hi[i];
    }
    return any && all != 0xFF ? hi : NULL;
}

/* 16 colours in text modes, as on a CGA. The Poisk shows a picture of the text
 * (BC000) that the BIOS draws. The letters and their colours stay in B8000.
 * A cell whose picture is not that letter (a game drew there) is left alone. */
static void color_text(Host *h, const VideoLut *lut, uint16_t *fb)
{
    uint8_t p68 = machine_port68(h->m), attr, c;
    const uint8_t *vram = machine_vram(h->m), *hi;
    if (!(p68 & 0x40) || lut->rep == 1 || machine_peek(h->m, 0x449) > 3 || !h->font) return;
    int cols = p68 & 0x80 ? 80 : 40, w = VID_W / cols / 8;
    const uint8_t *text = vram + (machine_peek(h->m, 0x462) * (cols == 80 ? 0x1000 : 0x800) & 0x3FFF);
    if (text + cols * 50 > vram + 0x4000) return;
    hi = font_high(h);
    for (int i = 0; i < cols * 25; i++) {
        c = text[i * 2], attr = text[i * 2 + 1];
        const uint8_t *f = c < 0x80 ? h->font + c * 8 : hi ? hi + (c - 0x80) * 8 : NULL;
        if (!f) continue;
        uint8_t diff[8];                    /* drawn ^ the letter */
        int same = 1, inverse = 1;
        for (int r = 0; r < 8; r++) {
            int y = i / cols * 8 + r, x = i % cols;
            const uint8_t *s = vram + 0x4000 + ((y & 1) << 13) + (y >> 1) * 80;
            unsigned g = s[x];
            if (cols == 40) {               /* 2 bits per dot, dot 0 is always background */
                unsigned d = (unsigned)s[x * 2] << 8 | s[x * 2 + 1];
                g = 0;
                for (int b = 0; b < 8; b++) g |= ((d >> (14 - 2 * b) & 3) != d >> 14) ? 0x80u >> b : 0;
            }
            diff[r] = (uint8_t)((g ^ f[r]) & 0x7F);
            if (r < 6) same &= !diff[r], inverse &= diff[r] == 0x7F;
        }
        if (!same && !inverse) continue;
        uint16_t bg = attr & 0x70 ? lut->pal[attr >> 4 & 7] : lut->px[0][0], fg = lut->pal[attr & 15];
        if (attr & 0x80 && h->frame / 16 & 1) fg = bg;      /* blinks */
        for (int r = 0; r < 8; r++) {
            uint16_t *o = fb + (i / cols * 8 + r) * 2 * VID_W + i % cols * 8 * w;
            uint8_t ink = r > 5 && diff[r] != (inverse ? 0x7F : 0) ? 0xFF : f[r];   /* cursor */
            if (c >= 0xB3 && c < 0xE0) ink |= (ink & 0x40) << 1;    /* frames without gaps */
            for (int b = 0; b < 8 * w; b++) o[b] = o[b + VID_W] = ink & 0x80 >> b / w ? fg : bg;
        }
    }
}

void host_render(Host *h, VideoLut *lut, uint16_t *fb)
{
    uint8_t p68 = machine_port68(h->m), p6a = machine_port6a(h->m);
    const uint8_t *vram = machine_vram(h->m);
    video_lut_update(lut, p68, p6a, machine_xv(h->m), machine_hdcol(h->m));
    if (lut->rep == 1) {                      /* HD: 400 lines, one per output line */
        for (int y = 0; y < lut->lines; y++) video_render_line(lut, vram, p68, y, fb + y * VID_W);
        return;
    }
    for (int y = 0; y < VID_H; y++) {         /* 200 lines, each shown twice */
        uint16_t *o = fb + 2 * y * VID_W;
        video_render_line(lut, vram, p68, y, o);
        memcpy(o + VID_W, o, VID_W * sizeof *o);
    }
    if (!h->o.no_xv) color_text(h, lut, fb);
}

int host_save_ppm(const char *path, const uint16_t *fb)
{
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); return -1; }
    fprintf(f, "P6\n%d %d\n255\n", VID_W, VID_OUT_H);
    static uint8_t row[VID_W * 3];
    for (int y = 0; y < VID_OUT_H; y++) {
        for (int x = 0; x < VID_W; x++) {
            uint16_t p = fb[y * VID_W + x];
            uint8_t r = (uint8_t)((p >> 11) & 31), g = (uint8_t)((p >> 5) & 63), b = (uint8_t)(p & 31);
            row[x * 3]     = (uint8_t)((r << 3) | (r >> 2));
            row[x * 3 + 1] = (uint8_t)((g << 2) | (g >> 4));
            row[x * 3 + 2] = (uint8_t)((b << 3) | (b >> 2));
        }
        fwrite(row, 1, sizeof row, f);
    }
    fclose(f);
    return 0;
}

/* CP866 80h-FFh -> UTF-8 (Cyrillic only; others '#'). */
static size_t put_cp866(char *o, unsigned c)
{
    unsigned u;
    if (c < 0xB0) u = 0x410 + (c - 0x80);
    else if (c >= 0xE0 && c < 0xF0) u = 0x440 + (c - 0xE0);
    else if (c == 0xF0) u = 0x401;
    else if (c == 0xF1) u = 0x451;
    else { o[0] = '#'; return 1; }
    o[0] = (char)(0xC0 | (u >> 6));
    o[1] = (char)(0x80 | (u & 0x3F));
    return 2;
}

/* Match an 8-row cell (7-bit glyph columns). rows = 8 or 6 (cursor rows ignored). */
static int match_cell(const uint8_t g[8], const uint8_t *lo, const uint8_t *hi, int rows)
{
    static const uint8_t order[3][2] = { { 0x20, 0x7F }, { 0x80, 0xFF }, { 0x01, 0x1F } };
    for (int inv = 0; inv < 2; inv++)
        for (int o = 0; o < 3; o++)
            for (int c = order[o][0]; c <= order[o][1]; c++) {
                const uint8_t *f = c < 0x80 ? lo + c * 8 : (hi ? hi + (c - 0x80) * 8 : NULL);
                if (!f) break;
                int r = 0;
                for (; r < rows; r++) {
                    uint8_t v = inv ? (uint8_t)~g[r] : g[r];
                    if ((v ^ f[r]) & 0x7F) break;
                }
                if (r == rows) return c;
            }
    return -1;
}

/* Latin and Cyrillic glyphs that look alike match ASCII first. In a word
 * that has Cyrillic letters, turn them into Cyrillic (CP866). */
static void cyr_words(int *codes, int cols)
{
    static const char lat[] = "ABEKMHOPCTXaeopcyx3";
    static const uint8_t cyr[] = { 0x80,0x82,0x85,0x8A,0x8C,0x8D,0x8E,0x90,0x91,0x92,0x95,
                                   0xA0,0xA5,0xAE,0xE0,0xE1,0xE3,0xE5,0x87 };
    for (int i = 0; i < cols;) {
        int j = i, cy = 0;
        while (j < cols && codes[j] > 0x20) {
            int c = codes[j++];             /* Cyrillic letters only, not pseudographics */
            cy |= (c >= 0x80 && c < 0xB0) || (c >= 0xE0 && c < 0xF2);
        }
        if (cy)
            for (int k = i; k < j; k++)
                for (int m = 0; lat[m]; m++)
                    if (codes[k] == lat[m]) { codes[k] = cyr[m]; break; }
        i = j + 1;
    }
}

size_t screen_text_decode(const uint8_t *vram32k, uint8_t p68, uint8_t p6a,
                          const uint8_t *font_lo, const uint8_t *font_hi,
                          char *out, size_t n)
{
    if (!font_lo || n < 2) { if (n) out[0] = 0; return 0; }
    int wide = (p68 & 0x80) != 0;            /* 80 columns, 1 byte per cell row */
    int cols = wide ? 80 : 40;
    const uint8_t *bank = vram32k + ((p68 & 0x40) ? 0x4000 : 0);
    size_t len = 0;
    (void)p6a;                                /* 1 bpp and Poisk text decode alike */
    for (int cr = 0; cr < 25; cr++) {
        size_t line_start = len, last_nb = len;
        int codes[80];
        for (int cc = 0; cc < cols; cc++) {
            uint8_t g[8];
            int c = -1;
            /* 2 bpp: ink = "not the colour of the cell's top-left pixel"
             * (font column 0 is always background), then "not colour 0". */
            for (int pass = 0; pass < (wide ? 1 : 2) && c < 0; pass++) {
                unsigned bgc = 0;
                for (int r = 0; r < 8; r++) {
                    int y = cr * 8 + r;
                    const uint8_t *s = bank + ((y & 1) << 13) + (y >> 1) * 80;
                    if (wide) { g[r] = s[cc]; continue; }
                    unsigned w = ((unsigned)s[cc * 2] << 8) | s[cc * 2 + 1], b = 0;
                    if (!pass && r == 0) bgc = w >> 14;
                    for (int i = 0; i < 8; i++)
                        if (((w >> (14 - 2 * i)) & 3) != bgc) b |= 0x80u >> i;
                    g[r] = (uint8_t)b;
                }
                c = match_cell(g, font_lo, font_hi, 8);
                if (c < 0) c = match_cell(g, font_lo, font_hi, 6);
            }
            codes[cc] = c;
        }
        if (font_hi) cyr_words(codes, cols);
        for (int cc = 0; cc < cols; cc++) {
            int c = codes[cc];
            char tmp[2];
            size_t k = 1;
            if (c < 0 || (c < 0x20 && c != 0)) tmp[0] = '?';
            else if (c == 0x7F) tmp[0] = '?';
            else if (c >= 0x80) k = put_cp866(tmp, (unsigned)c);
            else tmp[0] = (char)c;
            if (len + k + 2 > n) goto done;
            memcpy(out + len, tmp, k);
            len += k;
            if (tmp[0] != ' ') last_nb = len;
        }
        len = last_nb > line_start ? last_nb : line_start;
        out[len++] = '\n';
    }
done:
    out[len] = 0;
    return len;
}

size_t host_screen_text(Host *h, char *out, size_t n)
{
    if (machine_xv(h->m) & XV_HD) { if (n) out[0] = 0; return 0; }   /* HD: no text layout */
    return screen_text_decode(machine_vram(h->m), machine_port68(h->m), machine_port6a(h->m),
                              h->font, font_high(h), out, n);
}
