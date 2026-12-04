#include "ui.h"
#include "board.h"
#include "sys.h"
#include "text.h"
#include <stdio.h>
#include <string.h>

void ui_rect(lv_layer_t *l, int x, int y, int w, int h, lv_color_t c)
{
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = c;
    lv_area_t a = {x, y, x + w - 1, y + h - 1};
    lv_draw_rect(l, &d, &a);
}

void ui_line(lv_layer_t *l, float x1, float y1, float x2, float y2, int width, lv_color_t c)
{
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.p1 = (lv_point_precise_t){x1, y1};
    d.p2 = (lv_point_precise_t){x2, y2};
    d.width = width;
    d.color = c;
    lv_draw_line(l, &d);
}

static void corner(lv_layer_t *l, int x, int y, int dx, int dy)
{
    lv_draw_triangle_dsc_t d;
    lv_draw_triangle_dsc_init(&d);
    d.color = C_BACK;
    d.p[0] = (lv_point_precise_t){x, y};
    d.p[1] = (lv_point_precise_t){x + dx, y};
    d.p[2] = (lv_point_precise_t){x, y + dy};
    lv_draw_triangle(l, &d);
}

static void frame(lv_layer_t *l, int x, int y, int w, int h, lv_color_t fill, lv_color_t edge)
{
    ui_rect(l, x, y, w, h, edge);
    ui_rect(l, x + 1, y + 1, w - 2, h - 2, fill);
}

int ui_style;

lv_color_t ui_button(lv_layer_t *l, int x, int y, int w, int h, bool on, lv_color_t edge)
{
    int r = x + w - 1, b = y + h - 1;
    lv_color_t fill = on ? C_AMBER : C_CELL, ink = on ? C_BACK : edge;
    bool quiet = lv_color_eq(edge, C_LINE);
    if(on) edge = C_AMBER;
    switch(ui_style) {
        case STYLE_AIM: {
            int n = 11, t = on ? 3 : 2;
            ui_rect(l, x + 5, y + 5, w - 10, h - 10, on ? lv_color_hex(0x3A2A10) : C_CELL);
            for(int i = 0; i < 4; i++) {
                ui_rect(l, i & 1 ? r - n + 1 : x, i & 2 ? b - t + 1 : y, n, t, edge);
                ui_rect(l, i & 1 ? r - t + 1 : x, i & 2 ? b - n + 1 : y, t, n, edge);
            }
            return C_AMBER;
        }
        case STYLE_KEY:
            ui_rect(l, x, y, w, h, on ? C_FAR : lv_color_hex(0x2A210F));
            ui_rect(l, x, y, w, h - 5, on ? C_AMBER : lv_color_hex(0x211A0D));
            ui_rect(l, x, y, w, 2, on ? lv_color_hex(0xFFD58F) : edge);
            break;
        case STYLE_MODULE: {
            int n = w * 28 / 100;
            frame(l, x, y, w, h, fill, edge);
            ui_rect(l, x, y, n, 6, C_BACK);
            corner(l, x + n, y, 6, 6);
            ui_rect(l, x, y + 6, n, 1, edge);
            ui_line(l, x + n, y + 6, x + n + 6, y, 2, edge);
            ui_rect(l, r - 13, y + 6, 7, 3, on ? C_BACK : quiet ? C_LINE : C_MINT);
            break;
        }
        case STYLE_GAUGE:
            frame(l, x, y, w, h, C_BACK, edge);
            ui_rect(l, x + 4, y + 4, w - 8, h - 8, fill);
            if(h >= 60) /* a small button has no room for the scale */
                for(int i = 10; i < w - 8; i += 8) ui_rect(l, x + i, b - 9, 1, 5, ink);
            break;
        case STYLE_HATCH:
            ui_rect(l, x, y, w, h, fill);
            for(int i = 5; i < h; i += 7) ui_line(l, x, y + i, x + 3, y + i - 3, 2, ink);
            ui_rect(l, x + 4, y, 1, h, ink);
            break;
        default: {
            int cut = LV_MIN(12, h / 5);
            frame(l, x, y, w, h, fill, edge);
            corner(l, r + 1, y - 1, -cut - 1, cut + 1);
            corner(l, x - 1, b + 1, cut + 1, -cut - 1);
            ui_line(l, r - cut, y, r, y + cut, 2, edge); /* 1 is dimmer than the sides */
            ui_line(l, x, b - cut, x + cut, b, 2, edge);
        }
    }
    return C_BACK;
}

