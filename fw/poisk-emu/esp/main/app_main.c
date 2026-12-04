/* Poisk-1 emulator on the Waveshare ESP32-S3-Touch-LCD-2.8B.
 *
 * Core 0: app_main (board init, SD, machine setup), RGB panel ISR (bounce
 *         buffers), USB host + keyboard, console input, speaker.
 * Core 1: the emulator task alone, paced to real time (docs/perf.md 4.4).
 * Files: /sdcard/poisk/{bios.bin, cart.bin, fdc.bin, fdd0.img, fdd1.img,
 *        hdc.bin, hdd.img, poisk.ini}. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_memory_utils.h"
#include "driver/uart.h"
#include "driver/usb_serial_jtag.h"
#include "esp_vfs_dev.h"
#include "driver/ledc.h"
#include "machine.h"
#include "keymap.h"
#include "keymap_priv.h"
#include "poisk_alloc.h"
#include "poisk_esp.h"
#include "svc_esp.h"

static const char *TAG = "poisk";

#define FONT_OFF   0x1A6E          /* F000:FA6E in both ROMs (host/hostcommon.c) */
#define KEY_HOLD   4               /* frames per typing phase (BIOS scans at ~19 Hz) */
#define CHUNK_CLK  5000            /* 1 ms of guest time per run call */

static PoiskIni ini;
static Machine *mach;
static Keymap km;
static KeyChars kc;
static DRAM_ATTR uint8_t font_copy[128 * 8];
static int have_font;
static char disk_info[48];
static int low_ram_kb;            /* guest RAM in internal SRAM, KB */

/* ---------------- input events (core 0 -> emulator task) ---------------- */
typedef struct InEv {
    uint8_t  kind;                 /* 0 = live key (set-1 code), 1 = typed char, 2 = typed set-1 key */
    int8_t   down;
    uint16_t code;
} InEv;
static QueueHandle_t in_q;

/* HID usage -> PC/XT set-1 code (0xE0xx = extended), 0 = none. */
static const uint16_t hid2set1[0x66] = {
    [0x04] = 0x1E, [0x05] = 0x30, [0x06] = 0x2E, [0x07] = 0x20, [0x08] = 0x12, [0x09] = 0x21,
    [0x0A] = 0x22, [0x0B] = 0x23, [0x0C] = 0x17, [0x0D] = 0x24, [0x0E] = 0x25, [0x0F] = 0x26,
    [0x10] = 0x32, [0x11] = 0x31, [0x12] = 0x18, [0x13] = 0x19, [0x14] = 0x10, [0x15] = 0x13,
    [0x16] = 0x1F, [0x17] = 0x14, [0x18] = 0x16, [0x19] = 0x2F, [0x1A] = 0x11, [0x1B] = 0x2D,
    [0x1C] = 0x15, [0x1D] = 0x2C,
    [0x1E] = 0x02, [0x1F] = 0x03, [0x20] = 0x04, [0x21] = 0x05, [0x22] = 0x06, [0x23] = 0x07,
    [0x24] = 0x08, [0x25] = 0x09, [0x26] = 0x0A, [0x27] = 0x0B,
    [0x28] = 0x1C, [0x29] = 0x01, [0x2A] = 0x0E, [0x2B] = 0x0F, [0x2C] = 0x39, [0x2D] = 0x0C,
    [0x2E] = 0x0D, [0x2F] = 0x1A, [0x30] = 0x1B, [0x31] = 0x2B, [0x32] = 0x2B, [0x33] = 0x27,
    [0x34] = 0x28, [0x35] = 0x29, [0x36] = 0x33, [0x37] = 0x34, [0x38] = 0x35, [0x39] = 0x3A,
    [0x3A] = 0x3B, [0x3B] = 0x3C, [0x3C] = 0x3D, [0x3D] = 0x3E, [0x3E] = 0x3F, [0x3F] = 0x40,
    [0x40] = 0x41, [0x41] = 0x42, [0x42] = 0x43, [0x43] = 0x44, [0x44] = 0x57, [0x45] = 0x58,
    [0x46] = 0xE037, [0x47] = 0x46, [0x49] = 0xE052, [0x4A] = 0xE047, [0x4B] = 0xE049,
    [0x4C] = 0xE053, [0x4D] = 0xE04F, [0x4E] = 0xE051, [0x4F] = 0xE04D, [0x50] = 0xE04B,
    [0x51] = 0xE050, [0x52] = 0xE048, [0x53] = 0x45, [0x54] = 0xE035, [0x55] = 0x37,
    [0x56] = 0x4A, [0x57] = 0x4E, [0x58] = 0xE01C, [0x59] = 0x4F, [0x5A] = 0x50, [0x5B] = 0x51,
    [0x5C] = 0x4B, [0x5D] = 0x4C, [0x5E] = 0x4D, [0x5F] = 0x47, [0x60] = 0x48, [0x61] = 0x49,
    [0x62] = 0x52, [0x63] = 0x53, [0x64] = 0x56, [0x65] = 0xE05D,
};
static const uint16_t hidmod2set1[8] = { 0x1D, 0x2A, 0x38, 0xE05B, 0xE01D, 0x36, 0xE038, 0xE05C };

