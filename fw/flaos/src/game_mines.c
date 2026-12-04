#include "board.h"
#include "games.h"
#include "ui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CELL  40
#define W     18
#define H     10
#define MINES 28
#define X     ((SCREEN_W - W * CELL) / 2)
#define Y     (BAR_H + 3)

enum { MINE = 1, OPEN = 2, FLAG = 4 };
static uint8_t field[W * H];
static int at, opened;                  /* at = the cursor */

static int around(int c)                /* mines next to it */
{
    int n = 0;
    for(int i = 0; i < 9; i++) {
        int x = c % W + i % 3 - 1, y = c / W + i / 3 - 1;
        if(i == 4 || x < 0 || y < 0 || x >= W || y >= H) continue;
        n += field[y * W + x] & MINE;
    }
    return n;
}

static void start(void)
{
    memset(field, 0, sizeof field);
    at = H / 2 * W + W / 2;
    opened = 0;
}

static void flood(int c)                /* the mines are known, an empty place opens its neighbours */
{
    static int16_t queue[W * H];
    int n = 0;
    queue[n++] = c;
    field[c] |= OPEN;
    for(int i = 0; i < n; i++) {
        opened++;
        if(around(queue[i])) continue;
        for(int k = 0; k < 9; k++) {
            int x = queue[i] % W + k % 3 - 1, y = queue[i] / W + k / 3 - 1, to = y * W + x;
            if(x < 0 || y < 0 || x >= W || y >= H || field[to]) continue;
            field[to] |= OPEN;
            queue[n++] = to;
        }
    }
}

static void dig(int c)
{
    if(field[c] & (OPEN | FLAG)) return;
    if(!opened)                         /* the first step and its neighbours are safe */
        for(int n = 0; n < MINES;) {
            int m = rand() % (W * H);
            if((field[m] & MINE) || (abs(m % W - c % W) < 2 && abs(m / W - c / W) < 2)) continue;
            field[m] |= MINE;
            n++;
        }
    if(field[c] & MINE) {
        field[c] |= OPEN;
        game_over = "Міна!";
        return;
    }
    flood(c);
    game_score = opened;
    if(opened == W * H - MINES) game_over = "Поле чисте!";
}

static void key(uint32_t k)
{
    if(k == LV_KEY_LEFT && at % W) at--;
    if(k == LV_KEY_RIGHT && at % W < W - 1) at++;
    if(k == LV_KEY_UP && at >= W) at -= W;
    if(k == LV_KEY_DOWN && at < W * H - W) at += W;
    if(k == LV_KEY_ENTER) dig(at);
    if(k == ' ' && !(field[at] & OPEN)) field[at] ^= FLAG;
}

static void click(int x, int y)
{
    if(x < X || y < Y || x >= X + W * CELL || y >= Y + H * CELL) return;
    at = (y - Y) / CELL * W + (x - X) / CELL;
    dig(at);
}

static void draw(lv_layer_t *l)
{
    for(int c = 0; c < W * H; c++) {
        int x = X + c % W * CELL, y = Y + c / W * CELL, n = around(c);
        bool open = field[c] & OPEN, mine = (field[c] & MINE) && game_over;
        if(c == at) ui_rect(l, x, y, CELL, CELL, C_AMBER);
        ui_rect(l, x + 2, y + 2, CELL - 4, CELL - 4, open ? C_BACK : lv_color_hex(0x2E2412));
        char s[4];
        snprintf(s, sizeof s, "%d", n);
        if(mine) ui_rect(l, x + 13, y + 13, CELL - 26, CELL - 26, open ? C_AMBER : C_TEXT);
        else if(open && n) ui_text(l, &font_mid, x + CELL / 2, y + 4, LV_TEXT_ALIGN_CENTER, n == 1 ? C_DIM : n == 2 ? C_MINT : C_AMBER, s);
        if(field[c] & FLAG && !mine) ui_text(l, &font_mid, x + CELL / 2, y + 4, LV_TEXT_ALIGN_CENTER, C_AMBER, "!");
    }
}

const game_t game_mines = {"mines", "Сапер", "Enter: відкрити   Пробіл: прапорець", start, NULL, key, draw, click};
