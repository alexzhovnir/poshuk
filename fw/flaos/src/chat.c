/* Chat with the agent. The talk is kept until flaOS is closed. */
#include "net.h"
#include "sys.h"
#include "talk.h"
#include "ui.h"

static lv_obj_t *view;
static lv_timer_t *timer;
static talk_t talk;
static net_t net;
static const char *error;

static void draw(lv_event_t *e)
{
    lv_layer_t *l = lv_event_get_layer(e);
    if(!net_agent()) {
        ui_text(l, &font_mid, 16, 56, LV_TEXT_ALIGN_LEFT, C_TEXT, "Потрібен ключ Claude API");
        ui_text(l, &font_ui, 16, 100, LV_TEXT_ALIGN_LEFT, C_DIM, "Створи в домашній папці файл .poisk/agent.conf з одним рядком:");
        ui_text(l, &font_mono, 16, 134, LV_TEXT_ALIGN_LEFT, C_AMBER, "key=твій ключ");
        ui_text(l, &font_ui, 16, 172, LV_TEXT_ALIGN_LEFT, C_DIM, "Відповіді платні: їх оплачує власник ключа.");
        ui_hint(l, 16, ui_foot(l, C_DIM, ""), C_DIM, "Esc: до меню", LV_KEY_ESC);
        return;
    }
    talk_draw(l, &talk);
    int x = 16, y = ui_foot(l, C_AMBER, error ? error : net.handle ? "Claude відповідає" : "");
    x = ui_hint(l, x, y, C_DIM, "Enter: спитати", LV_KEY_ENTER);
    ui_hint(l, x, y, C_DIM, "PgUp: вище", KEY_PGUP);
}

static void tick(lv_timer_t *t)
{
    net_state_t s = net_poll(&net);
    if(s == NET_IDLE) return;
    if(net.len) talk_add(&talk, net.text);
    net.len = 0;
    if(s == NET_FAIL) error = net.error;
    lv_obj_invalidate(view);
}

static void key(lv_event_t *e)
{
    error = NULL;
    lv_obj_invalidate(view);
    if(!net_agent() || !talk_key(&talk, lv_event_get_key(e)) || net.handle) return;
    if(!net_ask(&net, talk.input)) {
        error = net.error;
        return;
    }
    talk_sent(&talk);
    talk_line(&talk, "");
}

void chat_open(lv_obj_t *body)
{
    error = NULL;
    view = sys_canvas(body, draw, key, NULL);
    timer = lv_timer_create(tick, 50, NULL);
}

void chat_close(void)
{
    net_close(&net);
    lv_timer_delete(timer);
}
