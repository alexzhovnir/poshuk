/* Poisk-1 emulator: video renderer.
 * Spec: docs/resolved.md R2, R8, R9, R10; docs/mame.md 4.4-4.5.
 * Colours follow MAME poisk1.cpp (set_palette_luts, *_update_row), BSD-3.
 */
#include <string.h>
#include "video.h"

/* CGA RGBI palette (MAME cgapal.cpp, first 16 entries). */
const uint8_t video_rgbi[16][3] = {
    {0x00,0x00,0x00},{0x00,0x00,0xAA},{0x00,0xAA,0x00},{0x00,0xAA,0xAA},
    {0xAA,0x00,0x00},{0xAA,0x00,0xAA},{0xAA,0x55,0x00},{0xAA,0xAA,0xAA},
    {0x55,0x55,0x55},{0x55,0x55,0xFF},{0x55,0xFF,0x55},{0x55,0xFF,0xFF},
    {0xFF,0x55,0x55},{0xFF,0x55,0xFF},{0xFF,0xFF,0x55},{0xFF,0xFF,0xFF},
};

#define P68_KEY VID_P68_KEY
#define P6A_KEY VID_P6A_KEY

/* bg/border colour: bits 2-0 = RGB, bit4 = intensity (R2). */
static unsigned bg_color(uint8_t p68) { return (p68 & 7u) | ((p68 & 0x10u) >> 1); }

static uint16_t rgb565(const uint8_t *c) {
    return (uint16_t)(((c[0] & 0xF8u) << 8) | ((c[1] & 0xFCu) << 3) | (c[2] >> 3));
}

void video_lut_update(VideoLut *l, uint8_t p68, uint8_t p6a, uint8_t xv, uint8_t hdcol)
{
    if (video_lut_same(l, p68, p6a, xv, hdcol)) return;
    p68 &= P68_KEY;
    p6a &= P6A_KEY;
    xv &= VID_XV_HD;
    l->p68 = p68; l->p6a = p6a; l->xv = xv; l->hdcol = hdcol; l->valid = 1;
    l->lines = VID_H; l->rep = 2;
    for (int i = 0; i < 16; i++) l->pal[i] = rgb565(video_rgbi[i]);

    uint16_t bg = l->pal[bg_color(p68)];
    if (xv) {
        /* HD 640x400 1 bpp, colours from E9h: low nibble bg, high nibble fg. */
        uint16_t hbg = l->pal[hdcol & 15], hfg = l->pal[hdcol >> 4];
        l->kind = 3;
        l->lines = VID_H_HD; l->rep = 1;
        for (int b = 0; b < 256; b++)
            for (int i = 0; i < 8; i++)
                l->px[b][i] = (b & (0x80 >> i)) ? hfg : hbg;
    } else if (!(p68 & 0x80)) {
        /* 320x200 2 bpp: MSB pair left, each pixel doubled. */
        uint16_t c[4];
        c[0] = bg;
        if (p68 & 0x20) { c[1] = l->pal[11]; c[2] = l->pal[13]; c[3] = l->pal[15]; }
        else            { c[1] = l->pal[2];  c[2] = l->pal[4];  c[3] = l->pal[6];  }
        l->kind = 0;
        for (int b = 0; b < 256; b++)
            for (int k = 0; k < 4; k++) {
                uint16_t v = c[(b >> (6 - 2 * k)) & 3];
                l->px[b][2 * k] = v;
                l->px[b][2 * k + 1] = v;
            }
    } else if (p6a & 0x80) {
        /* 640x200 1 bpp, fg white. */
        uint16_t fg = l->pal[15];
        l->kind = 1;
        for (int b = 0; b < 256; b++)
            for (int i = 0; i < 8; i++)
                l->px[b][i] = (b & (0x80 >> i)) ? fg : bg;
    } else {
        /* Poisk text: pixel 0 = bg, pixels 1-7 = bits 6..0, bit7 = fg select
         * (MAME guess: 10/11 for bit7 = 1, else 15; resolved.md R9 T). */
        uint16_t fhi = l->pal[(p68 & 0x20) ? 10 : 11];
        uint16_t flo = l->pal[15];
        l->kind = 2;
        for (int b = 0; b < 256; b++) {
            uint16_t fg = (b & 0x80) ? fhi : flo;
            l->px[b][0] = bg;
            for (int i = 1; i < 8; i++)
                l->px[b][i] = (b & (0x80 >> i)) ? fg : bg;
        }
    }
}

