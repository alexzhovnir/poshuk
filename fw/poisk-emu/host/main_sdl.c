/* Poisk-1 emulator: SDL2 front end.
 * 640x400 window (lines doubled) x scale, 62.78 Hz pacing, keyboard via the
 * ROM-derived keymap, square-wave speaker. F11 = turbo, F12 = screenshot. */
#include <stdlib.h>
#include <string.h>
#include <SDL.h>
#include "hostcommon.h"

#define AUDIO_RATE 44100

/* SDL scancode -> PC set-1 code (0xE0xx = extended). */
static uint16_t sdl_to_set1(SDL_Scancode s)
{
    if (s >= SDL_SCANCODE_A && s <= SDL_SCANCODE_Z) {
        static const uint8_t az[26] = { 0x1E,0x30,0x2E,0x20,0x12,0x21,0x22,0x23,0x17,0x24,0x25,0x26,0x32,
                                        0x31,0x18,0x19,0x10,0x13,0x1F,0x14,0x16,0x2F,0x11,0x2D,0x15,0x2C };
        return az[s - SDL_SCANCODE_A];
    }
    if (s >= SDL_SCANCODE_1 && s <= SDL_SCANCODE_0) return (uint16_t)(0x02 + (s - SDL_SCANCODE_1));
    if (s >= SDL_SCANCODE_F1 && s <= SDL_SCANCODE_F10) return (uint16_t)(0x3B + (s - SDL_SCANCODE_F1));
    switch (s) {
    case SDL_SCANCODE_RETURN: return 0x1C;      case SDL_SCANCODE_ESCAPE: return 0x01;
    case SDL_SCANCODE_BACKSPACE: return 0x0E;   case SDL_SCANCODE_TAB: return 0x0F;
    case SDL_SCANCODE_SPACE: return 0x39;       case SDL_SCANCODE_MINUS: return 0x0C;
    case SDL_SCANCODE_EQUALS: return 0x0D;      case SDL_SCANCODE_LEFTBRACKET: return 0x1A;
    case SDL_SCANCODE_RIGHTBRACKET: return 0x1B; case SDL_SCANCODE_BACKSLASH: return 0x2B;
    case SDL_SCANCODE_SEMICOLON: return 0x27;   case SDL_SCANCODE_APOSTROPHE: return 0x28;
    case SDL_SCANCODE_GRAVE: return 0x29;       case SDL_SCANCODE_COMMA: return 0x33;
    case SDL_SCANCODE_PERIOD: return 0x34;      case SDL_SCANCODE_SLASH: return 0x35;
    case SDL_SCANCODE_CAPSLOCK: return 0x3A;    case SDL_SCANCODE_LSHIFT: return 0x2A;
    case SDL_SCANCODE_RSHIFT: return 0x36;      case SDL_SCANCODE_LCTRL: return 0x1D;
    case SDL_SCANCODE_RCTRL: return 0xE01D;     case SDL_SCANCODE_LALT: return 0x38;
    case SDL_SCANCODE_RALT: return 0xE038;      case SDL_SCANCODE_LGUI: return 0xE05B;
    case SDL_SCANCODE_RGUI: return 0xE05C;      case SDL_SCANCODE_NUMLOCKCLEAR: return 0x45;
    case SDL_SCANCODE_SCROLLLOCK: return 0x46;  case SDL_SCANCODE_KP_MULTIPLY: return 0x37;
    case SDL_SCANCODE_KP_MINUS: return 0x4A;    case SDL_SCANCODE_KP_PLUS: return 0x4E;
    case SDL_SCANCODE_KP_PERIOD: return 0x53;   case SDL_SCANCODE_KP_ENTER: return 0xE01C;
    case SDL_SCANCODE_KP_DIVIDE: return 0xE035;
    case SDL_SCANCODE_KP_7: return 0x47; case SDL_SCANCODE_KP_8: return 0x48; case SDL_SCANCODE_KP_9: return 0x49;
    case SDL_SCANCODE_KP_4: return 0x4B; case SDL_SCANCODE_KP_5: return 0x4C; case SDL_SCANCODE_KP_6: return 0x4D;
    case SDL_SCANCODE_KP_1: return 0x4F; case SDL_SCANCODE_KP_2: return 0x50; case SDL_SCANCODE_KP_3: return 0x51;
    case SDL_SCANCODE_KP_0: return 0x52;
    case SDL_SCANCODE_UP: return 0xE048;    case SDL_SCANCODE_DOWN: return 0xE050;
    case SDL_SCANCODE_LEFT: return 0xE04B;  case SDL_SCANCODE_RIGHT: return 0xE04D;
    case SDL_SCANCODE_HOME: return 0xE047;  case SDL_SCANCODE_END: return 0xE04F;
    case SDL_SCANCODE_PAGEUP: return 0xE049; case SDL_SCANCODE_PAGEDOWN: return 0xE051;
    case SDL_SCANCODE_INSERT: return 0xE052; case SDL_SCANCODE_DELETE: return 0xE053;
    default: return 0;
    }
}

/* Speaker -> samples for the clock span [c0, c1). */
typedef struct Audio {
    SDL_AudioDeviceID dev;
    uint32_t rd;              /* speaker ring read index */
    int level;
    double frac;              /* sample position carry */
    int16_t buf[4096];
} Audio;

