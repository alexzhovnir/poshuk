#include "board.h"
#include "games.h"
#include "ui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CELL 98
#define X    ((SCREEN_W - 4 * CELL) / 2)
#define Y    (BAR_H + 7)

static int grid[16];

static void add(void)
{
    int at;
    do at = rand() % 16;
    while(grid[at]);
    grid[at] = rand() % 10 ? 2 : 4;
}

static void start(void)
{
    memset(grid, 0, sizeof grid);
    add();
    add();
}

/* Moves the four cells from, from + step... towards from. Returns true if something moved. */
static bool slide(int *g, int from, int step, int *score)
{
    int out[4] = {0}, n = 0;
    bool joined = false, moved = false;
    for(int i = 0; i < 4; i++) {
        int v = g[from + i * step];
        if(!v) continue;
        if(n && out[n - 1] == v && !joined) {
            *score += out[n - 1] *= 2;
            joined = true;
        } else {
            out[n++] = v;
            joined = false;
        }
    }
    for(int i = 0; i < 4; i++) {
        moved |= g[from + i * step] != out[i];
        g[from + i * step] = out[i];
    }
    return moved;
}

static bool move(int *g, int d, int *score)     /* left, right, up, down */
{
    static const int from[] = {0, 3, 0, 12}, next[] = {4, 4, 1, 1}, step[] = {1, -1, 4, -4};
    bool moved = false;
    for(int i = 0; i < 4; i++) moved |= slide(g, from[d] + i * next[d], step[d], score);
    return moved;
}

static void key(uint32_t k)
{
    int d = k == LV_KEY_LEFT ? 0 : k == LV_KEY_RIGHT ? 1 : k == LV_KEY_UP ? 2 : k == LV_KEY_DOWN ? 3 : -1;
    if(d < 0 || !move(grid, d, &game_score)) return;
    add();
    for(d = 0; d < 4; d++) {
        int copy[16], none = 0;
        memcpy(copy, grid, sizeof copy);
        if(move(copy, d, &none)) return;
    }
    game_over = "Ходів немає.";
}

static void draw(lv_layer_t *l)
{
    for(int i = 0; i < 16; i++) {
        int x = X + i % 4 * CELL, y = Y + i / 4 * CELL, power = 0;
        for(int v = grid[i]; v > 1; v /= 2) power++;
        ui_rect(l, x, y, CELL - 6, CELL - 6, power ? lv_color_mix(C_AMBER, C_CELL, LV_MIN(255, 10 + power * 22)) : C_CELL);
        char s[8];
        snprintf(s, sizeof s, "%d", grid[i]);
        if(power) ui_text(l, &font_mid, x + CELL / 2 - 3, y + 30, LV_TEXT_ALIGN_CENTER, power > 5 ? C_BACK : C_TEXT, s);
    }
}

const game_t game_2048 = {"2048", "2048", "Стрілки: зсунути", start, NULL, key, draw, NULL};
