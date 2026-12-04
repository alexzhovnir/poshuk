/* Host benchmark: cost of video_render_column per 480-px panel row
 * (one logical column: 200 Poisk lines doubled = 400 px, or 400 HD lines
 * shown once, plus 80 px of border/status written by the caller). Build and run:
 *   cc -O2 -std=c99 -I../../core bench_column.c ../../core/video.c -o /tmp/bench && /tmp/bench
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "video.h"

static double now_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1e9 + ts.tv_nsec;
}

int main(void)
{
    static uint8_t vram[32768];
    static VideoLut lut;
    static uint16_t row[480];
    for (int i = 0; i < 32768; i++) vram[i] = (uint8_t)(i * 37 + (i >> 7));
    /* 68h, 6Ah, XV (E8h), E9h */
    const uint8_t modes[4][4] = { {0x00, 0x00, 0, 0xF0}, {0x80, 0x80, 0, 0xF0},
                                  {0x80, 0x00, 0, 0xF0}, {0x80, 0x80, VID_XV_HD, 0xF0} };
    const char *names[4] = { "320x200x4", "640x200x2", "text", "HD640x400" };
    volatile uint32_t sink = 0;
    for (int md = 0; md < 4; md++) {
        memset(&lut, 0, sizeof lut);
        video_lut_update(&lut, modes[md][0], modes[md][1], modes[md][2], modes[md][3]);
        const int frames = 2000;
        double t0 = now_ns();
        for (int f = 0; f < frames; f++)
            for (int x = 0; x < 640; x++) {
                video_render_column(&lut, vram, modes[md][0], x, 0, lut.lines, lut.rep, row);
                uint16_t bg = lut.px[0][0];
                for (int i = 400; i < 480; i++) row[i] = bg;     /* border / status */
                sink += row[x % 480];
            }
        double ns = (now_ns() - t0) / (frames * 640.0);
        printf("%-10s %.1f ns per 480-px column (%.2f ns/px)\n", names[md], ns, ns / 480.0);
    }
    (void)sink;
    return 0;
}
