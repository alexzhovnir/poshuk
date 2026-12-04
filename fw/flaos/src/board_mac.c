/* flaOS in a window on a Mac. The folder build/card plays the memory card. */
#include "board.h"
#include "lvgl.h"
#include "svc_host.h"
#include "sys.h"
#include <SDL.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

static bool all_keys;

void board_keys(bool all) { all_keys = all; }

/* LVGL mixes up or drops some keys: they turn into letters for a terminal */
static int terminal_key(SDL_Event *e)
{
    const SDL_Keysym k = e->key.keysym;
    bool shift = k.mod & KMOD_SHIFT, ctrl = k.mod & KMOD_CTRL;
    uint32_t to = 0;
    if(k.mod & KMOD_GUI) return 1;
    if(ctrl && k.scancode >= SDL_SCANCODE_A && k.scancode <= SDL_SCANCODE_Z) to = KEY_CTRL(k.scancode - SDL_SCANCODE_A + 1);
    else if(k.scancode >= SDL_SCANCODE_F1 && k.scancode <= SDL_SCANCODE_F12) to = KEY_F(k.scancode - SDL_SCANCODE_F1 + 1);
    else switch(k.scancode) {
        case SDL_SCANCODE_TAB: to = shift ? KEY_BACK_TAB : KEY_CTRL('I'); break;
        case SDL_SCANCODE_INSERT: to = KEY_INSERT; break;
        case SDL_SCANCODE_LEFTBRACKET: to = ctrl ? KEY_CTRL('[') : 0; break;
        case SDL_SCANCODE_BACKSLASH: to = ctrl ? KEY_CTRL('\\') : 0; break;
        case SDL_SCANCODE_RIGHTBRACKET: to = ctrl ? KEY_CTRL(']') : 0; break;
        case SDL_SCANCODE_PAGEUP: to = shift ? KEY_OLDER : 0; break;
        case SDL_SCANCODE_PAGEDOWN: to = shift ? KEY_NEWER : 0; break;
        case SDL_SCANCODE_KP_PLUS: case SDL_SCANCODE_KP_MINUS: return 0; /* the sign comes as text */
        default: break;
    }
    if(to == KEY_F(12) && shift) to = KEY_HANG_UP;
    if(!to) return 1;
    uint32_t window = e->key.windowID;
    e->type = SDL_TEXTINPUT;
    e->text.windowID = window;
    memset(e->text.text, 0, sizeof e->text.text);
    memcpy(e->text.text, &to, 3);
    return 1;
}

/* LVGL must not see a new window size: SDL scales the picture instead. So the full screen of macOS works. */
static int filter(void *data, SDL_Event *e)
{
    if(all_keys && e->type == SDL_KEYDOWN) return terminal_key(e);
    return e->type != SDL_WINDOWEVENT || e->window.event != SDL_WINDOWEVENT_RESIZED;
}

/* The black bars of the full screen are outside of the picture, and LVGL complains about every point there */
static int inside(void *data, SDL_Event *e)
{
    if(e->type == SDL_MOUSEMOTION) {
        e->motion.x = LV_CLAMP(0, e->motion.x, SCREEN_W - 1);
        e->motion.y = LV_CLAMP(0, e->motion.y, SCREEN_H - 1);
    }
    if(e->type == SDL_MOUSEBUTTONDOWN || e->type == SDL_MOUSEBUTTONUP) {
        e->button.x = LV_CLAMP(0, e->button.x, SCREEN_W - 1);
        e->button.y = LV_CLAMP(0, e->button.y, SCREEN_H - 1);
    }
    return 0;
}

void board_init(void)
{
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");
    lv_display_t *d = lv_sdl_window_create(SCREEN_W, SCREEN_H);
    lv_sdl_window_set_title(d, "flaOS");
    SDL_SetEventFilter(filter, NULL);
    SDL_AddEventWatch(inside, NULL);    /* after the one of the renderer, which scales the point */
    SDL_RenderSetLogicalSize(lv_sdl_window_get_renderer(d), SCREEN_W, SCREEN_H);
    lv_sdl_window_set_resizeable(d, true);
    lv_sdl_keyboard_create();
    lv_sdl_mouse_create();
}

bool board_run(void)
{
    uint32_t ms = lv_timer_handler();
    usleep(LV_CLAMP(1, ms, 10) * 1000);
    return true;
}

void board_status(board_status_t *s)
{
    *s = (board_status_t){.battery = -1};
}

const char *board_card(void)
{
    static const char *dirs[] = {"build/card", "build/card/apps", "build/card/games", "build/card/notes", "build/card/nes", "build/card/doom"};
    for(int i = 0; i < 6; i++) mkdir(dirs[i], 0755);
    return dirs[0];
}

bool board_space(uint64_t *free, uint64_t *all)
{
    struct statvfs s;
    if(statvfs(board_card(), &s)) return false;
    *free = (uint64_t)s.f_bavail * s.f_frsize;
    *all = (uint64_t)s.f_blocks * s.f_frsize;
    return true;
}

const struct SvcBackend *board_net(void)
{
    static SvcHost *h;
    if(!h) h = svc_host_create(1, 0);
    return h ? svc_host_backend(h) : NULL;
}

void board_bright(int percent)
{
    static lv_obj_t *shade;             /* a window has no backlight */
    if(!shade) {
        shade = lv_obj_create(lv_layer_sys());
        lv_obj_remove_style_all(shade);
        lv_obj_set_size(shade, SCREEN_W, SCREEN_H);
        lv_obj_set_style_bg_color(shade, lv_color_black(), 0);
        lv_obj_set_clickable(shade, false);
    }
    lv_obj_set_style_bg_opa(shade, percent ? (100 - percent) * 2 : LV_OPA_COVER, 0);
}

int board_pad(int player)
{
    static const uint8_t keys[2][8] = {
        {SDL_SCANCODE_X, SDL_SCANCODE_Z, SDL_SCANCODE_SPACE, SDL_SCANCODE_RETURN, SDL_SCANCODE_UP, SDL_SCANCODE_DOWN, SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT},
        {SDL_SCANCODE_F, SDL_SCANCODE_G, SDL_SCANCODE_R, SDL_SCANCODE_T, SDL_SCANCODE_W, SDL_SCANCODE_S, SDL_SCANCODE_A, SDL_SCANCODE_D},
    };
    const Uint8 *down = SDL_GetKeyboardState(NULL);
    int pad = !player && down[SDL_SCANCODE_RSHIFT] ? PAD_A : 0;
    for(int i = 0; i < 8; i++) pad |= down[keys[player][i]] << i;
    return pad;
}

void board_sound(const int16_t *samples, int count)
{
    static SDL_AudioDeviceID dev;
    if(!dev) {
        SDL_AudioSpec want = {.freq = BOARD_RATE, .format = AUDIO_S16SYS, .channels = 1, .samples = 512};
        SDL_InitSubSystem(SDL_INIT_AUDIO);
        dev = SDL_OpenAudioDevice(NULL, 0, &want, NULL, 0);
        if(!dev) return;
        SDL_PauseAudioDevice(dev, 0);
    }
    if(SDL_GetQueuedAudioSize(dev) < BOARD_RATE / 5) SDL_QueueAudio(dev, samples, count * 2); /* never more than 0.1 s late */
}

void board_beep(void)
{
    write(STDOUT_FILENO, "\a", 1); /* the terminal beeps */
}
