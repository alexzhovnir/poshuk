#pragma once
/* Colours, fonts and drawing helpers. Call the helpers from a draw event only. */
#include "lvgl.h"

#define C_BACK   lv_color_hex(0x0C0B08)
#define C_CELL   lv_color_hex(0x17130B)
#define C_BAR    lv_color_hex(0x1B160C)
#define C_LINE   lv_color_hex(0x5E4720)
#define C_FAR    lv_color_hex(0x8A6524)
#define C_NEAR   lv_color_hex(0xFFC566)
#define C_AMBER  lv_color_hex(0xFFB13B)
#define C_TEXT   lv_color_hex(0xF6EEDB)
#define C_DIM    lv_color_hex(0xA89874)
#define C_MINT   lv_color_hex(0x7FE3C4)

#define BAR_H 40

extern const lv_font_t font_small, font_ui, font_mid, font_big, font_mono, font_term;

void ui_rect(lv_layer_t *l, int x, int y, int w, int h, lv_color_t c);
/* Button on C_BACK in the style of the user. edge: C_FAR, C_LINE for a quiet one.
   Returns the colour for the text of a button that is on. */
enum { STYLE_CUT, STYLE_AIM, STYLE_KEY, STYLE_MODULE, STYLE_GAUGE, STYLE_HATCH };
extern int ui_style;
lv_color_t ui_button(lv_layer_t *l, int x, int y, int w, int h, bool on, lv_color_t edge);
void ui_line(lv_layer_t *l, float x1, float y1, float x2, float y2, int width, lv_color_t c);
/* x is the left edge, the centre or the right edge, by align */
void ui_text(lv_layer_t *l, const lv_font_t *f, int x, int y, lv_text_align_t align, lv_color_t c, const char *text);
/* Text that a click turns into a key. key = 0: plain text. Returns x for the next one. */
int ui_hint(lv_layer_t *l, int x, int y, lv_color_t c, const char *text, uint32_t key);
void ui_hints_reset(void);              /* called before every redraw */
uint32_t ui_hint_at(int x, int y);      /* key under the pointer or 0 */

/* Line at the bottom with a status on the right. Returns y for the hints. */
#define FOOT_H 34
int ui_foot(lv_layer_t *l, lv_color_t c, const char *status);

/* Full-screen list: count rows, one is selected */
#define ITEM_H 49
typedef struct { int sel, top, count; } ui_list_t;
void ui_list_fix(ui_list_t *l);                     /* keeps the selection inside and visible */
bool ui_list_key(ui_list_t *l, uint32_t key);       /* true = the key moved the selection */
int ui_list_at(const ui_list_t *l, int y);          /* row under the pointer or -1 */
int ui_list_end(const ui_list_t *l);                /* row after the last visible one */
void ui_list_row(lv_layer_t *layer, const ui_list_t *l, int row, lv_color_t c, const char *text, const char *right);

/* Typing into text. Enter is a letter here, take it before the call. */
typedef enum { TYPE_NONE, TYPE_MOVED, TYPE_CHANGED, TYPE_FULL } ui_type_t;
ui_type_t ui_type(char *text, int size, int *cursor, uint32_t key);

/* One line of text with a cursor, cols letters wide. Scrolls after the cursor. */
void ui_field(lv_layer_t *l, int x, int y, int cols, const char *text, int cursor);
/* Digits and colons of a scoreboard, h high, x is the centre */
void ui_digits(lv_layer_t *l, int x, int y, int h, lv_color_t c, const char *s);