static void audio_frame(Audio *a, Machine *m, uint64_t c0, uint64_t c1, int enabled)
{
    SpkEvent ev[512];
    uint32_t n = 0;
    double spc = (double)POISK_CPU_HZ / AUDIO_RATE;   /* clocks per sample */
    a->rd = machine_spk_events(m, a->rd, ev, 512, &n);
    if (!a->dev) return;
    if (!enabled || SDL_GetQueuedAudioSize(a->dev) > AUDIO_RATE / 4 * sizeof(int16_t)) {
        if (n) a->level = ev[n - 1].level;
        return;
    }
    uint32_t e = 0;
    int ns = 0;
    double t = (double)c0 + a->frac;
    while (t < (double)c1 && ns < 4096) {
        while (e < n && (double)ev[e].clock <= t) a->level = ev[e++].level;
        a->buf[ns++] = a->level ? 6000 : -6000;
        t += spc;
    }
    while (e < n) a->level = ev[e++].level;
    a->frac = t - (double)c1;
    if (a->frac < 0) a->frac = 0;
    SDL_QueueAudio(a->dev, a->buf, (Uint32)(ns * sizeof(int16_t)));
}

static void save_bmp(const uint16_t *fb)
{
    static int n;
    char name[64];
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, VID_W, VID_OUT_H, 16, SDL_PIXELFORMAT_RGB565);
    if (!s) return;
    for (int y = 0; y < VID_OUT_H; y++)
        memcpy((uint8_t *)s->pixels + y * s->pitch, fb + y * VID_W, VID_W * 2);
    snprintf(name, sizeof name, "poisk-%04d.bmp", n++);
    if (SDL_SaveBMP(s, name) == 0) fprintf(stderr, "saved %s\n", name);
    SDL_FreeSurface(s);
}

int main(int argc, char **argv)
{
    HostOpts o;
    host_opts_default(&o);
    int scale = 2;
    for (int i = 1; i < argc;) {
        int r = host_parse_opt(&o, argc, argv, &i);
        if (r < 0) return 2;
        if (r > 0) continue;
        if (!strcmp(argv[i], "--scale") && i + 1 < argc) { scale = atoi(argv[i + 1]); i += 2; }
        else {
            fprintf(stderr, "usage: %s [options]\n%s  --scale N       window scale 1..3 (default 2)\n",
                    argv[0], host_usage());
            return 2;
        }
    }
    if (scale < 1) scale = 1;
    if (scale > 3) scale = 3;

    static Host h;
    if (host_init(&h, &o)) return 1;

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_TIMER) != 0) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    SDL_Window *win = SDL_CreateWindow("Poisk-1", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                       VID_W * scale, VID_OUT_H * scale, 0);
    SDL_Renderer *ren = win ? SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED) : NULL;
    if (!ren) ren = win ? SDL_CreateRenderer(win, -1, 0) : NULL;
    SDL_Texture *tex = ren ? SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING,
                                               VID_W, VID_OUT_H) : NULL;
    if (!tex) { fprintf(stderr, "SDL video: %s\n", SDL_GetError()); return 1; }

    Audio au;
    memset(&au, 0, sizeof au);
    SDL_AudioSpec want, have;
    SDL_zero(want);
    want.freq = AUDIO_RATE; want.format = AUDIO_S16SYS; want.channels = 1; want.samples = 1024;
    au.dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (au.dev) SDL_PauseAudioDevice(au.dev, 0);
    else fprintf(stderr, "no audio: %s\n", SDL_GetError());

    static VideoLut lut;
    static uint16_t fb[VID_W * VID_OUT_H];
    int turbo = 0, quit = 0;
    double freq = (double)SDL_GetPerformanceFrequency();
    double frame_s = (double)POISK_CLK_PER_FRAME / POISK_CPU_HZ;
    uint64_t next = SDL_GetPerformanceCounter();
    uint64_t t_title = next, c_title = machine_clock(h.m);

    while (!quit) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_QUIT) quit = 1;
            else if (ev.type == SDL_KEYDOWN || ev.type == SDL_KEYUP) {
                int down = ev.type == SDL_KEYDOWN;
                SDL_Scancode sc = ev.key.keysym.scancode;
                if (sc == SDL_SCANCODE_F11) { if (down && !ev.key.repeat) turbo = !turbo; continue; }
                if (sc == SDL_SCANCODE_F12) { if (down && !ev.key.repeat) save_bmp(fb); continue; }
                if (ev.key.repeat) continue;
                uint16_t k = sdl_to_set1(sc);
                if (k) host_key(&h, k, down);
            } else if (ev.type == SDL_WINDOWEVENT && ev.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
                host_keys_release(&h);
            }
        }

        uint64_t c0 = machine_clock(h.m);
        host_run_frame(&h);
        audio_frame(&au, h.m, c0, machine_clock(h.m), !turbo);

        host_render(&h, &lut, fb);
        SDL_UpdateTexture(tex, NULL, fb, VID_W * 2);
        SDL_RenderClear(ren);
        SDL_RenderCopy(ren, tex, NULL, NULL);
        SDL_RenderPresent(ren);

        uint64_t now = SDL_GetPerformanceCounter();
        if ((now - t_title) / freq >= 1.0) {
            double mhz = (machine_clock(h.m) - c_title) / ((now - t_title) / freq) / 1e6;
            char title[96];
            snprintf(title, sizeof title, "Poisk-1  %.2f MHz%s", mhz, turbo ? "  [turbo]" : "");
            SDL_SetWindowTitle(win, title);
            t_title = now; c_title = machine_clock(h.m);
        }
        if (turbo || o.speed <= 0) { next = now; continue; }
        next += (uint64_t)(frame_s * 100.0 / o.speed * freq);
        if (next > now) {
            double wait_ms = (next - now) * 1000.0 / freq;
            if (wait_ms > 2) SDL_Delay((Uint32)(wait_ms - 1));
            while (SDL_GetPerformanceCounter() < next) { }
        } else if ((now - next) / freq > 0.25) {
            next = now;                    /* fell behind: resync */
        }
    }

    if (au.dev) SDL_CloseAudioDevice(au.dev);
    SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    host_free(&h);
    return 0;
}
