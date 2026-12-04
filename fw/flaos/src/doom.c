/* Doom on the whole screen. The engine is a process of its own (doom/main.c), so it cannot break flaOS.
   On the device Doom will be a separate firmware, like DOS, so this file is not built for it. */
#include "doom.h"
#include "board.h"
#include "sys.h"
#include "ui.h"
#include "../doom/link.h"
#include <fcntl.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#ifdef FLA_SDL
#include <SDL.h>
#define HINT 0                          /* the game has the mouse, there is no pointer to click with */
#define GRAB(on) SDL_SetRelativeMouseMode(on)
#else
#define HINT LV_KEY_ESC
#define GRAB(on) (void)0
#endif

#define HELP_MS 7000
#define HELP_H  34

enum { RIGHT = 0xAE, LEFT = 0xAC, UP = 0xAD, DOWN = 0xAF, CTRL = 0x9D, SHIFT = 0xB6, ALT = 0xB8, BACKSPACE = 127, F1 = 0xBB, F11 = 0xD7 };

static doom_link_t *io;
static pid_t pid;
static lv_obj_t *view;
static lv_timer_t *timer;
static uint32_t shown, opened;
static int waits;                       /* io->wait on the screen */
static bool help;
static char error[256];

static void send(int key, bool up)
{
    if(!io || io->key_in - io->key_out >= (key & 0x4000 ? DOOM_KEYS / 2 : DOOM_KEYS)) return;   /* the mouse leaves room for the keys */
    io->key[io->key_in % DOOM_KEYS] = key | (up ? 0x8000 : 0);
    io->key_in++;
}

static void games(void) { sys_open(sys_find("games")); }

static void run(lv_timer_t *t)
{
    int status;
    if(*error) return;
    if(waitpid(pid, &status, WNOHANG) == pid) {
        pid = 0;
        if(WIFEXITED(status) && !WEXITSTATUS(status)) games();          /* Quit Game in the menu */
        else {
            bool net = WIFEXITED(status) && WEXITSTATUS(status) == 2;
            snprintf(error, sizeof error, "%s%.180s", net ? "" : "Doom остановился. ", WIFEXITED(status) ? io->message : "");
            GRAB(false);
            lv_obj_invalidate(view);
        }
        return;
    }
#ifndef FLA_SDL
    static const uint8_t pad[8] = {CTRL, ' ', '\t', 13, UP, DOWN, LEFT, RIGHT};
    static int was;
    int now = board_pad(0);
    for(int i = 0; i < 8; i++) if((was ^ now) >> i & 1) send(pad[i], was >> i & 1);
    was = now;
#endif
    while(io->sound_out != io->sound_in) {
        uint32_t from = io->sound_out % DOOM_SOUND, n = LV_MIN(io->sound_in - io->sound_out, DOOM_SOUND - from);
        board_sound(io->sound + from, n);
        io->sound_out += n;
    }
    if(help && lv_tick_elaps(opened) > HELP_MS) help = false;
    if(io->frame == shown && io->wait == waits) return;
    waits = io->wait;
    shown = io->frame;
    lv_obj_invalidate(view);
}

