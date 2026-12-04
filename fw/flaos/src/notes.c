/* Notes: text files of the folder notes, newest first. */
#include "board.h"
#include "edit.h"
#include "store.h"
#include "sys.h"
#include "ui.h"
#include <stdio.h>
#include <string.h>

#define MAX_NOTES 200

static lv_obj_t *view;
static note_t notes[MAX_NOTES];
static ui_list_t list;            /* row 0 is the new note */
static bool more, asking;         /* asking = delete the selected one? */
static const char *error;         /* shown until the next key */

static const char *dir(void)
{
    static char path[384];
    snprintf(path, sizeof path, "%s/notes", board_card());
    return path;
}

static void reload(void)
{
    int all = board_card() ? note_list(dir(), notes, MAX_NOTES) : 0;
    list.count = LV_MIN(all, MAX_NOTES) + 1;
    more = all > MAX_NOTES;
    ui_list_fix(&list);
}

static void draw(lv_event_t *e)
{
    lv_layer_t *l = lv_event_get_layer(e);
    if(edit_on()) {
        edit_draw(l);
        return;
    }
    if(!board_card()) {
        ui_text(l, &font_mid, 16, BAR_H + 16, LV_TEXT_ALIGN_LEFT, C_TEXT, "Встав карту пам’яті");
        ui_hint(l, 16, ui_foot(l, C_DIM, ""), C_DIM, "Esc: до меню", LV_KEY_ESC);
        return;
    }
    for(int i = list.top; i < ui_list_end(&list); i++) {
        char s[32] = "";
        if(i) strftime(s, sizeof s, "%d.%m  %H:%M", localtime(&notes[i - 1].time));
        ui_list_row(l, &list, i, i ? C_TEXT : C_AMBER, i ? notes[i - 1].title : "Нова нотатка", s);
    }
    int y = ui_foot(l, C_AMBER, error ? error : more ? "Показано не всі нотатки" : ""), x = 16;
    if(asking) {
        x = ui_hint(l, x, y, C_TEXT, "Видалити нотатку?", 0);
        x = ui_hint(l, x, y, C_AMBER, "Enter: видалити", LV_KEY_ENTER);
        ui_hint(l, x, y, C_AMBER, "Esc: залишити", LV_KEY_ESC);
    } else {
        x = ui_hint(l, x, y, C_DIM, list.sel ? "Enter: відкрити" : "Enter: створити", LV_KEY_ENTER);
        if(list.sel) ui_hint(l, x, y, C_DIM, "Del: видалити", LV_KEY_DEL);
    }
}

static void open(void)
{
    error = edit_open(dir(), list.sel ? notes[list.sel - 1].file : "");
}

static void key(lv_event_t *e)
{
    uint32_t k = lv_event_get_key(e);
    lv_obj_invalidate(view);
    if(edit_on()) {
        edit_key(e);
        if(edit_on()) return;
        list.sel = 0;
        reload();
        for(int i = 1; i < list.count; i++)
            if(!strcmp(notes[i - 1].file, edit_name())) list.sel = i;
        ui_list_fix(&list);
        return;
    }
    error = NULL;
    if(asking) {
        if(k == LV_KEY_ENTER) error = file_delete(dir(), notes[list.sel - 1].file);
        if(k == LV_KEY_ESC) lv_event_stop_processing(e); /* stay in the list */
        asking = false;
        reload();
    } else if(!board_card() || ui_list_key(&list, k)) return;
    else if(k == LV_KEY_ENTER) open();
    else if(k == LV_KEY_DEL || k == LV_KEY_BACKSPACE) asking = list.sel > 0;
}

static void click(int x, int y)
{
    int k = ui_list_at(&list, y);
    lv_obj_invalidate(view);
    if(edit_on()) edit_click(x, y);
    else if(asking) asking = false;
    else if(k >= 0 && board_card()) {
        list.sel = k;
        open();
    }
}

void notes_open(lv_obj_t *body)
{
    list = (ui_list_t){0};
    asking = false;
    error = NULL;
    reload();
    view = sys_canvas(body, draw, key, click);
    edit_start(view);
}

void notes_close(void)
{
    edit_stop();
}
