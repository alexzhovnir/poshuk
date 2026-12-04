/* Poisk-1: agent chat, see agent.h. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "agent.h"

/* CP866 80h-FFh -> Unicode */
static const uint16_t cp866[128] = {
    0x0410, 0x0411, 0x0412, 0x0413, 0x0414, 0x0415, 0x0416, 0x0417,
    0x0418, 0x0419, 0x041A, 0x041B, 0x041C, 0x041D, 0x041E, 0x041F,
    0x0420, 0x0421, 0x0422, 0x0423, 0x0424, 0x0425, 0x0426, 0x0427,
    0x0428, 0x0429, 0x042A, 0x042B, 0x042C, 0x042D, 0x042E, 0x042F,
    0x0430, 0x0431, 0x0432, 0x0433, 0x0434, 0x0435, 0x0436, 0x0437,
    0x0438, 0x0439, 0x043A, 0x043B, 0x043C, 0x043D, 0x043E, 0x043F,
    0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x2561, 0x2562, 0x2556,
    0x2555, 0x2563, 0x2551, 0x2557, 0x255D, 0x255C, 0x255B, 0x2510,
    0x2514, 0x2534, 0x252C, 0x251C, 0x2500, 0x253C, 0x255E, 0x255F,
    0x255A, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256C, 0x2567,
    0x2568, 0x2564, 0x2565, 0x2559, 0x2558, 0x2552, 0x2553, 0x256B,
    0x256A, 0x2518, 0x250C, 0x2588, 0x2584, 0x258C, 0x2590, 0x2580,
    0x0440, 0x0441, 0x0442, 0x0443, 0x0444, 0x0445, 0x0446, 0x0447,
    0x0448, 0x0449, 0x044A, 0x044B, 0x044C, 0x044D, 0x044E, 0x044F,
    0x0401, 0x0451, 0x0404, 0x0454, 0x0407, 0x0457, 0x040E, 0x045E,
    0x00B0, 0x2219, 0x00B7, 0x221A, 0x2116, 0x00A4, 0x25A0, 0x00A0,
};

static const char SYSTEM[] =
    "You are the assistant on Poisk, a pocket DOS computer with an 80x25 text screen. "
    "Answer in the language the user writes in. Write plain text: the screen shows Markdown "
    "marks as they are. The screen has only the CP866 characters (Latin, Cyrillic, box drawing), "
    "so no emoji. Keep answers short unless the user asks for detail.";

/* ---------- buffers ---------- */

static int put(AgentBuf *b, const char *p, size_t n)
{
    if (b->len + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 256;
        while (cap < b->len + n + 1) cap *= 2;
        char *q = (char *)realloc(b->p, cap);
        if (!q) return 0;
        b->p = q;
        b->cap = cap;
    }
    memcpy(b->p + b->len, p, n);
    b->len += n;
    b->p[b->len] = 0;
    return 1;
}

static int puts_(AgentBuf *b, const char *s) { return put(b, s, strlen(s)); }

static void clear(AgentBuf *b)
{
    b->len = 0;
    if (b->p) b->p[0] = 0;
}

static void drop(AgentBuf *b)
{
    free(b->p);
    memset(b, 0, sizeof *b);
}

/* ---------- text ---------- */

static int put_cp866(AgentBuf *b, const uint8_t *t, size_t n)
{
    int ok = 1;
    for (size_t i = 0; i < n && ok; i++) {
        uint8_t c = t[i];
        char u[4];
        if (c == '\r') continue;
        if (c == '\n') ok = puts_(b, "\\n");
        else if (c < 0x20 || c == 0x7F) ok = puts_(b, " ");
        else if (c == '"' || c == '\\') { u[0] = '\\'; u[1] = (char)c; ok = put(b, u, 2); }
        else if (c < 0x80) { u[0] = (char)c; ok = put(b, u, 1); }
        else {
            unsigned w = cp866[c - 0x80];
            if (w < 0x800) {
                u[0] = (char)(0xC0 | w >> 6);
                u[1] = (char)(0x80 | (w & 63));
                ok = put(b, u, 2);
            } else {
                u[0] = (char)(0xE0 | w >> 12);
                u[1] = (char)(0x80 | (w >> 6 & 63));
                u[2] = (char)(0x80 | (w & 63));
                ok = put(b, u, 3);
            }
        }
    }
    return ok;
}