static void on_usb_key(uint8_t usage, int down)
{
    uint16_t s = 0;
    if (usage >= 0xE0) s = hidmod2set1[usage - 0xE0];
    else if (usage < sizeof hid2set1 / sizeof hid2set1[0]) s = hid2set1[usage];
    if (!s) return;
    InEv e = { .kind = 0, .down = (int8_t)down, .code = s };
    xQueueSend(in_q, &e, 0);
}

/* Console input: ASCII is typed as Poisk characters. "`1".."`0" = F1..F10, "`e" = Esc. */
static void console_byte(uint8_t c, int *tick)
{
    InEv e = { .kind = 1, .down = 1, .code = c };
    if (*tick) {
        *tick = 0;
        if (c >= '1' && c <= '9') { e.kind = 2; e.code = (uint16_t)(0x3B + (c - '1')); }
        else if (c == '0') { e.kind = 2; e.code = 0x44; }
        else if (c == 'e') { e.kind = 1; e.code = 27; }
        else if (c != '`') return;
    } else if (c == '`') { *tick = 1; return; }
    if (c == '\r') e.code = '\n';
    if (c == 0x7F) e.code = '\b';
    xQueueSend(in_q, &e, 0);
}

static void console_task(void *arg)
{
    int jtag = (int)(intptr_t)arg, tick = 0;
    uart_driver_install(UART_NUM_0, 512, 0, 0, NULL, 0);
    if (jtag) {
        usb_serial_jtag_driver_config_t jc = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
        if (usb_serial_jtag_driver_install(&jc) == ESP_OK) esp_vfs_usb_serial_jtag_use_driver();
        else jtag = 0;
    }
    uint8_t buf[32];
    for (;;) {
        int n = uart_read_bytes(UART_NUM_0, buf, sizeof buf, pdMS_TO_TICKS(jtag ? 10 : 50));
        for (int i = 0; i < n; i++) console_byte(buf[i], &tick);
        if (jtag) {
            n = usb_serial_jtag_read_bytes(buf, sizeof buf, pdMS_TO_TICKS(10));
            for (int i = 0; i < n; i++) console_byte(buf[i], &tick);
        }
    }
}

/* ---------------- speaker ---------------- */
static volatile uint32_t spk_hz;          /* tone estimate, emulator task -> speaker task */