P_INLINE const uint8_t *line_ptr(const uint8_t *vram32k, uint8_t p68, int y)
{
    return vram32k + ((p68 & 0x40u) << 8)          /* bank: 0x4000 */
                   + ((unsigned)(y & 1) << 13)
                   + (unsigned)(y >> 1) * 80u;
}

P_HOT void video_render_line(const VideoLut *l, const uint8_t *vram32k, uint8_t p68, int y, uint16_t *out)
{
    const uint8_t *s = P_UNLIKELY(l->kind == 3) ? vram32k + (unsigned)y * 80u   /* HD: linear */
                                                : line_ptr(vram32k, p68, y);
    for (int i = 0; i < 80; i++) {
        memcpy(out, l->px[s[i]], 16);
        out += 8;
    }
}

P_HOT void video_render_column(const VideoLut *l, const uint8_t *vram32k, uint8_t p68,
                               int x, int y0, int n, int rep, uint16_t *out)
{
    /* Clamp to the source lines of the LUT's kind, so a caller that pairs
     * this LUT with a stale n (the ESP ISR can see a LUT that is being
     * rebuilt) never reads past the 32 KB VRAM: n <= 400 - y0 in HD,
     * n <= 200 - y0 in the Poisk modes (bank 1 + odd line 199 = 7FFFh). */
    if (P_UNLIKELY(l->kind == 3)) {             /* HD: linear lines, 80 bytes apart */
        if (n > VID_H_HD - y0) n = VID_H_HD - y0;
        const uint16_t *hpx = &l->px[0][x & 7];
        const uint8_t *p = vram32k + (unsigned)y0 * 80u + (x >> 3);
        if (P_LIKELY(rep == 1)) {
            for (int i = 0; i < n; i++, p += 80) *out++ = hpx[(unsigned)*p << 3];
        } else {
            for (int i = 0; i < n; i++, p += 80) {
                uint16_t v = hpx[(unsigned)*p << 3];
                for (int r = 0; r < rep; r++) *out++ = v;
            }
        }
        return;
    }
    if (n > VID_H - y0) n = VID_H - y0;
    const uint8_t *base = vram32k + ((p68 & 0x40u) << 8) + (x >> 3);
    const uint16_t *px = &l->px[0][x & 7];          /* stride 8 per byte value */
    /* even/odd line pointers advance by 80 every two lines */
    const uint8_t *pe = base + (unsigned)(y0 >> 1) * 80u + ((unsigned)(y0 & 1) << 13);
    const uint8_t *po = (y0 & 1) ? pe - 0x2000 + 80 : pe + 0x2000;
    const uint8_t *cur = pe, *nxt = po;
    if (P_LIKELY(rep == 2)) {
        for (int i = 0; i < n; i++) {
            uint16_t v = px[(unsigned)*cur << 3];
            out[0] = v; out[1] = v; out += 2;
            const uint8_t *t = cur + 80; cur = nxt; nxt = t;
        }
    } else if (rep == 1) {
        for (int i = 0; i < n; i++) {
            *out++ = px[(unsigned)*cur << 3];
            const uint8_t *t = cur + 80; cur = nxt; nxt = t;
        }
    } else {
        for (int i = 0; i < n; i++) {
            uint16_t v = px[(unsigned)*cur << 3];
            for (int r = 0; r < rep; r++) *out++ = v;
            const uint8_t *t = cur + 80; cur = nxt; nxt = t;
        }
    }
}
