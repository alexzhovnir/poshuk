#include "board.h"
#include "games.h"
#include "ui.h"
#include <stdlib.h>
#include <string.h>

#define CELL 20
#define W    38
#define H    20
#define X    ((SCREEN_W - W * CELL) / 2)
#define Y    (BAR_H + 3)

static int16_t body[W * H];             /* head first */
static int len, dir, food, turns[2], turn_n; /* two turns can wait: quick corners */

static bool on(int cell, int n)
{
    for(int i = 0; i < n; i++)
        if(body[i] == cell) return true;
    return false;
}

static void feed(void)
{
    do food = rand() % (W * H);
    while(on(food, len));
}

static void start(void)
{
    len = 4;
    dir = turn_n = 0;
    for(int i = 0; i < len; i++) body[i] = H / 2 * W + 10 - i;
    feed();
}

static int tick(void)
{
    static const int dx[] = {1, 0, -1, 0}, dy[] = {0, 1, 0, -1};
    if(turn_n) {
        dir = turns[0];
        turns[0] = turns[1];
        turn_n--;
    }
    int x = body[0] % W + dx[dir], y = body[0] / W + dy[dir], to = y * W + x;
    if(x < 0 || y < 0 || x >= W || y >= H || on(to, len - 1)) { /* the tail moves away */
        game_over = "Врізалася.";
        return 400;
    }
    bool eat = to == food;
    if(eat) len++;
    memmove(body + 1, body, (len - 1) * sizeof *body);
    body[0] = to;
    if(eat) {
        game_score++;
        if(len == W * H) game_over = "Поле заповнено!";
        else feed();
    }
    return LV_MAX(60, 140 - game_score * 2);
}

static void key(uint32_t k)
{
    int d = k == LV_KEY_RIGHT ? 0 : k == LV_KEY_DOWN ? 1 : k == LV_KEY_LEFT ? 2 : k == LV_KEY_UP ? 3 : -1;
    int last = turn_n ? turns[turn_n - 1] : dir;
    if(d < 0 || turn_n == 2 || d % 2 == last % 2) return;
    turns[turn_n++] = d;
}

static void draw(lv_layer_t *l)
{
    ui_rect(l, X - 1, Y - 1, W * CELL + 2, H * CELL + 2, C_LINE);
    ui_rect(l, X, Y, W * CELL, H * CELL, C_BACK);
    ui_rect(l, X + food % W * CELL + 4, Y + food / W * CELL + 4, CELL - 8, CELL - 8, C_MINT);
    for(int i = 0; i < len; i++)
        ui_rect(l, X + body[i] % W * CELL + 1, Y + body[i] / W * CELL + 1, CELL - 2, CELL - 2, i ? C_AMBER : C_TEXT);
}

const game_t game_snake = {"snake", "Змійка", "Стрілки: повернути", start, tick, key, draw, NULL};
