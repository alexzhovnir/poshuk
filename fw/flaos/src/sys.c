#include "sys.h"
#include "board.h"
#include "ui.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

#define BACK_W 90

static const app_t *current, *next;
static lv_obj_t *bar, *body;
static void (*app_click)(int x, int y);
static const char *notice;

static void bar_draw(lv_event_t *e)
{
    lv_layer_t *l = lv_event_get_layer(e);
    ui_rect(l, 0, 0, SCREEN_W, BAR_H - 1, C_BAR);
    ui_rect(l, 0, BAR_H - 1, SCREEN_W, 1, C_FAR);
    if(current != &app_home) ui_text(l, &font_ui, 16, 7, LV_TEXT_ALIGN_LEFT, C_AMBER, "Назад");
    ui_text(l, &font_mid, current == &app_home ? 16 : BACK_W, 3, LV_TEXT_ALIGN_LEFT, C_TEXT, current->name);

    if(notice) ui_text(l, &font_ui, 335, 7, LV_TEXT_ALIGN_CENTER, C_AMBER, notice);

    char s[16];
    time_t t = time(NULL);
    strftime(s, sizeof s, "%H:%M", localtime(&t));
    int x = SCREEN_W - 16, y = 7;
    ui_text(l, &font_ui, x, y, LV_TEXT_ALIGN_RIGHT, C_TEXT, s);
    x -= 68;
    board_status_t st;
    board_status(&st);
    if(st.battery >= 0) {
        snprintf(s, sizeof s, "%d%%", st.battery);
        ui_text(l, &font_ui, x, y, LV_TEXT_ALIGN_RIGHT, C_DIM, s);
        x -= 60;
    }
    ui_text(l, &font_ui, x, y, LV_TEXT_ALIGN_RIGHT, st.bluetooth ? C_MINT : C_DIM, "Bluetooth");
    x -= 108;
    ui_text(l, &font_ui, x, y, LV_TEXT_ALIGN_RIGHT, st.wifi ? C_MINT : C_DIM, "Wi-Fi");
    if(st.module) ui_text(l, &font_ui, x - 60, y, LV_TEXT_ALIGN_RIGHT, C_MINT, st.module);
}

static void bar_tick(lv_timer_t *t)
{
    lv_obj_invalidate(bar);
}

static void switch_app(void *arg)
{
    if(!next) return;
    if(current && current->close) current->close();
    lv_obj_clean(body);
    current = next;
    next = NULL;
    current->open(body);
    lv_obj_invalidate(bar);
}

void sys_open(const app_t *app)
{
    if(!app || !app->open) return;
    next = app;
    lv_async_call(switch_app, NULL);
}

void sys_home(void)
{
    sys_open(&app_home);
}

void sys_full(bool on)
{
    lv_obj_set_hidden(bar, on);
    lv_obj_set_pos(body, 0, on ? 0 : BAR_H);
    lv_obj_set_size(body, SCREEN_W, on ? SCREEN_H : SCREEN_H - BAR_H);
}

void sys_notice(const char *text)
{
    if(!text && !notice) return;
    notice = text;
    lv_obj_invalidate(bar);
}

const app_t *sys_find(const char *id)
{
    for(const app_t *a = apps; a->id; a++)
        if(!strcmp(a->id, id) || !strcmp(a->name, id)) return a;
    return NULL;
}

static void esc_key(lv_event_t *e)
{
    if(lv_event_get_key(e) == LV_KEY_ESC && current != &app_home) sys_home();
}

/* Enter on the keyboard sends a click too: only real pointers count */
static bool pointer(lv_point_t *p)
{
    lv_indev_t *i = lv_indev_active();
    if(!i || lv_indev_get_type(i) != LV_INDEV_TYPE_POINTER) return false;
    lv_indev_get_point(i, p);
    return true;
}

static void bar_click(lv_event_t *e)
{
    lv_point_t p;
    if(pointer(&p) && p.x < BACK_W) lv_group_send_data(lv_group_get_default(), LV_KEY_ESC);
}

static void canvas_click(lv_event_t *e)
{
    lv_point_t p;
    if(!pointer(&p)) return;
    uint32_t key = ui_hint_at(p.x, p.y);
    if(key) lv_group_send_data(lv_group_get_default(), key);
    else if(app_click) app_click(p.x, p.y);
}

static void canvas_draw(lv_event_t *e)
{
    ui_hints_reset();
}

lv_obj_t *sys_canvas(lv_obj_t *parent, lv_event_cb_t draw, lv_event_cb_t key, void (*click)(int x, int y))
{
    app_click = click;
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, lv_pct(100), lv_pct(100));
    lv_obj_add_event_cb(o, canvas_draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(o, draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(o, canvas_click, LV_EVENT_CLICKED, NULL);
    if(key) lv_obj_add_event_cb(o, key, LV_EVENT_KEY, NULL);
    lv_obj_add_event_cb(o, esc_key, LV_EVENT_KEY, NULL);
    lv_group_add_obj(lv_group_get_default(), o);
    lv_group_focus_obj(o);
    return o;
}

static uint32_t remap(lv_indev_t *i, uint32_t k)
{
    if(settings_dark()) return 0;       /* the key that lights the screen does nothing else */
    return k == LV_KEY_PREV ? KEY_PGUP : k == LV_KEY_NEXT ? KEY_PGDN : k;
}

void sys_start(void)
{
    lv_group_t *g = lv_group_create();
    lv_group_set_default(g);
    for(lv_indev_t *i = lv_indev_get_next(NULL); i; i = lv_indev_get_next(i)) {
        lv_indev_set_group(i, g);
        lv_indev_set_key_remap_cb(i, remap);
    }

    lv_obj_t *scr = lv_screen_active();
    lv_obj_remove_style_all(scr);
    lv_obj_set_style_bg_color(scr, C_BACK, 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);

    bar = lv_obj_create(scr);
    lv_obj_remove_style_all(bar);
    lv_obj_set_size(bar, SCREEN_W, BAR_H);
    lv_obj_add_event_cb(bar, bar_draw, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(bar, bar_click, LV_EVENT_CLICKED, NULL);
    lv_timer_create(bar_tick, 5000, NULL);

    body = lv_obj_create(scr);
    lv_obj_remove_style_all(body);
    lv_obj_set_pos(body, 0, BAR_H);
    lv_obj_set_size(body, SCREEN_W, SCREEN_H - BAR_H);
    settings_start();
    next = &app_home;
    switch_app(NULL);
}
