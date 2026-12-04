/* LoRa: messages by radio to everyone who hears them. */
#include "modules.h"
#include "sys.h"
#include "talk.h"
#include "ui.h"
#include <stdio.h>
#include <string.h>

static lv_obj_t *view;
static lv_timer_t *timer;
static talk_t talk;
static const char *error;

static void draw(lv_event_t *e)
{
    lv_layer_t *l = lv_event_get_layer(e);
    talk_draw(l, &talk);
    if(!*talk.log) {
        char s[64];
        snprintf(s, sizeof s, "Ти в ефірі: %s", mod_radio_name());
        ui_text(l, &font_mid, 16, 56, LV_TEXT_ALIGN_LEFT, C_TEXT, s);
        ui_text(l, &font_ui, 16, 96, LV_TEXT_ALIGN_LEFT, C_DIM, "Повідомлення почують усі, хто поруч. Мережа не потрібна.");
    }
    int x = 16, y = ui_foot(l, C_AMBER, error ? error : mod_note);
    x = ui_hint(l, x, y, C_DIM, "Enter: передати", LV_KEY_ENTER);
    ui_hint(l, x, y, C_DIM, "Esc: до меню", LV_KEY_ESC);
}

static void tick(lv_timer_t *t)
{
    char s[RADIO_MAX + 1];
    while(mod_radio_get(s)) {
        for(char *p = s; *p; p++)
            if((unsigned char)*p < 32) *p = ' ';
        talk_line(&talk, *s == '>' ? " " : ""); /* only my lines start with > */
        talk_add(&talk, s);
        if(view) lv_obj_invalidate(view);
        else sys_notice("Повідомлення LoRa");
    }
}

static void key(lv_event_t *e)
{
    error = NULL;
    lv_obj_invalidate(view);
    if(!talk_key(&talk, lv_event_get_key(e))) return;
    char s[RADIO_MAX + 1];
    snprintf(s, sizeof s, "%s: %s", mod_radio_name(), talk.input);
    if(mod_radio_send(s)) talk_sent(&talk);
    else error = "Не передано";
}

void lora_open(lv_obj_t *body)
{
    error = NULL;
    sys_notice(NULL);
    talk.limit = RADIO_MAX - 32;        /* room for the name */
    view = sys_canvas(body, draw, key, NULL);
    if(!timer) timer = lv_timer_create(tick, 300, NULL); /* goes on listening */
    tick(timer);
}

void lora_close(void)
{
    view = NULL;
}
