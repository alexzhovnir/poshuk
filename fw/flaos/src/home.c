/* Home screen: the grid of apps and the wireframe of the selected one. */
#include "board.h"
#include "models.h"
#include "sys.h"
#include "ui.h"
#include <math.h>
#include <string.h>

#define COLS   4
#define ROWS   5
#define CELL_W 108
#define CELL_H 83
#define GAP    4
#define GRID_W (COLS * CELL_W - GAP)
#define GRID_X (SCREEN_W - GRID_W - 16)
#define GRID_Y (BAR_H + (SCREEN_H - BAR_H - ROWS * CELL_H) / 2)
#define REST    -.45f
#define SPIN_MS 4000 /* the model turns after a choice, then rests: saves power */

static int sel, top; /* kept while other apps run */
static lv_obj_t *view;
static lv_timer_t *timer;
static float angle;
static uint32_t started;

static int count(void)
{
    int n = 0;
    while(apps[n].id) n++;
    return n;
}

static const model_t *model(const char *id)
{
    for(const model_t *m = models; m->id; m++)
        if(!strcmp(m->id, id)) return m;
    return NULL;
}

static void draw_model(lv_layer_t *l, const model_t *m)
{
    const float cx = GRID_X / 2.f, cy = BAR_H + 156, scale = 1.25f;
    const float c = cosf(angle), s = sinf(angle), a = cosf(.42f), b = sinf(.42f);
    for(int pass = 0; pass < 2; pass++) { /* far lines first */
        for(int i = 0; i < m->edges; i++) {
            float p[2][2], depth = 0;
            for(int k = 0; k < 2; k++) {
                const int8_t *v = m->edge[i] + k * 3;
                float x = v[0] * c + v[2] * s, z = v[2] * c - v[0] * s;
                float y = v[1] * a - z * b, d = v[1] * b + z * a;
                float f = 620 / (620 + d) * scale;
                p[k][0] = cx + x * f;
                p[k][1] = cy + y * f;
                depth += d;
            }
            if((depth > 0) == !pass)
                ui_line(l, p[0][0], p[0][1], p[1][0], p[1][1], pass ? 2 : 1, pass ? C_NEAR : C_FAR);
        }
    }
}

static void draw(lv_event_t *e)
{
    lv_layer_t *l = lv_event_get_layer(e);
    const app_t *a = &apps[sel];
    const model_t *m = model(a->id);
    int n = count();

    if(m) draw_model(l, m);
    ui_text(l, &font_big, 16, SCREEN_H - 112, LV_TEXT_ALIGN_LEFT, C_TEXT, a->name);
    ui_hint(l, 18, SCREEN_H - 42, a->open ? C_MINT : C_DIM, a->open ? "Enter: открыть" : "Ещё не готово",
            a->open ? LV_KEY_ENTER : 0);

    for(int i = 0; i < ROWS * COLS; i++) {
        int k = i + top * COLS, x = GRID_X + i % COLS * CELL_W, y = GRID_Y + i / COLS * CELL_H;
        bool on = k == sel;
        if(k >= n) break;
        lv_color_t c = ui_button(l, x, y, CELL_W - GAP, CELL_H - GAP, on, apps[k].open ? C_FAR : C_LINE);
        if(!on) c = apps[k].open ? C_TEXT : C_DIM;
        if((m = model(apps[k].id)))
            for(int j = 0; j < m->lines; j++) {
                const int8_t *q = m->icon[j];
                const float f = 28 / 120.f, ox = x + (CELL_W - GAP) / 2 - 14, oy = y + 13;
                ui_line(l, ox + q[0] * f, oy + q[1] * f, ox + q[2] * f, oy + q[3] * f, 2, c);
            }
        ui_text(l, &font_small, x + (CELL_W - GAP) / 2, y + 47, LV_TEXT_ALIGN_CENTER, c, apps[k].name);
    }
}

static void tick(lv_timer_t *t)
{
    uint32_t ms = lv_tick_elaps(started);
    float left = ms < SPIN_MS ? 1 - (float)ms / SPIN_MS : 0;
    angle = REST - 3 * left * left; /* slows down and stops facing the user */
    if(!left) lv_timer_pause(timer);
    lv_area_t a = {0, BAR_H, GRID_X - 1, SCREEN_H - 113};
    lv_obj_invalidate_area(view, &a);
}

static void spin(void)
{
    started = lv_tick_get();
    lv_timer_resume(timer);
    lv_obj_invalidate(view);
}

static void key(lv_event_t *e)
{
    int to = sel, n = count();
    switch(lv_event_get_key(e)) {
        case LV_KEY_LEFT: to--; break;
        case LV_KEY_RIGHT: to++; break;
        case LV_KEY_UP: to -= COLS; break;
        case LV_KEY_DOWN: to += COLS; if(to >= n && sel / COLS < (n - 1) / COLS) to = n - 1; break;
        case LV_KEY_ENTER: sys_open(&apps[sel]); return;
        default: return;
    }
    if(to < 0 || to >= n || to == sel) return;
    sel = to;
    if(sel / COLS < top) top = sel / COLS;
    if(sel / COLS >= top + ROWS) top = sel / COLS - ROWS + 1;
    spin();
}

static void click(int x, int y)
{
    if(x < GRID_X || y < GRID_Y || x >= GRID_X + COLS * CELL_W || y >= GRID_Y + ROWS * CELL_H) return;
    int k = (y - GRID_Y) / CELL_H * COLS + (x - GRID_X) / CELL_W + top * COLS;
    if(k >= count()) return;
    if(k != sel) {
        sel = k;
        spin();
    }
    sys_open(&apps[k]);
}

static void open(lv_obj_t *body)
{
    view = sys_canvas(body, draw, key, click);
    timer = lv_timer_create(tick, 33, NULL);
    spin();
}

static void close(void)
{
    lv_timer_delete(timer);
}

const app_t app_home = {"home", "flaOS", open, close};
