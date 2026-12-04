/* Timer: counts down in any app, the status bar shows it. */
#include "board.h"
#include "sys.h"
#include "ui.h"
#include <stdio.h>

#define MAX_S (99 * 60 + 59)
#define BEEPS 10

static lv_obj_t *view;                  /* NULL = the app is closed */
static lv_timer_t *timer;               /* NULL = not counting */
static uint32_t last;
static int set = 5 * 60, left = 5 * 60 * 1000; /* seconds, ms */
static int digits;                      /* typed so far, 130 = 1:30 */
static int beeps;                       /* left to do, the time is over */

static void show(char *s)
{
    int t = (left + 999) / 1000;
    sprintf(s, "%02d:%02d", t / 60 % 100, t % 60);
}

static void stop(void)
{
    if(timer) lv_timer_delete(timer);
    timer = NULL;
    beeps = 0;
    sys_notice(NULL);
}

static void tick(lv_timer_t *t)
{
    static char s[8];
    static int second;
    uint32_t ms = lv_tick_elaps(last);
    last += ms;
    if(beeps) {
        second += ms;
        if(second < 1000) return;
        second = 0;
        settings_beep();
        if(--beeps == 0) {              /* the notice stays until the timer is opened */
            lv_timer_delete(timer);
            timer = NULL;
        }
        return;
    }
    left = LV_MAX(0, left - (int)ms);
    show(s);
    sys_notice(view ? NULL : s);
    if(!left) {
        beeps = BEEPS;
        second = 1000;
        sys_notice(view ? NULL : "Час вийшов");
    }
    if(view) lv_obj_invalidate(view);
}

static void draw(lv_event_t *e)
{
    lv_layer_t *l = lv_event_get_layer(e);
    char s[8];
    show(s);
    ui_digits(l, SCREEN_W / 2, BAR_H + 70, 220, timer && !beeps ? C_MINT : C_AMBER, s);
    ui_text(l, &font_mid, SCREEN_W / 2, BAR_H + 330, LV_TEXT_ALIGN_CENTER, left ? C_DIM : C_TEXT,
            !left && set ? "Час вийшов" : timer ? "" : "Набери хвилини й секунди: 130 це 1:30");
    int y = ui_foot(l, C_DIM, ""), x = 16;
    x = ui_hint(l, x, y, C_DIM, timer && !beeps ? "Enter: пауза" : left ? "Enter: пуск" : "Enter: готово", LV_KEY_ENTER);
    if(!timer) {
        x = ui_hint(l, x, y, C_DIM, "Вгору: +1 хв", LV_KEY_UP);
        x = ui_hint(l, x, y, C_DIM, "Праворуч: +10 хв", LV_KEY_RIGHT);
    }
    if(left) ui_hint(l, x, y, C_DIM, "Del: скинути", LV_KEY_DEL);
}

static void start_from(int seconds)
{
    set = LV_CLAMP(0, seconds, MAX_S);
    left = set * 1000;
}

static void key(lv_event_t *e)
{
    uint32_t k = lv_event_get_key(e);
    lv_obj_invalidate(view);
    if(k == LV_KEY_ESC) return;
    if(!left && set) {                  /* any key stops the sound */
        stop();
        start_from(set);
        digits = 0;
        if(k == LV_KEY_ENTER || k == LV_KEY_DEL) return;
    }
    int now = (left + 999) / 1000;
    if(k == LV_KEY_ENTER) {
        digits = 0;
        if(timer) stop();
        else if(left) {
            last = lv_tick_get();
            timer = lv_timer_create(tick, 100, NULL);
        }
    } else if(k == LV_KEY_DEL || k == LV_KEY_BACKSPACE) {
        bool used = timer || left != set * 1000;
        stop();
        digits = 0;
        start_from(used ? set : 0);
    } else if(timer) return;
    else if(k == LV_KEY_UP) start_from(now + 60);
    else if(k == LV_KEY_DOWN) start_from(now - 60);
    else if(k == LV_KEY_RIGHT) start_from(now + 600);
    else if(k == LV_KEY_LEFT) start_from(now - 600);
    else if(k >= '0' && k <= '9') {
        digits = (digits * 10 + k - '0') % 10000;
        start_from(digits / 100 * 60 + digits % 100);
    }
}

void timer_open(lv_obj_t *body)
{
    if(!left) stop();                   /* the user has seen it */
    digits = 0;
    view = sys_canvas(body, draw, key, NULL);
}

void timer_close(void)
{
    view = NULL;
    if(!left) stop();                   /* the user has seen it */
}
