#include "term.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static term_t t;
static int bad;
static char answer[64];

static void reply(const char *s) { snprintf(answer, sizeof answer, "%s", s); }

/* Row y must start with want and be empty after it */
static void row(const char *what, int y, int back, const char *want)
{
    char s[TERM_W * 3 + 1];
    int n = 0;
    const cell_t *r = term_row(&t, y, back);
    for(int x = 0; x < TERM_W; x++) {
        int c = r[x].ch;
        if(!c) continue;
        if(c < 0x80) s[n++] = c;
        else if(c < 0x800) s[n++] = 0xC0 | c >> 6, s[n++] = 0x80 | (c & 63);
        else s[n++] = 0xE0 | c >> 12, s[n++] = 0x80 | (c >> 6 & 63), s[n++] = 0x80 | (c & 63);
    }
    while(n && s[n - 1] == ' ') n--;
    s[n] = 0;
    if(strcmp(s, want)) bad++, printf("%s: row %d is '%s', want '%s'\n", what, y, s, want);
}

static void put(const char *s) { term_put(&t, s, strlen(s)); }

static void is(const char *what, int got, int want)
{
    if(got != want) bad++, printf("%s: %d, want %d\n", what, got, want);
}

int main(void)
{
    t.reply = reply;
    term_reset(&t);
    put("привіт\r\nмир\xE2\x94");
    put("\x80");                        /* a letter cut in half */
    row("utf-8", 0, 0, "привіт");
    row("utf-8", 1, 0, "мир─");
    put("\033[2J\033[Habc\033[1;2HX\033[K");
    row("place and clear", 0, 0, "aX");
    put("\033[H12345\033[1;2H\033[2P\033[2@");
    row("delete and insert", 0, 0, "1  45");
    put("\r\033(0lqqk\033(B x");
    row("line drawing", 0, 0, "┌──┐ x");
    put("\033[3;1H-\033[4b\033]0;title\007!\033P1$r0m\033\\.");
    row("repeat and strings", 2, 0, "-----!.");
    put("\033[31;1mr\033[38;5;200;48;2;255;0;0mg\033[0m");
    is("colour", t.now[2][7].fg, 1);
    is("colour 256", t.now[2][8].fg, 200);
    is("colour rgb", t.now[2][8].bg, 196);
    put("\033[>4;2mz");
    is("not a colour", t.now[2][9].attr, 0);
    put("\033[5;7H\033[6n");
    is("place of the cursor", strcmp(answer, "\033[5;7R"), 0);

    term_reset(&t);
    for(int i = 0; i < 80; i++) put("a");
    is("the last letter waits", t.at.y, 0);
    put("b");
    row("new row", 1, 0, "b");
    put("\033[?7l\033[3;79Hxyz");
    is("no wrap", t.now[2][79].ch, 'z');
    row("no wrap", 3, 0, "");

    term_reset(&t);
    for(int i = 1; i <= 30; i++) {
        char s[16];
        snprintf(s, sizeof s, "%s%d", i > 1 ? "\r\n" : "", i);
        put(s);
    }
    row("scroll", 0, 0, "7");
    row("scroll back", 0, 6, "1");
    row("scroll back", 6, 6, "7");
    is("scroll back", term_back(&t), 6);
    put("\033[2;4r\033[4;1H\n");
    row("region", 0, 0, "7");
    row("region", 1, 0, "9");
    row("region", 3, 0, "");
    row("region", 4, 0, "11");
    put("\033[2;1H\033M\033[3;1H\033[M");
    row("region back", 1, 0, "");
    row("delete row", 2, 0, "10");
    put("\033[r\033[?1049h\033[Hvim\033[99L\033[99M\033[99S\033[99T");
    is("no scroll back in a program", term_back(&t), 0);
    put("\033[?1049l");
    row("back from a program", 0, 0, "7");

    /* garbage must not break anything */
    for(int i = 0; i < 3000000; i++) {
        static const char often[] = "\033\033\033[[[[;;?0123456789ABCDHJKLMPSTXhlmrbdGcsu@\n\r\t\b";
        char c = rand() % 4 ? often[rand() % (sizeof often - 1)] : rand();
        term_put(&t, &c, 1);
        if(t.at.x < 0 || t.at.x > TERM_W || t.at.y < 0 || t.at.y >= TERM_H) {
            printf("cursor %d %d\n", t.at.x, t.at.y);
            return 1;
        }
    }
    if(!bad) puts("term: ok");
    return bad != 0;
}
