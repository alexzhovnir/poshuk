#include "board.h"
#include "games.h"
#include "ui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CELL 20
#define W    10
#define H    20
#define X    ((SCREEN_W - W * CELL) / 2)
#define Y    (BAR_H + 3)

/* 4x4 boxes, one bit per cell, the first rotation; the others are computed */
static const uint16_t shapes[7] = {0x00F0, 0x0660, 0x0270, 0x0470, 0x0170, 0x0360, 0x0630};
static uint8_t field[H][W];
static int piece, next, rot, px, py, lines;

static bool cell(int p, int r, int x, int y)
{
    for(; r; r--) {                     /* a quarter turn back */
        int t = x;
        x = y;
        y = 3 - t;
    }
    return shapes[p] >> (y * 4 + x) & 1;
}

static bool fits(int r, int x, int y)
{
    for(int i = 0; i < 16; i++) {
        int cx = x + i % 4, cy = y + i / 4;
        if(cell(piece, r, i % 4, i / 4) && (cx < 0 || cx >= W || cy >= H || (cy >= 0 && field[cy][cx]))) return false;
    }
    return true;
}

static void spawn(void)
{
    piece = next;
    next = rand() % 7;
    rot = 0;
    px = 3;
    py = -1;
    if(!fits(rot, px, py)) game_over = "Места нет.";
}

static void start(void)
{
    memset(field, 0, sizeof field);
    lines = 0;
    next = rand() % 7;
    spawn();
}

static void land(void)
{
    for(int i = 0; i < 16; i++)
        if(cell(piece, rot, i % 4, i / 4) && py + i / 4 >= 0) field[py + i / 4][px + i % 4] = 1 + piece % 3;
    int full = 0;
    for(int y = 0; y < H; y++) {
        if(memchr(field[y], 0, W)) continue;
        memmove(field[1], field[0], y * W);
        memset(field[0], 0, W);
        full++;
    }
    static const int points[] = {0, 100, 300, 500, 800};
    game_score += points[full] * (lines / 10 + 1);
    lines += full;
    spawn();
}

static int tick(void)
{
    if(fits(rot, px, py + 1)) py++;
    else land();
    return LV_MAX(80, 600 - lines / 10 * 60);
}

static void key(uint32_t k)
{
    if(k == LV_KEY_LEFT && fits(rot, px - 1, py)) px--;
    if(k == LV_KEY_RIGHT && fits(rot, px + 1, py)) px++;
    if(k == LV_KEY_DOWN && fits(rot, px, py + 1)) py++;
    if(k == LV_KEY_UP) {
        static const int shift[] = {0, -1, 1, -2, 2};   /* next to a wall the piece moves aside */
        for(int i = 0; i < 5; i++)
            if(fits((rot + 1) % 4, px + shift[i], py)) {
                rot = (rot + 1) % 4;
                px += shift[i];
                break;
            }
    }
    if(k == ' ' || k == LV_KEY_ENTER) {
        while(fits(rot, px, py + 1)) py++;
        land();
    }
}

static void box(lv_layer_t *l, int x, int y, int c)
{
    ui_rect(l, x + 1, y + 1, CELL - 2, CELL - 2, c == 1 ? C_AMBER : c == 2 ? C_MINT : C_TEXT);
}

static void draw(lv_layer_t *l)
{
    char s[32];
    ui_rect(l, X - 1, Y - 1, W * CELL + 2, H * CELL + 2, C_LINE);
    ui_rect(l, X, Y, W * CELL, H * CELL, C_BACK);
    for(int i = 0; i < W * H; i++)
        if(field[i / W][i % W]) box(l, X + i % W * CELL, Y + i / W * CELL, field[i / W][i % W]);
    ui_text(l, &font_ui, X + W * CELL + 40, Y + 10, LV_TEXT_ALIGN_LEFT, C_DIM, "Дальше");
    for(int i = 0; i < 16; i++) {
        if(cell(piece, rot, i % 4, i / 4) && py + i / 4 >= 0) box(l, X + (px + i % 4) * CELL, Y + (py + i / 4) * CELL, 1 + piece % 3);
        if(cell(next, 0, i % 4, i / 4)) box(l, X + W * CELL + 40 + i % 4 * CELL, Y + 40 + i / 4 * CELL, 1 + next % 3);
    }
    snprintf(s, sizeof s, "Линии: %d", lines);
    ui_text(l, &font_ui, X + W * CELL + 40, Y + 140, LV_TEXT_ALIGN_LEFT, C_DIM, s);
}

const game_t game_blocks = {"blocks", "Блоки", "Вверх: повернуть   Пробел: бросить", start, tick, key, draw, NULL};
