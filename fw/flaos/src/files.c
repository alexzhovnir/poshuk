/* Files of the memory card: folders, text, rename, delete. */
#include "board.h"
#include "edit.h"
#include "store.h"
#include "sys.h"
#include "text.h"
#include "ui.h"
#include <stdio.h>
#include <string.h>

#define MAX_FILES 300

static lv_obj_t *view;
static file_t files[MAX_FILES];
static ui_list_t list;
static char folder[256];          /* inside the card, "" or "/notes" */
static char name[128];            /* new name while renaming */
static int cursor;
static bool more;
static enum { LIST, DELETE, RENAME } mode;
static const char *error;         /* shown until the next key */

static const char *dir(void)
{
    static char path[384];
    snprintf(path, sizeof path, "%s%s", board_card(), folder);
    return path;
}

static void reload(const char *select)
{
    int all = board_card() ? file_list(dir(), files, MAX_FILES) : 0;
    list.count = LV_MIN(all, MAX_FILES);
    more = all > MAX_FILES;
    for(int i = 0; select && i < list.count; i++)
        if(!strcmp(files[i].name, select)) list.sel = i;
    ui_list_fix(&list);
}

static void open(void)
{
    const file_t *f = &files[list.sel];
    if(!list.count) return;
    if(!f->dir) error = edit_open(dir(), f->name);
    else if(strlen(folder) + strlen(f->name) + 2 > sizeof folder) error = "Папка лежить заглибоко";
    else {
        strcat(strcat(folder, "/"), f->name);
        list = (ui_list_t){0};
        reload(NULL);
    }
}

static void up(void)
{
    char from[128];
    char *s = strrchr(folder, '/');
    snprintf(from, sizeof from, "%s", s + 1);
    *s = 0;
    list = (ui_list_t){0};
    reload(from);
}

static void draw_name(lv_layer_t *l)
{
    int y = ui_foot(l, C_AMBER, error ? error : "");
    int x = ui_hint(l, 16, y, C_AMBER, "Нова назва:", 0);
    ui_field(l, x, y - 2, 31, name, cursor);
    if(error) return;
    x = ui_hint(l, SCREEN_W - 270, y, C_DIM, "Enter: готово", LV_KEY_ENTER);
    ui_hint(l, x, y, C_DIM, "Esc: скасувати", LV_KEY_ESC);
}

static void draw(lv_event_t *e)
{
    lv_layer_t *l = lv_event_get_layer(e);
    if(edit_on()) {
        edit_draw(l);
        return;
    }
    if(!board_card() || !list.count)
        ui_text(l, &font_mid, 16, BAR_H + 16, LV_TEXT_ALIGN_LEFT, C_TEXT, board_card() ? "Папка порожня" : "Встав карту пам’яті");
    for(int i = list.top; i < ui_list_end(&list); i++) {
        const file_t *f = &files[i];
        char s[32] = "папка";
        if(!f->dir && f->size < 1024) snprintf(s, sizeof s, "%ld Б", f->size);
        else if(!f->dir && f->size < 1024 * 1024) snprintf(s, sizeof s, "%ld КБ", (f->size + 512) / 1024);
        else if(!f->dir) snprintf(s, sizeof s, "%.1f МБ", f->size / 1048576.);
        ui_list_row(l, &list, i, f->dir ? C_NEAR : C_TEXT, f->name, s);
    }
    if(mode == RENAME) {
        draw_name(l);
        return;
    }
    const char *where = folder;
    while(text_letters(where, strlen(where)) > 22) where += text_step(where); /* the end of a long path */
    if(mode == DELETE) where = "";
    int y = ui_foot(l, error ? C_AMBER : C_DIM, error ? error : more ? "Показано не всі файли" : where), x = 16;
    if(mode == DELETE) {
        x = ui_hint(l, x, y, C_TEXT, files[list.sel].dir ? "Видалити папку?" : "Видалити файл?", 0);
        x = ui_hint(l, x, y, C_AMBER, "Enter: видалити", LV_KEY_ENTER);
        ui_hint(l, x, y, C_AMBER, "Esc: залишити", LV_KEY_ESC);
        return;
    }
    if(list.count) {
        x = ui_hint(l, x, y, C_DIM, "Enter: відкрити", LV_KEY_ENTER);
        x = ui_hint(l, x, y, C_DIM, "R: назва", 'R');
        x = ui_hint(l, x, y, C_DIM, "Del: видалити", LV_KEY_DEL);
    }
    ui_hint(l, x, y, C_DIM, *folder ? "Esc: назад" : "Esc: до меню", LV_KEY_ESC);
}

static bool key_r(uint32_t k) /* the same key in both layouts */
{
    char s[5] = {0};
    memcpy(s, &k, 4);
    return !strcmp(s, "r") || !strcmp(s, "R") || !strcmp(s, "к") || !strcmp(s, "К");
}

static void key(lv_event_t *e)
{
    uint32_t k = lv_event_get_key(e);
    lv_obj_invalidate(view);
    if(edit_on()) {
        edit_key(e);
        if(!edit_on()) reload(edit_name());
        return;
    }
    error = NULL;
    if(k == LV_KEY_ESC && (mode != LIST || *folder)) {
        lv_event_stop_processing(e);
        if(mode == LIST) up();
        mode = LIST;
    } else if(mode == RENAME) {
        if(k != LV_KEY_ENTER) ui_type(name, sizeof name, &cursor, k);
        else if(!(error = file_rename(dir(), files[list.sel].name, name))) {
            mode = LIST;
            reload(name);
        }
    } else if(mode == DELETE) {
        if(k == LV_KEY_ENTER) error = file_delete(dir(), files[list.sel].name);
        mode = LIST;
        reload(NULL);
    } else if(ui_list_key(&list, k) || !list.count) return;
    else if(k == LV_KEY_ENTER) open();
    else if(k == LV_KEY_DEL || k == LV_KEY_BACKSPACE) mode = DELETE;
    else if(key_r(k)) {
        strcpy(name, files[list.sel].name);
        const char *dot = strrchr(name, '.');
        cursor = dot && !files[list.sel].dir ? dot - name : (int)strlen(name); /* before .txt */
        mode = RENAME;
    }
}

static void click(int x, int y)
{
    int k = ui_list_at(&list, y);
    lv_obj_invalidate(view);
    if(edit_on()) edit_click(x, y);
    else if(mode != LIST) mode = LIST;
    else if(k >= 0) {
        error = NULL;
        list.sel = k;
        open();
    }
}

void files_open(lv_obj_t *body)
{
    list = (ui_list_t){0};
    *folder = 0;
    mode = LIST;
    error = NULL;
    reload(NULL);
    view = sys_canvas(body, draw, key, click);
    edit_start(view);
}

void files_close(void)
{
    edit_stop();
}
