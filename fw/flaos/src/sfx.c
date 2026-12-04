#include "sfx.h"
#include "board.h"
#include "lvgl.h"
#include <string.h>

#define VOICES 16
#define CHUNK  240

static struct { int wait, left, all, volume; float freq, slide, phase; } voices[VOICES]; /* in samples */
static uint32_t last, noise = 1;

void sfx(int delay, int freq, int slide, int ms, int volume)
{
    int v = 0;
    for(int i = 1; i < VOICES; i++)     /* a free one, or the one that ends first */
        if(voices[i].wait + voices[i].left < voices[v].wait + voices[v].left) v = i;
    int n = ms * (BOARD_RATE / 1000);
    memset(&voices[v], 0, sizeof *voices);
    voices[v].wait = delay * (BOARD_RATE / 1000);
    voices[v].left = voices[v].all = n;
    voices[v].volume = volume;
    voices[v].freq = freq;
    voices[v].slide = slide;
}

void sfx_stop(void)
{
    memset(voices, 0, sizeof voices);
}

void sfx_run(void)
{
    int16_t out[CHUNK];
    uint32_t ms = lv_tick_elaps(last);
    last = lv_tick_get();
    if(ms > 150) ms = 60;               /* the first call: some sound ahead hides the gaps */
    for(int n = ms * (BOARD_RATE / 1000); n > 0; n -= CHUNK) {
        int len = LV_MIN(n, CHUNK);
        memset(out, 0, sizeof out);
        for(int v = 0; v < VOICES; v++)
            for(int i = 0; i < len; i++) {
                if(voices[v].wait) {
                    voices[v].wait--;
                    continue;
                }
                if(!voices[v].left) break;
                float *p = &voices[v].phase;
                int sign;
                if(voices[v].freq > 0) {
                    *p += voices[v].freq / BOARD_RATE;
                    *p -= (int)*p;
                    sign = *p < 0.5f ? 1 : -1;
                    voices[v].freq = LV_MAX(voices[v].freq + voices[v].slide / BOARD_RATE, 20);
                } else {
                    if(voices[v].left % 3 == 0) noise = noise >> 1 ^ (-(noise & 1) & 0xB400);
                    sign = noise & 1 ? 1 : -1;
                }
                out[i] += sign * (int)((int64_t)voices[v].volume * voices[v].left / voices[v].all); /* fades out */
                voices[v].left--;
            }
        board_sound(out, len);
    }
}
