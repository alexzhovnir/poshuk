/* Poisk-1 ESP port: Waveshare ESP32-S3-Touch-LCD-2.8B board bring-up.
 * Copied from fw/ports/tiny386-ws28b/lcd_ws28b.c and board_ws28b.h (same
 * board): TCA9554 expander at 0x20, ST7701 init over bit-banged 3-wire 9-bit
 * SPI (SDA = GPIO1, SCK = GPIO2, CS = EXIO3), backlight PWM on GPIO6,
 * TF card SDMMC 1-bit (CLK 2, CMD 1, D0 42, D3 = EXIO4 held high).
 * GPIO1/2 are shared by the panel init and the TF card: init the panel first.
 * Sources: Waveshare wiki + schematic (2024-10-28), ESP-IDF demo ST7701S.c. */
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_err.h"
#include "esp_rom_sys.h"
#include "driver/i2c.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "driver/sdmmc_host.h"
#include "sdmmc_cmd.h"
#include "esp_vfs_fat.h"
#include "poisk_esp.h"

static const char *TAG = "board";

#define WS_I2C_SDA     15
#define WS_I2C_SCL     7
#define WS_LCD_SPI_SDA 1
#define WS_LCD_SPI_SCK 2
#define WS_BL_PWM      6
#define SD_CLK  2
#define SD_CMD  1
#define SD_D0   42

/* ---- TCA9554 at 0x20 ---- */
#define EXP_ADDR    0x20
#define EXP_LCD_RST (1 << 0)     /* EXIO1 */
#define EXP_TP_RST  (1 << 1)     /* EXIO2 */
#define EXP_LCD_CS  (1 << 2)     /* EXIO3, active low */
#define EXP_SD_CS   (1 << 3)     /* EXIO4 = SD D3, keep high for SD mode */
#define EXP_BUZZER  (1 << 7)     /* EXIO8 */
#define I2C_PORT    POISK_I2C_PORT

static uint8_t exp_out = EXP_LCD_RST | EXP_TP_RST | EXP_LCD_CS | EXP_SD_CS;

static esp_err_t exp_write(uint8_t reg, uint8_t val)
{
    uint8_t b[2] = { reg, val };
    return i2c_master_write_to_device(I2C_PORT, EXP_ADDR, b, 2, pdMS_TO_TICKS(50));
}

static void exp_set(uint8_t mask, int on)
{
    exp_out = on ? (exp_out | mask) : (exp_out & ~mask);
    exp_write(0x01, exp_out);
}

void board_buzzer(int on)
{
    exp_set(EXP_BUZZER, on);
}

/* ---- 3-wire 9-bit SPI, bit-banged: used only for the init table ---- */
static void spi9(int dc, uint8_t v)
{
    uint16_t w = (dc ? 0x100 : 0) | v;
    for (int i = 8; i >= 0; i--) {
        gpio_set_level(WS_LCD_SPI_SCK, 0);
        gpio_set_level(WS_LCD_SPI_SDA, (w >> i) & 1);
        esp_rom_delay_us(1);
        gpio_set_level(WS_LCD_SPI_SCK, 1);   /* sampled on the rising edge */
        esp_rom_delay_us(1);
    }
}

static void lcd_cmd(uint8_t cmd, const uint8_t *data, int n)
{
    spi9(0, cmd);
    for (int i = 0; i < n; i++)
        spi9(1, data[i]);
}

