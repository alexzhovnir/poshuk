/* Calculator: the answer appears while you type, Enter keeps it. */
#include "board.h"
#include "eval.h"
#include "sys.h"
#include "ui.h"
#include <stdio.h>
#include <string.h>

#define INPUT 100
#define PAD_X 400
#define PAD_W 76
#define PAD_H 104
#define PAD_Y (BAR_H + 12)
#define WIDTH (PAD_X - 32)
#define COLS  (WIDTH / 12 - 1)
#define OLD   8                         /* kept answers */

static const char pad[] = "789/<456*(123-)0,%+=";

static lv_obj_t *view;
static char input[INPUT], old[OLD][INPUT + 40];
static int cursor;
static bool answer;                     /* the input is the last answer: a digit starts a new one */
static const char *error;               /* shown until the next key */

static void draw(lv_event_t *e)
{
    lv_layer_t *l = lv_event_get_layer(e);
    for(int i = 0; i < OLD; i++) {
        int bytes = strlen(old[i]);     /* only Latin letters here */
        ui_text(l, &font_mono, 16, PAD_Y + i * 30, LV_TEXT_ALIGN_LEFT, C_DIM, old[i] + LV_MAX(0, bytes - COLS));
    }
    int y = PAD_Y + OLD * 30 + 10;
    ui_rect(l, 16, y, WIDTH, 1, C_LINE);
    ui_field(l, 16, y + 18, COLS, input, cursor);
    char out[64] = "";
    if(!error && !answer && eval(input, out, sizeof out)) *out = 0;
    const char *s = error ? error : answer ? input : out;
    lv_point_t size;
    lv_text_get_size(&size, s, &font_big, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    bool big = size.x <= WIDTH;
    ui_text(l, big && !error ? &font_big : &font_mid, 16 + WIDTH, y + (big && !error ? 66 : 90), LV_TEXT_ALIGN_RIGHT,
            error || answer ? C_AMBER : C_TEXT, s);

    for(int i = 0; i < 20; i++) {
        int x = PAD_X + i % 5 * PAD_W;
        y = PAD_Y + i / 5 * PAD_H;
        char key[2] = {pad[i]};
        lv_color_t on = ui_button(l, x, y, PAD_W - 4, PAD_H - 4, *key == '=', C_FAR);
        ui_text(l, &font_mid, x + PAD_W / 2 - 2, y + 34, LV_TEXT_ALIGN_CENTER,
                *key == '=' ? on : strchr("0123456789,", *key) ? C_TEXT : C_AMBER, key);
    }
}

static void press(uint32_t k)
{
    char out[64];
    lv_obj_invalidate(view);
    error = NULL;
    if(k == LV_KEY_ENTER || k == '=') {
        if(!*input || answer || (error = eval(input, out, sizeof out))) return;
        memmove(old, old[1], sizeof old - sizeof *old);
        snprintf(old[OLD - 1], sizeof *old, "%s = %s", input, out);
        strcpy(input, out);
        cursor = strlen(input);
        answer = true;
        return;
    }
    if(k == LV_KEY_DEL || (answer && (k == LV_KEY_BACKSPACE || (k < 128 && strchr("0123456789,.(", k))))) {
        *input = cursor = 0;
        answer = false;
        if(k == LV_KEY_DEL || k == LV_KEY_BACKSPACE) return;
    }
    if(k >= 32 && k != LV_KEY_DEL && (k > 126 || !strchr("0123456789,.()%+-*/ ", k))) return;
    if(ui_type(input, INPUT, &cursor, k) != TYPE_NONE) answer = false;
}

static void key(lv_event_t *e)
{
    press(lv_event_get_key(e));
}

static void click(int x, int y)
{
    if(x < PAD_X || y < PAD_Y) return;
    int col = (x - PAD_X) / PAD_W, row = (y - PAD_Y) / PAD_H;
    if(col > 4 || row > 3) return;
    char c = pad[row * 5 + col];
    press(c == '<' ? LV_KEY_BACKSPACE : (uint32_t)c);
}

void calc_open(lv_obj_t *body)
{
    error = NULL;
    view = sys_canvas(body, draw, key, click);
}
