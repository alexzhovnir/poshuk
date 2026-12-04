/* Command line screen. */
#include "board.h"
#include "shell.h"
#include "ssh.h"
#include "sys.h"
#include "text.h"
#include "ui.h"
#include <stdio.h>
#include <string.h>

#define CHAR_W 12
#define LINE_H 27
#define COLS   ((SCREEN_W - 32) / CHAR_W)
#define ROWS   ((SCREEN_H - BAR_H - 12) / LINE_H - 1) /* the last row is the input */
#define KEEP   128                                    /* lines kept for scrolling back */
#define PROMPT "fla> "
#define INPUT  256
#define PAST   16

typedef struct {
    bool mine; /* typed by the user */
    char text[COLS * 4 + 1];
} row_t;

static row_t rows[KEEP];      /* ring: row i of the log is rows[i % KEEP] */
static int total, back;       /* lines ever written, lines scrolled back */
static char input[INPUT];
static int cursor;            /* byte position in input */
static char past[PAST][INPUT];
static int past_n, past_i;
static lv_obj_t *view;

static void put(const char *s, bool mine)
{
    for(;;) {
        row_t *r = &rows[total++ % KEEP];
        int n = 0, col = 0;
        r->mine = mine;
        while(*s && *s != '\n' && col < COLS) {
            int k = text_step(s);
            if((unsigned char)*s >= 32 && n + k < (int)sizeof r->text) {
                memcpy(r->text + n, s, k);
                n += k;
                col++;
            } else if(*s == '\t' && n + 1 < (int)sizeof r->text) {
                r->text[n++] = ' ';
                col++;
            }
            s += k;
        }
        r->text[n] = 0;
        if(*s == '\n') s++;
        else if(!*s) break;
    }
}

static void out(const char *s)
{
    put(s, false);
}

static void draw(lv_event_t *e)
{
    lv_layer_t *l = lv_event_get_layer(e);
    int y = SCREEN_H - 8 - LINE_H, have = LV_MIN(total, KEEP);
    /* input: shows the part around the cursor when the line is long */
    int room = COLS - (int)strlen(PROMPT) - 1, pos = text_letters(input, cursor), skip = LV_MAX(0, pos - room);
    const char *s = input;
    for(int i = 0; i < skip; i++) s += text_step(s);
    int bytes = 0;
    for(int i = 0; i < room && s[bytes]; i++) bytes += text_step(s + bytes);
    char part[INPUT];
    snprintf(part, sizeof part, "%.*s", bytes, s);
    int x = 16 + (int)strlen(PROMPT) * CHAR_W;
    ui_text(l, &font_mono, 16, y, LV_TEXT_ALIGN_LEFT, C_AMBER, PROMPT);
    ui_text(l, &font_mono, x, y, LV_TEXT_ALIGN_LEFT, C_TEXT, part);
    ui_rect(l, x + (pos - skip) * CHAR_W, y + LINE_H - 4, CHAR_W, 3, C_AMBER);

    for(int i = 1; i <= ROWS && i + back <= have; i++) {
        row_t *r = &rows[(total - i - back) % KEEP];
        ui_text(l, &font_mono, 16, y - i * LINE_H, LV_TEXT_ALIGN_LEFT, r->mine ? C_AMBER : C_TEXT, r->text);
    }
}

static void enter(void)
{
    char line[INPUT + 8], arg[INPUT];
    snprintf(line, sizeof line, PROMPT "%s", input);
    put(line, true);
    if(*input && (!past_n || strcmp(past[(past_n - 1) % PAST], input))) strcpy(past[past_n++ % PAST], input);
    past_i = past_n;
    back = 0;
    switch(shell_run(board_card(), input, out, arg, sizeof arg)) {
        case SHELL_CLEAR: total = 0; break;
        case SHELL_EXIT: sys_home(); break;
        case SHELL_SSH: ssh_start(arg, out); break;
        case SHELL_RUN: {
            const app_t *a = sys_find(arg);
            if(!a) out("Немає такого застосунку");
            else if(!a->open) out("Застосунок ще не готовий");
            else sys_open(a);
            break;
        }
        default: break;
    }
    *input = 0;
    cursor = 0;
}

static void recall(int to)
{
    if(to < 0 || to < past_n - PAST || to > past_n) return;
    past_i = to;
    strcpy(input, to == past_n ? "" : past[to % PAST]);
    cursor = strlen(input);
}

static void key(lv_event_t *e)
{
    uint32_t k = lv_event_get_key(e);
    switch(k) {
        case LV_KEY_ESC: return;
        case LV_KEY_ENTER: enter(); break;
        case LV_KEY_UP: recall(past_i - 1); break;
        case LV_KEY_DOWN: recall(past_i + 1); break;
        case KEY_PGUP: back = LV_MAX(0, LV_MIN(back + ROWS - 1, LV_MIN(total, KEEP) - ROWS)); break;
        case KEY_PGDN: back = LV_MAX(0, back - ROWS + 1); break;
        default:
            if(ui_type(input, INPUT, &cursor, k) == TYPE_CHANGED) back = 0;
    }
    lv_obj_invalidate(view);
}

void console_open(lv_obj_t *body)
{
    if(!total) out("flaOS " FLA_VERSION ". Список команд: help");
    if(ssh_server()) {
        char s[128];
        snprintf(s, sizeof s, "Під’єднано %.60s. Повернутися: ssh", ssh_server());
        out(s);
    }
    view = sys_canvas(body, draw, key, NULL);
}
