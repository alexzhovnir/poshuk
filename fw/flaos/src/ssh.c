#include "ssh.h"
#include "board.h"
#include "net.h"
#include "store.h"
#include "svc.h"
#include "sys.h"
#include "term.h"
#include "text.h"
#include "ui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHAR_W 10
#define LINE_H 19
#define LIST   "ssh.txt"                /* known servers, one per line. No passwords. */

enum { OFF, CONNECT, TRUST, PASSWORD, OPEN, OVER };

static term_t t;
static int phase, handle, back;
static char user[SVC_USER_MAX + 1], host[SVC_HOST_MAX + 1], name[sizeof user + sizeof host + 8];
static int port;
static bool tried;                      /* a password. The first try is with the key of the device. */
static char line[SVC_SSHPASS_MAX + 1];  /* what is typed here, not on the server */
static lv_obj_t *view;
static lv_timer_t *timer;

static void say(const char *s) { term_put(&t, s, strlen(s)); }

static void send(const char *s)
{
    const SvcBackend *b = board_net();
    uint16_t sent;
    if(phase == OPEN) b->conn_send(b->ctx, handle, (const uint8_t *)s, strlen(s), &sent);
}

static void hang_up(void)
{
    const SvcBackend *b = board_net();
    if(handle) b->conn_close(b->ctx, handle);
    handle = 0;
    memset(line, 0, sizeof line);
}

static void over(const char *why)
{
    hang_up();
    phase = OVER;
    say("\033[?1049l\0337\033[r\0338\033[?25h\033[0m\r\n\033[33m");
    say(why);
    say(". Enter: до консолі\033[0m");
}

static void call(const char *password)
{
    const SvcBackend *b = board_net();
    int code = b->ssh_open(b->ctx, host, port, user, password, TERM_W, TERM_H, &handle);
    phase = CONNECT;
    tried = *password;
    if(code) handle = 0, over(net_reason(code));
}

/* Adds the server to the list on the card */
static void remember(void)
{
    static char text[4096];
    char file[128] = LIST, find[sizeof name + 2];
    const char *card = board_card();
    note_load_t r = card ? note_load(card, LIST, text + 1, sizeof text - 1) : NOTE_BIG;
    if(r == NOTE_MISSING) text[1] = 0;
    else if(r != NOTE_OK) return;
    *text = '\n';
    size_t n = strlen(text);
    if(n + strlen(name) + 3 > sizeof text) return;
    if(text[n - 1] != '\n') strcpy(text + n++, "\n");
    snprintf(find, sizeof find, "\n%s\n", name);
    if(strstr(text, find)) return;
    sprintf(text + n, "%s\n", name);
    note_save(card, file, text + 1);
}

static void ask_trust(void)
{
    const SvcBackend *b = board_net();
    char print[SVC_INFO_SIZE] = "";
    uint8_t known = SVC_KEY_NEW;
    b->ssh_key(b->ctx, handle, SVC_KEYOP_READ, print, &known);
    phase = TRUST;
    if(known == SVC_KEY_CHANGED)
        say("\r\n\033[31mКлюч цього сервера змінився.\033[0m\r\n"
            "Якщо сервер не перевстановлювали, це може бути чужий комп’ютер.\r\n");
    else say("\r\nПерше під’єднання до цього сервера.\r\n");
    say("Відбиток ключа: ");
    say(print);
    say("\r\nПід’єднатися? Напиши «так»: ");
}