/* One code point -> up to 3 CP866 bytes; characters without a look-alike are dropped. */
static size_t to_cp866(uint32_t w, uint8_t *o)
{
    static const struct { uint16_t u; const char *s; } alt[] = {
        { 0x2014, "-" }, { 0x2013, "-" }, { 0x2012, "-" }, { 0x2011, "-" }, { 0x2010, "-" },
        { 0x2212, "-" }, { 0x2018, "'" }, { 0x2019, "'" }, { 0x02BC, "'" }, { 0x201C, "\"" },
        { 0x201D, "\"" }, { 0x201E, "\"" }, { 0x00AB, "\"" }, { 0x00BB, "\"" }, { 0x2026, "..." },
        { 0x2022, "\xFA" }, { 0x2190, "<-" }, { 0x2192, "->" }, { 0x00D7, "x" }, { 0x00F7, "/" },
        { 0x2264, "<=" }, { 0x2265, ">=" }, { 0x2260, "!=" }, { 0x2248, "~" }, { 0x00B1, "+-" },
        { 0x0406, "I" }, { 0x0456, "i" }, { 0x0490, "\x83" }, { 0x0491, "\xA3" },
        { 0x20AC, "EUR" }, { 0x202F, " " }, { 0x2009, " " }, { 0x00A9, "c" }
    };
    if (w == '\n') { o[0] = '\n'; return 1; }
    if (w == '\t') { o[0] = ' '; return 1; }
    if (w < 0x20 || w == 0x7F) return 0;        /* no control codes: the guest has a terminal */
    if (w < 0x80) { o[0] = (uint8_t)w; return 1; }
    for (int i = 0; i < 128; i++)
        if (cp866[i] == w) { o[0] = (uint8_t)(w == 0xA0 ? ' ' : 0x80 + i); return 1; }
    for (size_t i = 0; i < sizeof alt / sizeof alt[0]; i++)
        if (alt[i].u == w) {
            size_t n = strlen(alt[i].s);
            memcpy(o, alt[i].s, n);
            return n;
        }
    return 0;
}

static int hex4(const char *p, const char *e, uint32_t *v)
{
    *v = 0;
    if (e - p < 4) return 0;
    for (int i = 0; i < 4; i++) {
        char c = p[i];
        int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10
              : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (d < 0) return 0;
        *v = *v << 4 | (uint32_t)d;
    }
    return 1;
}

/* JSON string body p..e (between the quotes) -> CP866 to out. The output is never
 * longer than the input: a replacement has at most as many characters as the
 * UTF-8 form has bytes. */
static void emit(const char *p, const char *e, AgentOut out, void *ctx)
{
    uint8_t buf[256];
    size_t n = 0;
    while (p < e) {
        uint32_t w = (uint8_t)*p++;
        if (w == '\\' && p < e) {
            char c = *p++;
            if (c == 'n') w = '\n';
            else if (c == 't') w = '\t';
            else if (c == 'r' || c == 'b' || c == 'f') continue;
            else if (c == 'u') {
                if (!hex4(p, e, &w)) return;
                p += 4;
                if (w >= 0xD800 && w < 0xE000) continue;        /* emoji: no CP866 anyway */
            } else w = (uint8_t)c;
        } else if (w >= 0x80) {
            int k = w >= 0xF0 ? 3 : w >= 0xE0 ? 2 : 1;
            w &= k == 3 ? 7u : k == 2 ? 15u : 31u;
            while (k-- && p < e && ((uint8_t)*p & 0xC0) == 0x80) w = w << 6 | ((uint8_t)*p++ & 63u);
        }
        n += to_cp866(w, buf + n);
        if (n > sizeof buf - 4) { out(ctx, buf, n); n = 0; }
    }
    if (n) out(ctx, buf, n);
}

/* ---------- JSON reading ---------- */

static const char *ws(const char *p, const char *e)
{
    while (p < e && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) p++;
    return p;
}

/* p at a quote -> past the closing quote, NULL if unterminated */
static const char *skip_str(const char *p, const char *e)
{
    for (p++; p < e; p++) {
        if (*p == '\\') p++;
        else if (*p == '"') return p + 1;
    }
    return NULL;
}

/* past the value at p, NULL if malformed */
static const char *skip_val(const char *p, const char *e)
{
    int depth = 0;
    p = ws(p, e);
    if (p >= e) return NULL;
    if (*p == '"') return skip_str(p, e);
    for (; p < e; p++) {
        if (*p == '"') {
            if (!(p = skip_str(p, e))) return NULL;
            p--;
        } else if (*p == '{' || *p == '[') {
            depth++;
        } else if (*p == '}' || *p == ']') {
            if (!depth) return p;
            if (!--depth) return p + 1;
        } else if (*p == ',' && !depth) {
            return p;
        }
    }
    return depth ? NULL : p;
}

/* value of key in the object at p, NULL if absent */
static const char *member(const char *p, const char *e, const char *key)
{
    size_t kl = strlen(key);
    if (!p || (p = ws(p, e)) >= e || *p != '{') return NULL;
    p++;
    for (;;) {
        p = ws(p, e);
        if (p >= e || *p != '"') return NULL;
        const char *k = p + 1;
        if (!(p = skip_str(p, e))) return NULL;
        int hit = (size_t)(p - 1 - k) == kl && !memcmp(k, key, kl);
        p = ws(p, e);
        if (p >= e || *p != ':') return NULL;
        p = ws(p + 1, e);
        if (hit) return p < e ? p : NULL;
        if (!(p = skip_val(p, e))) return NULL;
        p = ws(p, e);
        if (p >= e || *p != ',') return NULL;
        p++;
    }
}