static void spk_task(void *arg)
{
    int buz = 0;
#if POISK_SPK_GPIO >= 0
    uint32_t last_hz = 0;
    ledc_timer_config_t t = { .speed_mode = LEDC_LOW_SPEED_MODE, .duty_resolution = LEDC_TIMER_10_BIT,
                              .timer_num = LEDC_TIMER_1, .freq_hz = 1000, .clk_cfg = LEDC_AUTO_CLK };
    ledc_timer_config(&t);
    ledc_channel_config_t c = { .gpio_num = POISK_SPK_GPIO, .speed_mode = LEDC_LOW_SPEED_MODE,
                                .channel = LEDC_CHANNEL_1, .timer_sel = LEDC_TIMER_1, .duty = 0 };
    ledc_channel_config(&c);
#endif
    for (;;) {
        uint32_t hz = spk_hz;
        int on = hz >= 20 && hz <= 15000;
        if (ini.buzzer && on != buz) { board_buzzer(on); buz = on; }
#if POISK_SPK_GPIO >= 0
        if (hz != last_hz) {
            if (on) {
                ledc_set_freq(LEDC_LOW_SPEED_MODE, LEDC_TIMER_1, hz);
                ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1, 512);
            } else {
                ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1, 0);
            }
            ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_1);
        }
        last_hz = hz;
#endif
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

/* ---------------- typing queue (emulator task) ---------------- */
typedef struct Typed { int8_t row, col, shift; } Typed;   /* shift: -1 leave, 0 up, 1 down */
#define TQ 128
static Typed tq[TQ];
static unsigned tq_rd, tq_wr;
static int t_phase;
static uint64_t t_next;

static void type_push(int row, int col, int shift)
{
    if (row < 0 || tq_wr - tq_rd >= TQ) return;
    tq[tq_wr++ % TQ] = (Typed){ (int8_t)row, (int8_t)col, (int8_t)shift };
}

static void type_step(uint64_t frame)
{
    if (tq_rd == tq_wr || frame < t_next) return;
    const Typed *t = &tq[tq_rd % TQ];
    int sh = t->shift > 0 && kc.shift.row >= 0;
    switch (t_phase) {
    case 0: if (sh) machine_key(mach, kc.shift.row, kc.shift.col, 1); break;
    case 1: machine_key(mach, t->row, t->col, 1); break;
    case 2: machine_key(mach, t->row, t->col, 0); break;
    case 3: if (sh) machine_key(mach, kc.shift.row, kc.shift.col, 0); break;
    }
    t_next = frame + ((t_phase == 0 && !sh) ? 0 : KEY_HOLD);
    if (++t_phase == 4) { t_phase = 0; tq_rd++; }
}

static void input_drain(void)
{
    InEv e;
    while (xQueueReceive(in_q, &e, 0) == pdTRUE) {
        if (e.kind == 0) {
            KeyPos p = keymap_lookup(&km, e.code);
            if (p.row >= 0) machine_key(mach, p.row, p.col, e.down);
        } else if (e.kind == 1) {
            if (e.code < 128) {
                KeyChord c = kc.ch[e.code];
                type_push(c.row, c.col, c.shift);
            }
        } else {
            KeyPos p = keymap_lookup(&km, e.code);
            type_push(p.row, p.col, -1);
        }
    }
}

