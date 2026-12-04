#include "book.h"
#include "text.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int bad;

static void is(const char *raw, const char *want)
{
    char *s = book_text(raw, strlen(raw));
    if(strcmp(s, want)) bad++, printf("[%s] = [%s], want [%s]\n", raw, s, want);
    free(s);
}

int main(void)
{
    is("", "");
    is("Привет\r\nмир", "Привет\nмир");
    is("\xEF\xBB\xBFтекст", "текст");
    is("\xCF\xF0\xE8\xE2\xE5\xF2 \x97 \xB8", "Привет — ё");                     /* Windows-1251 */
    is("“да” ’ é", "\"да\" ' ?");
    is("<?xml?><FictionBook><description><p>нет</p></description><body><title><p>Глава</p></title>\n <p>Раз &amp; <i>два</i>\n три&#33;</p></body>"
       "<binary id=\"a\">QUJD</binary></FictionBook>", "  Глава\n\n  Раз & два три!\n");
    is("<FictionBook><p>обрыв</p><bin", "  обрыв\n");
    is("<FictionBook><description>обрыв", "");
    is("<FictionBook>a&#", "a&#");

    const char *t = "один два три\nчетыре\n\nпять шесть семь восемь";
    int rows[32], n = 0, next, at = 0;
    for(;; at += next) {
        rows[n++] = at;
        text_row(t + at, 8, &next);
        if(!next) break;
    }
    for(int i = n - 1; i; i--)
        if(book_back(t, rows[i], 8) != rows[i - 1]) bad++, printf("back from row %d: %d, want %d\n", i, book_back(t, rows[i], 8), rows[i - 1]);
    if(book_back(t, 0, 8)) bad++, printf("back from the start\n");
    puts(bad ? "book: FAILED" : "book: ok");
    return bad != 0;
}
