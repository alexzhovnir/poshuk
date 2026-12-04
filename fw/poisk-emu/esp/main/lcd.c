/* Poisk-1 ESP port: RGB panel without a frame buffer (docs/perf.md section 5).
 *
 * The ST7701 panel is 480 x 640 with 480-px scanlines; it is mounted turned
 * 90 degrees, so one panel scanline (row R = 0..639) is one column x of the
 * 640 x 480 logical picture, and pixel p (0..479) in it is logical row y.
 * The driver runs with no_fb + two internal bounce buffers; on_bounce_empty
 * (GDMA EOF ISR, core 0) fills each buffer straight from guest VRAM through
 * video_render_column (Poisk 640x200, lines doubled to 400 px; HD extension
 * 640x400, 400 real lines, l->lines / l->rep say which).
 * Row layout: POISK_STATUS_BAR 0 -> 40 px border | 400 px image | 40 px border;
 *             POISK_STATUS_BAR 1 -> 400 px image | 80 px status bar.
 *
 * Everything the ISR reads is in internal RAM: VRAM (inside the Machine,
 * allocated internal by app_main.c), the two LUTs, the status bitmap.
 * The ISR and video_render_column (P_HOT = IRAM_ATTR) are in IRAM, so the
 * picture survives CONFIG_LCD_RGB_ISR_IRAM_SAFE and cache-off periods. */
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "esp_log.h"
#include "esp_err.h"
#include "esp_attr.h"
#include "esp_cpu.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_rgb.h"
#include "esp_clk_tree.h"
#include "poisk_esp.h"

static const char *TAG = "lcd";

/* RGB timing - vendor ESP-IDF demo (as in fw/ports/tiny386-ws28b/lcd_ws28b.c) */
#define WS_HSYNC_PW 8
#define WS_HSYNC_BP 10
#define WS_HSYNC_FP 50
#define WS_VSYNC_PW 2
#define WS_VSYNC_BP 18
#define WS_VSYNC_FP 8
#define WS_GPIO_PCLK  41
#define WS_GPIO_DE    40
#define WS_GPIO_VSYNC 39
#define WS_GPIO_HSYNC 38

#if (PANEL_H % POISK_BOUNCE_LINES) || ((PANEL_H / 2) % POISK_BOUNCE_LINES) || (POISK_BOUNCE_LINES % 8)
#error "POISK_BOUNCE_LINES must be a multiple of 8 that divides 320"
#endif

#define IMG_H     VID_OUT_H                  /* 200 Poisk lines doubled, or 400 HD lines */
#define BORDER    ((PANEL_W - IMG_H) / 2)    /* 40 */
#define STATUS_H  (PANEL_W - IMG_H)          /* 80 */
#define STATUS_B  (STATUS_H / 8)             /* 10 bytes per column, 1 bpp */

/* ---- state shared with the ISR (internal DRAM) ---- */
static DRAM_ATTR VideoLut lut_buf[2];
static const VideoLut *volatile lut_cur = &lut_buf[0];
static DRAM_ATTR volatile uint8_t cur_p68;
static const uint8_t *volatile vram;

#if POISK_STATUS_BAR
static DRAM_ATTR uint8_t status_bits[2][PANEL_H][STATUS_B];   /* 2 x 6.4 KB, pre-transposed */
static volatile uint8_t status_cur;
static DRAM_ATTR uint16_t status_fg, status_bg;
#endif
static const uint8_t *font;

static DRAM_ATTR volatile uint32_t st_frames, st_fills, st_max_cyc;
static DRAM_ATTR volatile uint64_t st_sum_cyc;

P_INLINE void fill16(uint16_t *o, uint16_t v, int n)
{
    uint32_t w = v | ((uint32_t)v << 16);
    uint32_t *o32 = (uint32_t *)o;              /* o is 4-byte aligned: offsets 0, 40, 440 */
    for (int i = 0; i < n / 2; i++) o32[i] = w;
}

