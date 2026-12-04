/* Settings: sections on the left, the values of the section on the right. Kept in settings.txt on the card. */
#include "board.h"
#include "store.h"
#include "sys.h"
#include "ui.h"
#include <stdio.h>
#include <string.h>

#define LIST_W 204
#define LIST_H 49
#define TOP    (BAR_H + 12)
#define X      (LIST_W + 48)
#define WIDTH  (SCREEN_W - X - 16)
#define ROW_H  104
#define FILE_NAME "settings.txt"

enum { SCREEN, BUTTONS, SOUND, WIFI, BLUETOOTH, BATTERY, SYSTEM, MODULE };
static const char *const names[] = {"Екран", "Кнопки", "Звук", "Wi-Fi", "Bluetooth", "Батарея", "Система", "Модуль"};

/* A value is the number of the chosen option */
static const struct {
    int section;
    const char *key, *label;
    int count;
    const char *options[10];            /* none = a bar of 10% steps */
} rows[] = {
    {SCREEN, "bright", "Яскравість", 10},
    {SCREEN, "sleep", "Гасити екран без дій", 4, {"Ніколи", "1 хв", "5 хв", "10 хв"}},
    {BUTTONS, "style", "Стиль", 6, {"Зріз", "Приціл", "Клавіша", "Модуль", "Прилад", "Штрих"}},
    {SOUND, "beep", "Сигнал таймера", 2, {"Вимкнено", "Увімкнено"}},
};
enum { BRIGHT, SLEEP, STYLE, BEEP, ROWS };
static int value[ROWS] = {9, 2, STYLE_CUT, 1};

static lv_obj_t *view;
static int sel, row = -1;               /* row -1: the keys move in the list */
static bool failed, dark;

static void tick(lv_timer_t *t)
{
    static const int minutes[] = {0, 1, 5, 10};
    int m = minutes[value[SLEEP]];
    bool off = m && lv_display_get_inactive_time(NULL) > m * 60000u;
    if(off == dark) return;
    dark = off;
    board_bright(dark ? 0 : value[BRIGHT] * 10 + 10);
}

static void apply(void)
{
    board_bright(value[BRIGHT] * 10 + 10);
    ui_style = value[STYLE];
}

void settings_start(void)
{
    char text[512];
    const char *card = board_card();
    if(card && note_load(card, FILE_NAME, text, sizeof text) == NOTE_OK)
        for(char *p = strtok(text, "\n"); p; p = strtok(NULL, "\n"))
            for(int i = 0, v; i < ROWS; i++) {
                size_t n = strlen(rows[i].key);
                if(!strncmp(p, rows[i].key, n) && sscanf(p + n, "=%d", &v) == 1 && v >= 0 && v < rows[i].count) value[i] = v;
            }
    apply();
    lv_timer_create(tick, 200, NULL);
}

bool settings_dark(void)
{
    return dark;
}

void settings_beep(void)
{
    lv_display_trigger_activity(lv_display_get_default());  /* lights the screen */
    if(value[BEEP]) board_beep();
}

static void set(int i, int v)
{
    if(v < 0 || v >= rows[i].count || v == value[i]) return;
    value[i] = v;
    apply();
    char text[512] = "", file[128] = FILE_NAME;
    for(int k = 0; k < ROWS; k++) {
        size_t n = strlen(text);
        snprintf(text + n, sizeof text - n, "%s=%d\n", rows[k].key, value[k]);
    }
    failed = !board_card() || !note_save(board_card(), file, text);
}

static int sections(void)               /* the module is shown only when it is plugged in */
{
    board_status_t st;
    board_status(&st);
    return st.module ? MODULE + 1 : MODULE;
}

static int first(int section, int *count)  /* its rows follow each other */
{
    int at = -1;
    *count = 0;
    for(int i = 0; i < ROWS; i++)
        if(rows[i].section == section && !(*count)++) at = i;
    return at;
}

static void pair(lv_layer_t *l, int n, const char *label, const char *text, lv_color_t c)
{
    int y = TOP + 52 + n * 44;
    ui_text(l, &font_ui, X, y, LV_TEXT_ALIGN_LEFT, C_DIM, label);
    ui_text(l, &font_ui, X + WIDTH, y, LV_TEXT_ALIGN_RIGHT, c, text);
    ui_rect(l, X, y + 32, WIDTH, 1, C_LINE);
}

static int columns(int i)
{
    return i == STYLE ? 3 : rows[i].count;
}

/* Place of option n. at = the row on the screen */
static lv_area_t place(int i, int n, int at)
{
    int w = WIDTH / columns(i), h = i == STYLE ? 92 : rows[i].options[0] ? 48 : 40;
    int x = X + n % columns(i) * w, y = TOP + 86 + at * ROW_H + n / columns(i) * h;
    return (lv_area_t){x, y, x + w - 5, y + h - 5};
}

static void option(lv_layer_t *l, int i, int n, int at)
{
    lv_area_t a = place(i, n, at);
    int w = lv_area_get_width(&a), h = lv_area_get_height(&a);
    if(!rows[i].options[0]) {
        ui_rect(l, a.x1, a.y1, w, h, n <= value[i] ? C_AMBER : C_CELL);
        return;
    }
    if(i == STYLE) ui_style = n;        /* every style shows itself */
    lv_color_t c = ui_button(l, a.x1, a.y1, w, h, n == value[i], C_FAR);
    ui_style = value[STYLE];
    ui_text(l, &font_ui, a.x1 + w / 2, a.y1 + h / 2 - 12, LV_TEXT_ALIGN_CENTER, n == value[i] ? c : C_TEXT, rows[i].options[n]);
}