/* ---------------- emulator task (core 1) ---------------- */
static void emu_task(void *arg)
{
    ESP_LOGI(TAG, "emulator on core %d, speed %d%%", esp_cpu_get_core_id(), ini.speed);
    const int speed = ini.speed;
    uint64_t c0 = machine_clock(mach);
    int64_t t0 = esp_timer_get_time();
    int64_t log_t = t0;
    uint64_t log_c = c0;
    uint32_t spk_rd = 0, spk_chunks = 0, spk_rises = 0;
    int last_level = machine_spk_level(mach);
    SpkEvent ev[32];

    for (;;) {
        input_drain();
        uint64_t clk = machine_clock(mach);
        type_step(clk / POISK_CLK_PER_FRAME);

        machine_run_clocks(mach, CHUNK_CLK);
        lcd_set_video_regs(machine_port68(mach), machine_port6a(mach), machine_xv(mach), machine_hdcol(mach));

        /* speaker: count rising edges over 10 ms of guest time */
        uint32_t n;
        do {
            spk_rd = machine_spk_events(mach, spk_rd, ev, 32, &n);
            for (uint32_t i = 0; i < n; i++) {
                if (ev[i].level && !last_level) spk_rises++;
                last_level = ev[i].level;
            }
        } while (n == 32);
        if (++spk_chunks == 10) {
            spk_hz = spk_rises * 100;
            spk_rises = 0;
            spk_chunks = 0;
        }

        int64_t now = esp_timer_get_time();
        clk = machine_clock(mach);
        if (speed > 0) {
            int64_t emu_us = (int64_t)((clk - c0) * 100 / ((uint64_t)POISK_CPU_HZ / 1000000 * speed));
            int64_t ahead = emu_us - (now - t0);
            if (ahead > 2000) vTaskDelay(pdMS_TO_TICKS(ahead / 1000));
            else if (ahead < -100000) { t0 = now; c0 = clk; }     /* behind: resync, no catch-up storm */
        }

        if (now - log_t >= 5000000) {
            double dt = (double)(now - log_t);
            uint64_t dc = clk - log_c;
            LcdStats ls;
            lcd_get_stats(&ls);
            static uint32_t pf_prev;
            uint32_t pf = ls.panel_frames - pf_prev;
            pf_prev = ls.panel_frames;
            double mhz = dc / dt;
            char net[96];
            svc_esp_status(net, sizeof net);
            printf("POISK,t=%lld,mhz=%.3f,frames=%llu,panel_fps=%.1f,fill_avg_us=%lu.%02lu,fill_max_us=%lu.%02lu,"
                   "fills=%lu,free_int_kb=%u,min_int_kb=%u,big_int_kb=%u,free_psram_kb=%u,ram_int_kb=%d,kbd=%s,%s\n",
                   now / 1000, mhz, (unsigned long long)(dc / POISK_CLK_PER_FRAME), pf * 1e6 / dt,
                   (unsigned long)(ls.fill_avg_us_x100 / 100), (unsigned long)(ls.fill_avg_us_x100 % 100),
                   (unsigned long)(ls.fill_max_us_x100 / 100), (unsigned long)(ls.fill_max_us_x100 % 100),
                   (unsigned long)ls.fills,
                   (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
                   (unsigned)(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL) / 1024),
                   (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024),
                   (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024), low_ram_kb,
                   usb_kbd_connected() ? "usb" : "none", net);
            char l1[48], l2[48];
            snprintf(l1, sizeof l1, "POISK-1 %4.2f MHz  RAM %dK/%dK  KBD %s", mhz, ini.ram_kb, low_ram_kb,
                     usb_kbd_connected() ? "USB" : "--");
            snprintf(l2, sizeof l2, "%s", disk_info);
            lcd_set_status(l1, l2);
            log_t = now;
            log_c = clk;
        }
    }
}

/* ---------------- setup ---------------- */
static uint8_t *load_file(const char *path, size_t *len, int required)
{
    *len = 0;
    if (!path[0]) return NULL;
    FILE *f = fopen(path, "rb");
    if (!f) {
        if (required) ESP_LOGE(TAG, "%s: not found", path);
        return NULL;
    }
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *p = n > 0 ? heap_caps_malloc((size_t)n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) : NULL;
    if (!p && n > 0) p = malloc((size_t)n);
    if (p && fread(p, 1, (size_t)n, f) != (size_t)n) { free(p); p = NULL; }
    fclose(f);
    if (p) { *len = (size_t)n; ESP_LOGI(TAG, "%s: %ld bytes", path, n); }
    return p;
}

static FILE *open_img(const char *path, int *ro)
{
    if (!path[0]) return NULL;
    *ro = 0;
    FILE *f = fopen(path, "r+b");
    if (!f) { f = fopen(path, "rb"); *ro = 1; }
    if (f) ESP_LOGI(TAG, "%s: attached%s", path, *ro ? " read-only" : "");
    return f;
}