void ui_text(lv_layer_t *l, const lv_font_t *f, int x, int y, lv_text_align_t align, lv_color_t c, const char *text)
{
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.font = f;
    d.color = c;
    d.text = text;
    d.text_local = 1;
    d.align = align;
    int w = 1000;
    if(align == LV_TEXT_ALIGN_CENTER) x -= w / 2;
    if(align == LV_TEXT_ALIGN_RIGHT) x -= w;
    lv_area_t a = {x, y, x + w - 1, y + f->line_height - 1};
    lv_draw_label(l, &d, &a);
}

static struct { int x1, x2, y; uint32_t key; } hints[8];
static int hint_n;

void ui_hints_reset(void)
{
    hint_n = 0;
}

int ui_hint(lv_layer_t *l, int x, int y, lv_color_t c, const char *text, uint32_t key)
{
    lv_point_t size;
    lv_text_get_size(&size, text, &font_ui, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    ui_text(l, &font_ui, x, y, LV_TEXT_ALIGN_LEFT, c, text);
    if(key && hint_n < 8) {
        hints[hint_n].x1 = x - 10;
        hints[hint_n].x2 = x + size.x + 10;
        hints[hint_n].y = y;
        hints[hint_n++].key = key;
    }
    return x + size.x + 22;
}

uint32_t ui_hint_at(int x, int y)
{
    for(int i = 0; i < hint_n; i++)
        if(x >= hints[i].x1 && x < hints[i].x2 && y >= hints[i].y - 10 && y < hints[i].y + 34) return hints[i].key;
    return 0;
}

int ui_foot(lv_layer_t *l, lv_color_t c, const char *status)
{
    int y = SCREEN_H - FOOT_H;
    ui_rect(l, 0, y, SCREEN_W, FOOT_H, C_BACK);
    ui_rect(l, 0, y, SCREEN_W, 1, C_LINE);
    ui_text(l, &font_ui, SCREEN_W - 16, y + 5, LV_TEXT_ALIGN_RIGHT, c, status);
    return y + 5;
}

#define ITEMS ((SCREEN_H - BAR_H - FOOT_H) / ITEM_H)

void ui_list_fix(ui_list_t *l)
{
    l->sel = LV_MAX(0, LV_MIN(l->sel, l->count - 1));
    l->top = LV_CLAMP(LV_MAX(0, l->sel - ITEMS + 1), l->top, l->sel);
}

bool ui_list_key(ui_list_t *l, uint32_t key)
{
    switch(key) {
        case LV_KEY_UP: l->sel--; break;
        case LV_KEY_DOWN: l->sel++; break;
        case KEY_PGUP: l->sel -= ITEMS - 1; break;
        case KEY_PGDN: l->sel += ITEMS - 1; break;
        case LV_KEY_HOME: l->sel = 0; break;
        case LV_KEY_END: l->sel = l->count; break;
        default: return false;
    }
    ui_list_fix(l);
    return true;
}

int ui_list_at(const ui_list_t *l, int y)
{
    int k = l->top + (y - BAR_H) / ITEM_H;
    return y >= BAR_H && k < ui_list_end(l) ? k : -1;
}

int ui_list_end(const ui_list_t *l)
{
    return LV_MIN(l->count, l->top + ITEMS);
}

void ui_list_row(lv_layer_t *layer, const ui_list_t *l, int row, lv_color_t c, const char *text, const char *right)
{
    int y = BAR_H + (row - l->top) * ITEM_H;
    bool on = row == l->sel;
    lv_color_t back = on ? C_AMBER : C_BACK;
    ui_rect(layer, 0, y, SCREEN_W, ITEM_H - 1, back);
    ui_rect(layer, 0, y + ITEM_H - 1, SCREEN_W, 1, C_LINE);
    ui_text(layer, &font_mid, 16, y + 8, LV_TEXT_ALIGN_LEFT, on ? C_BACK : c, text);
    if(!*right) return;
    ui_rect(layer, SCREEN_W - 144, y, 144, ITEM_H - 1, back); /* hides the end of a long text */
    ui_text(layer, &font_ui, SCREEN_W - 16, y + 12, LV_TEXT_ALIGN_RIGHT, on ? C_BACK : C_DIM, right);
}

ui_type_t ui_type(char *text, int size, int *cursor, uint32_t key)
{
    int at = *cursor, from = at, to = at;
    char s[5] = {0};
    switch(key) {
        case LV_KEY_LEFT: *cursor = text_prev(text, at); return TYPE_MOVED;
        case LV_KEY_RIGHT: *cursor += text_step(text + at); return TYPE_MOVED;
        case LV_KEY_HOME: *cursor = 0; return TYPE_MOVED;
        case LV_KEY_END: *cursor = strlen(text); return TYPE_MOVED;
        case LV_KEY_BACKSPACE: from = text_prev(text, at); break;
        case LV_KEY_DEL: to += text_step(text + at); break;
        default: {
            memcpy(s, &key, 4); /* LVGL packs the UTF-8 bytes of a letter into the key */
            int n = strlen(s);
            if((unsigned char)*s < 32 && key != LV_KEY_ENTER) return TYPE_NONE;
            if((int)strlen(text) + n >= size - 1) return TYPE_FULL;
            memmove(text + at + n, text + at, strlen(text + at) + 1);
            memcpy(text + at, s, n);
            *cursor += n;
            return TYPE_CHANGED;
        }
    }
    if(from == to) return TYPE_NONE;
    memmove(text + from, text + to, strlen(text + to) + 1);
    *cursor = from;
    return TYPE_CHANGED;
}

void ui_field(lv_layer_t *l, int x, int y, int cols, const char *text, int cursor)
{
    int pos = text_letters(text, cursor), bytes = 0;
    for(int skip = pos - cols; skip > 0; skip--) text += text_step(text);
    for(int i = 0; i < cols && text[bytes]; i++) bytes += text_step(text + bytes);
    char part[256];
    snprintf(part, sizeof part, "%.*s", bytes, text);
    ui_text(l, &font_mono, x, y, LV_TEXT_ALIGN_LEFT, C_TEXT, part);
    ui_rect(l, x + LV_MIN(pos, cols) * 12, y + 24, 12, 3, C_AMBER);
}

void ui_digits(lv_layer_t *l, int x, int y, int h, lv_color_t c, const char *s)
{
    /* bits: top, top right, bottom right, bottom, bottom left, top left, middle */
    static const uint8_t on[] = {0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F};
    int t = h / 12, w = h / 2, half = (h - 3 * t) / 2, all = -2 * t;
    for(const char *p = s; *p; p++) all += (*p == ':' ? t : w) + 2 * t;
    x -= all / 2;
    for(; *s; s++) {
        if(*s == ':') {
            ui_rect(l, x, y + h / 3 - t / 2, t, t, c);
            ui_rect(l, x, y + h * 2 / 3 - t / 2, t, t, c);
            x += 3 * t;
            continue;
        }
        const int part[7][4] = {
            {t, 0, w - 2 * t, t}, {w - t, t, t, half}, {w - t, 2 * t + half, t, half}, {t, h - t, w - 2 * t, t},
            {0, 2 * t + half, t, half}, {0, t, t, half}, {t, t + half, w - 2 * t, t},
        };
        for(int i = 0; i < 7; i++)
            ui_rect(l, x + part[i][0] + 1, y + part[i][1] + 1, part[i][2] - 2, part[i][3] - 2, on[*s - '0'] >> i & 1 ? c : C_CELL);
        x += w + 2 * t;
    }
}
