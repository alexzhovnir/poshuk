#include "term.h"
#include <stdio.h>
#include <string.h>

enum { TEXT, ESC, CSI, STRING, STRING_ESC, CHARSET, SKIP };

static int clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static void touch(term_t *t, int from, int to)
{
    if(from < t->from) t->from = from;
    if(to > t->to) t->to = to;
}

static void blank(term_t *t, int y, int from, int to)
{
    cell_t c = {' ', 0, t->at.pen.bg, t->at.pen.attr & CELL_BG};
    for(int x = from; x < to; x++) t->now[y][x] = c;
    touch(t, y, y);
}

/* Moves the rows from..bottom by n, up when n > 0 */
static void scroll(term_t *t, int from, int n)
{
    int rows = t->bottom - from + 1, k = clamp(n < 0 ? -n : n, 0, rows);
    memmove(t->now[n > 0 ? from : from + k], t->now[n > 0 ? from + k : from], (rows - k) * sizeof t->now[0]);
    for(int i = 0; i < k; i++) blank(t, n > 0 ? t->bottom - i : from + i, 0, TERM_W);
    touch(t, from, t->bottom);
}

static void down(term_t *t)
{
    if(t->at.y == t->bottom) {
        if(!t->top && !t->alt) memcpy(t->past[t->past_n++ % TERM_KEEP], t->now[0], sizeof t->now[0]);
        scroll(t, t->top, 1);
    } else if(t->at.y < TERM_H - 1) t->at.y++;
}

static void up(term_t *t)
{
    if(t->at.y == t->top) scroll(t, t->top, -1);
    else if(t->at.y) t->at.y--;
}

static int width(uint32_t c)
{
    if((c >= 0x300 && c < 0x370) || (c >= 0x200B && c < 0x2010) || (c >= 0xFE00 && c < 0xFE10)) return 0;
    if((c >= 0x1100 && c < 0x1160) || (c >= 0x2E80 && c < 0xA4D0) || (c >= 0xAC00 && c < 0xD7A4) || (c >= 0xF900 && c < 0xFB00) ||
       (c >= 0xFF00 && c < 0xFF61) || (c >= 0x1F300 && c < 0x1FB00) || (c >= 0x20000 && c < 0x40000)) return 2;
    return 1;
}

static void letter(term_t *t, uint32_t c)
{
    /* line drawing of vt100, from ` to ~ */
    static const uint16_t lines[] = {0x25C6, 0x2592, ' ', ' ', ' ', ' ', 0xB0, 0xB1, ' ', ' ', 0x2518, 0x2510, 0x250C, 0x2514, 0x253C, 0x2500,
        0x2500, 0x2500, 0x2500, 0x2500, 0x251C, 0x2524, 0x2534, 0x252C, 0x2502, 0x2264, 0x2265, 0x3C0, 0x2260, 0xA3, 0xB7};
    if(t->at.lines[t->at.set] && c >= '`' && c <= '~') c = lines[c - '`'];
    int w = width(c);
    if(!w) return;
    if(t->at.x + w > TERM_W) {
        if(t->wrap) {
            t->at.x = 0;
            down(t);
        } else t->at.x = TERM_W - w;
    }
    cell_t *row = t->now[t->at.y];
    if(t->insert) memmove(row + t->at.x + w, row + t->at.x, (TERM_W - t->at.x - w) * sizeof *row);
    t->last = c > 0xFFFF ? '?' : c;
    for(int i = 0; i < w; i++) {
        row[t->at.x] = t->at.pen;
        row[t->at.x++].ch = i ? 0 : t->last;
    }
    touch(t, t->at.y, t->at.y);
}

static int cube(int v) { return v < 48 ? 0 : v < 115 ? 1 : (clamp(v, 0, 255) - 35) / 40; }

static void colours(term_t *t)
{
    cell_t *p = &t->at.pen;
    for(int i = 0; i < t->args; i++) {
        int a = t->arg[i], c = -1;
        bool back = a / 10 == 4 || a / 10 == 10;
        if(a == 0) *p = (cell_t){' '};
        else if(a == 1) p->attr |= CELL_BOLD;
        else if(a == 2) p->attr |= CELL_DIM;
        else if(a == 4) p->attr |= CELL_LINE;
        else if(a == 7) p->attr |= CELL_SWAP;
        else if(a == 22) p->attr &= ~(CELL_BOLD | CELL_DIM);
        else if(a == 24) p->attr &= ~CELL_LINE;
        else if(a == 27) p->attr &= ~CELL_SWAP;
        else if(a == 39) p->attr &= ~CELL_FG;
        else if(a == 49) p->attr &= ~CELL_BG;
        else if((a >= 30 && a < 38) || (a >= 40 && a < 48)) c = a % 10;
        else if((a >= 90 && a < 98) || (a >= 100 && a < 108)) c = a % 10 + 8;
        else if((a == 38 || a == 48) && i + 2 < t->args && t->arg[i + 1] == 5) c = t->arg[i += 2] & 255;
        else if((a == 38 || a == 48) && i + 4 < t->args && t->arg[i + 1] == 2) {
            c = 16 + cube(t->arg[i + 2]) * 36 + cube(t->arg[i + 3]) * 6 + cube(t->arg[i + 4]);
            i += 4;
        }
        if(c < 0) continue;
        if(back) p->bg = c, p->attr |= CELL_BG;
        else p->fg = c, p->attr |= CELL_FG;
    }
}

