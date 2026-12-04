/* Poisk-1 emulator: video renderer (no frame buffer needed).
 * Spec: docs/resolved.md R2, R8, R9, R10; docs/mame.md 4.2-4.5.
 *
 * Displayed image: 640 x 200 logical pixels (320 modes give 2 identical
 * host pixels per Poisk pixel). Bank = port68 bit6 ? BC000 : B8000.
 * Line y at bank + (y & 1) * 0x2000 + (y >> 1) * 80, 80 bytes per line.
 * Three byte->pixel kinds:
 *   320x200x4  (68h bit7 = 0): 2 bpp, MSB pair left, colours from 68h.
 *   640x200x2  (68h bit7 = 1, 6Ah bit7 = 1): 1 bpp, MSB left.
 *   Poisk text (68h bit7 = 1, 6Ah bit7 = 0): pixel 0 = background, pixels
 *              1-7 from bits 6..0, bit7 selects the foreground colour.
 * HD extension (Poisk-0 / N1 only, docs/hd-mode.md): XV bit0 = 1 (port E8h)
 * gives 640x400 1 bpp, MSB left, LINEAR: line y (0..399) at B8000 + y*80.
 * Colours from port E9h (low nibble bg, high nibble fg, RGBI). 68h/6Ah are
 * ignored for the picture. LUT kind 3.
 * Output pixels are RGB565 (host order uint16_t).
 */
#ifndef POISK_VIDEO_H
#define POISK_VIDEO_H

#include "platform.h"

#define VID_W    640
#define VID_H    200          /* logical lines in the Poisk modes (shown doubled) */
#define VID_H_HD 400          /* lines in the HD mode (not doubled) */
#define VID_OUT_H 400         /* displayed height in every mode */
#define VID_XV_HD 0x01u       /* XV (port E8h) bit0: HD 640x400 on */

/* Per-mode lookup tables. Rebuild when 68h/6Ah/XV/E9h change (cheap). */
typedef struct VideoLut {
    uint8_t  p68, p6a, valid;
    uint8_t  kind;                 /* 0 = 320x4, 1 = 640x2, 2 = text, 3 = HD 640x400 */
    uint8_t  xv, hdcol;            /* key: XV bit0, E9h (E9h only counts in HD) */
    uint16_t lines;                /* source lines: 200 (shown doubled) or 400 (HD) */
    uint8_t  rep;                  /* VID_OUT_H / lines: 2 or 1 */
    uint16_t pal[16];              /* RGBI -> RGB565 */
    uint16_t px[256][8];           /* byte -> 8 host pixels, RGB565 */
} VideoLut;

extern const uint8_t video_rgbi[16][3];   /* CGA RGBI palette, 8-bit RGB */

/* Key masks: bits that change the picture. Bit6 (bank) of 68h is read per
 * line, bit3 (trap gate) has no visible effect. */
#define VID_P68_KEY 0xB7u
#define VID_P6A_KEY 0x80u

/* 1 if l already holds the tables for these registers. */
P_INLINE int video_lut_same(const VideoLut *l, uint8_t p68, uint8_t p6a, uint8_t xv, uint8_t hdcol)
{
    if (!l->valid) return 0;
    if (xv & VID_XV_HD) return l->kind == 3 && l->hdcol == hdcol;
    return l->kind != 3 && l->p68 == (p68 & VID_P68_KEY) && l->p6a == (p6a & VID_P6A_KEY);
}

/* no-op if unchanged. xv = port E8h register, hdcol = port E9h. */
void video_lut_update(VideoLut *l, uint8_t p68, uint8_t p6a, uint8_t xv, uint8_t hdcol);
/* Render one line into out[640]: y = 0..199 (Poisk modes) or 0..399 (HD,
 * l->lines = 400). */
void video_render_line(const VideoLut *l, const uint8_t *vram32k, uint8_t p68, int y, uint16_t *out);
/* Render a vertical strip for a rotated panel: logical column x (0..639),
 * lines y0..y0+n-1, each line written `rep` times (vertical doubling).
 * In HD pass n up to 400 and rep 1 (use l->lines and l->rep). n is
 * clamped to the source lines of l's kind (400 - y0 in HD, 200 - y0 else),
 * so VRAM is never read past 32 KB; out then gets fewer pixels.
 * out receives n*rep pixels, top to bottom. For the ESP32 bounce buffer. */
void video_render_column(const VideoLut *l, const uint8_t *vram32k, uint8_t p68,
                         int x, int y0, int n, int rep, uint16_t *out);

#endif