/* {cmd, n, data[n]} ...; {0xFE, t}: delay t*10 ms; {0xFF, 0xFF} ends */
static const uint8_t st7701_init[] = {
    0xFF, 5, 0x77, 0x01, 0x00, 0x00, 0x13,
    0xEF, 1, 0x08,
    0xFF, 5, 0x77, 0x01, 0x00, 0x00, 0x10,
    0xC0, 2, 0x4F, 0x00,
    0xC1, 2, 0x10, 0x02,
    0xC2, 2, 0x07, 0x02,
    0xCC, 1, 0x10,
#if POISK_LCD_SS
    0xC7, 1, 0x04,                          /* SS: flip source direction (mirrors logical y) */
#endif
    0xB0, 16, 0x00, 0x10, 0x17, 0x0D, 0x11, 0x06, 0x05, 0x08, 0x07, 0x1F, 0x04, 0x11, 0x0E, 0x29, 0x30, 0x1F,
    0xB1, 16, 0x00, 0x0D, 0x14, 0x0E, 0x11, 0x06, 0x04, 0x08, 0x08, 0x20, 0x05, 0x13, 0x13, 0x26, 0x30, 0x1F,
    0xFF, 5, 0x77, 0x01, 0x00, 0x00, 0x11,
    0xB0, 1, 0x65,
    0xB1, 1, 0x71,
    0xB2, 1, 0x82,
    0xB3, 1, 0x80,
    0xB5, 1, 0x42,
    0xB7, 1, 0x85,
    0xB8, 1, 0x20,
    0xC0, 1, 0x09,
    0xC1, 1, 0x78,
    0xC2, 1, 0x78,
    0xD0, 1, 0x88,
    0xEE, 1, 0x42,
    0xE0, 3, 0x00, 0x00, 0x02,
    0xE1, 11, 0x04, 0xA0, 0x06, 0xA0, 0x05, 0xA0, 0x07, 0xA0, 0x00, 0x44, 0x44,
    0xE2, 12, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
    0xE3, 4, 0x00, 0x00, 0x22, 0x22,
    0xE4, 2, 0x44, 0x44,
    0xE5, 16, 0x0C, 0x90, 0xA0, 0xA0, 0x0E, 0x92, 0xA0, 0xA0, 0x08, 0x8C, 0xA0, 0xA0, 0x0A, 0x8E, 0xA0, 0xA0,
    0xE6, 4, 0x00, 0x00, 0x22, 0x22,
    0xE7, 2, 0x44, 0x44,
    0xE8, 16, 0x0D, 0x91, 0xA0, 0xA0, 0x0F, 0x93, 0xA0, 0xA0, 0x09, 0x8D, 0xA0, 0xA0, 0x0B, 0x8F, 0xA0, 0xA0,
    0xEB, 7, 0x00, 0x00, 0xE4, 0xE4, 0x44, 0x00, 0x40,
    0xED, 16, 0xFF, 0xF5, 0x47, 0x6F, 0x0B, 0xA1, 0xAB, 0xFF, 0xFF, 0xBA, 0x1A, 0xB0, 0xF6, 0x74, 0x5F, 0xFF,
    0xEF, 6, 0x08, 0x08, 0x08, 0x40, 0x3F, 0x64,
    0xFF, 5, 0x77, 0x01, 0x00, 0x00, 0x00,
    0xFF, 5, 0x77, 0x01, 0x00, 0x00, 0x13,
    0xE6, 2, 0x16, 0x7C,
    0xE8, 2, 0x00, 0x0E,
    0xFF, 5, 0x77, 0x01, 0x00, 0x00, 0x00,
    0x11, 0x00, 0xFE, 20,
    0xFF, 5, 0x77, 0x01, 0x00, 0x00, 0x13,
    0xE8, 2, 0x00, 0x0C, 0xFE, 15,
    0xE8, 2, 0x00, 0x00,
    0xFF, 5, 0x77, 0x01, 0x00, 0x00, 0x00,
#if POISK_LCD_GS
    0x36, 1, 0x10,                          /* ML: flip gate direction (mirrors logical x) */
#endif
    0x29, 0x00,
    0x35, 1, 0x00,
    0x11, 0x00, 0xFE, 20,
    0x29, 0x00,
    0x29, 0x00, 0xFE, 10,
    0xFF, 0xFF,
};