static int is(const char *v, const char *e, const char *s)
{
    size_t n = strlen(s);
    return v && *v == '"' && (size_t)(e - v) >= n + 2 && !memcmp(v + 1, s, n) && v[n + 1] == '"';
}

/* ---------- the stream ---------- */

static void note(const char *utf8, AgentOut out, void *ctx) { emit(utf8, utf8 + strlen(utf8), out, ctx); }

static void event(AgentChat *a, const char *p, const char *e, AgentOut out, void *ctx)
{
    const char *type = member(p, e, "type");
    if (is(type, e, "content_block_delta")) {
        const char *d = member(p, e, "delta");
        const char *t = is(member(d, e, "type"), e, "text_delta") ? member(d, e, "text") : NULL;
        const char *q = t && *t == '"' ? skip_str(t, e) : NULL;
        if (!q) return;
        if (!put(&a->reply, t + 1, (size_t)(q - 1 - (t + 1)))) a->failed = 1;
        emit(t + 1, q - 1, out, ctx);
    } else if (is(type, e, "message_delta")) {
        const char *r = member(member(p, e, "delta"), e, "stop_reason");
        if (is(r, e, "refusal")) {
            a->refused = 1;
            note("\\n[Модель відмовилася відповідати]", out, ctx);
        } else if (is(r, e, "max_tokens")) {
            note("\\n[Відповідь обрізано: задовга]", out, ctx);
        }
    } else if (is(type, e, "message_stop")) {
        a->done = 1;
    } else if (is(type, e, "error")) {
        a->failed = 1;
    }
}

void agent_feed(AgentChat *a, const char *p, size_t n, AgentOut out, void *ctx)
{
    while (n && !a->failed) {
        const char *nl = (const char *)memchr(p, '\n', n);
        size_t k = nl ? (size_t)(nl - p) : n;
        if (a->line.len + k > AGENT_LINE_MAX || !put(&a->line, p, k)) { a->failed = 1; return; }
        if (!nl) return;
        if (a->line.len > 5 && !memcmp(a->line.p, "data:", 5))
            event(a, a->line.p + 5, a->line.p + a->line.len, out, ctx);
        clear(&a->line);
        p += k + 1;
        n -= k + 1;
    }
}

/* ---------- the conversation ---------- */

int agent_has_fallback(const char *model) { return strncmp(model, "claude-haiku", 12) != 0; }

char *agent_begin(AgentChat *a, const char *model, const uint8_t *text, size_t len, int fresh)
{
    AgentBuf b = { 0 };
    if (fresh) clear(&a->hist);
    clear(&a->user);
    clear(&a->reply);
    clear(&a->line);
    a->done = a->failed = a->refused = 0;
    /* Quotes inside texts are escaped, so this mark only matches a real message start. */
    if (a->hist.len > AGENT_HIST_MAX) {
        char *q = strstr(a->hist.p + a->hist.len / 2, ",{\"role\":\"user\"");
        if (q) {
            size_t left = a->hist.len - (size_t)(q + 1 - a->hist.p);
            memmove(a->hist.p, q + 1, left + 1);
            a->hist.len = left;
        } else {
            clear(&a->hist);
        }
    }
    int ok = put_cp866(&a->user, text, len)
        && puts_(&b, "{\"model\":\"") && puts_(&b, model)
        && puts_(&b, "\",\"max_tokens\":16000,\"stream\":true,\"output_config\":{\"effort\":\"medium\"},"
                     "\"cache_control\":{\"type\":\"ephemeral\"},")
        && (!agent_has_fallback(model) || puts_(&b, "\"fallbacks\":\"default\","))
        && puts_(&b, "\"system\":\"") && puts_(&b, SYSTEM) && puts_(&b, "\",\"messages\":[")
        && (!a->hist.len || (put(&b, a->hist.p, a->hist.len) && puts_(&b, ",")))
        && puts_(&b, "{\"role\":\"user\",\"content\":\"") && put(&b, a->user.p ? a->user.p : "", a->user.len)
        && puts_(&b, "\"}]}");
    if (!ok) { drop(&b); return NULL; }
    a->busy = 1;
    return b.p;
}

int agent_end(AgentChat *a)
{
    int good = a->busy && a->done && !a->failed;
    a->busy = 0;
    if (good && !a->refused && a->reply.len) {
        size_t was = a->hist.len;
        int ok = (!was || puts_(&a->hist, ","))
            && puts_(&a->hist, "{\"role\":\"user\",\"content\":\"") && put(&a->hist, a->user.p, a->user.len)
            && puts_(&a->hist, "\"},{\"role\":\"assistant\",\"content\":\"") && put(&a->hist, a->reply.p, a->reply.len)
            && puts_(&a->hist, "\"}");
        if (!ok && a->hist.p) { a->hist.len = was; a->hist.p[was] = 0; }
    }
    return good;
}

void agent_free(AgentChat *a)
{
    drop(&a->hist);
    drop(&a->user);
    drop(&a->reply);
    drop(&a->line);
    memset(a, 0, sizeof *a);
}
