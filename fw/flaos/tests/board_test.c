/* Screenless board: presses the keys from $KEYS (byte 1 and "x,y;" = a click), then saves the screen to $SHOT (PPM). */
#include "svc_host.h"
#include "board.h"
#include "lvgl.h"
#include "svc.h"
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint16_t frame[SCREEN_W * SCREEN_H];
static uint32_t now;
static const char *keys;
static int light;

static uint32_t tick(void) { return now; }

static void flush(lv_display_t *d, const lv_area_t *a, uint8_t *px) { lv_display_flush_ready(d); }

static lv_indev_data_t mouse;
static int click; /* steps left */

static void read_mouse(lv_indev_t *i, lv_indev_data_t *data)
{
    *data = mouse;
    data->state = click > 1 ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    if(click) click--;
}

static void read_key(lv_indev_t *i, lv_indev_data_t *data)
{
    static bool down;
    static uint32_t wait;               /* byte 5 = a pause of 2 seconds */
    if(!down && *keys == 5) {
        keys++;
        wait = now + 2000;
    }
    if(now < wait) {
        data->state = LV_INDEV_STATE_RELEASED;
        down = false;
        return;
    }
    if(!down && !click && *keys == 1) {
        int x, y;
        sscanf(keys + 1, "%d,%d", &x, &y);
        mouse.point = (lv_point_t){x, y};
        keys = strchr(keys, ';') + 1;
        click = 6;
    }
    down = !down && !click && *keys && *keys != 1;
    data->state = down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    if(!down) return;
    int n = 1;
    while(((unsigned char)keys[n] & 0xC0) == 0x80) n++;
    data->key = 0;
    memcpy(&data->key, keys, n);
    keys += n;
}

void board_keys(bool all) {}

void board_init(void)
{
    keys = getenv("KEYS") ? getenv("KEYS") : "";
    lv_tick_set_cb(tick);
    lv_display_t *d = lv_display_create(SCREEN_W, SCREEN_H);
    lv_display_set_buffers(d, frame, NULL, sizeof frame, LV_DISPLAY_RENDER_MODE_DIRECT);
    lv_display_set_flush_cb(d, flush);
    lv_indev_t *i = lv_indev_create();
    lv_indev_set_type(i, LV_INDEV_TYPE_KEYPAD);
    lv_indev_set_read_cb(i, read_key);
    i = lv_indev_create();
    lv_indev_set_type(i, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(i, read_mouse);
}

bool board_run(void)
{
    static int rest;
    if(!rest) rest = getenv("REST") ? atoi(getenv("REST")) : 130;
    now += 35;
    if(getenv("LIVENET")) usleep(35000);
    if(getenv("WAIT")) usleep(atoi(getenv("WAIT"))); /* two of them can talk, faster than in life */
    lv_timer_handler();
    if(*keys || --rest > 0) return true;
    FILE *f = getenv("SHOT") ? fopen(getenv("SHOT"), "wb") : NULL;
    if(f) {
        fprintf(f, "P6 %d %d 255\n", SCREEN_W, SCREEN_H);
        for(int k = 0; k < SCREEN_W * SCREEN_H; k++) {
            uint16_t p = light ? frame[k] : 0;
            fputc((p >> 11) * 255 / 31, f);
            fputc((p >> 5 & 63) * 255 / 63, f);
            fputc((p & 31) * 255 / 31, f);
        }
        fclose(f);
    }
    return false;
}

void board_status(board_status_t *s)
{
    *s = (board_status_t){.battery = 87, .wifi = true, .module = "LoRa"};
}

const char *board_card(void) 
{
    const char *c = getenv("CARD");
    return c && *c ? c : NULL;
}

/* PAD = buttons pressed every second, -1 = a player that drives at random and shoots only up, not at the base */
int board_pad(int player)
{
    int pad = getenv("PAD") ? atoi(getenv("PAD")) : 0;
    if(pad < 0) return (const int[]){PAD_UP | PAD_A, PAD_LEFT, PAD_UP | PAD_A, PAD_RIGHT, PAD_DOWN}[((now / 700 + player) * 2654435761u >> 16) % 5];
    return now / 500 % 2 ? pad : 0;
}

void board_sound(const int16_t *samples, int count)
{
    static FILE *f;
    if(!f && getenv("SOUND")) f = fopen(getenv("SOUND"), "wb");
    if(f) fwrite(samples, 2, count, f);
}

void board_beep(void) {}

/* The internet of the tests: canned answers, NONET=1 switches it off */
static const char *answer;

static int get(void *c, const char *url, int *h)
{
    if(getenv("NONET")) return SVC_E_NONET;
    answer = strstr(url, "name=%D0") ? "{\"results\":[{\"id\":1,\"name\":\"Лондон\",\"latitude\":51.5,\"longitude\":-0.12}]}" :
             strstr(url, "name=") ? "{\"generationtime_ms\":0.5}" :
             "{\"current_units\":{\"temperature_2m\":\"°C\"},\"current\":{\"temperature_2m\":-3.4,\"relative_humidity_2m\":81,\"weather_code\":71,\"wind_speed_10m\":4.2},"
             "\"daily_units\":{},\"daily\":{\"time\":[1],\"weather_code\":[71,3,0,61,95],\"temperature_2m_max\":[-1.2,0.4,3.0,5.5,7.1],\"temperature_2m_min\":[-6.0,-4.1,-2.2,0.1,2.9]}}";
    *h = 1;
    return 0;
}

static int ask(void *c, const uint8_t *t, uint16_t len, int fresh, int *h)
{
    answer = len == 6 && !memcmp(t, "\x8F\xE0\xA8\xA2\xA5\xE2", 6) ? "\x8F\xE0\xA8\xA2\xA5\xE2! 2 + 2 = 4" : "?"; /* Привет */
    *h = 1;
    return 0;
}

static int recv_(void *c, int h, uint8_t *buf, uint16_t len, uint16_t *got)
{
    *got = LV_MIN(len, LV_MIN(100, strlen(answer)));
    memcpy(buf, answer, *got);
    answer += *got;
    return 0;
}

static int status(void *c, int h, SvcConnStatus *s)
{
    *s = (SvcConnStatus){SVC_ST_EOF, strlen(answer), 200};
    return 0;
}

static int close_(void *c, int h) { return 0; }

static int info(void *c, char *name, uint8_t *ready)
{
    *ready = !getenv("NOKEY");
    return 0;
}

const struct SvcBackend *board_net(void)
{
    static SvcHost *h;                  /* LIVENET=1: the real internet */
    if(getenv("LIVENET") && !h) h = svc_host_create(1, 0);
    if(h) return svc_host_backend(h);
    static const SvcBackend b = {.http_get = get, .agent_ask = ask, .agent_info = info, .conn_recv = recv_, .conn_status = status, .conn_close = close_};
    return &b;
}

void board_bright(int percent) { light = percent; }

bool board_space(uint64_t *free, uint64_t *all)
{
    *free = 12300000000;
    *all = 32000000000;
    return board_card();
}
