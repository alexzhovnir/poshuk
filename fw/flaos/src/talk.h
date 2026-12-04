#pragma once
/* A conversation: what was said above, a line to type in below. Lines that start with "> " are mine. */
#include "lvgl.h"

typedef struct {
    char log[24000], input[400];
    int cursor, limit;                  /* limit = bytes in the input, 0 = all */
    int up;                             /* rows scrolled back */
} talk_t;

void talk_add(talk_t *t, const char *text);     /* goes on in the same line */
void talk_line(talk_t *t, const char *text);    /* starts a new line */
void talk_draw(lv_layer_t *l, talk_t *t);
/* Returns true when Enter was pressed with a text. Take it and call talk_sent. */
bool talk_key(talk_t *t, uint32_t key);
void talk_sent(talk_t *t);              /* moves the input to the log */