static void about(lv_layer_t *l)
{
    char s[64];
    board_status_t st;
    board_status(&st);
    switch(sel) {
        case WIFI:
        case BLUETOOTH: {
            bool on = sel == WIFI ? st.wifi : st.bluetooth;
            pair(l, 0, "Стан", on ? "Під’єднано" : "Вимкнено", on ? C_MINT : C_TEXT);
            ui_text(l, &font_ui, X, TOP + 112, LV_TEXT_ALIGN_LEFT, C_DIM, sel == WIFI ? "Вибір мережі з’явиться на пристрої." : "Пошук пристроїв з’явиться пізніше.");
            break;
        }
        case MODULE: pair(l, 0, "Вставлено", st.module ? st.module : "Немає", C_MINT); break;
        case BATTERY:
            if(st.battery < 0) snprintf(s, sizeof s, "Немає даних");
            else snprintf(s, sizeof s, "%d%%", st.battery);
            pair(l, 0, "Заряд", s, C_TEXT);
            break;
        case SYSTEM: {
            uint64_t free, all;
            pair(l, 0, "flaOS", FLA_VERSION, C_TEXT);
            snprintf(s, sizeof s, "%dx%d", SCREEN_W, SCREEN_H);
            pair(l, 1, "Екран", s, C_TEXT);
            if(board_space(&free, &all)) snprintf(s, sizeof s, "вільно %d з %d ГБ", (int)(free / 1000000000), (int)(all / 1000000000));
            else snprintf(s, sizeof s, "Немає");
            pair(l, 2, "Карта пам’яті", s, C_TEXT);
            unsigned min = lv_tick_get() / 60000;
            snprintf(s, sizeof s, "%u год %u хв", min / 60, min % 60);
            pair(l, 3, "Працює", s, C_TEXT);
        }
    }
}

static void draw(lv_event_t *e)
{
    lv_layer_t *l = lv_event_get_layer(e);
    for(int i = 0; i < sections(); i++) {
        int y = TOP + i * LIST_H;
        bool on = i == sel, fill = on && row < 0;
        lv_color_t c = ui_button(l, 16, y, LIST_W, LIST_H - 4, fill, on ? C_AMBER : C_LINE);
        ui_text(l, &font_ui, 34, y + 10, LV_TEXT_ALIGN_LEFT, fill ? c : on ? C_AMBER : C_TEXT, names[i]);
    }
    ui_text(l, &font_mid, X, TOP + 4, LV_TEXT_ALIGN_LEFT, C_TEXT, names[sel]);

    int n, at = first(sel, &n);
    for(int i = at; i < at + n; i++) {
        int y = TOP + 52 + (i - at) * ROW_H;
        char s[8];
        ui_text(l, &font_ui, X, y, LV_TEXT_ALIGN_LEFT, i - at == row ? C_AMBER : C_DIM, rows[i].label);
        snprintf(s, sizeof s, "%d%%", value[i] * 10 + 10);
        if(!rows[i].options[0]) ui_text(l, &font_ui, X + WIDTH - 4, y, LV_TEXT_ALIGN_RIGHT, C_TEXT, s);
        for(int k = 0; k < rows[i].count; k++) option(l, i, k, i - at);
    }
    if(!n) about(l);

    int x = 16, y = ui_foot(l, C_AMBER, failed ? "Не збережено: перевір карту пам’яті" : "");
    if(row < 0 && n) x = ui_hint(l, x, y, C_DIM, "Enter: змінити", LV_KEY_ENTER);
    if(row >= 0) {
        x = ui_hint(l, x, y, C_DIM, "Ліворуч", LV_KEY_LEFT);
        x = ui_hint(l, x, y, C_DIM, "Праворуч", LV_KEY_RIGHT);
    }
    ui_hint(l, x, y, C_DIM, row < 0 ? "Esc: до меню" : "Esc: назад", LV_KEY_ESC);
}

static void key(lv_event_t *e)
{
    uint32_t k = lv_event_get_key(e);
    int n, at = first(sel, &n);
    if(row < 0) {
        if(k == LV_KEY_UP && sel) sel--;
        if(k == LV_KEY_DOWN && sel < sections() - 1) sel++;
        if((k == LV_KEY_ENTER || k == LV_KEY_RIGHT) && n) row = 0;
    } else {
        if(at + row == STYLE) {
            if(k == LV_KEY_UP) set(STYLE, value[STYLE] - columns(STYLE));
            if(k == LV_KEY_DOWN) set(STYLE, value[STYLE] + columns(STYLE));
        } else if(k == LV_KEY_UP && row) row--;
        else if(k == LV_KEY_DOWN && row < n - 1) row++;
        if(k == LV_KEY_LEFT) set(at + row, value[at + row] - 1);
        if(k == LV_KEY_RIGHT) set(at + row, value[at + row] + 1);
        if(k == LV_KEY_ESC || k == LV_KEY_ENTER) {
            row = -1;
            lv_event_stop_processing(e);
        }
    }
    lv_obj_invalidate(view);
}

static void click(int x, int y)
{
    if(y < TOP) return;
    lv_obj_invalidate(view);
    if(x < 16 + LIST_W) {
        if((y - TOP) / LIST_H >= sections()) return;
        sel = (y - TOP) / LIST_H;
        row = -1;
        return;
    }
    int n, at = first(sel, &n);
    for(int i = at; i < at + n; i++)
        for(int k = 0; k < rows[i].count; k++) {
            lv_area_t a = place(i, k, i - at);
            if(x < a.x1 || x > a.x2 || y < a.y1 || y > a.y2) continue;
            row = i - at;
            set(i, k);
        }
}

void settings_open(lv_obj_t *body)
{
    row = -1;
    sel = LV_MIN(sel, sections() - 1);
    failed = false;
    view = sys_canvas(body, draw, key, click);
}
