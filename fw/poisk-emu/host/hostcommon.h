/* Poisk-1 emulator: code shared by the host front ends (SDL, headless).
 * Options, ROM/disk loading, machine creation, the keyboard event queue
 * ("type text" and live keys) and a screen-text decoder for tests. */
#ifndef POISK_HOSTCOMMON_H
#define POISK_HOSTCOMMON_H

#include <stdio.h>
#include "machine.h"
#include "video.h"
#include "keymap_priv.h"
#include "svc_host.h"

#define HOST_DEFAULT_BIOS "../../../poisk-1/archive/refs/koshovyi_Poisk1/Data/poisk1_1991.BIN"
#define HOST_KEY_HOLD 4          /* frames per keyboard phase (BIOS scans at ~19 Hz) */
#define HOST_QLEN     1024

typedef struct HostOpts {
    const char *bios, *cart, *fdc_rom, *fdd[2], *hdc_rom, *hdd;
    int ram_kb;                  /* conventional RAM, 0 = default: 640 with the memory
                                    extension, 96 without it (--no-xv, --mem 0) */
    int mem_kb;                  /* memory extension, total RAM (docs/memory.md):
                                    1024 / 2048 (default) / 4096, 0 = none */
    int speed;                   /* % of real time, 0 = unlimited; default 100 */
    int fdd1_empty;              /* drive B connected without an image */
    int no_xv;                   /* strict Poisk-1: no HD extension, no INT E0h services */
    int no_net;                  /* services without network (RTC and power only) */
    int net_wait_ms;             /* services: wait for the network on an idle poll (svc_host.h) */
    int net_reply_ms;            /* services: wait for a reply after open/send (svc_host.h) */
} HostOpts;

typedef struct HostEv {
    uint64_t frame;
    int8_t   row, col;           /* row = -1: shift force event */
    int8_t   val;                /* key: 1 down / 0 up; force: -1 none, 0 up, 1 down */
    int8_t   typed;              /* typed-text key press: hold until the BIOS buffers it */
} HostEv;

typedef struct Host {
    HostOpts  o;
    Machine  *m;
    uint8_t  *bios, *cart, *fdc_rom, *hdc_rom;
    size_t    bios_len, cart_len, fdc_rom_len, hdc_rom_len;
    FILE     *fdd[2], *hdd;
    Keymap    km;
    KeyChars  kc;
    int       rom_version;
    const uint8_t *font;         /* ROM 8x8 font, chars 00-7Fh (NULL if not found) */
    SvcHost  *svc;               /* INT E0h services backend (NULL with --no-xv) */

    uint64_t  frame;             /* frames run so far */
    HostEv    q[HOST_QLEN];      /* pending events, insertion order */
    int       qn;
    uint64_t  q_end;             /* first free frame after the typed text */
    int8_t    type_force;        /* shift force state left by the typing queue */
    uint16_t  ack_tail;          /* BIOS key buffer tail (40:1C) when a typed key went down */
    int       ack_wait;          /* frames left to wait for that key to reach the buffer */

    uint8_t   cnt[8][12];        /* press count per matrix key */
    int8_t    force;             /* current shift force (-1 none) */
    KeyPos    shift_pos[2];      /* matrix Shift keys (codes 2Ah, 36h) */
    struct { int8_t row, col, chord; uint64_t t; } live[512];  /* what each host key pressed, when */
} Host;

void        host_opts_default(HostOpts *o);
/* Parse one common option at argv[*i]. 1 = consumed (advances *i past the
 * value), 0 = not a common option, -1 = error (message printed). */
int         host_parse_opt(HostOpts *o, int argc, char **argv, int *i);
const char *host_usage(void);

uint8_t    *host_load_file(const char *path, size_t *len);   /* malloc'd, NULL on error */
int         host_init(Host *h, const HostOpts *o);           /* 0 = ok */
void        host_free(Host *h);

/* Apply key events due at the current frame (host_run_frame does this). */
void        host_pre_frame(Host *h);
/* host_pre_frame, then run one raster frame, then frame++. */
void        host_run_frame(Host *h);
/* Queue ASCII text ('\n' = Enter). Characters with no key are skipped. */
void        host_type(Host *h, const char *text);
int         host_busy(const Host *h);                        /* queue not empty */
/* Live host key (set-1 code, 0xE0xx for extended). */
void        host_key(Host *h, uint16_t set1, int down);
void        host_keys_release(Host *h);

/* Screen text. Returns the length written to out (NUL terminated): 25 lines
 * of 40 or 80 characters, '\n' separated, trailing blanks trimmed, '?' for
 * unknown cells, Cyrillic (CP866 80h-FFh, via font_hi) as UTF-8.
 * Returns 0 if the display is not decodable. */
size_t      screen_text_decode(const uint8_t *vram32k, uint8_t p68, uint8_t p6a,
                               const uint8_t *font_lo, const uint8_t *font_hi,
                               char *out, size_t n);
size_t      host_screen_text(Host *h, char *out, size_t n);

/* Render the whole picture (RGB565). fb = VID_W x VID_OUT_H (640x400) in
 * every mode: Poisk lines doubled, HD 1:1. */
void        host_render(Host *h, VideoLut *lut, uint16_t *fb);
/* Write a 640x400 P6 PPM from a 640x400 RGB565 frame (host_render). */
int         host_save_ppm(const char *path, const uint16_t *fb);

#endif
