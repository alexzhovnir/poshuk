#include "book.h"
#include "text.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static const uint16_t cp1251[64] = {
    0x402, 0x403, 0x201A, 0x453, 0x201E, 0x2026, 0x2020, 0x2021, 0x20AC, 0x2030, 0x409, 0x2039, 0x40A, 0x40C, 0x40B, 0x40F,
    0x452, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0, 0x2122, 0x459, 0x203A, 0x45A, 0x45C, 0x45B, 0x45F,
    0xA0, 0x40E, 0x45E, 0x408, 0xA4, 0x490, 0xA6, 0xA7, 0x401, 0xA9, 0x404, 0xAB, 0xAC, 0xAD, 0xAE, 0x407,
    0xB0, 0xB1, 0x406, 0x456, 0x491, 0xB5, 0xB6, 0xB7, 0x451, 0x2116, 0x454, 0xBB, 0x458, 0x405, 0x455, 0x457,
};

typedef struct { char *p; size_t n; } out_t;    /* p = NULL: only counts */

static void byte(out_t *o, int c)
{
    if(o->p) o->p[o->n] = (char)c;
    o->n++;
}

/* Writes a letter the font has, or its nearest look-alike */
static void put(out_t *o, uint32_t c)
{
    switch(c) {
        case 0xAD: case 0x200B: case 0xFEFF: case '\r': return;
        case '\t': case 0xA0: case 0x2009: case 0x202F: c = ' '; break;
        case 0x201A: case 0x2018: case 0x2019: case 0x301: c = '\''; break;
        case 0x201C: case 0x201D: case 0x201E: c = '"'; break;
        case 0x2010: case 0x2011: case 0x2212: case 0x2022: case 0xB7: c = '-'; break;
        case 0xD7: c = 'x'; break;
    }
    bool known = c == '\n' || (c >= 32 && c < 127) || c == 0xAB || c == 0xB0 || c == 0xBB || (c >= 0x400 && c < 0x460) ||
                 c == 0x490 || c == 0x491 || c == 0x2013 || c == 0x2014 || c == 0x2026 || c == 0x20AC || c == 0x2116;
    if(!known) c = '?';
    if(c < 0x80) byte(o, c);
    else if(c < 0x800) byte(o, 0xC0 | c >> 6), byte(o, 0x80 | (c & 63));
    else byte(o, 0xE0 | c >> 12), byte(o, 0x80 | (c >> 6 & 63)), byte(o, 0x80 | (c & 63));
}

/* Letter at p, NULL-safe at the end. Returns its bytes, 0 = not UTF-8. */
static int letter(const uint8_t *p, const uint8_t *end, uint32_t *c)
{
    int n = *p < 0x80 ? 1 : *p >> 5 == 6 ? 2 : *p >> 4 == 14 ? 3 : *p >> 3 == 30 ? 4 : 0;
    if(!n || end - p < n) return 0;
    *c = n == 1 ? *p : *p & (0x7F >> n);
    for(int i = 1; i < n; i++) {
        if((p[i] & 0xC0) != 0x80) return 0;
        *c = *c << 6 | (p[i] & 63);
    }
    return n;
}

static const uint8_t *find(const uint8_t *p, const uint8_t *end, const char *s)
{
    size_t n = strlen(s);
    for(; (size_t)(end - p) >= n; p++)
        if(!memcmp(p, s, n)) return p;
    return NULL;
}

static bool tag(const uint8_t *p, const uint8_t *end, const char *name)
{
    size_t n = strlen(name);
    return (size_t)(end - p) > n && !memcmp(p, name, n) && strchr(" />\t\r\n", p[n]);
}

static void convert(const uint8_t *p, const uint8_t *end, bool utf, bool fb2, out_t *o)
{
    bool space = true;                  /* FB2: a run of spaces is one space */
    while(p < end) {
        uint32_t c;
        if(fb2 && *p == '<') {
            const uint8_t *t = p + 1, *close = find(p, end, ">");
            if(tag(t, end, "description")) close = find(p, end, "</description>");
            if(tag(t, end, "binary")) close = find(p, end, "</binary>");
            if(!close) return;
            if(tag(t, end, "p")) put(o, ' '), put(o, ' '), space = true;
            if(tag(t, end, "/p") || tag(t, end, "/v") || tag(t, end, "/title") || tag(t, end, "/subtitle") || tag(t, end, "empty-line"))
                put(o, '\n'), space = true;
            p = *close == '>' ? close + 1 : find(close, end, ">");
            if(!p) return;
            if(*close != '>') p++;
            continue;
        }
        if(utf) p += letter(p, end, &c);
        else {
            c = *p < 0x80 ? *p : *p < 0xC0 ? cp1251[*p - 0x80] : 0x410u + *p - 0xC0;
            p++;
        }
        if(fb2 && c == '&') {
            static const struct { const char *s; int c; } names[] = {{"amp;", '&'}, {"lt;", '<'}, {"gt;", '>'}, {"quot;", '"'}, {"apos;", '\''}, {"nbsp;", ' '}};
            for(int i = 0; i < 6; i++) {
                size_t n = strlen(names[i].s);
                if((size_t)(end - p) >= n && !memcmp(p, names[i].s, n)) c = names[i].c, p += n;
            }
            const uint8_t *semi;
            if(c == '&' && p < end && *p == '#' && (semi = find(p, end, ";")) && semi - p < 9) {
                char s[10] = "";
                memcpy(s, p + 1, semi - p - 1);
                c = *s == 'x' ? strtoul(s + 1, NULL, 16) : strtoul(s, NULL, 10);
                p = semi + 1;
            }
        }
        if(fb2) {
            if(c == '\n' || c == '\r' || c == '\t') c = ' ';
            if(c == ' ' && space) continue;
            space = c == ' ';
        }
        if(c) put(o, c);
    }
}

char *book_text(const char *raw, size_t size)
{
    const uint8_t *p = (const uint8_t *)raw, *end = p + size;
    bool utf = true;
    uint32_t c;
    for(const uint8_t *q = p; q < end && utf;) {
        int n = letter(q, end, &c);
        utf = n > 0;
        q += n;
    }
    bool fb2 = find(p, size > 2000 ? p + 2000 : end, "<FictionBook") != NULL;
    out_t o = {0};
    convert(p, end, utf, fb2, &o);      /* the first pass only counts */
    o.p = malloc(o.n + 1);
    if(!o.p) return NULL;
    o.n = 0;
    convert(p, end, utf, fb2, &o);
    o.p[o.n] = 0;
    return o.p;
}

int book_back(const char *text, int pos, int cols)
{
    if(pos <= 0) return 0;
    int at = pos - 1, next;
    while(at && text[at - 1] != '\n') at--; /* start of the paragraph */
    for(;; at += next) {
        text_row(text + at, cols, &next);
        if(!next || at + next >= pos) return at;
    }
}
