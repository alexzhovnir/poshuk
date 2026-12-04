#pragma once
/* Built-in games. games.c shows the list, keeps the records and runs one game at a time. */
#include "lvgl.h"

typedef struct {
    const char *id, *name, *hint;
    void (*start)(void);
    int (*tick)(void);                  /* optional: one step, returns ms until the next one */
    void (*key)(uint32_t key);
    void (*draw)(lv_layer_t *l);
    void (*click)(int x, int y);        /* optional */
    void (*stop)(void);                 /* optional: frees memory */
    bool full;                          /* takes the whole screen and redraws its own parts */
} game_t;

extern const game_t game_snake, game_blocks, game_2048, game_mines, game_tanks;
extern lv_obj_t *game_view;
extern int game_score;
extern const char *game_over;           /* set it to end the game: says how it ended */
