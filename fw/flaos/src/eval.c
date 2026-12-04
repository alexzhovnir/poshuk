#include "eval.h"
#include <ctype.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *at, *error;

static double sum(void);

static char next(void)
{
    while(*at == ' ') at++;
    return *at;
}

/* percent = this is a bare "10%", so 200+10% is 220 */
static double value(bool *percent)
{
    double v = 0;
    *percent = false;
    char c = next();
    if(c == '-' || c == '+') {
        at++;
        v = value(percent);
        return c == '-' ? -v : v;
    }
    if(c == '(') {
        at++;
        v = sum();
        if(next() == ')') at++;
        else error = "Бракує дужки";
    } else if(isdigit((unsigned char)c) || c == '.') {
        char *end;
        v = strtod(at, &end);
        if(end == at) error = "Не розумію";
        at = end;
    } else error = "Не розумію";
    while(!error && next() == '%') {
        at++;
        v /= 100;
        *percent = true;
    }
    return v;
}

static double product(bool *percent)
{
    double v = value(percent);
    while(!error && (next() == '*' || next() == '/')) {
        bool p, times = *at++ == '*';
        double b = value(&p);
        *percent = false;
        if(!times && b == 0 && !error) error = "На нуль ділити не можна";
        v = times ? v * b : v / b;
    }
    return v;
}

static double sum(void)
{
    bool percent;
    double v = product(&percent);
    while(!error && (next() == '+' || next() == '-')) {
        bool plus = *at++ == '+';
        double b = product(&percent);
        if(percent) b *= v;
        v = plus ? v + b : v - b;
    }
    return v;
}

const char *eval(const char *expression, char *out, size_t size)
{
    char text[256];
    if(strlen(expression) >= sizeof text) return "Задовго";
    strcpy(text, expression);
    for(char *p = text; *p; p++)
        if(*p == ',') *p = '.';
    at = text;
    error = NULL;
    double v = sum();
    if(!error && next()) error = "Не розумію";
    if(!error && !isfinite(v)) error = "Завелике число";
    if(error) return error;
    snprintf(out, size, "%.12g", v == 0 ? 0 : v); /* no -0 */
    for(char *p = out; *p; p++)
        if(*p == '.') *p = ',';
    return NULL;
}
