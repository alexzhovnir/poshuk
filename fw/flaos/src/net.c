#include "net.h"
#include "board.h"
#include "svc.h"
#include <stdio.h>
#include <string.h>

const char *net_reason(int code)
{
    switch(code) {
        case SVC_E_NONET: return "Немає мережі";
        case SVC_E_DNS: return "Сервер не знайдено: перевір мережу";
        case SVC_E_REFUSED: return "Сервер не відповідає";
        case SVC_E_AUTH: return "Ключ не підходить";
        case SVC_E_NOCONF: return "Немає ключа";
        case SVC_E_BUSY: return "Сервер зайнятий, спробуй пізніше";
        case SVC_E_TLS: return "Немає захищеного зв’язку";
        default: return "Зв’язок перервався";
    }
}

/* The services speak the code page of DOS, the screen UTF-8 */
static const char *const extra[16] = {"Ё", "ё", "Є", "є", "Ї", "ї", "Ў", "ў", "°", "-", "-", "v", "№", "", "", " "};

static size_t to_dos(const char *s, uint8_t *out, size_t size)
{
    size_t n = 0;
    for(const uint8_t *p = (const uint8_t *)s; *p && n < size;) {
        if(*p < 0x80) {
            out[n++] = *p++;
            continue;
        }
        int bytes = *p < 0xE0 ? 2 : *p < 0xF0 ? 3 : 4, c = '?';
        for(int i = 0; i < 16; i++)
            if((int)strlen(extra[i]) == bytes && !memcmp(extra[i], p, bytes)) c = 0xF0 + i;
        unsigned u = bytes == 2 ? (p[0] & 31u) << 6 | (p[1] & 63) : 0;
        if(u >= 0x410 && u < 0x440) c = 0x80 + u - 0x410;
        if(u >= 0x440 && u < 0x450) c = 0xE0 + u - 0x440;
        if(u == 0x406 || u == 0x456) c = u == 0x406 ? 'I' : 'i';
        if(u == 0x490 || u == 0x491) c = u == 0x490 ? 0x83 : 0xA3;
        if(u == 0xAB || u == 0xBB) c = '"';
        if(bytes == 3) c = p[0] == 0xE2 && p[1] == 0x80 && (p[2] == 0x93 || p[2] == 0x94) ? '-' : p[0] == 0xE2 && p[1] == 0x80 && p[2] == 0x99 ? '\'' : c;
        out[n++] = c;
        for(; bytes && *p; bytes--) p++;
    }
    return n;
}

static void from_dos(net_t *n, const uint8_t *p, int count)
{
    for(int i = 0; i < count && n->len + 4 < sizeof n->text; i++) {
        unsigned c = p[i], u = 0;
        char *o = n->text + n->len;
        if(c < 0x80) u = c;
        else if(c < 0xB0) u = 0x410 + c - 0x80;
        else if(c >= 0xE0 && c < 0xF0) u = 0x440 + c - 0xE0;
        else if(c >= 0xF0) {
            strcpy(o, extra[c - 0xF0]);
            n->len += strlen(o);
            continue;
        } else u = '#';                 /* box drawing: the font has none */
        if(u < 0x80) o[0] = u, n->len++;
        else o[0] = 0xC0 | u >> 6, o[1] = 0x80 | (u & 63), n->len += 2;
    }
    n->text[n->len] = 0;
}

static bool begin(net_t *n, int code)
{
    n->len = 0;
    *n->text = 0;
    n->error = code ? net_reason(code) : NULL;
    if(code) n->handle = 0;
    return !code;
}

bool net_get(net_t *n, const char *url)
{
    const SvcBackend *b = board_net();
    net_close(n);
    n->agent = false;
    return begin(n, b ? b->http_get(b->ctx, url, &n->handle) : SVC_E_NONET);
}

bool net_ask(net_t *n, const char *question)
{
    const SvcBackend *b = board_net();
    uint8_t dos[SVC_ASK_MAX];
    static bool talked;                 /* the first question starts a new talk */
    net_close(n);
    n->agent = true;
    bool ok = begin(n, b ? b->agent_ask(b->ctx, dos, to_dos(question, dos, sizeof dos), !talked, &n->handle) : SVC_E_NONET);
    talked |= ok;
    return ok;
}

bool net_agent(void)
{
    const SvcBackend *b = board_net();
    char name[SVC_INFO_SIZE];
    uint8_t ready = 0;
    return b && !b->agent_info(b->ctx, name, &ready) && ready;
}

net_state_t net_poll(net_t *n)
{
    const SvcBackend *b = board_net();
    if(!n->handle) return NET_IDLE;
    uint8_t part[2048];
    uint16_t got = 0;
    size_t room = (sizeof n->text - n->len - 1) / 2;    /* a letter of DOS takes up to 2 bytes, № takes 3 */
    if(room < 64) {
        n->error = "Відповідь задовга";
        net_close(n);
        return NET_FAIL;
    }
    int code = b->conn_recv(b->ctx, n->handle, part, room < sizeof part ? room / 2 : sizeof part, &got);
    if(got && n->agent) from_dos(n, part, got);
    else if(got) {
        memcpy(n->text + n->len, part, got);
        n->text[n->len += got] = 0;
    }
    if(got) return NET_BUSY;
    SvcConnStatus st = {0};
    if(!code) code = b->conn_status(b->ctx, n->handle, &st);
    if(!code && st.state != SVC_ST_EOF && st.state != SVC_ST_ERROR) return NET_BUSY;
    if(!code && st.avail) return NET_BUSY;
    bool ok = !code && st.state == SVC_ST_EOF && st.http_code == 200;
    if(!ok) n->error = code ? net_reason(code) : "Сервер відповів помилкою";
    net_close(n);
    return ok ? NET_DONE : NET_FAIL;
}

void net_close(net_t *n)
{
    const SvcBackend *b = board_net();
    if(n->handle && b) b->conn_close(b->ctx, n->handle);
    n->handle = 0;
}

void net_escape(char *out, size_t size, const char *s)
{
    for(; *s && size > 3; s++) {
        bool plain = (*s >= '0' && *s <= '9') || (*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z');
        int n = snprintf(out, size, plain ? "%c" : "%%%02X", (unsigned char)*s);
        out += n;
        size -= n;
    }
    *out = 0;
}
