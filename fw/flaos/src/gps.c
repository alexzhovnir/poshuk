/* GPS: where I am and the way back to a saved point. */
#include "board.h"
#include "modules.h"
#include "store.h"
#include "sys.h"
#include "ui.h"
#include <math.h>
#include <stdio.h>

#define FILE_NAME "gps.txt"
#define CX 590
#define CY (BAR_H + 200)
#define R  150
#define RAD .017453292519943295

static lv_obj_t *view;
static lv_timer_t *timer;
static gps_t gps;
static bool known, saved;
static double to_lat, to_lon;
static const char *error;

static void line(lv_layer_t *l, int n, const char *label, const char *value)
{
    int y = BAR_H + 24 + n * 46;
    ui_text(l, &font_ui, 16, y + 4, LV_TEXT_ALIGN_LEFT, C_DIM, label);
    ui_text(l, &font_mid, 360, y, LV_TEXT_ALIGN_RIGHT, C_TEXT, value);
}

static void draw(lv_event_t *e)
{
    lv_layer_t *l = lv_event_get_layer(e);
    char s[48];
    if(known) {
        snprintf(s, sizeof s, "%.5f°", gps.lat);
        line(l, 0, "Широта", s);
        snprintf(s, sizeof s, "%.5f°", gps.lon);
        line(l, 1, "Довгота", s);
        snprintf(s, sizeof s, "%.0f м", gps.height);
        line(l, 2, "Висота", s);
        snprintf(s, sizeof s, "%.1f км/ч", gps.speed);
        line(l, 3, "Швидкість", s);
        snprintf(s, sizeof s, "%d", gps.satellites);
        line(l, 4, "Супутники", s);
    } else ui_text(l, &font_mid, 16, BAR_H + 24, LV_TEXT_ALIGN_LEFT, C_TEXT, "Шукаю супутники");

    for(int a = 0; a < 360; a += 10) {
        float x1 = CX + R * sinf(a * RAD), y1 = CY - R * cosf(a * RAD), in = a % 90 ? R - 8 : R - 18;
        ui_line(l, x1, y1, CX + R * sinf((a + 10) * RAD), CY - R * cosf((a + 10) * RAD), 1, C_LINE);
        ui_line(l, x1, y1, CX + in * sinf(a * RAD), CY - in * cosf(a * RAD), 2, C_FAR);
    }
    ui_text(l, &font_ui, CX, CY - R + 22, LV_TEXT_ALIGN_CENTER, C_DIM, "Пн");
    if(known && saved) {
        double north = (to_lat - gps.lat) * 111195, east = remainder(to_lon - gps.lon, 360) * 111195 * cos(gps.lat * RAD); /* m, fine for a walk */
        double far = hypot(north, east), a = atan2(east, north);
        for(int i = -1; i < 2 && far >= 5; i++) { /* the arrow */
            float tx = CX + 110 * sin(a), ty = CY - 110 * cos(a), b = a + i * .5, len = i ? -34 : -60;
            ui_line(l, tx, ty, tx + len * sin(b), ty - len * cos(b), 5, C_AMBER);
        }
        snprintf(s, sizeof s, far < 1000 ? "%.0f м" : "%.1f км", far < 1000 ? far : far / 1000);
        ui_text(l, &font_mid, CX, CY + 10, LV_TEXT_ALIGN_CENTER, C_TEXT, s);
        ui_text(l, &font_ui, CX, CY + 44, LV_TEXT_ALIGN_CENTER, C_DIM, "до точки");
    } else ui_text(l, &font_ui, CX, CY - 10, LV_TEXT_ALIGN_CENTER, C_DIM, "Точки немає");
    int x = 16, y = ui_foot(l, C_AMBER, error ? error : mod_note);
    if(known) x = ui_hint(l, x, y, C_DIM, "Enter: запам’ятати місце", LV_KEY_ENTER);
    ui_hint(l, x, y, C_DIM, "Esc: до меню", LV_KEY_ESC);
}

static void tick(lv_timer_t *t)
{
    known = mod_gps(&gps);
    lv_obj_invalidate(view);
}

static void key(lv_event_t *e)
{
    error = NULL;
    if(lv_event_get_key(e) != LV_KEY_ENTER || !known) return;
    char s[64], file[128] = FILE_NAME;
    saved = true;
    to_lat = gps.lat;
    to_lon = gps.lon;
    snprintf(s, sizeof s, "%.6f %.6f", to_lat, to_lon);
    if(!board_card() || !note_save(board_card(), file, s)) error = "Не збережено";
    lv_obj_invalidate(view);
}

void gps_open(lv_obj_t *body)
{
    char s[64];
    error = NULL;
    if(!saved && board_card() && note_load(board_card(), FILE_NAME, s, sizeof s) == NOTE_OK)
        saved = sscanf(s, "%lf %lf", &to_lat, &to_lon) == 2;
    view = sys_canvas(body, draw, key, NULL);
    timer = lv_timer_create(tick, 1000, NULL);
    tick(timer);
}

void gps_close(void)
{
    lv_timer_delete(timer);
}