static void draw(lv_event_t *e)
{
    static lv_image_dsc_t image = {
        .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = DOOM_W, .h = DOOM_H, .stride = DOOM_W * 2},
        .data_size = DOOM_W * DOOM_H * 2,
    };
    lv_layer_t *l = lv_event_get_layer(e);
    if(*error || !shown) {
        ui_rect(l, 0, 0, SCREEN_W, SCREEN_H, C_BACK);
        ui_text(l, &font_mid, 16, 16, LV_TEXT_ALIGN_LEFT, C_TEXT, *error ? error : waits ? "Ищу второго игрока. Ему нужна та же строка в Играх." : "Загружаю Doom");
        ui_hint(l, 16, SCREEN_H - 30, C_DIM, "Esc: к играм", LV_KEY_ESC);
        return;
    }
    image.data = (const uint8_t *)io->picture[io->frame & 1];
    lv_draw_image_dsc_t d;
    lv_draw_image_dsc_init(&d);
    d.src = &image;
    lv_draw_image(l, &d, &(lv_area_t){0, 0, DOOM_W - 1, DOOM_H - 1});
    if(waits) ui_text(l, &font_mid, SCREEN_W / 2, 60, LV_TEXT_ALIGN_CENTER, C_AMBER, "Жду второго игрока");
    if(!help) return;
    ui_rect(l, 0, 0, SCREEN_W, HELP_H, C_BAR);
    ui_text(l, &font_ui, 12, 5, LV_TEXT_ALIGN_LEFT, C_TEXT, "WASD, мышь: огонь и двери, 1-7: оружие, Tab: карта, Esc: меню");
    ui_hint(l, SCREEN_W - 106, 5, C_AMBER, "F12: выход", HINT);
}

static void key(lv_event_t *e)
{
    uint32_t k = lv_event_get_key(e);
    lv_event_stop_processing(e);
    if(k == LV_KEY_ESC && (*error || !shown || lv_indev_get_type(lv_indev_active()) == LV_INDEV_TYPE_POINTER)) games();
#ifndef FLA_SDL
    else {
        static const uint8_t arrows[] = {UP, DOWN, RIGHT, LEFT};
        k = k == LV_KEY_ENTER ? 13 : k >= LV_KEY_UP && k <= LV_KEY_LEFT ? arrows[k - LV_KEY_UP] : k;
        send(k, false);
        send(k, true);
    }
#endif
}

#ifdef FLA_SDL
/* The game needs to know when a key goes down and up. The letters do not depend on the layout. */
static int sdl_event(void *data, SDL_Event *e)
{
    static const struct { int scan, key; } keys[] = {
        {SDL_SCANCODE_UP, UP}, {SDL_SCANCODE_DOWN, DOWN}, {SDL_SCANCODE_LEFT, LEFT}, {SDL_SCANCODE_RIGHT, RIGHT}, {SDL_SCANCODE_RETURN, 13},
        {SDL_SCANCODE_KP_ENTER, 13}, {SDL_SCANCODE_ESCAPE, 27}, {SDL_SCANCODE_TAB, 9}, {SDL_SCANCODE_SPACE, ' '}, {SDL_SCANCODE_BACKSPACE, BACKSPACE},
        {SDL_SCANCODE_LCTRL, CTRL}, {SDL_SCANCODE_RCTRL, CTRL}, {SDL_SCANCODE_LSHIFT, SHIFT}, {SDL_SCANCODE_RSHIFT, SHIFT}, {SDL_SCANCODE_LALT, ALT},
        {SDL_SCANCODE_RALT, ALT}, {SDL_SCANCODE_COMMA, ','}, {SDL_SCANCODE_PERIOD, '.'}, {SDL_SCANCODE_MINUS, '-'}, {SDL_SCANCODE_EQUALS, '='},
        {SDL_SCANCODE_SLASH, '/'}, {SDL_SCANCODE_F11, F11}, {SDL_SCANCODE_0, '0'},
    };
    static bool down[SDL_NUM_SCANCODES];
    if(e->type == SDL_WINDOWEVENT && e->window.event == SDL_WINDOWEVENT_FOCUS_LOST) {   /* macOS does not tell that they went up */
        for(int i = 0; i < SDL_NUM_SCANCODES; i++) if(down[i]) {
            SDL_Event up = {.type = SDL_KEYUP};
            up.key.keysym.scancode = i;
            sdl_event(NULL, &up);
        }
        return 0;
    }
    if(e->type == SDL_MOUSEMOTION) {
        if(e->motion.xrel) send(MOUSE_X | (LV_CLAMP(-2047, e->motion.xrel, 2047) & 0xFFF), false);
        if(e->motion.yrel) send(MOUSE_Y | (LV_CLAMP(-2047, e->motion.yrel, 2047) & 0xFFF), false);
    }
    if(e->type == SDL_MOUSEBUTTONDOWN || e->type == SDL_MOUSEBUTTONUP)
        if(e->button.button != SDL_BUTTON_MIDDLE) send(e->button.button == SDL_BUTTON_LEFT ? MOUSE_LEFT : MOUSE_RIGHT, e->type == SDL_MOUSEBUTTONUP);
    if((e->type != SDL_KEYDOWN && e->type != SDL_KEYUP) || e->key.repeat) return 0;
    int s = e->key.keysym.scancode, k = 0;
    bool up = e->type == SDL_KEYUP;
    if(s == SDL_SCANCODE_F12 && up) games();
    if(s >= SDL_SCANCODE_A && s <= SDL_SCANCODE_Z) k = 'a' + s - SDL_SCANCODE_A;
    if(s >= SDL_SCANCODE_1 && s <= SDL_SCANCODE_9) k = '1' + s - SDL_SCANCODE_1;
    if(s >= SDL_SCANCODE_F1 && s <= SDL_SCANCODE_F10) k = F1 + s - SDL_SCANCODE_F1;
    for(size_t i = 0; i < sizeof keys / sizeof *keys; i++) if(keys[i].scan == s) k = keys[i].key;
    if(!k || (up && !down[s])) return 0;        /* the Enter that started the game goes up here */
    down[s] = !up;
    send(k, up);
    return 0;
}
#endif

