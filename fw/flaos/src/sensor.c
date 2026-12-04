/* Sensors: six values with their last two minutes. */
#include "board.h"
#include "modules.h"
#include "sys.h"
#include "ui.h"
#include <stdio.h>

#define KEEP 120
#define W    ((SCREEN_W - 32) / 3)
#define H    194

static const struct { const char *name, *format; float span; } kinds[6] = { /* span = the least height of the graph */
    {"Температура", "%.1f°", 2}, {"Вологість", "%.0f%%", 10}, {"Тиск", "%.0f мм", 4},
    {"Світло", "%.0f лк", 100}, {"Нахил убік", "%.0f°", 10}, {"Нахил уперед", "%.0f°", 10},
};
static lv_obj_t *view;
static lv_timer_t *timer;
static float past[KEEP][6];
static int count;                       /* measures taken, past is a ring */

static void draw(lv_event_t *e)
{
    lv_layer_t *l = lv_event_get_layer(e);
    int n = LV_MIN(count, KEEP);
    for(int i = 0; i < 6; i++) {
        int x = 16 + i % 3 * W, y = BAR_H + 8 + i / 3 * (H + 6);
        ui_rect(l, x, y, W - 6, H, C_CELL);
        ui_text(l, &font_ui, x + 14, y + 10, LV_TEXT_ALIGN_LEFT, C_DIM, kinds[i].name);
        if(!n) continue;
        char s[32];
        snprintf(s, sizeof s, kinds[i].format, past[(count - 1) % KEEP][i]);
        ui_text(l, &font_mid, x + 14, y + 38, LV_TEXT_ALIGN_LEFT, C_TEXT, s);
        float low = past[0][i], high = low;
        for(int k = 1; k < n; k++) {
            low = LV_MIN(low, past[k][i]);
            high = LV_MAX(high, past[k][i]);
        }
        float mid = (low + high) / 2, span = LV_MAX(high - low, kinds[i].span);
        for(int k = 1; k < n; k++) {
            float a = past[(count - n + k - 1) % KEEP][i], b = past[(count - n + k) % KEEP][i], step = (W - 34) / (float)(KEEP - 1);
            ui_line(l, x + 14 + (k - 1) * step, y + 130 - (a - mid) / span * 90, x + 14 + k * step, y + 130 - (b - mid) / span * 90, 2, C_AMBER);
        }
    }
    ui_hint(l, 16, ui_foot(l, C_AMBER, count ? mod_note : "Датчики не відповідають"), C_DIM, "Esc: до меню", LV_KEY_ESC);
}

static void tick(lv_timer_t *t)
{
    sensors_t s;
    if(!mod_sensors(&s)) return;
    for(int i = 0; i < 6; i++) past[count % KEEP][i] = s.value[i];
    count++;
    lv_obj_invalidate(view);
}

void sensor_open(lv_obj_t *body)
{
    count = 0;
    view = sys_canvas(body, draw, NULL, NULL);
    timer = lv_timer_create(tick, 1000, NULL);
    tick(timer);
}

void sensor_close(void)
{
    lv_timer_delete(timer);
}
