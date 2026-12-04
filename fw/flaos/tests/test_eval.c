#include "eval.h"
#include <stdio.h>
#include <string.h>

static int bad;

static void is(const char *expression, const char *want)
{
    char out[64];
    const char *e = eval(expression, out, sizeof out);
    if(strcmp(e ? e : out, want)) bad++, printf("%s = %s, want %s\n", expression, e ? e : out, want);
}

int main(void)
{
    is("2+2*2", "6");
    is("(2+2)*2", "8");
    is("10-3-2", "5");
    is("100/10/5", "2");
    is("0,1+0,2", "0,3");
    is(" 1.5 * 2 ", "3");
    is("-5+3", "-2");
    is("2*-3", "-6");
    is("0*-1", "0");
    is("1/3", "0,333333333333");
    is("200+10%", "220");
    is("200-10%", "180");
    is("200*10%", "20");
    is("50%", "0,5");
    is("200+(10%)", "200,1");
    is("1e+20*10", "1e+21");
    is("7/0", "На нуль ділити не можна");
    is("1e308*1e308", "Завелике число");
    is("(2+2", "Бракує дужки");
    is("2+2)", "Не розумію");
    is("2+", "Не розумію");
    is(".", "Не розумію");
    is("", "Не розумію");
    is("2(3)", "Не розумію");
    puts(bad ? "eval: FAILED" : "eval: ok");
    return bad > 0;
}