static void open_(lv_obj_t *body)
{
    sys_full(true);
    view = sys_canvas(body, draw, key, NULL);
    shown = waits = 0;
    help = true;
    opened = lv_tick_get();
    timer = lv_timer_create(run, 5, NULL);
#ifdef FLA_SDL
    SDL_AddEventWatch(sdl_event, NULL);
    GRAB(true);
#endif
}

static void close_(void)
{
#ifdef FLA_SDL
    SDL_DelEventWatch(sdl_event, NULL);
    GRAB(false);
#endif
    sys_full(false);
    lv_timer_delete(timer);
    io->quit = 1;                       /* it saves its settings and ends */
    for(int i = 0; pid && i < 100 && !waitpid(pid, NULL, WNOHANG); i++) {
        usleep(5000);
        if(i < 99) continue;
        kill(pid, SIGKILL);
        waitpid(pid, NULL, 0);
    }
    pid = 0;
    munmap(io, sizeof *io);
    io = NULL;
}

static const app_t app = {"doom", "Doom", open_, close_};

const char *doom_load(const char *dir, const char *name, int two)
{
    extern char **environ;
    char path[640], mark[4] = "", tmp[] = "/tmp/flaos-doom-XXXXXX", program[] = "build/doom";
    snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "rb");
    if(f) {
        fread(mark, 1, 4, f);
        fclose(f);
    }
    if(memcmp(mark, "IWAD", 4)) return memcmp(mark, "PWAD", 4) ? "Это не игра Doom" : "Это дополнение, а не вся игра";
    int file = mkstemp(tmp);            /* the memory for both */
    if(file < 0) return "Не хватает памяти";
    unlink(tmp);
    io = ftruncate(file, sizeof *io) ? MAP_FAILED : mmap(NULL, sizeof *io, PROT_READ | PROT_WRITE, MAP_SHARED, file, 0);
    posix_spawn_file_actions_t a;
    posix_spawn_file_actions_init(&a);
    posix_spawn_file_actions_adddup2(&a, file, 3);
    char mode[] = {'0' + two, 0}, *args[] = {program, (char *)dir, (char *)name, mode, NULL};
    int bad = io == MAP_FAILED || posix_spawn(&pid, program, &a, NULL, args, environ);
    posix_spawn_file_actions_destroy(&a);
    close(file);
    if(bad) {
        if(io != MAP_FAILED) munmap(io, sizeof *io);
        io = NULL;
        pid = 0;
        return "Doom не запустился";
    }
    *error = 0;
    sys_open(&app);
    return NULL;
}
