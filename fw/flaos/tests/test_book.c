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
    is("Привіт\r\nмир", "Привіт\nмир");
    is("\xEF\xBB\xBFтекст", "текст");
    is("\xCF\xF0\xE8\xE2\xB3\xF2 \x97 \xBF\xAA\xB4", "Привіт — їЄґ");                     /* Windows-1251 */
    is("“так” ’ é", "\"так\" ' ?");
    is("<?xml?><FictionBook><description><p>ні</p></description><body><title><p>Розділ</p></title>\n <p>Раз &amp; <i>два</i>\n три&#33;</p></body>"
       "<binary id=\"a\">QUJD</binary></FictionBook>", "  Розділ\n\n  Раз & два три!\n");
    is("<FictionBook><p>обрив</p><bin", "  обрив\n");
    is("<FictionBook><description>обрив", "");
    is("<FictionBook>a&#", "a&#");

    const char *t = "один два три\nчотири\n\nп’ять шість сім вісім";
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
