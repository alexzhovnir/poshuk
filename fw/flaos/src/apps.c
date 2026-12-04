/* The application list, in the order of the home screen. */
#include "sys.h"

void console_open(lv_obj_t *body);
void notes_open(lv_obj_t *body);
void notes_close(void);
void files_open(lv_obj_t *body);
void files_close(void);
void poisk_open(lv_obj_t *body);
void poisk_close(void);
void settings_open(lv_obj_t *body);
void reader_open(lv_obj_t *body);
void reader_close(void);
void games_open(lv_obj_t *body);
void games_close(void);
void chat_open(lv_obj_t *body);
void chat_close(void);
void lora_open(lv_obj_t *body);
void lora_close(void);
void weather_open(lv_obj_t *body);
void weather_close(void);
void gps_open(lv_obj_t *body);
void gps_close(void);
void remote_open(lv_obj_t *body);
void nfc_open(lv_obj_t *body);
void nfc_close(void);
void sensor_open(lv_obj_t *body);
void sensor_close(void);
void clock_open(lv_obj_t *body);
void clock_close(void);
void calc_open(lv_obj_t *body);
void calendar_open(lv_obj_t *body);
void calendar_close(void);
void timer_open(lv_obj_t *body);
void timer_close(void);

const app_t apps[] = {
    {"console", "Консоль", console_open},
    {"chat", "Чат", chat_open, chat_close},
    {"games", "Ігри", games_open, games_close},
    {"poisk", "Пошук", poisk_open, poisk_close},
    {"lora", "LoRa", lora_open, lora_close},
    {"notes", "Нотатки", notes_open, notes_close},
    {"files", "Файли", files_open, files_close},
    {"settings", "Параметри", settings_open},
    {"clock", "Годинник", clock_open, clock_close},
    {"calc", "Лічба", calc_open},
    {"calendar", "Календар", calendar_open, calendar_close},
    {"weather", "Погода", weather_open, weather_close},
    {"book", "Читалка", reader_open, reader_close},
    {"gps", "GPS", gps_open, gps_close},
    {"remote", "Пульт", remote_open},
    {"nfc", "NFC", nfc_open, nfc_close},
    {"sensor", "Датчики", sensor_open, sensor_close},
    {"timer", "Таймер", timer_open, timer_close},
    {0}
};