static void swap(term_t *t, bool alt)
{
    if(t->alt == alt) return;
    static cell_t row[TERM_W];
    for(int y = 0; y < TERM_H; y++) {
        memcpy(row, t->now[y], sizeof row);
        memcpy(t->now[y], t->other[y], sizeof row);
        memcpy(t->other[y], row, sizeof row);
    }
    t->alt = alt;
    touch(t, 0, TERM_H - 1);
    if(alt) for(int y = 0; y < TERM_H; y++) blank(t, y, 0, TERM_W);
}

static void mode(term_t *t, bool on)
{
    for(int i = 0; i < t->args; i++) {
        int a = t->arg[i];
        if(!t->mark) {
            if(a == 4) t->insert = on;
        } else if(t->mark != '?') return;
        else if(a == 1) t->keypad = on;
        else if(a == 7) t->wrap = on;
        else if(a == 25) t->hidden = !on;
        else if(a == 47 || a == 1047) swap(t, on);
        else if(a == 1049) {
            if(on == t->alt) continue;
            if(on) t->saved_other = t->at;
            swap(t, on);
            if(!on) t->at = t->saved_other;
        }
    }
}

static void command(term_t *t, char c)
{
    int a = t->arg[0], n = a ? a : 1, x = clamp(t->at.x, 0, TERM_W - 1), y = t->at.y;
    char s[32];
    if(t->args < 16) t->args++;
    if(c == 'h' || c == 'l') {
        mode(t, c == 'h');
        return;
    }
    if(c == 'c' && t->reply && t->mark != '=') t->reply(t->mark ? "\033[>0;10;1c" : "\033[?6c");
    if(t->mark) return;
    cell_t *row = t->now[y];
    switch(c) {
        case 'm': colours(t); return;       /* the cursor may wait for a new row */
        case 'A': y = clamp(y - n, y >= t->top ? t->top : 0, y); break;
        case 'B': case 'e': y = clamp(y + n, y, y <= t->bottom ? t->bottom : TERM_H - 1); break;
        case 'C': case 'a': x += n; break;
        case 'D': x -= n; break;
        case 'E': x = 0; y += n; break;
        case 'F': x = 0; y -= n; break;
        case 'G': case '`': x = n - 1; break;
        case 'd': y = n - 1; break;
        case 'H': case 'f': y = n - 1; x = (t->arg[1] ? t->arg[1] : 1) - 1; break;
        case 'J':
            if(a == 3) t->past_n = 0;
            for(int i = 0; i < TERM_H && a < 3; i++)
                if(a == 2 || (a == 0 && i > y) || (a == 1 && i < y)) blank(t, i, 0, TERM_W);
            if(a > 1) break;
            /* fall through */
        case 'K': if(a < 3) blank(t, y, a ? 0 : x, a == 1 ? x + 1 : TERM_W); break;
        case 'L': case 'M': if(y >= t->top && y <= t->bottom) scroll(t, y, c == 'M' ? n : -n); x = 0; break;
        case 'S': scroll(t, t->top, n); break;
        case 'T': scroll(t, t->top, -n); break;
        case 'P': case '@':
            n = clamp(n, 1, TERM_W - x);
            memmove(row + (c == 'P' ? x : x + n), row + (c == 'P' ? x + n : x), (TERM_W - x - n) * sizeof *row);
            if(c == 'P') blank(t, y, TERM_W - n, TERM_W);
            else blank(t, y, x, x + n);
            break;
        case 'X': blank(t, y, x, clamp(x + n, 0, TERM_W)); break;
        case 'b': for(n = clamp(n, 1, TERM_W * TERM_H); n && t->last; n--) letter(t, t->last); return;
        case 'r': {
            int top = n - 1, bottom = (t->arg[1] ? clamp(t->arg[1], 1, TERM_H) : TERM_H) - 1;
            if(top >= bottom) return;
            t->top = top;
            t->bottom = bottom;
            x = y = 0;
            break;
        }
        case 's': t->saved = t->at; return;
        case 'u': t->at = t->saved; return;
        case 'n':
            snprintf(s, sizeof s, a == 6 ? "\033[%d;%dR" : "\033[0n", y + 1, x + 1);
            if(t->reply && (a == 5 || a == 6)) t->reply(s);
            return;
        default: return;
    }
    t->at.x = clamp(x, 0, TERM_W - 1);
    t->at.y = clamp(y, 0, TERM_H - 1);
}