/* perf.md 3.1: guest 00000-1FFFF in internal SRAM, the rest in PSRAM.
 * Internal RAM is short (Machine with VRAM ~113 KB, cpu_run ~52 KB IRAM,
 * bounce buffers 30 KB), so this runs last, after the panel, USB and the
 * core-0 tasks took theirs, and maps as much of the low 128 KB as fits
 * (16 KB steps, POISK_INT_RESERVE + svc_esp_int_reserve() left free). The lowest pages hold the IVT,
 * BIOS data, DOS kernel and stacks, so a partial block still pays. */
static void place_low_ram(void)
{
    const PoiskAllocInfo *ai = poisk_alloc_info();
    ESP_LOGI(TAG, "Machine %u B at %p (%s), RAM %u KB at %p (%s)",
             (unsigned)ai->machine_size, ai->machine, esp_ptr_internal(ai->machine) ? "internal" : "PSRAM",
             (unsigned)(ai->ram_size / 1024), ai->ram, esp_ptr_internal(ai->ram) ? "internal" : "PSRAM");
    if (machine_ems_pages(mach) >= 0) {   /* UMB + EMS pool: one block, PSRAM (poisk_alloc.c) */
        const uint8_t *umb = machine_bus(mach)->rd[0xB0000u >> PG_SHIFT] + 0xB0000u;
        ESP_LOGI(TAG, "memory %d KB: UMB 80 KB + EMS %d pages at %p (%s)", ini.mem_kb,
                 machine_ems_pages(mach), umb, esp_ptr_external_ram(umb) ? "PSRAM" : "internal");
    }
    if (!esp_ptr_internal(machine_vram(mach)))
        ESP_LOGW(TAG, "VRAM is not in internal RAM: the display may glitch during flash access");
    if (esp_ptr_internal(ai->ram)) return;
    size_t want = ai->ram_size < POISK_RAM_INTERNAL ? ai->ram_size : POISK_RAM_INTERNAL;
    size_t blk = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    size_t fre = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    size_t reserve = POISK_INT_RESERVE + svc_esp_int_reserve();     /* + network stack when Wi-Fi is on */
    size_t can = fre > reserve ? fre - reserve : 0;
    if (can > blk) can = blk;
    if (want > can) want = can;
    want &= ~(size_t)(16 * 1024 - 1);
    uint8_t *lo = want ? heap_caps_malloc(want, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) : NULL;
    if (!lo) {
        ESP_LOGW(TAG, "no internal RAM left (free %u KB): all guest RAM in PSRAM", (unsigned)(fre / 1024));
        return;
    }
    memcpy(lo, ai->ram, want);
    Bus *b = machine_bus(mach);
    bus_map_rd(b, 0, (uint32_t)want, lo);
    bus_map_wr(b, 0, (uint32_t)want, lo);
    low_ram_kb = (int)(want / 1024);
    ESP_LOGI(TAG, "guest 00000-%05X -> internal %p, %05X-%05X -> PSRAM", (unsigned)want - 1, lo,
             (unsigned)want, (unsigned)ai->ram_size - 1);
}

static void halt_forever(const char *why)
{
    ESP_LOGE(TAG, "stopped: %s", why);
    for (;;) {
        board_buzzer(1); vTaskDelay(pdMS_TO_TICKS(100));
        board_buzzer(0); vTaskDelay(pdMS_TO_TICKS(2900));
    }
}

