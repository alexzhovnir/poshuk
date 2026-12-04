#pragma once
/* The system: application list, switching, status bar. */
#include "lvgl.h"

#define FLA_VERSION "0.1"

/* LVGL keeps its NEXT and PREV keys for moving the focus, so paging has own codes */
#define KEY_PGUP 14
#define KEY_PGDN 15
/* Keys of a terminal, only after board_keys(true): a letter from the private part of Unicode */
#define KEY_RAW(n)       (0xEEu | (0x80u | (n) >> 6) << 8 | (0x80u | ((n) & 63)) << 16)
#define KEY_CTRL(c)      KEY_RAW((c) & 31u)
#define KEY_IS_CTRL(k)   (((k) & 0xFFE0FFFFu) == 0x80EEu + 0x800000u)
#define KEY_CTRL_CODE(k) ((k) >> 16 & 31)
#define KEY_F(n)         KEY_RAW(128u + (n))
#define KEY_INSERT       KEY_RAW(141u)
#define KEY_BACK_TAB     KEY_RAW(142u)
#define KEY_OLDER        KEY_RAW(143u)  /* Shift+PgUp */
#define KEY_NEWER        KEY_RAW(144u)
#define KEY_HANG_UP      KEY_RAW(145u)  /* Shift+F12 */

typedef struct {
    const char *id;                     /* latin, used by the command line */
    const char *name;
    void (*open)(lv_obj_t *body);       /* NULL = not ready yet */
    void (*close)(void);                /* optional: stop timers, free memory */
} app_t;

extern const app_t apps[];              /* ends with id = NULL */
extern const app_t app_home;

void sys_start(void);
void sys_open(const app_t *app);        /* safe to call from an event */
void sys_home(void);
void sys_full(bool on);                 /* hides the status bar, the app gets the whole screen */
void sys_notice(const char *text);      /* text in the status bar, NULL = none. Keeps the pointer. */
void settings_start(void);              /* reads the settings and applies them */
bool settings_dark(void);               /* the screen is off to save power */
void settings_beep(void);               /* lights the screen, beeps if the user wants it */
const app_t *sys_find(const char *id);  /* by id or name */
/* Full-size object that draws itself and gets the keys. Esc goes home.
   click gets screen points outside of the hints. key and click may be NULL. */
lv_obj_t *sys_canvas(lv_obj_t *body, lv_event_cb_t draw, lv_event_cb_t key, void (*click)(int x, int y));