static void escape(term_t *t, char c)
{
    t->state = TEXT;
    switch(c) {
        case '[':
            t->state = CSI;
            t->args = t->mark = 0;
            memset(t->arg, 0, sizeof t->arg);
            break;
        case ']': case 'P': case '^': case '_': case 'X': t->state = STRING; break;
        case '(': case ')': t->state = CHARSET; t->mark = c; break;
        case '*': case '+': case '#': case '%': case ' ': t->state = SKIP; break;
        case '7': t->saved = t->at; break;
        case '8': t->at = t->saved; break;
        case 'D': down(t); break;
        case 'E': t->at.x = 0; down(t); break;
        case 'M': up(t); break;
        case 'c': term_reset(t); break;
    }
}

static void control(term_t *t, uint8_t c)
{
    if(c == '\r') t->at.x = 0;
    else if(c == '\n' || c == 11 || c == 12) down(t);
    else if(c == '\b') t->at.x = clamp(clamp(t->at.x, 0, TERM_W - 1) - 1, 0, TERM_W);
    else if(c == '\t') t->at.x = clamp((t->at.x / 8 + 1) * 8, 0, TERM_W - 1);
    else if(c == 14 || c == 15) t->at.set = c == 14;
    else if(c == 27) t->state = ESC;
}

static void text(term_t *t, uint8_t c)
{
    if(t->need && (c & 0xC0) == 0x80) {
        t->code = t->code << 6 | (c & 63);
        if(!--t->need) letter(t, t->code);
        return;
    }
    if(t->need) letter(t, '?');         /* a broken letter */
    t->need = 0;
    if(c < 32) control(t, c);
    else if(c < 127) letter(t, c);
    else if(c >= 0xC2 && c < 0xF5) {
        t->need = c < 0xE0 ? 1 : c < 0xF0 ? 2 : 3;
        t->code = c & (0x3F >> t->need);
    } else if(c != 127) letter(t, '?');
}

static void byte(term_t *t, uint8_t c)
{
    if(c == 24 || c == 26) t->state = TEXT; /* cancels a sequence */
    else if(t->state == STRING || t->state == STRING_ESC) {
        if(c == 7 || (t->state == STRING_ESC && c == '\\')) t->state = TEXT;
        else t->state = c == 27 ? STRING_ESC : STRING;
    } else if(t->state == TEXT) text(t, c);
    else if(c < 32) control(t, c);
    else if(t->state == ESC) escape(t, c);
    else if(t->state == CHARSET) {
        t->at.lines[t->mark == ')'] = c == '0';
        t->state = TEXT;
    } else if(t->state == SKIP) t->state = TEXT;
    else if(c >= '0' && c <= '9') {
        if(t->arg[t->args] < 10000) t->arg[t->args] = t->arg[t->args] * 10 + c - '0';
    } else if(c == ';' || c == ':') {
        if(t->args < 15) t->args++;
    } else if(c < '@') t->mark = c;     /* ? > = < ! and space: not a common command */
    else {
        t->state = TEXT;
        command(t, c);
    }
}

void term_put(term_t *t, const void *data, size_t len)
{
    touch(t, t->at.y, t->at.y);         /* the cursor leaves this row */
    for(const uint8_t *p = data; len; len--) byte(t, *p++);
    touch(t, t->at.y, t->at.y);
}

void term_reset(term_t *t)
{
    void (*reply)(const char *) = t->reply;
    memset(t, 0, sizeof *t);
    t->reply = reply;
    t->wrap = true;
    t->bottom = TERM_H - 1;
    t->at.pen.ch = ' ';
    t->saved = t->saved_other = t->at;
    for(int y = 0; y < TERM_H; y++) blank(t, y, 0, TERM_W);
    memcpy(t->other, t->now, sizeof t->now);
}

int term_back(const term_t *t)
{
    return t->alt ? 0 : clamp(t->past_n, 0, TERM_KEEP);
}

const cell_t *term_row(const term_t *t, int y, int back)
{
    return y >= back ? t->now[y - back] : t->past[(t->past_n + y - back) % TERM_KEEP];
}