static void st7701_run_table(void)
{
    const uint8_t *p = st7701_init;
    for (;;) {
        uint8_t cmd = p[0], n = p[1];
        if (cmd == 0xFF && n == 0xFF)
            break;
        if (cmd == 0xFE) {
            vTaskDelay(pdMS_TO_TICKS(n * 10));
            p += 2;
            continue;
        }
        lcd_cmd(cmd, p + 2, n);
        p += 2 + n;
    }
}

void board_early_init(void)
{
    i2c_config_t cfg = {
        .mode = I2C_MODE_MASTER,
        .sda_io_num = WS_I2C_SDA,
        .scl_io_num = WS_I2C_SCL,
        .sda_pullup_en = GPIO_PULLUP_ENABLE,
        .scl_pullup_en = GPIO_PULLUP_ENABLE,
        .master.clk_speed = 400000,
    };
    ESP_ERROR_CHECK(i2c_param_config(I2C_PORT, &cfg));
    ESP_ERROR_CHECK(i2c_driver_install(I2C_PORT, I2C_MODE_MASTER, 0, 0, 0));

    /* EXIO1-4 and EXIO8 outputs; EXIO5-7 (IMU, RTC interrupts) inputs */
    exp_write(0x01, exp_out);
    if (exp_write(0x03, 0x70) != ESP_OK)
        ESP_LOGE(TAG, "TCA9554 at 0x20 does not answer");

    gpio_config_t io = {
        .pin_bit_mask = (1ULL << WS_LCD_SPI_SDA) | (1ULL << WS_LCD_SPI_SCK),
        .mode = GPIO_MODE_OUTPUT,
    };
    gpio_config(&io);
    gpio_set_level(WS_LCD_SPI_SCK, 1);

    exp_set(EXP_LCD_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    exp_set(EXP_LCD_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(120));

    exp_set(EXP_LCD_CS, 0);
    st7701_run_table();
    exp_set(EXP_LCD_CS, 1);
    ESP_LOGI(TAG, "ST7701 initialised (SS %d, GS %d)", POISK_LCD_SS, POISK_LCD_GS);

    gpio_reset_pin(WS_LCD_SPI_SDA);
    gpio_reset_pin(WS_LCD_SPI_SCK);
}

void board_backlight(int percent)
{
    static int inited;
    if (percent < 0) percent = 0;
    if (percent > 100) percent = 100;
    if (!inited) {
        ledc_timer_config_t t = {
            .speed_mode = LEDC_LOW_SPEED_MODE,
            .duty_resolution = LEDC_TIMER_10_BIT,
            .timer_num = LEDC_TIMER_0,
            .freq_hz = 20000,
            .clk_cfg = LEDC_AUTO_CLK,
        };
        ledc_timer_config(&t);
        ledc_channel_config_t c = {
            .gpio_num = WS_BL_PWM,
            .speed_mode = LEDC_LOW_SPEED_MODE,
            .channel = LEDC_CHANNEL_0,
            .timer_sel = LEDC_TIMER_0,
            .duty = 1023 * percent / 100,
        };
        ledc_channel_config(&c);
        inited = 1;
        return;
    }
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, 1023 * percent / 100);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

int board_sd_mount(void)
{
    esp_vfs_fat_sdmmc_mount_config_t mcfg = {
        .format_if_mount_failed = false,
        .max_files = 8,
        .allocation_unit_size = 16 * 1024,
    };
    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.slot = SDMMC_HOST_SLOT_0;
    sdmmc_slot_config_t slot = SDMMC_SLOT_CONFIG_DEFAULT();
    slot.width = 1;
    slot.clk = SD_CLK;
    slot.cmd = SD_CMD;
    slot.d0 = SD_D0;
    slot.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;
    sdmmc_card_t *card = NULL;
    esp_err_t r = esp_vfs_fat_sdmmc_mount(POISK_SD_ROOT, &host, &slot, &mcfg, &card);
    if (r != ESP_OK) {
        ESP_LOGE(TAG, "TF card mount failed: %s", esp_err_to_name(r));
        return -1;
    }
    sdmmc_card_print_info(stdout, card);
    return 0;
}
