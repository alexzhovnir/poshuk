/* Reader: books from the folder books. The place in every book is kept. */
#include "board.h"
#include "book.h"
#include "store.h"
#include "sys.h"
#include "text.h"
#include "ui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_BOOKS 200
#define MAX_SIZE  (3 << 20)
#define COLS      ((SCREEN_W - 32) / 12)
#define LINE_H    27
#define ROWS      ((SCREEN_H - BAR_H - FOOT_H - 8) / LINE_H)

static lv_obj_t *view;
static file_t books[MAX_BOOKS];
static ui_list_t list;
static char *text;                      /* the open book, NULL = the list is shown */
static int pos, size;                   /* first letter on the screen */
static const char *error;               /* shown until the next key */

static const char *dir(void)
{
    static char path[384];
    snprintf(path, sizeof path, "%s/books", board_card());
    return path;
}

/* The place is kept in a hidden file next to the book */
static void mark(char name[128])
{
    snprintf(name, 128, ".%.120s.pos", books[list.sel].name);
}

/* On every page, so a dead battery does not lose the place */
static void save(void)
{
    char name[128], s[16];
    mark(name);
    snprintf(s, sizeof s, "%d", pos);
    if(board_card()) note_save(dir(), name, s);
}

static void leave(void)
{
    free(text);
    text = NULL;
}

static const char *load(void)
{
    char path[640], name[128], s[16];
    file_t *b = &books[list.sel];
    if(b->size > MAX_SIZE) return "Книжка більша за 3 МБ";
    snprintf(path, sizeof path, "%s/%s", dir(), b->name);
    FILE *f = fopen(path, "rb");
    char *raw = f ? malloc(b->size + 1) : NULL;
    size_t n = raw ? fread(raw, 1, b->size, f) : 0;
    if(f) fclose(f);
    if(raw && n > 1 && !memcmp(raw, "PK", 2)) {
        free(raw);
        return "Це архів: розпакуй книжку";
    }
    text = raw ? book_text(raw, n) : NULL;
    free(raw);
    if(!text) return "Не відкривається";
    size = strlen(text);
    pos = 0;
    mark(name);
    if(note_load(dir(), name, s, sizeof s) == NOTE_OK) pos = LV_CLAMP(0, atoi(s), size);
    while(pos && ((unsigned char)text[pos] & 0xC0) == 0x80) pos--;
    return NULL;
}

static void draw_page(lv_layer_t *l)
{
    int at = pos, next = 1;
    for(int i = 0; i < ROWS && next; i++, at += next) {
        char row[COLS * 4 + 1];
        snprintf(row, sizeof row, "%.*s", text_row(text + at, COLS, &next), text + at);
        ui_text(l, &font_mono, 16, BAR_H + 8 + i * LINE_H, LV_TEXT_ALIGN_LEFT, C_TEXT, row);
    }
    char s[16];
    snprintf(s, sizeof s, "%d%%", !next || !size ? 100 : (int)(100LL * pos / size));
    int y = ui_foot(l, C_AMBER, s), x = 16;
    x = ui_hint(l, x, y, C_DIM, "Ліворуч: назад", LV_KEY_LEFT);
    x = ui_hint(l, x, y, C_DIM, "Праворуч: далі", LV_KEY_RIGHT);
    x = ui_hint(l, x, y, C_DIM, "Home: на початок", LV_KEY_HOME);
    ui_hint(l, x, y, C_DIM, "Esc: до книжок", LV_KEY_ESC);
}

static void draw(lv_event_t *e)
{
    lv_layer_t *l = lv_event_get_layer(e);
    if(text) {
        draw_page(l);
        return;
    }
    for(int i = list.top; i < ui_list_end(&list); i++) {
        char s[32];
        snprintf(s, sizeof s, "%ld КБ", (books[i].size + 1023) / 1024);
        ui_list_row(l, &list, i, C_TEXT, books[i].name, s);
    }
    if(!list.count) {
        ui_text(l, &font_mid, 16, BAR_H + 16, LV_TEXT_ALIGN_LEFT, C_TEXT, board_card() ? "Книжок поки немає" : "Встав карту пам’яті");
        if(board_card()) ui_text(l, &font_ui, 16, BAR_H + 56, LV_TEXT_ALIGN_LEFT, C_DIM, "Поклади файли TXT або FB2 у папку books на карті.");
    }
    int x = 16, y = ui_foot(l, C_AMBER, error ? error : "");
    if(list.count) x = ui_hint(l, x, y, C_DIM, "Enter: читати", LV_KEY_ENTER);
    ui_hint(l, x, y, C_DIM, "Esc: до меню", LV_KEY_ESC);
}

static void turn(bool on)
{
    int at = pos, next = 1;
    for(int i = 0; i < ROWS; i++) {
        if(on) {
            text_row(text + at, COLS, &next);
            if(!next) return;           /* the end is on this page */
            at += next;
        } else at = book_back(text, at, COLS);
    }
    pos = at;
    save();
}

static void key(lv_event_t *e)
{
    uint32_t k = lv_event_get_key(e);
    lv_obj_invalidate(view);
    error = NULL;
    if(!text) {
        if(!ui_list_key(&list, k) && k == LV_KEY_ENTER && list.count) error = load();
        return;
    }
    if(k == LV_KEY_ESC) {
        leave();
        lv_event_stop_processing(e);
    } else if(k == LV_KEY_LEFT || k == LV_KEY_UP || k == KEY_PGUP) turn(false);
    else if(k == LV_KEY_HOME) {
        pos = 0;
        save();
    }
    else if(k == LV_KEY_RIGHT || k == LV_KEY_DOWN || k == KEY_PGDN || k == ' ' || k == LV_KEY_ENTER) turn(true);
}

static void click(int x, int y)
{
    lv_obj_invalidate(view);
    if(text) {
        turn(x > SCREEN_W / 3);
        return;
    }
    int k = ui_list_at(&list, y);
    if(k < 0) return;
    list.sel = k;
    error = load();
}

void reader_open(lv_obj_t *body)
{
    static file_t all[MAX_BOOKS];
    int n = board_card() ? LV_MIN(file_list(dir(), all, MAX_BOOKS), MAX_BOOKS) : 0;
    list.count = 0;
    for(int i = 0; i < n; i++)
        if(!all[i].dir) books[list.count++] = all[i];
    ui_list_fix(&list);
    error = NULL;
    view = sys_canvas(body, draw, key, click);
}

void reader_close(void)
{
    leave();
}
