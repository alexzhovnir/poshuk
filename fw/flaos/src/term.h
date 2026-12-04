#pragma once
/* Terminal like xterm: takes the bytes of a server, keeps the picture. No screen here, so it can be tested. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TERM_W    80
#define TERM_H    24
#define TERM_KEEP 300                   /* rows kept for scrolling back */

enum { CELL_BOLD = 1, CELL_DIM = 2, CELL_LINE = 4, CELL_SWAP = 8, CELL_FG = 16, CELL_BG = 32 }; /* FG, BG: own colour */

typedef struct {
    uint16_t ch;                        /* 0 = second half of a wide letter */
    uint8_t fg, bg, attr;               /* colours of xterm, 0-255 */
} cell_t;

typedef struct { int x, y; cell_t pen; bool lines[2]; int set; } term_pen_t;

typedef struct {
    cell_t now[TERM_H][TERM_W], other[TERM_H][TERM_W], past[TERM_KEEP][TERM_W];
    int past_n;                         /* rows ever scrolled away */
    term_pen_t at, saved, saved_other;  /* x = TERM_W: the next letter goes to a new row */
    int top, bottom;                    /* rows that scroll */
    bool alt, hidden, wrap, insert, keypad; /* alt: full-screen program. keypad: arrows have other codes */
    int from, to;                       /* changed rows, from > to = none. The reader resets them. */
    void (*reply)(const char *s);       /* answers for the server, may be NULL */
    int state, arg[16], args, need;     /* of the sequence that is being read */
    char mark;
    uint32_t code;
    uint16_t last;
} term_t;

void term_reset(term_t *t);             /* keeps reply */
void term_put(term_t *t, const void *data, size_t len);
const cell_t *term_row(const term_t *t, int y, int back); /* back = rows scrolled back */
int term_back(const term_t *t);         /* how far it can scroll back */
