/* Weather from open-meteo.com: free, needs no key. The city is kept in weather.txt. */
#include "board.h"
#include "dates.h"
#include "net.h"
#include "store.h"
#include "sys.h"
#include "ui.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define FILE_NAME "weather.txt"
#define DAYS 5

static lv_obj_t *view;
static lv_timer_t *timer;
static net_t net;
static char place[64], input[64];
static double lat, lon;
static int cursor;
static bool asking, finding, ready;     /* asking = types a city, finding = looks for it */
static const char *error;
static float now_t, wind, high[DAYS], low[DAYS];
static int humid, code, codes[DAYS];

static const char *words(int c)         /* WMO codes */
{
    return c == 0 ? "Ясно" : c < 3 ? "Малооблачно" : c == 3 ? "Пасмурно" : c < 50 ? "Туман" : c < 60 ? "Морось" :
           c < 70 ? "Дождь" : c < 80 ? "Снег" : c < 83 ? "Ливень" : c < 90 ? "Снегопад" : "Гроза";
}

/* Number number i of "key": 1 or "key": [1, 2, 3] after the place from */
static double number(const char *from, const char *key, int i)
{
    char s[40];
    snprintf(s, sizeof s, "\"%s\":", key);
    const char *p = from ? strstr(from, s) : NULL;
    if(!p) return 0;
    p += strlen(s);
    if(*p == '[') p++;
    while(i-- && p) p = (p = strchr(p, ',')) ? p + 1 : NULL;
    return p ? atof(p) : 0;
}

static void forecast(void)
{
    char url[256];
    snprintf(url, sizeof url, "https://api.open-meteo.com/v1/forecast?latitude=%.2f&longitude=%.2f&timezone=auto&forecast_days=%d&wind_speed_unit=ms"
             "&current=temperature_2m,relative_humidity_2m,weather_code,wind_speed_10m&daily=weather_code,temperature_2m_max,temperature_2m_min", lat, lon, DAYS);
    finding = false;
    if(!net_get(&net, url)) error = net.error;
}

static void find(void)
{
    char url[256], name[200];
    net_escape(name, sizeof name - 40, input);
    snprintf(url, sizeof url, "https://geocoding-api.open-meteo.com/v1/search?count=1&language=ru&name=%s", name);
    finding = true;
    if(!net_get(&net, url)) error = net.error;
}

static void found(void)
{
    const char *r = strstr(net.text, "\"results\":["), *p = r ? strstr(r, "\"name\":\"") : NULL;
    if(!p) {
        error = "Город не найден";
        return;
    }
    p += 8;
    snprintf(place, sizeof place, "%.*s", (int)strcspn(p, "\""), p);
    lat = number(r, "latitude", 0);
    lon = number(r, "longitude", 0);
    asking = ready = false;
    char s[128], file[128] = FILE_NAME;
    snprintf(s, sizeof s, "%.4f %.4f %s", lat, lon, place);
    if(board_card()) note_save(board_card(), file, s);
    forecast();
}

static void parse(void)
{
    const char *c = strstr(net.text, "\"current\":{"), *d = strstr(net.text, "\"daily\":{");
    if(!c || !d) {
        error = "Непонятный ответ сервера";
        return;
    }
    now_t = number(c, "temperature_2m", 0);
    humid = number(c, "relative_humidity_2m", 0);
    code = number(c, "weather_code", 0);
    wind = number(c, "wind_speed_10m", 0);
    for(int i = 0; i < DAYS; i++) {
        codes[i] = number(d, "weather_code", i);
        high[i] = number(d, "temperature_2m_max", i);
        low[i] = number(d, "temperature_2m_min", i);
    }
    ready = true;
}

static void tick(lv_timer_t *t)
{
    net_state_t s = net_poll(&net);
    if(s == NET_IDLE) return;
    if(s == NET_FAIL) error = net.error;
    if(s == NET_DONE) finding ? found() : parse();
    lv_obj_invalidate(view);
}

