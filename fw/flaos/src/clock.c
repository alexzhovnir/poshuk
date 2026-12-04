/* Clock: time and date on the whole screen. */
#include "board.h"
#include "dates.h"
#include "sys.h"
#include "ui.h"
#include <stdio.h>
#include <time.h>

static lv_obj_t *view;
static lv_timer_t *timer;
static time_t shown;

static void draw(lv_event_t *e)
{
    lv_layer_t *l = lv_event_get_layer(e);
    char s[64];
    struct tm *t = localtime(&shown);
    strftime(s, sizeof s, "%H:%M:%S", t);
    ui_digits(l, SCREEN_W / 2, BAR_H + 100, 160, C_AMBER, s);
    snprintf(s, sizeof s, "%s, %d %s", date_days[t->tm_wday], t->tm_mday, date_months_of[t->tm_mon]);
    ui_text(l, &font_mid, SCREEN_W / 2, BAR_H + 320, LV_TEXT_ALIGN_CENTER, C_TEXT, s);
}

static void tick(lv_timer_t *t)
{
    time_t now = time(NULL);
    if(now == shown) return;
    shown = now;
    lv_obj_invalidate(view);
}

void clock_open(lv_obj_t *body)
{
    shown = time(NULL);
    view = sys_canvas(body, draw, NULL, NULL);
    timer = lv_timer_create(tick, 50, NULL);
}

void clock_close(void)
{
    lv_timer_delete(timer);
}
