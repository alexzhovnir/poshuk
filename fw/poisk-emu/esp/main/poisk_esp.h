/* Poisk-1 emulator, ESP32-S3 port for the Waveshare ESP32-S3-Touch-LCD-2.8B.
 * Shared configuration and the interfaces between the port's modules.
 * Design: ../../docs/perf.md (sections 3.1, 4.4, 5). */
#ifndef POISK_ESP_H
#define POISK_ESP_H

#include <stdint.h>
#include <stdbool.h>
#include "video.h"

/* ---------------- build-time options ---------------- */

#ifndef POISK_PCLK_MHZ
#define POISK_PCLK_MHZ 16          /* panel pixel clock; 16 MHz = ~43.7 Hz refresh */
#endif
#ifndef POISK_BOUNCE_LINES
#define POISK_BOUNCE_LINES 8       /* panel rows per bounce buffer: multiple of 8 dividing 320 (perf.md
                                      suggests 16; 8 saves 15 KB of scarce internal RAM, deadline 274 us) */
#endif
#ifndef POISK_STATUS_BAR
#define POISK_STATUS_BAR 0         /* 0: 40-line borders top and bottom; 1: 80-line status bar at the bottom */
#endif

/* Orientation. Panel row R (0..639) = logical column x, panel pixel p (0..479)
 * in that row = logical row y. Prefer the free hardware mirrors:
 *   POISK_LCD_SS      1 = ST7701 C7h source-direction flip (mirrors y)
 *   POISK_LCD_GS      1 = ST7701 36h gate-direction flip (mirrors x)
 * Software flips cost a little ISR time:
 *   POISK_FLIP_X_SW   1 = render columns right-to-left (free: index arithmetic)
 *   POISK_FLIP_Y_SW   1 = reverse each panel row (one extra pass per row)
 * Default = the tiny386-ws28b bench setting (C7h SS on), a 90-degree rotation. */
#ifndef POISK_LCD_SS
#define POISK_LCD_SS 1
#endif
#ifndef POISK_LCD_GS
#define POISK_LCD_GS 0
#endif
#ifndef POISK_FLIP_X_SW
#define POISK_FLIP_X_SW 0
#endif
#ifndef POISK_FLIP_Y_SW
#define POISK_FLIP_Y_SW 0
#endif

#ifndef POISK_SPK_GPIO
#define POISK_SPK_GPIO -1          /* optional LEDC square-wave speaker pin; -1 = only the EXIO8 buzzer */
#endif

#define POISK_SD_ROOT "/sdcard"
#define POISK_DIR     POISK_SD_ROOT "/poisk"

#define PANEL_W 480                /* native scanline */
#define PANEL_H 640

/* ---------------- board.c ---------------- */
#define POISK_I2C_PORT 0           /* I2C_NUM_0, GPIO15 SDA / GPIO7 SCL: TCA9554 0x20, PCF85063 0x51 */
void board_early_init(void);       /* I2C, TCA9554, ST7701 init table (before the SD card) */
int  board_sd_mount(void);         /* 0 = mounted at /sdcard */
void board_backlight(int percent);
void board_buzzer(int on);

/* ---------------- lcd.c ---------------- */
typedef struct LcdStats {
    uint32_t panel_frames;         /* on_bounce_frame_finish count */
    uint32_t fills;                /* bounce fills since last read */
    uint32_t fill_avg_us_x100;     /* average fill time, 1/100 us */
    uint32_t fill_max_us_x100;     /* worst fill time, 1/100 us */
} LcdStats;

/* Create the no-frame-buffer RGB panel (call from a core-0 task). */
void lcd_start(const uint8_t *vram32k, int backlight);
/* Publish video registers (emulator task, between slices). Rebuilds and
 * swaps the double-buffered LUT when the mode or colours change. */
void lcd_set_video_regs(uint8_t p68, uint8_t p6a, uint8_t xv, uint8_t hdcol);   /* xv = E8h, hdcol = E9h */
/* Status bar text (up to 2 lines of 40 chars), task context. */
void lcd_set_status(const char *line1, const char *line2);
void lcd_set_font(const uint8_t *font8x8_128);   /* ROM font, chars 00-7Fh */
void lcd_get_stats(LcdStats *s);                 /* resets fill min/max */

/* ---------------- usb_kbd.c ---------------- */
/* HID usage events: usage (0x04..0xE7), down 1/0. */
typedef void (*usb_kbd_cb_t)(uint8_t usage, int down);
void usb_kbd_start(usb_kbd_cb_t cb);
int  usb_kbd_connected(void);

/* ---------------- ini.c ---------------- */
typedef struct PoiskIni {
    char bios[128], cart[128], fdc[128], fdd0[128], fdd1[128], hdc[128], hdd[128];
    int  ram_kb;                   /* 96 .. 640 */
    int  mem_kb;                   /* memory extension (docs/memory.md): 1024 / 2048 / 4096, 0 = none */
    int  backlight;                /* 0 .. 100 */
    int  speed;                    /* % of real time, 0 = unlimited */
    int  usb;                      /* 1 = start the USB keyboard host */
    int  buzzer;                   /* 1 = EXIO8 buzzer follows the speaker */
    int  wifi;                     /* 1 = Wi-Fi and network services (svc_esp.c) */
    char wifi_ssid[33], wifi_pass[65];  /* initial network (NVS keeps the last joined one) */
    char tz[64];                   /* POSIX TZ string, "" = CET-1CEST,M3.5.0,M10.5.0/3 */
    char ntp[64];                  /* SNTP server, "" = pool.ntp.org */
} PoiskIni;

void ini_defaults(PoiskIni *c);
int  ini_load(PoiskIni *c, const char *path);    /* 0 = read, -1 = no file (defaults kept) */

#endif
