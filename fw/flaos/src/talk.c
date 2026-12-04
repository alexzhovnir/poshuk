#include "talk.h"
#include "board.h"
#include "sys.h"
#include "text.h"
#include "ui.h"
#include <stdio.h>
#include <string.h>

#define COLS   ((SCREEN_W - 32) / 12)
#define LINE_H 27
#define INPUT_Y (SCREEN_H - FOOT_H - 36)
#define ROWS   ((INPUT_Y - BAR_H - 10) / LINE_H)

void talk_add(talk_t *t, const char *text)
{
    size_t n = strlen(t->log), more = strlen(text);
    if(more >= sizeof t->log / 2) return;
    if(n + more >= sizeof t->log) {     /* the older half goes */
        char *p = strchr(t->log + sizeof t->log / 2, '\n');
        p = p ? p + 1 : t->log + n;
        memmove(t->log, p, strlen(p) + 1);
        n = strlen(t->log);
        if(n + more >= sizeof t->log) n = 0;
    }
    strcpy(t->log + n, text);
}

void talk_line(talk_t *t, const char *text)
{
    if(*t->log) talk_add(t, "\n");
    talk_add(t, text);
}

void talk_draw(lv_layer_t *l, talk_t *t)
{
    int rows = 1, next;
    for(const char *p = t->log; text_row(p, COLS, &next), next; p += next) rows++;
    t->up = LV_CLAMP(0, t->up, LV_MAX(0, rows - ROWS));
    int first = LV_MAX(0, rows - ROWS - t->up), y = BAR_H + 10;
    bool mine = false, start = true;
    next = 1;
    const char *p = t->log;
    for(int i = 0; next && i < first + ROWS; i++, p += next) {
        char row[COLS * 4 + 1];
        if(start) mine = !strncmp(p, "> ", 2);
        int n = text_row(p, COLS, &next);
        start = p[n] == '\n';
        if(i < first) continue;
        snprintf(row, sizeof row, "%.*s", n, p);
        ui_text(l, &font_mono, 16, y, LV_TEXT_ALIGN_LEFT, mine ? C_AMBER : C_TEXT, row);
        y += LINE_H;
    }
    ui_rect(l, 16, INPUT_Y - 4, SCREEN_W - 32, 1, C_LINE);
    ui_field(l, 16, INPUT_Y + 2, COLS - 1, t->input, t->cursor);
}

bool talk_key(talk_t *t, uint32_t k)
{
    if(k == KEY_PGUP || k == LV_KEY_UP) t->up += k == LV_KEY_UP ? 1 : ROWS - 1;
    else if(k == KEY_PGDN || k == LV_KEY_DOWN) t->up -= k == LV_KEY_DOWN ? 1 : ROWS - 1;
    else if(k == LV_KEY_ENTER) return t->input[strspn(t->input, " ")];
    else if(k != LV_KEY_ESC) ui_type(t->input, t->limit ? t->limit : (int)sizeof t->input, &t->cursor, k);
    return false;
}

void talk_sent(talk_t *t)
{
    talk_line(t, "> ");
    talk_add(t, t->input);
    *t->input = t->cursor = t->up = 0;
}