static const char *degrees(float v)
{
    static char s[12];
    int n = lroundf(v);
    snprintf(s, sizeof s, n ? "%+d°" : "%d°", n);
    return s;
}

static void draw(lv_event_t *e)
{
    lv_layer_t *l = lv_event_get_layer(e);
    char s[64];
    if(asking) {
        ui_text(l, &font_mid, 16, BAR_H + 16, LV_TEXT_ALIGN_LEFT, C_TEXT, "Какой город?");
        ui_field(l, 16, BAR_H + 60, 60, input, cursor);
    } else {
        ui_text(l, &font_mid, 16, BAR_H + 16, LV_TEXT_ALIGN_LEFT, C_AMBER, place);
        if(ready) {
            ui_text(l, &font_big, 16, BAR_H + 56, LV_TEXT_ALIGN_LEFT, C_TEXT, degrees(now_t));
            ui_text(l, &font_mid, 190, BAR_H + 62, LV_TEXT_ALIGN_LEFT, C_TEXT, words(code));
            snprintf(s, sizeof s, "Ветер %.0f м/с, влажность %d%%", wind, humid);
            ui_text(l, &font_ui, 190, BAR_H + 98, LV_TEXT_ALIGN_LEFT, C_DIM, s);
        }
        for(int i = 0; ready && i < DAYS; i++) {
            time_t t = time(NULL) + i * 86400;
            int w = (SCREEN_W - 32) / DAYS, x = 16 + i * w, y = BAR_H + 170, mid = x + w / 2 - 3;
            ui_rect(l, x, y, w - 6, 190, C_CELL);
            snprintf(s, sizeof s, "%s", i ? date_days[localtime(&t)->tm_wday] : "Сегодня");
            ui_text(l, &font_ui, mid, y + 14, LV_TEXT_ALIGN_CENTER, i ? C_DIM : C_AMBER, s);
            ui_text(l, &font_mid, mid, y + 56, LV_TEXT_ALIGN_CENTER, C_TEXT, degrees(high[i]));
            ui_text(l, &font_mid, mid, y + 92, LV_TEXT_ALIGN_CENTER, C_DIM, degrees(low[i]));
            ui_text(l, &font_ui, mid, y + 144, LV_TEXT_ALIGN_CENTER, C_TEXT, words(codes[i]));
        }
    }
    int x = 16, y = ui_foot(l, error ? C_AMBER : C_DIM, error ? error : net.handle ? "Загружаю" : ready && !asking ? "Данные: open-meteo.com" : "");
    x = ui_hint(l, x, y, C_DIM, asking ? "Enter: найти" : "Enter: другой город", LV_KEY_ENTER);
    ui_hint(l, x, y, C_DIM, asking && *place ? "Esc: назад" : "Esc: в меню", LV_KEY_ESC);
}

static void key(lv_event_t *e)
{
    uint32_t k = lv_event_get_key(e);
    lv_obj_invalidate(view);
    error = NULL;
    if(!asking) {
        if(k != LV_KEY_ENTER) return;
        asking = true;
        *input = cursor = 0;
    } else if(k == LV_KEY_ESC && *place) {
        asking = false;
        lv_event_stop_processing(e);
    } else if(k == LV_KEY_ENTER) {
        if(input[strspn(input, " ")]) find();
    } else if(k != LV_KEY_ESC) ui_type(input, 48, &cursor, k);
}

void weather_open(lv_obj_t *body)
{
    char s[128];
    error = NULL;
    *input = cursor = 0;
    view = sys_canvas(body, draw, key, NULL);
    timer = lv_timer_create(tick, 100, NULL);
    if(!*place && board_card() && note_load(board_card(), FILE_NAME, s, sizeof s) == NOTE_OK)
        sscanf(s, "%lf %lf %63[^\n]", &lat, &lon, place);
    asking = !*place;
    if(!asking) forecast();
}

void weather_close(void)
{
    net_close(&net);
    lv_timer_delete(timer);
}