void app_main(void)
{
    ESP_LOGI(TAG, "Poisk-1 emulator, free internal %u KB, PSRAM %u KB",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
    board_early_init();
    in_q = xQueueCreate(64, sizeof(InEv));

    ini_defaults(&ini);
    int sd = board_sd_mount();
    if (sd == 0 && ini_load(&ini, POISK_DIR "/poisk.ini") == 0) ESP_LOGI(TAG, "poisk.ini read");
    board_backlight(ini.backlight);

    size_t bios_len, cart_len, fdc_len, hdc_len;
    uint8_t *bios = load_file(ini.bios, &bios_len, 1);
    if (!bios) {
        uint8_t *black = heap_caps_calloc(1, VRAM_SIZE, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        if (black) lcd_start(black, ini.backlight);
        halt_forever(sd ? "no TF card" : "bios.bin missing in /sdcard/poisk/");
    }
    uint8_t *cart = load_file(ini.cart, &cart_len, 0);
    uint8_t *fdc = load_file(ini.fdc, &fdc_len, 0);
    uint8_t *hdc = load_file(ini.hdc, &hdc_len, 0);

    MachineConfig cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.bios = bios; cfg.bios_len = bios_len;
    cfg.ram_kb = ini.ram_kb;
    cfg.mem_kb = ini.mem_kb;
    cfg.cart = cart; cfg.cart_len = cart_len;
    cfg.fdc_rom = fdc; cfg.fdc_rom_len = fdc_len;
    cfg.hdc_rom = hdc; cfg.hdc_rom_len = hdc_len;
    cfg.cpu_mhz_x10 = 50;
    poisk_alloc_arm();
    mach = machine_create(&cfg);
    if (!mach) halt_forever("machine_create failed (out of memory?)");
    machine_set_svc_backend(mach, svc_esp_backend());   /* filled by svc_esp_start below, before the emulator runs */

    int ver = keymap_build(&km, bios, bios_len);
    keymap_chars_build(&kc, bios, bios_len);
    if (bios_len >= 0x2000) {
        const uint8_t *f = bios + bios_len - 0x2000 + FONT_OFF;
        int blank = 1, a = 0;
        for (int i = 0; i < 8; i++) { blank &= f[0x20 * 8 + i] == 0; a |= f['A' * 8 + i]; }
        if (blank && a) { memcpy(font_copy, f, sizeof font_copy); have_font = 1; }
    }
    ESP_LOGI(TAG, "ROM version %d, font %s", ver, have_font ? "found" : "not found");
    free(bios); free(cart); free(fdc); free(hdc);

    int ro;
    FILE *img;
    disk_info[0] = 0;
    if ((img = open_img(ini.fdd0, &ro))) {
        if (machine_fdd_insert(mach, 0, img, ro)) ESP_LOGW(TAG, "fdd0: no fdc.bin, image ignored");
        else strlcat(disk_info, "A: fdd0  ", sizeof disk_info);
    }
    if ((img = open_img(ini.fdd1, &ro))) {
        if (machine_fdd_insert(mach, 1, img, ro)) ESP_LOGW(TAG, "fdd1: no fdc.bin, image ignored");
        else strlcat(disk_info, "B: fdd1  ", sizeof disk_info);
    }
    if ((img = open_img(ini.hdd, &ro))) {
        if (machine_hdd_attach(mach, img)) ESP_LOGW(TAG, "hdd: no hdc.bin, image ignored");
        else strlcat(disk_info, "C: hdd", sizeof disk_info);
    }

    lcd_set_font(have_font ? font_copy : NULL);
    lcd_set_video_regs(machine_port68(mach), machine_port6a(mach), machine_xv(mach), machine_hdcol(mach));
    lcd_start(machine_vram(mach), ini.backlight);      /* core 0: the panel ISR lives here */
    lcd_set_status("POISK-1", disk_info);

    if (ini.usb) usb_kbd_start(on_usb_key);
    xTaskCreatePinnedToCore(console_task, "console", 3072, (void *)(intptr_t)(!ini.usb), 4, NULL, 0);
    xTaskCreatePinnedToCore(spk_task, "spk", 3072, NULL, 3, NULL, 0);
    svc_esp_start(&ini);           /* INT E0h services: RTC, battery, Wi-Fi (takes its internal RAM now) */
    place_low_ram();
    ESP_LOGI(TAG, "free internal before emulator task: %u KB",
             (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
    xTaskCreatePinnedToCore(emu_task, "emu", 8192, NULL, 5, NULL, 1);
}
