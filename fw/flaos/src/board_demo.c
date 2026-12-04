/* Boards without modules: sample data. The radio is a file that all windows of flaOS on this computer share. */
#include "modules.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

const char mod_note[] = "Приклад: модуля немає";

bool mod_gps(gps_t *g)
{
    double t = time(NULL) % 600 / 600. * 6.283;
    *g = (gps_t){51.4779 + sin(t) * .002, -.0015 + cos(t) * .003, 46, 4.6, 9};
    return true;
}

bool mod_sensors(sensors_t *s)
{
    float t = time(NULL) % 3600 / 20.f;
    *s = (sensors_t){{22.4f + sinf(t), 41 + 3 * sinf(t / 2), 751 + sinf(t / 5), 320 + 40 * sinf(t * 2), 2 * sinf(t * 3), -1}};
    return true;
}

const char *mod_nfc(void)
{
    static const char *const cards[] = {"MIFARE Classic  04 A2 5F 1B", "NTAG215  04 8E 33 C2 7A 60 80"};
    time_t t = time(NULL);
    return t % 8 < 3 ? cards[t / 8 % 2] : NULL;
}

bool mod_ir(ir_t protocol, uint8_t address, uint8_t command)
{
    return true;
}

static const char *air(void)
{
    return getenv("AIR") ? getenv("AIR") : "build/air.txt";
}

const char *mod_radio_name(void)
{
    static char name[24];
    snprintf(name, sizeof name, "Пошук-%d", (int)getpid() % 1000);
    return name;
}

bool mod_radio_send(const char *text)
{
    FILE *f = fopen(air(), "a");
    if(!f) return false;
    fprintf(f, "%d %s\n", (int)getpid(), text);
    return !fclose(f);
}

bool mod_radio_get(char text[RADIO_MAX + 1])
{
    static long at = -1;
    char line[RADIO_MAX + 32];
    FILE *f = fopen(air(), "r");
    if(!f) {
        at = 0;
        return false;
    }
    if(at < 0) {                        /* only what is sent from now on */
        fseek(f, 0, SEEK_END);
        at = ftell(f);
    }
    fseek(f, at, SEEK_SET);
    bool got = false;
    while(!got && fgets(line, sizeof line, f) && strchr(line, '\n')) {
        at = ftell(f);
        char *p;
        if(strtol(line, &p, 10) == getpid() || *p != ' ') continue;
        p[strcspn(p, "\n")] = 0;
        snprintf(text, RADIO_MAX + 1, "%s", p + 1);
        got = true;
    }
    fclose(f);
    return got;
}
