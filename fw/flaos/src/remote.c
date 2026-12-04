/* Remote control of a TV by infrared light. */
#include "board.h"
#include "modules.h"
#include "sys.h"
#include "ui.h"
#include <stdio.h>

#define COLS 5
#define ROWS 3
#define W    ((SCREEN_W - 32) / COLS)
#define H    114
#define TOP  (BAR_H + 52)

static const char *const names[ROWS * COLS] = {
    "Живлення", "Гучніше", "Вгору", "Канал +", "Джерело",
    "Без звуку", "Ліворуч", "OK", "Праворуч", "Меню",
    "Назад", "Тише", "Вниз", "Канал -", "Додому",
};
static const struct { const char *name; ir_t protocol; uint8_t address, code[ROWS * COLS]; } sets[] = {
    {"Samsung", IR_SAMSUNG, 0x07, {0x02, 0x07, 0x60, 0x12, 0x01, 0x0F, 0x65, 0x68, 0x62, 0x1A, 0x58, 0x0B, 0x61, 0x10, 0x79}},
    {"LG", IR_NEC, 0x04, {0x08, 0x02, 0x40, 0x00, 0x0B, 0x09, 0x07, 0x44, 0x06, 0x43, 0x28, 0x03, 0x41, 0x01, 0x7C}},
};
static lv_obj_t *view;
static int set, sel;
static char status[96];

static void draw(lv_event_t *e)
{
    lv_layer_t *l = lv_event_get_layer(e);
    char s[48];
    snprintf(s, sizeof s, "Телевізор %s", sets[set].name);
    ui_text(l, &font_mid, 16, BAR_H + 10, LV_TEXT_ALIGN_LEFT, C_TEXT, s);
    ui_text(l, &font_ui, SCREEN_W - 20, BAR_H + 14, LV_TEXT_ALIGN_RIGHT, C_MINT, status);
    for(int i = 0; i < ROWS * COLS; i++) {
        int x = 16 + i % COLS * W, y = TOP + i / COLS * H;
        lv_color_t c = ui_button(l, x, y, W - 4, H - 4, i == sel, C_FAR);
        ui_text(l, &font_ui, x + W / 2 - 2, y + H / 2 - 14, LV_TEXT_ALIGN_CENTER, i == sel ? c : C_TEXT, names[i]);
    }
    int x = 16, y = ui_foot(l, C_AMBER, mod_note);
    x = ui_hint(l, x, y, C_DIM, "Enter: натиснути", LV_KEY_ENTER);
    x = ui_hint(l, x, y, C_DIM, "PgDn: інший телевізор", KEY_PGDN);
    ui_hint(l, x, y, C_DIM, "Esc: до меню", LV_KEY_ESC);
}

static void send(void)
{
    bool ok = mod_ir(sets[set].protocol, sets[set].address, sets[set].code[sel]);
    snprintf(status, sizeof status, "%s: %s", names[sel], ok ? *mod_note ? "сигнал не надіслано, приклад" : "надіслано" : "не надіслано");
}

static void key(lv_event_t *e)
{
    uint32_t k = lv_event_get_key(e);
    *status = 0;
    if(k == LV_KEY_LEFT && sel % COLS) sel--;
    if(k == LV_KEY_RIGHT && sel % COLS < COLS - 1) sel++;
    if(k == LV_KEY_UP && sel >= COLS) sel -= COLS;
    if(k == LV_KEY_DOWN && sel < (ROWS - 1) * COLS) sel += COLS;
    if(k == KEY_PGDN || k == KEY_PGUP) set = !set;
    if(k == LV_KEY_ENTER) send();
    lv_obj_invalidate(view);
}

static void click(int x, int y)
{
    if(x < 16 || y < TOP || x >= 16 + COLS * W || y >= TOP + ROWS * H) return;
    sel = (y - TOP) / H * COLS + (x - 16) / W;
    send();
    lv_obj_invalidate(view);
}

void remote_open(lv_obj_t *body)
{
    sel = 7;
    *status = 0;
    view = sys_canvas(body, draw, key, click);
}
