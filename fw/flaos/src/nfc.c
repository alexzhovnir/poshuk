/* NFC: reads the number of a card and keeps a list of the cards seen. */
#include "board.h"
#include "modules.h"
#include "store.h"
#include "sys.h"
#include "ui.h"
#include <stdio.h>
#include <string.h>

#define FILE_NAME "nfc.txt"
#define MAX 60

static lv_obj_t *view;
static lv_timer_t *timer;
static char cards[MAX][64];             /* newest first */
static int count;
static ui_list_t list;
static const char *now, *error;

static void save(void)
{
    static char s[MAX * 64];
    char file[128] = FILE_NAME;
    *s = 0;
    for(int i = 0; i < count; i++) {
        strcat(s, cards[i]);
        strcat(s, "\n");
    }
    error = board_card() && note_save(board_card(), file, s) ? NULL : "Не збережено";
}

static void tick(lv_timer_t *t)
{
    const char *c = mod_nfc();
    if(c == now || (c && now && !strcmp(c, now))) return;
    now = c;
    lv_obj_invalidate(view);
    if(!c) return;
    int i = 0;
    while(i < count && strcmp(cards[i], c)) i++;
    if(i == MAX) i--;
    if(i == count) count++;
    memmove(cards[1], cards[0], i * sizeof *cards);
    snprintf(cards[0], sizeof *cards, "%s", c);
    list = (ui_list_t){.count = count};
    save();
}

static void draw(lv_event_t *e)
{
    lv_layer_t *l = lv_event_get_layer(e);
    for(int i = list.top; i < ui_list_end(&list); i++)
        ui_list_row(l, &list, i, C_TEXT, cards[i], now && !strcmp(cards[i], now) ? "біля антени" : "");
    if(!count) ui_text(l, &font_mid, 16, BAR_H + 16, LV_TEXT_ALIGN_LEFT, C_TEXT, "Приклади картку до модуля");
    int x = 16, y = ui_foot(l, C_AMBER, error ? error : mod_note);
    if(count) x = ui_hint(l, x, y, C_DIM, "Del: прибрати зі списку", LV_KEY_DEL);
    ui_hint(l, x, y, C_DIM, "Esc: до меню", LV_KEY_ESC);
}

static void key(lv_event_t *e)
{
    uint32_t k = lv_event_get_key(e);
    lv_obj_invalidate(view);
    if(ui_list_key(&list, k) || (k != LV_KEY_DEL && k != LV_KEY_BACKSPACE) || !count) return;
    memmove(cards[list.sel], cards[list.sel + 1], (--count - list.sel) * sizeof *cards);
    list.count = count;
    ui_list_fix(&list);
    save();
}

static void click(int x, int y)
{
    int k = ui_list_at(&list, y);
    if(k >= 0) list.sel = k;
    lv_obj_invalidate(view);
}

void nfc_open(lv_obj_t *body)
{
    static char s[MAX * 64];
    error = now = NULL;
    count = 0;
    if(board_card() && note_load(board_card(), FILE_NAME, s, sizeof s) == NOTE_OK)
        for(char *p = strtok(s, "\n"); p && count < MAX; p = strtok(NULL, "\n")) snprintf(cards[count++], sizeof *cards, "%s", p);
    list = (ui_list_t){.count = count};
    view = sys_canvas(body, draw, key, click);
    timer = lv_timer_create(tick, 200, NULL);
}

void nfc_close(void)
{
    lv_timer_delete(timer);
}
