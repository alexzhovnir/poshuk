#include "edit.h"
#include "board.h"
#include "store.h"
#include "sys.h"
#include "text.h"
#include "ui.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define MAX_TEXT 16384
#define SAVE_MS  2000                         /* pause in typing before a save */
#define CHAR_W   12
#define LINE_H   27
#define COLS     ((SCREEN_W - 32) / CHAR_W - 1) /* one place is left for the cursor */
#define LINES    ((SCREEN_H - BAR_H - FOOT_H - 6) / LINE_H)

static lv_obj_t *view;
static lv_timer_t *saver;
static char text[MAX_TEXT], dir[384], file[128];
static int cursor, first;                     /* first visible row */
static bool on, dirty, failed;
static const char *error;                     /* shown until the next key */

static bool save(void)
{
    if(!dirty) return true;
    if(!*file && !text[strspn(text, " \n")]) return true; /* a new note without text is not kept */
    dirty = failed = !note_save(dir, file, text);
    return !failed;
}

static void save_tick(lv_timer_t *t)
{
    save();
    lv_timer_pause(saver);
    lv_obj_invalidate(view);
}

void edit_start(lv_obj_t *v)
{
    view = v;
    on = false;
    saver = lv_timer_create(save_tick, SAVE_MS, NULL);
    lv_timer_pause(saver);
}

void edit_stop(void)
{
    if(on) save();
    on = false;
    lv_timer_delete(saver);
}

const char *edit_open(const char *d, const char *name)
{
    static const char *why[] = {NULL, "Файл не читается", "Слишком длинный текст", "Это не текст"};
    *text = 0;
    note_load_t r = *name ? note_load(d, name, text, sizeof text) : NOTE_OK;
    char path[512];
    snprintf(path, sizeof path, "%s/%s", d, name);
    if(r == NOTE_MISSING && access(path, F_OK)) r = NOTE_OK; /* a new file with this name */
    if(r != NOTE_OK) return why[r];
    snprintf(dir, sizeof dir, "%s", d);
    snprintf(file, sizeof file, "%s", name);
    cursor = strlen(text);
    first = 0;
    dirty = failed = false;
    error = NULL;
    on = true;
    return NULL;
}

bool edit_on(void)
{
    return on;
}

const char *edit_name(void)
{
    return file;
}

void edit_draw(lv_layer_t *l)
{
    int row, start = text_row_start(text, cursor, COLS, &row), next = 1;
    if(row < first) first = row;
    if(row >= first + LINES) first = row - LINES + 1;

    const char *s = text;
    for(int i = 0; i < first + LINES && next; i++, s += next) {
        int n = text_row(s, COLS, &next);
        if(i < first) continue;
        char part[COLS * 4 + 1];
        snprintf(part, sizeof part, "%.*s", n, s);
        for(char *p = part; *p; p++)
            if(*p == '\t') *p = ' ';
        ui_text(l, &font_mono, 16, BAR_H + 6 + (i - first) * LINE_H, LV_TEXT_ALIGN_LEFT, C_TEXT, part);
    }
    ui_rect(l, 16 + text_letters(text + start, cursor - start) * CHAR_W,
            BAR_H + 6 + (row - first) * LINE_H + LINE_H - 4, CHAR_W, 3, C_AMBER);

    int y = ui_foot(l, error || failed ? C_AMBER : C_MINT,
                    error ? error : failed ? "Не сохранено: проверь карту" : *file && !dirty ? "Сохранено" : "");
    ui_hint(l, 16, y, C_DIM, failed ? "Esc: выйти без сохранения" : "Esc: назад", LV_KEY_ESC);
}

void edit_key(lv_event_t *e)
{
    bool was = failed;
    error = NULL;
    switch(lv_event_get_key(e)) {
        case LV_KEY_ESC:
            lv_event_stop_processing(e);
            if(save() || was) { /* after a failed save the next Esc tries again and leaves */
                on = false;
                lv_timer_pause(saver);
            }
            return;
        case LV_KEY_UP: cursor = text_move(text, cursor, COLS, -1); return;
        case LV_KEY_DOWN: cursor = text_move(text, cursor, COLS, 1); return;
        case KEY_PGUP: cursor = text_move(text, cursor, COLS, 1 - LINES); return;
        case KEY_PGDN: cursor = text_move(text, cursor, COLS, LINES - 1); return;
        case LV_KEY_HOME: cursor = text_row_start(text, cursor, COLS, NULL); return;
        case LV_KEY_END: cursor = text_row_end(text, cursor, COLS); return;
        default: break;
    }
    ui_type_t r = ui_type(text, sizeof text, &cursor, lv_event_get_key(e));
    if(r == TYPE_FULL) error = "Больше текста не помещается";
    if(r != TYPE_CHANGED) return;
    dirty = true;
    failed = false;
    lv_timer_reset(saver);
    lv_timer_resume(saver);
}

void edit_click(int x, int y)
{
    if(y < SCREEN_H - FOOT_H)
        cursor = text_place(text, COLS, first + LV_MAX(0, y - BAR_H - 6) / LINE_H, (x - 16 + CHAR_W / 2) / CHAR_W);
}