static IRAM_ATTR bool on_bounce_empty(esp_lcd_panel_handle_t panel, void *bb, int pos_px, int len_bytes, void *ctx)
{
    uint32_t t0 = esp_cpu_get_cycle_count();
    const VideoLut *l = lut_cur;
    /* lines * rep must be IMG_H whatever we read: if l is being rebuilt
     * (two LUT swaps during one fill), its lines and rep fields can come
     * from different modes, and 400 x 2 would write 400 px past this row
     * (and past the bounce buffer on the last row). Derive lines from rep;
     * video_render_column clamps lines to the LUT kind's source lines. */
    const int rep = (l->rep == 1) ? 1 : 2;
    const int lines = (rep == 1) ? IMG_H : IMG_H / 2;
    const uint8_t *vr = vram;
    const uint8_t p68 = cur_p68;
    const int row0 = pos_px / PANEL_W;
    const int nrows = len_bytes / (PANEL_W * 2);
    uint16_t *out = (uint16_t *)bb;
#if POISK_STATUS_BAR
    const uint8_t (*sb)[STATUS_B] = status_bits[status_cur];
    const uint16_t fg = status_fg, sbg = status_bg;
#else
    const uint16_t bg = l->px[0][0];            /* byte 0 = background in every mode */
#endif
    for (int r = 0; r < nrows; r++, out += PANEL_W) {
        int x = row0 + r;
#if POISK_FLIP_X_SW
        x = PANEL_H - 1 - x;
#endif
#if POISK_STATUS_BAR
        video_render_column(l, vr, p68, x, 0, lines, rep, out);
        const uint8_t *s = sb[x];
        uint16_t *o = out + IMG_H;
        for (int b = 0; b < STATUS_B; b++) {
            unsigned v = s[b];
            for (int i = 7; i >= 0; i--) *o++ = ((v >> i) & 1) ? fg : sbg;
        }
#else
        fill16(out, bg, BORDER);
        video_render_column(l, vr, p68, x, 0, lines, rep, out + BORDER);
        fill16(out + BORDER + IMG_H, bg, BORDER);
#endif
#if POISK_FLIP_Y_SW
        for (int i = 0, j = PANEL_W - 1; i < j; i++, j--) {
            uint16_t t = out[i]; out[i] = out[j]; out[j] = t;
        }
#endif
    }
    uint32_t d = esp_cpu_get_cycle_count() - t0;
    st_fills++;
    st_sum_cyc += d;
    if (d > st_max_cyc) st_max_cyc = d;
    return false;
}

static IRAM_ATTR bool on_frame_finish(esp_lcd_panel_handle_t panel, const esp_lcd_rgb_panel_event_data_t *e, void *ctx)
{
    st_frames++;
    return false;
}

void lcd_set_video_regs(uint8_t p68, uint8_t p6a, uint8_t xv, uint8_t hdcol)
{
    cur_p68 = p68;
    const VideoLut *a = lut_cur;
    if (video_lut_same(a, p68, p6a, xv, hdcol)) return;
    VideoLut *n = (a == &lut_buf[0]) ? &lut_buf[1] : &lut_buf[0];
    video_lut_update(n, p68, p6a, xv, hdcol);
    lut_cur = n;                                 /* one aligned pointer store */
#if POISK_STATUS_BAR
    status_fg = n->pal[15];
    status_bg = n->pal[1];
#endif
}

void lcd_set_font(const uint8_t *f) { font = f; }

void lcd_set_status(const char *line1, const char *line2)
{
#if POISK_STATUS_BAR
    uint8_t (*sb)[STATUS_B] = status_bits[status_cur ^ 1];
    memset(sb, 0, sizeof status_bits[0]);
    const char *lines[2] = { line1, line2 };
    for (int ln = 0; ln < 2 && font; ln++) {
        const char *t = lines[ln];
        if (!t) continue;
        int ybase = 12 + ln * 32;                /* 2x scaled 8x8 font: 16 px tall */
        for (int c = 0; t[c] && c < PANEL_H / 16; c++) {
            const uint8_t *g = font + ((unsigned char)t[c] & 0x7F) * 8;
            for (int gy = 0; gy < 8; gy++)
                for (int gx = 0; gx < 8; gx++) {
                    if (!(g[gy] & (0x80 >> gx))) continue;
                    for (int dx = 0; dx < 2; dx++)
                        for (int dy = 0; dy < 2; dy++) {
                            int x = c * 16 + gx * 2 + dx, y = ybase + gy * 2 + dy;
                            sb[x][y >> 3] |= (uint8_t)(0x80 >> (y & 7));
                        }
                }
        }
    }
    status_cur ^= 1;
#else
    (void)line1; (void)line2;
#endif
}

