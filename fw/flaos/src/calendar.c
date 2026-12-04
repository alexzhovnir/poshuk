/* Calendar: a month and one text for every day, in the folder calendar. */
#include "board.h"
#include "dates.h"
#include "edit.h"
#include "store.h"
#include "sys.h"
#include "text.h"
#include "ui.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#define CELL_W 64
#define CELL_H 53
#define GRID_Y (BAR_H + 80)
#define SIDE_X 488
#define COLS   ((SCREEN_W - SIDE_X - 8) / 12)
#define ROWS   10

static lv_obj_t *view;
static struct tm day;                   /* selected */
static int first, days;                 /* empty cells before the 1st, days in the month */
static bool busy[32];                   /* the day has a text */
static char text[1024];                 /* of the selected day */
static const char *error;               /* shown until the next key */

static const char *dir(void)
{
    static char path[384];
    snprintf(path, sizeof path, "%s/calendar", board_card());
    return path;
}

static const char *file(int d)
{
    static char name[64];
    snprintf(name, sizeof name, "%04d-%02d-%02d.txt", day.tm_year + 1900, day.tm_mon + 1, d);
    return name;
}

static bool month(int d)
{
    return d >= 1 && d <= days;
}

static void go(int add_days, int add_months)
{
    struct tm t = day;
    if(add_months) {                    /* 31 January + 1 month is the last day of February */
        struct tm end = {.tm_year = t.tm_year, .tm_mon = t.tm_mon + add_months + 1, .tm_mday = 0, .tm_hour = 12};
        mktime(&end);
        end.tm_mday = LV_MIN(end.tm_mday, t.tm_mday);
        t = end;
    }
    t.tm_mday += add_days;
    t.tm_hour = 12;
    t.tm_isdst = -1;
    mktime(&t);
    day = t;

    struct tm end = {.tm_year = t.tm_year, .tm_mon = t.tm_mon + 1, .tm_mday = 0, .tm_hour = 12};
    mktime(&end);
    days = end.tm_mday;
    first = (t.tm_wday + 6 - (t.tm_mday - 1) % 7 + 7) % 7;
    *text = 0;
    for(int d = 1; d <= days; d++) {
        char path[512];
        struct stat s;
        snprintf(path, sizeof path, "%s/%s", dir(), file(d));
        busy[d] = board_card() && !stat(path, &s) && s.st_size;
    }
    if(!busy[day.tm_mday]) return;
    FILE *f;
    char path[512];
    snprintf(path, sizeof path, "%s/%s", dir(), file(day.tm_mday));
    if(!(f = fopen(path, "rb"))) return;
    text[fread(text, 1, sizeof text - 1, f)] = 0;
    fclose(f);
}

static void today(void)
{
    time_t now = time(NULL);
    day = *localtime(&now);
    go(0, 0);
}

static void draw(lv_event_t *e)
{
    lv_layer_t *l = lv_event_get_layer(e);
    if(edit_on()) {
        edit_draw(l);
        return;
    }
    static const char *const week[] = {"Пн", "Вт", "Ср", "Чт", "Пт", "Сб", "Нд"};
    char s[64];
    time_t now = time(NULL);
    struct tm t = *localtime(&now);
    snprintf(s, sizeof s, "%s %d", date_months[day.tm_mon], day.tm_year + 1900);
    ui_text(l, &font_mid, 28, BAR_H + 10, LV_TEXT_ALIGN_LEFT, C_AMBER, s);
    for(int i = 0; i < 7; i++)
        ui_text(l, &font_ui, 16 + i * CELL_W + CELL_W / 2, GRID_Y - 30, LV_TEXT_ALIGN_CENTER, C_DIM, week[i]);
    for(int d = 1; d <= days; d++) {
        int i = first + d - 1, x = 16 + i % 7 * CELL_W, y = GRID_Y + i / 7 * CELL_H;
        bool on = d == day.tm_mday, now_day = d == t.tm_mday && day.tm_mon == t.tm_mon && day.tm_year == t.tm_year;
        lv_color_t c = ui_button(l, x, y, CELL_W - 3, CELL_H - 3, on, C_LINE);
        snprintf(s, sizeof s, "%d", d);
        ui_text(l, &font_mid, x + CELL_W / 2 - 1, y + 7, LV_TEXT_ALIGN_CENTER, on ? c : now_day ? C_MINT : C_TEXT, s);
        if(busy[d]) ui_rect(l, x + 20, y + CELL_H - 11, CELL_W - 43, 3, on ? c : C_MINT);
    }

    snprintf(s, sizeof s, "%d %s", day.tm_mday, date_months_of[day.tm_mon]);
    ui_text(l, &font_mid, SIDE_X, BAR_H + 10, LV_TEXT_ALIGN_LEFT, C_TEXT, s);
    ui_text(l, &font_ui, SIDE_X, BAR_H + 44, LV_TEXT_ALIGN_LEFT, C_DIM, date_days[day.tm_wday]);
    const char *p = text;
    for(int i = 0, next = 1; i < ROWS && next; i++, p += next) {
        char row[COLS * 4 + 1];
        snprintf(row, sizeof row, "%.*s", text_row(p, COLS, &next), p);
        ui_text(l, &font_mono, SIDE_X, GRID_Y + i * 27, LV_TEXT_ALIGN_LEFT, C_TEXT, row);
    }
    int y = ui_foot(l, C_AMBER, error ? error : ""), x = 16;
    x = ui_hint(l, x, y, C_DIM, busy[day.tm_mday] ? "Enter: змінити" : "Enter: записати", LV_KEY_ENTER);
    x = ui_hint(l, x, y, C_DIM, "PgUp: раніше", KEY_PGUP);
    x = ui_hint(l, x, y, C_DIM, "PgDn: пізніше", KEY_PGDN);
    ui_hint(l, x, y, C_DIM, "Home: сьогодні", LV_KEY_HOME);
}

static void open(void)
{
    error = board_card() ? edit_open(dir(), file(day.tm_mday)) : "Встав карту пам’яті";
}

static void key(lv_event_t *e)
{
    lv_obj_invalidate(view);
    if(edit_on()) {
        edit_key(e);
        if(!edit_on()) go(0, 0);
        return;
    }
    error = NULL;
    switch(lv_event_get_key(e)) {
        case LV_KEY_LEFT: go(-1, 0); break;
        case LV_KEY_RIGHT: go(1, 0); break;
        case LV_KEY_UP: go(-7, 0); break;
        case LV_KEY_DOWN: go(7, 0); break;
        case KEY_PGUP: go(0, -1); break;
        case KEY_PGDN: go(0, 1); break;
        case LV_KEY_HOME: today(); break;
        case LV_KEY_ENTER: open(); break;
        default: break;
    }
}

static void click(int x, int y)
{
    lv_obj_invalidate(view);
    if(edit_on()) {
        edit_click(x, y);
        return;
    }
    int d = (y - GRID_Y) / CELL_H * 7 + (x - 16) / CELL_W - first + 1;
    error = NULL;
    if(x < 16 || x >= 16 + 7 * CELL_W || y < GRID_Y || !month(d)) return;
    if(d == day.tm_mday) open();
    else go(d - day.tm_mday, 0);
}

void calendar_open(lv_obj_t *body)
{
    error = NULL;
    today();
    view = sys_canvas(body, draw, key, click);
    edit_start(view);
}

void calendar_close(void)
{
    edit_stop();
}
