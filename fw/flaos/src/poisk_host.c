/* Poisk: the DOS computer, inside the flaOS window on a Mac.
   On the device DOS is a separate firmware, so this file is not built for it.
   Both read the same files from the card: poisk/bios.bin, hdc.bin, hdd.img. */
#include "board.h"
#include "sys.h"
#include "ui.h"
#include "hostcommon.h"
#include <string.h>
#include <unistd.h>
#ifdef FLA_SDL
#define main poisk_main                 /* take the key table and the speaker from the emulator's own window */
#include "../../poisk-emu/host/main_sdl.c"
#undef main
static Audio audio;
#endif

#define LEFT ((SCREEN_W - VID_W) / 2)

static Host host;
static VideoLut colors;
static uint16_t picture[VID_W * VID_OUT_H];
static lv_obj_t *view;
static lv_timer_t *timer;
static double ahead;                    /* emulated time minus real time, ms */
static uint32_t last;
static const char *error;

static void run(lv_timer_t *t)
{
    ahead = LV_MAX(ahead - lv_tick_elaps(last), -100); /* too slow: do not try to catch up */
    last = lv_tick_get();
    if(ahead >= 0) return;
    while(ahead < 0) {
        uint64_t from = machine_clock(host.m);
        host_run_frame(&host);
#ifdef FLA_SDL
        audio_frame(&audio, host.m, from, machine_clock(host.m), 1);
#else
        (void)from;
#endif
        ahead += 1000.0 * POISK_CLK_PER_FRAME / POISK_CPU_HZ;
    }
    host_render(&host, &colors, picture);
    lv_obj_invalidate(view);
}

static void draw(lv_event_t *e)
{
    lv_layer_t *l = lv_event_get_layer(e);
    if(error) {
        ui_text(l, &font_mid, 16, BAR_H + 16, LV_TEXT_ALIGN_LEFT, C_TEXT, error);
        ui_hint(l, 16, ui_foot(l, C_DIM, ""), C_DIM, "Esc: до меню", LV_KEY_ESC);
        return;
    }
    static const lv_image_dsc_t image = {
        .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = VID_W, .h = VID_OUT_H, .stride = VID_W * 2},
        .data_size = sizeof picture, .data = (const uint8_t *)picture,
    };
    ui_rect(l, 0, BAR_H, SCREEN_W, SCREEN_H - BAR_H, lv_color_black());
    lv_draw_image_dsc_t d;
    lv_draw_image_dsc_init(&d);
    d.src = &image;
    lv_draw_image(l, &d, &(lv_area_t){LEFT, BAR_H, LEFT + VID_W - 1, BAR_H + VID_OUT_H - 1});
    ui_hint(l, LEFT, BAR_H + VID_OUT_H + 8, C_DIM, "F12: до меню", LV_KEY_ESC);
}

static void key(lv_event_t *e)
{
    /* Esc from the keyboard belongs to DOS, a click on a hint leaves it */
    if(error || lv_indev_get_type(lv_indev_active()) == LV_INDEV_TYPE_POINTER) return;
    lv_event_stop_processing(e);
#ifndef FLA_SDL
    char s[5] = {0};
    uint32_t k = lv_event_get_key(e);
    memcpy(s, &k, 4);
    host_type(&host, s);
#endif
}

#ifdef FLA_SDL
/* DOS needs to know when a key goes down and up, LVGL tells only about letters */
static int sdl_event(void *data, SDL_Event *e)
{
    if(e->type == SDL_WINDOWEVENT && e->window.event == SDL_WINDOWEVENT_FOCUS_LOST) host_keys_release(&host);
    if((e->type != SDL_KEYDOWN && e->type != SDL_KEYUP) || e->key.repeat) return 0;
    uint16_t k = sdl_to_set1(e->key.keysym.scancode);
    if(k) host_key(&host, k, e->type == SDL_KEYDOWN);
    else if(e->key.keysym.scancode == SDL_SCANCODE_F12 && e->type == SDL_KEYUP) sys_home();
    return 0;
}
#endif

static const char *file(char *path, const char *name)
{
    snprintf(path, 400, "%s/poisk/%s", board_card(), name);
    return access(path, R_OK) ? NULL : path;
}

static const char *start(void)
{
    static char path[6][400];
    HostOpts o;
    if(!board_card()) return "Встав карту пам’яті";
    host_opts_default(&o);
    o.bios = file(path[0], "bios.bin");
    o.cart = file(path[1], "cart.bin");
    o.hdc_rom = file(path[2], "hdc.bin");
    o.hdd = o.hdc_rom ? file(path[3], "hdd.img") : NULL;
    o.fdc_rom = file(path[4], "fdc.bin");
    o.fdd[0] = o.fdc_rom ? file(path[5], "fdd0.img") : NULL;
    if(!o.bios) return "На карті немає файлу poisk/bios.bin";
    if(!host_init(&host, &o)) return NULL;
    host_free(&host);
    return "Пошук не запустився: перевір папку poisk на карті";
}

void poisk_open(lv_obj_t *body)
{
    error = start();
    view = sys_canvas(body, draw, key, NULL);
    if(error) return;
    ahead = 0;
    last = lv_tick_get();
    memset(picture, 0, sizeof picture);
    timer = lv_timer_create(run, 5, NULL);
#ifdef FLA_SDL
    SDL_AudioSpec want = {.freq = AUDIO_RATE, .format = AUDIO_S16SYS, .channels = 1, .samples = 1024};
    audio = (Audio){0};
    SDL_InitSubSystem(SDL_INIT_AUDIO);
    audio.dev = SDL_OpenAudioDevice(NULL, 0, &want, NULL, 0);
    if(audio.dev) SDL_PauseAudioDevice(audio.dev, 0);
    SDL_AddEventWatch(sdl_event, NULL);
#endif
}

void poisk_close(void)
{
    if(error) return;
#ifdef FLA_SDL
    SDL_DelEventWatch(sdl_event, NULL);
    if(audio.dev) SDL_CloseAudioDevice(audio.dev);
#endif
    lv_timer_delete(timer);
    host_free(&host);
}