void lcd_get_stats(LcdStats *s)
{
    uint32_t fills = st_fills, mx = st_max_cyc;
    uint64_t sum = st_sum_cyc;
    st_fills = 0; st_sum_cyc = 0; st_max_cyc = 0;
    uint32_t mhz = 240;
    uint32_t hz = 0;
    if (esp_clk_tree_src_get_freq_hz(SOC_MOD_CLK_CPU, ESP_CLK_TREE_SRC_FREQ_PRECISION_CACHED, &hz) == ESP_OK && hz)
        mhz = hz / 1000000;
    s->panel_frames = st_frames;
    s->fills = fills;
    s->fill_avg_us_x100 = fills ? (uint32_t)(sum * 100 / fills / mhz) : 0;
    s->fill_max_us_x100 = mx * 100 / mhz;
}

void lcd_start(const uint8_t *vram32k, int backlight)
{
    vram = vram32k;
    lut_buf[0].valid = 0;
    video_lut_update(&lut_buf[0], 0, 0, 0, 0);
    lut_cur = &lut_buf[0];
#if POISK_STATUS_BAR
    status_fg = lut_buf[0].pal[15];
    status_bg = lut_buf[0].pal[1];
#endif

    esp_lcd_rgb_panel_config_t cfg = {
        .clk_src = LCD_CLK_SRC_DEFAULT,
        .timings = {
            .pclk_hz = POISK_PCLK_MHZ * 1000 * 1000,
            .h_res = PANEL_W,
            .v_res = PANEL_H,
            .hsync_pulse_width = WS_HSYNC_PW,
            .hsync_back_porch = WS_HSYNC_BP,
            .hsync_front_porch = WS_HSYNC_FP,
            .vsync_pulse_width = WS_VSYNC_PW,
            .vsync_back_porch = WS_VSYNC_BP,
            .vsync_front_porch = WS_VSYNC_FP,
            .flags = { .pclk_active_neg = 0 },
        },
        .data_width = 16,
        .bits_per_pixel = 16,
        .num_fbs = 0,
        .bounce_buffer_size_px = PANEL_W * POISK_BOUNCE_LINES,
        .sram_trans_align = 4,
        .hsync_gpio_num = WS_GPIO_HSYNC,
        .vsync_gpio_num = WS_GPIO_VSYNC,
        .de_gpio_num = WS_GPIO_DE,
        .pclk_gpio_num = WS_GPIO_PCLK,
        .disp_gpio_num = -1,
        .data_gpio_nums = {
            5, 45, 48, 47, 21,          /* B0-B4 */
            14, 13, 12, 11, 10, 9,      /* G0-G5 */
            46, 3, 8, 18, 17,           /* R0-R4 */
        },
        .flags = { .no_fb = 1 },
    };
    esp_lcd_panel_handle_t panel = NULL;
    ESP_ERROR_CHECK(esp_lcd_new_rgb_panel(&cfg, &panel));
    esp_lcd_rgb_panel_event_callbacks_t cbs = {
        .on_bounce_empty = on_bounce_empty,
        .on_bounce_frame_finish = on_frame_finish,
    };
    ESP_ERROR_CHECK(esp_lcd_rgb_panel_register_event_callbacks(panel, &cbs, NULL));
    ESP_ERROR_CHECK(esp_lcd_panel_reset(panel));
    ESP_ERROR_CHECK(esp_lcd_panel_init(panel));
    board_backlight(backlight);
    ESP_LOGI(TAG, "panel %dx%d no_fb, bounce %d lines x2, PCLK %d MHz, layout %s, core %d",
             PANEL_W, PANEL_H, POISK_BOUNCE_LINES, POISK_PCLK_MHZ,
             POISK_STATUS_BAR ? "status bar" : "borders", esp_cpu_get_core_id());
}