static void poll(lv_timer_t *tm)
{
    const SvcBackend *b = board_net();
    uint8_t part[2048];
    uint16_t got = 1;
    int code = 0;
    if(phase == CONNECT || phase == OPEN) {
        SvcConnStatus st = {0};
        code = b->conn_status(b->ctx, handle, &st);
        if(phase == CONNECT && !code) {
            if(st.state == SVC_ST_HOSTKEY) ask_trust();
            if(st.state == SVC_ST_OPEN || st.state == SVC_ST_EOF) {
                phase = OPEN;           /* from here on the text is of the server */
                say("\033[2J\033[H");
                remember();
            }
        }
        for(int i = 0; i < 16 && got && !code && (phase == OPEN || st.state == SVC_ST_ERROR); i++) {
            code = b->conn_recv(b->ctx, handle, part, sizeof part, &got);
            term_put(&t, part, got);
        }
        if(code == SVC_E_AUTH) {
            hang_up();
            phase = PASSWORD;
            say(tried ? "Пароль не підходить. Пароль: " : "Пароль: ");
        } else if(code) over(net_reason(code));
        else if(st.state == SVC_ST_EOF && !got) over("З’єднання закрито");
    }
    static int shown;                   /* the footer tells about it */
    if(shown != phase) lv_obj_invalidate(view);
    shown = phase;
    if(t.from > t.to) return;
    lv_area_t a = {0, t.from * LINE_H, SCREEN_W - 1, (t.to + 1) * LINE_H - 1};
    if(back) lv_obj_invalidate(view);
    else lv_obj_invalidate_area(view, &a);
    t.from = TERM_H;
    t.to = -1;
}

static void answer(void)
{
    const SvcBackend *b = board_net();
    say("\r\n");
    if(phase == PASSWORD) {
        call(line);
    } else if(!strcmp(line, "так") || !strcmp(line, "Так") || !strcmp(line, "yes")) {
        phase = CONNECT;
        b->ssh_key(b->ctx, handle, SVC_KEYOP_ACCEPT, NULL, NULL);
    } else over("Не під’єднуюся");
    memset(line, 0, sizeof line);
}

/* ---------- screen ---------- */

static lv_color_t colour(int c)
{
    static const uint32_t base[16] = {0x2A2418, 0xE8604C, 0x7FC97F, 0xFFB13B, 0x6FA8DC, 0xC792EA, 0x7FE3C4, 0xD8CFB8,
                                      0x7A6E55, 0xFF8A75, 0xA6E3A1, 0xFFD58F, 0x9CC9F5, 0xDDB6F2, 0xB0F5E0, 0xFFFFFF};
    if(c < 16) return lv_color_hex(base[c]);
    if(c > 231) return lv_color_make(c * 10 - 2312, c * 10 - 2312, c * 10 - 2312);
    int v[3] = {(c - 16) / 36, (c - 16) / 6 % 6, (c - 16) % 6};
    for(int i = 0; i < 3; i++) v[i] = v[i] ? v[i] * 40 + 55 : 0;
    return lv_color_make(v[0], v[1], v[2]);
}

/* Signs that the font does not have */
static int known(int c)
{
    static const uint16_t like[][2] = {{0x2713, 0x221A}, {0x2714, 0x221A}, {0x2717, 0x2715}, {0x2718, 0x2715}, {0x279C, 0x2192}, {0x23FA, 0x25CF},
                                       {0x23BF, 0x2514}, {0x2722, '*'}, {0x2733, '*'}, {0x2736, '*'}, {0x273B, '*'}, {0x273D, '*'}};
    lv_font_glyph_dsc_t g;
    if(c < 0x7F || (lv_font_get_glyph_dsc(&font_term, &g, c, 0) && !g.is_placeholder)) return c;
    for(size_t i = 0; i < sizeof like / sizeof *like; i++) if(like[i][0] == c) return like[i][1];
    return '?';
}

static void draw_row(lv_layer_t *l, int y, const cell_t *r)
{
    for(int x = 0, from = 0; x < TERM_W; from = x) {
        char s[TERM_W * 3 + 1];
        int n = 0;
        const cell_t c = r[x];
        for(; x < TERM_W && r[x].attr == c.attr && r[x].fg == c.fg && r[x].bg == c.bg; x++) {
            int u = r[x].ch ? known(r[x].ch) : ' ';
            if(u < 0x80) s[n++] = u;
            else if(u < 0x800) s[n++] = 0xC0 | u >> 6, s[n++] = 0x80 | (u & 63);
            else s[n++] = 0xE0 | u >> 12, s[n++] = 0x80 | (u >> 6 & 63), s[n++] = 0x80 | (u & 63);
        }
        s[n] = 0;
        bool bold = c.attr & CELL_BOLD;
        lv_color_t ink = c.attr & CELL_FG ? colour(bold && c.fg < 8 ? c.fg + 8 : c.fg) : c.attr & CELL_DIM ? C_DIM : bold ? C_NEAR : C_TEXT;
        lv_color_t paper = c.attr & CELL_BG ? colour(c.bg) : C_BACK;
        if(c.attr & CELL_SWAP) {
            lv_color_t k = ink;
            ink = paper;
            paper = k;
        }
        if(c.attr & (CELL_BG | CELL_SWAP)) ui_rect(l, from * CHAR_W, y, (x - from) * CHAR_W, LINE_H, paper);
        if(s[strspn(s, " ")]) ui_text(l, &font_term, from * CHAR_W, y, LV_TEXT_ALIGN_LEFT, ink, s);
        if(c.attr & CELL_LINE) ui_rect(l, from * CHAR_W, y + LINE_H - 2, (x - from) * CHAR_W, 1, ink);
    }
}

