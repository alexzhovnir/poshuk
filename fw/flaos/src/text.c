#include "text.h"

int text_step(const char *s)
{
    int n = 1;
    if(!*s) return 0;
    while(((unsigned char)s[n] & 0xC0) == 0x80) n++;
    return n;
}

int text_prev(const char *s, int pos)
{
    while(pos && ((unsigned char)s[--pos] & 0xC0) == 0x80) {}
    return pos;
}

int text_letters(const char *s, int bytes)
{
    int n = 0;
    for(int i = 0; i < bytes && s[i]; i += text_step(s + i)) n++;
    return n;
}

int text_row(const char *s, int cols, int *next)
{
    int n = 0, space = -1;
    for(int col = 0; col < cols && s[n] && s[n] != '\n'; col++) {
        if(s[n] == ' ') space = n;
        n += text_step(s + n);
    }
    if(!s[n]) *next = 0;
    else if(s[n] == '\n' || s[n] == ' ') *next = n + 1;
    else if(space >= 0) {
        n = space;
        *next = n + 1;
    } else *next = n; /* a word longer than the row */
    return n;
}

int text_row_start(const char *s, int pos, int cols, int *row)
{
    int start = 0, next, r = 0;
    for(;;) {
        text_row(s + start, cols, &next);
        if(!next || pos < start + next) break;
        start += next;
        r++;
    }
    if(row) *row = r;
    return start;
}

static int in_row(const char *s, int start, int cols, int col)
{
    int next, n = text_row(s + start, cols, &next), p = start;
    while(col-- > 0 && p < start + n) p += text_step(s + p);
    if(next && next == n && p == start + n) p = text_prev(s, p); /* that place belongs to the next row */
    return p;
}

int text_move(const char *s, int pos, int cols, int rows)
{
    int start = text_row_start(s, pos, cols, 0), col = text_letters(s + start, pos - start), next;
    for(; rows > 0; rows--) {
        text_row(s + start, cols, &next);
        if(!next) break;
        start += next;
    }
    for(; rows < 0 && start; rows++) start = text_row_start(s, start - 1, cols, 0);
    return in_row(s, start, cols, col);
}

int text_place(const char *s, int cols, int row, int col)
{
    return in_row(s, text_move(s, 0, cols, row), cols, col);
}

int text_row_end(const char *s, int pos, int cols)
{
    return in_row(s, text_row_start(s, pos, cols, 0), cols, cols);
}
