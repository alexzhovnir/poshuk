/* Poisk-1 ESP port: tiny poisk.ini parser.
 * Lines "key = value"; ';' or '#' at the line start or after a space or tab
 * start a comment (so "wifi_pass = ab#cd" keeps its '#'); [sections] are ignored.
 * A relative file name is taken from /sdcard/poisk/. An empty value ("cart =")
 * disables an optional file. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "poisk_esp.h"

static void set_path(char *dst, size_t n, const char *v)
{
    if (!*v) { dst[0] = 0; return; }
    if (v[0] == '/') snprintf(dst, n, "%s", v);
    else snprintf(dst, n, "%s/%s", POISK_DIR, v);
}

void ini_defaults(PoiskIni *c)
{
    memset(c, 0, sizeof *c);
    set_path(c->bios, sizeof c->bios, "bios.bin");
    set_path(c->cart, sizeof c->cart, "cart.bin");
    set_path(c->fdc,  sizeof c->fdc,  "fdc.bin");
    set_path(c->fdd0, sizeof c->fdd0, "fdd0.img");
    set_path(c->fdd1, sizeof c->fdd1, "fdd1.img");
    set_path(c->hdc,  sizeof c->hdc,  "hdc.bin");
    set_path(c->hdd,  sizeof c->hdd,  "hdd.img");
    c->ram_kb = 640;
    c->mem_kb = 2048;
    c->backlight = 60;
    c->speed = 100;
    c->usb = 1;
    c->buzzer = 1;
    c->wifi = 1;
}

static char *trim(char *s)
{
    while (isspace((unsigned char)*s)) s++;
    char *e = s + strlen(s);
    while (e > s && isspace((unsigned char)e[-1])) *--e = 0;
    return s;
}

int ini_load(PoiskIni *c, const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        char *s = line;
        for (char *p = s; *p; p++)
            if ((*p == ';' || *p == '#') && (p == s || p[-1] == ' ' || p[-1] == '\t')) { *p = 0; break; }
        s = trim(s);
        if (!*s || *s == '[') continue;
        char *eq = strchr(s, '=');
        if (!eq) continue;
        *eq = 0;
        char *k = trim(s), *v = trim(eq + 1);
        for (char *p = k; *p; p++) *p = (char)tolower((unsigned char)*p);
        if      (!strcmp(k, "bios")) set_path(c->bios, sizeof c->bios, v);
        else if (!strcmp(k, "cart")) set_path(c->cart, sizeof c->cart, v);
        else if (!strcmp(k, "fdc") || !strcmp(k, "fdc_rom")) set_path(c->fdc, sizeof c->fdc, v);
        else if (!strcmp(k, "fdd0") || !strcmp(k, "fdd")) set_path(c->fdd0, sizeof c->fdd0, v);
        else if (!strcmp(k, "fdd1")) set_path(c->fdd1, sizeof c->fdd1, v);
        else if (!strcmp(k, "hdc") || !strcmp(k, "hdc_rom")) set_path(c->hdc, sizeof c->hdc, v);
        else if (!strcmp(k, "hdd")) set_path(c->hdd, sizeof c->hdd, v);
        else if (!strcmp(k, "ram")) c->ram_kb = atoi(v);
        else if (!strcmp(k, "mem")) {      /* 1M / 2M / 4M (or KB), 0 = no EMS/UMB */
            char *e;
            long n = strtol(v, &e, 10);
            if (*e == 'M' || *e == 'm') n *= 1024;
            if (n == 0 || n == 1024 || n == 2048 || n == 4096) c->mem_kb = (int)n;
            else printf("poisk.ini: mem = %s: want 1M, 2M, 4M or 0, keeping %dK\n", v, c->mem_kb);
        }
        else if (!strcmp(k, "backlight")) c->backlight = atoi(v);
        else if (!strcmp(k, "speed")) c->speed = atoi(v);
        else if (!strcmp(k, "usb")) c->usb = atoi(v);
        else if (!strcmp(k, "buzzer")) c->buzzer = atoi(v);
        else if (!strcmp(k, "wifi")) c->wifi = atoi(v);
        else if (!strcmp(k, "wifi_ssid")) strlcpy(c->wifi_ssid, v, sizeof c->wifi_ssid);
        else if (!strcmp(k, "wifi_pass")) strlcpy(c->wifi_pass, v, sizeof c->wifi_pass);
        else if (!strcmp(k, "tz")) strlcpy(c->tz, v, sizeof c->tz);
        else if (!strcmp(k, "ntp")) strlcpy(c->ntp, v, sizeof c->ntp);
        else printf("poisk.ini: unknown key '%s'\n", k);
    }
    fclose(f);
    if (c->ram_kb < 16) c->ram_kb = 16;
    if (c->ram_kb > 640) c->ram_kb = 640;
    if (c->backlight < 0) c->backlight = 0;
    if (c->backlight > 100) c->backlight = 100;
    if (c->speed < 0) c->speed = 0;
    return 0;
}