static void draw(lv_event_t *e)
{
    lv_layer_t *l = lv_event_get_layer(e);
    ui_rect(l, 0, 0, SCREEN_W, SCREEN_H, C_BACK);
    for(int y = 0; y < TERM_H; y++) {
        if((y + 1) * LINE_H <= l->_clip_area.y1 || y * LINE_H > l->_clip_area.y2) continue;
        cell_t r[TERM_W];
        memcpy(r, term_row(&t, y, back), sizeof r);
        if(y == t.at.y && !t.hidden && !back) r[LV_MIN(t.at.x, TERM_W - 1)].attr ^= CELL_SWAP;
        draw_row(l, y * LINE_H, r);
    }
    int y = TERM_H * LINE_H;
    ui_rect(l, 0, y, SCREEN_W, SCREEN_H - y, C_BAR);
    int x = ui_hint(l, 10, y, C_DIM, "F12: згорнути", KEY_F(12));
    ui_hint(l, x, y, C_DIM, "Shift+F12: від’єднати", KEY_HANG_UP);
    char s[48];
    if(back) snprintf(s, sizeof s, "Назад на %d", back);
    else snprintf(s, sizeof s, "%.40s", name);
    ui_text(l, &font_ui, SCREEN_W - 10, y, LV_TEXT_ALIGN_RIGHT, phase == OPEN ? C_MINT : C_AMBER, s);
}

static void to_console(void) { sys_open(sys_find("console")); }

static void type(uint32_t k)
{
    int n = strlen(line);
    if(k == LV_KEY_ENTER && n) answer();
    else if(k == LV_KEY_ESC || k == KEY_CTRL('C')) over("Скасовано");
    else if(k == LV_KEY_BACKSPACE && n) {
        int from = text_prev(line, n);
        memset(line + from, 0, n - from);
        if(phase == TRUST) say("\b \b");
    } else if((k & 0xFF) >= 32 && (k & 0xFF) != 127 && (k & 0xFF) != 0xEE && n + 4 < (int)sizeof line) {
        memcpy(line + n, &k, 4);
        if(phase == TRUST) say(line + n);       /* a password is not shown */
    }
}

