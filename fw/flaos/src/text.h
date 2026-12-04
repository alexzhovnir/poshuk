#pragma once
/* UTF-8 text in rows of equal letters. No screen here, so it can be tested. */

int text_step(const char *s);                     /* bytes in the letter at s */
int text_prev(const char *s, int pos);            /* start of the letter before pos */
int text_letters(const char *s, int bytes);
/* Bytes shown in the row that starts at s. next = bytes to the next row, 0 for the last one. */
int text_row(const char *s, int cols, int *next);
int text_row_start(const char *s, int pos, int cols, int *row); /* start and number of the row with pos */
int text_move(const char *s, int pos, int cols, int rows);      /* cursor up (-) or down (+) */
int text_place(const char *s, int cols, int row, int col);       /* nearest letter to that place */
int text_row_end(const char *s, int pos, int cols);