static void key(lv_event_t *e)
{
    static const struct { uint32_t key; const char *code; } codes[] = {
        {LV_KEY_HOME, "\033[H"}, {LV_KEY_END, "\033[F"}, {LV_KEY_DEL, "\033[3~"}, {LV_KEY_BACKSPACE, "\177"}, {LV_KEY_ENTER, "\r"},
        {KEY_PGUP, "\033[5~"}, {KEY_PGDN, "\033[6~"}, {KEY_INSERT, "\033[2~"}, {KEY_BACK_TAB, "\033[Z"}, {LV_KEY_ESC, "\033"},
        {KEY_F(1), "\033OP"}, {KEY_F(2), "\033OQ"}, {KEY_F(3), "\033OR"}, {KEY_F(4), "\033OS"}, {KEY_F(5), "\033[15~"}, {KEY_F(6), "\033[17~"},
        {KEY_F(7), "\033[18~"}, {KEY_F(8), "\033[19~"}, {KEY_F(9), "\033[20~"}, {KEY_F(10), "\033[21~"}, {KEY_F(11), "\033[23~"},
    };
    uint32_t k = lv_event_get_key(e);
    char s[8] = {0};
    lv_event_stop_processing(e);        /* Esc belongs to the server */
    if(k == KEY_F(12)) to_console();
    else if(k == KEY_HANG_UP) {
        if(phase != OVER) over("Від’єднано");
        else to_console();
    } else if(k == KEY_OLDER || k == KEY_NEWER) {
        back = LV_CLAMP(0, back + (k == KEY_OLDER ? TERM_H - 4 : 4 - TERM_H), term_back(&t));
        lv_obj_invalidate(view);
    } else if(phase == OVER) {
        if(k == LV_KEY_ENTER || k == LV_KEY_ESC) to_console();
    } else if(phase == TRUST || phase == PASSWORD) type(k);
    else if(phase == OPEN) {
        if(back) lv_obj_invalidate(view);
        back = 0;
        for(size_t i = 0; i < sizeof codes / sizeof *codes; i++) if(codes[i].key == k) {
            send(codes[i].code);
            return;
        }
        if(k >= LV_KEY_UP && k <= LV_KEY_LEFT) snprintf(s, sizeof s, "\033%c%c", t.keypad ? 'O' : '[', "ABCD"[k - LV_KEY_UP]);
        else if(KEY_IS_CTRL(k)) *s = KEY_CTRL_CODE(k);
        else if((k & 0xFF) >= 32 && (k & 0xFF) != 0xEE) memcpy(s, &k, 4);
        send(s);
    }
}

static void open(lv_obj_t *body)
{
    sys_full(true);
    board_keys(true);
    back = 0;
    view = sys_canvas(body, draw, key, NULL);
    timer = lv_timer_create(poll, 10, NULL);
}

static void close(void)
{
    lv_timer_delete(timer);
    board_keys(false);
    sys_full(false);
    if(phase == OVER) phase = OFF;
}

static const app_t app = {"ssh", "SSH", open, close};

/* ---------- start ---------- */

static const char *parse(const char *to)
{
    const char *at = strrchr(to, '@'), *colon = at ? strchr(at, ':') : NULL;
    size_t u = at ? at - to : 0, h = at ? colon ? (size_t)(colon - at - 1) : strlen(at + 1) : 0;
    if(!u || !h || u >= sizeof user || h >= sizeof host || strchr(to, ' ')) return "Напиши так: ssh ім’я@сервер";
    port = colon ? atoi(colon + 1) : 22;
    if(port < 1 || port > 65535) return "Неправильний порт";
    snprintf(user, sizeof user, "%.*s", (int)u, to);
    snprintf(host, sizeof host, "%.*s", (int)h, at + 1);
    snprintf(name, sizeof name, port == 22 ? "%s@%s" : "%s@%s:%d", user, host, port);
    return NULL;
}

void ssh_start(const char *to, void (*out)(const char *))
{
    const SvcBackend *b = board_net();
    const char *card = board_card(), *error;
    static char text[4096];
    char s[400];
    if(phase != OFF) {                  /* one connection at a time */
        if(*to) out("Спершу від’єднайся від минулого сервера: ssh, потім Shift+F12");
        else sys_open(&app);
        return;
    }
    if(!b || !b->ssh_open) {
        out("SSH тут не працює");
        return;
    }
    int want = *to && !to[strspn(to, "0123456789")] ? atoi(to) : 0, n = 0;
    if(!*to || want) {
        if(!card || note_load(card, LIST, text, sizeof text) != NOTE_OK) *text = 0;
        for(char *p = strtok(text, "\r\n"); p; p = strtok(NULL, "\r\n")) {
            if(want && ++n == want) to = p;
            if(want) continue;
            snprintf(s, sizeof s, "%d  %.380s", ++n, p);
            out(s);
        }
        if(!want) out(n ? "Під’єднатися: ssh 1" : "Напиши так: ssh ім’я@сервер");
        if(want > n) out("Немає такого номера. Список: ssh");
        if(!want || want > n) return;
    }
    if((error = parse(to))) {
        out(error);
        return;
    }
    t.reply = send;
    term_reset(&t);
    say("Під’єднуюся до ");
    say(name);
    say("\r\n");
    call("");
    sys_open(&app);
}

const char *ssh_server(void) { return phase == OFF ? NULL : name; }
