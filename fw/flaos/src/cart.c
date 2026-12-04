/* NES: full screen, twice the size. The emulator is nofrendo. */
#include "cart.h"
#include "board.h"
#include "sys.h"
#include "ui.h"
#include "nofrendo.h"

#define W    NES_SCREEN_WIDTH
#define H    NES_SCREEN_HEIGHT
#define LEFT ((SCREEN_W - 2 * W) / 2)
#define RATE BOARD_RATE

static uint8_t *pixels;
static uint16_t *picture, *colors;
static char save_path[640];
static uint32_t saved;                  /* checksum of what the save file holds */
static lv_obj_t *view;
static lv_timer_t *timer;
static double ahead;                    /* emulated time minus real time, ms */
static uint32_t last;
static int held, frames;                /* held = the Enter that started the game does not count */

static void save(void)
{
    rom_t *r = nes_getptr()->cart;
    if(!r->battery) return;
    uint32_t sum = rg_crc32(0, r->prg_ram, r->prg_ram_banks * ROM_PRG_BANK_SIZE);
    if(sum != saved) rom_savesram(save_path);
    saved = sum;
}

static void show(void)
{
    for(int y = 0; y < H; y++) {
        const uint8_t *from = NES_SCREEN_GETPTR(pixels, 0, y);
        uint16_t *to = picture + y * 4 * W;
        for(int x = 0; x < W; x++) to[2 * x] = to[2 * x + 1] = colors[from[x]];
        memcpy(to + 2 * W, to, 4 * W);
    }
    lv_obj_invalidate_area(view, &(lv_area_t){LEFT, 0, LEFT + 2 * W - 1, 2 * H - 1});
}

static void run(lv_timer_t *t)
{
    nes_t *n = nes_getptr();
    ahead = LV_MAX(ahead - lv_tick_elaps(last), -100); /* too slow: do not try to catch up */
    last = lv_tick_get();
    if(ahead >= 0) return;
    while(ahead < 0) {
        ahead += 1000.0 / n->refresh_rate;
        int pad = board_pad(0);
        held &= pad;
        input_update(0, pad & ~held);
        input_update(1, board_pad(1));
        nes_emulate(ahead >= 0);        /* draws only the frame that will be seen */
        board_sound(n->apu->buffer, n->apu->samples_per_frame);
        if(++frames % 600 == 0) save();
    }
    show();
}

static void draw(lv_event_t *e)
{
    static lv_image_dsc_t image = {
        .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = 2 * W, .h = 2 * H, .stride = 4 * W},
        .data_size = 8 * W * H,
    };
    lv_layer_t *l = lv_event_get_layer(e);
    image.data = (const uint8_t *)picture;
    lv_draw_image_dsc_t d;
    lv_draw_image_dsc_init(&d);
    d.src = &image;
    lv_draw_image(l, &d, &(lv_area_t){LEFT, 0, LEFT + 2 * W - 1, 2 * H - 1});
    static const char *const keys[] = {"X: A", "Z: B", "Enter: Start", "Пробел: Select"};
    ui_hint(l, 12, 12, C_AMBER, "Esc: к играм", LV_KEY_ESC);
    for(int i = 0; i < 4; i++) ui_text(l, &font_ui, SCREEN_W - 6, 12 + i * 30, LV_TEXT_ALIGN_RIGHT, C_DIM, keys[i]);
}

static void key(lv_event_t *e)
{
    lv_event_stop_processing(e);
    if(lv_event_get_key(e) == LV_KEY_ESC) sys_open(sys_find("games"));
}

static void nes_open(lv_obj_t *body)
{
    sys_full(true);
    view = sys_canvas(body, draw, key, NULL);
    ahead = frames = 0;
    last = lv_tick_get();
    held = board_pad(0);
    timer = lv_timer_create(run, 5, NULL);
}

static void release(void)
{
    free(pixels);
    free(picture);
    free(colors);
    pixels = NULL;
    picture = colors = NULL;
}

static void nes_close(void)
{
    sys_full(false);
    lv_timer_delete(timer);
    save();
    nes_shutdown();
    release();
}

static const app_t app = {"nes", "NES", nes_open, nes_close};

/* nofrendo trusts the header, a cut file would crash it */
static const char *check(const char *path)
{
    inesheader_t h;
    FILE *f = fopen(path, "rb");
    if(!f) return "Не открывается";
    size_t n = fread(&h, 1, sizeof h, f);
    fseek(f, 0, SEEK_END);
    long size = ftell(f), want = 16 + (h.rom_type & ROM_FLAG_TRAINER ? 512 : 0) + h.prg_banks * 16384L + h.chr_banks * 8192L;
    fclose(f);
    if(n < sizeof h || memcmp(h.magic, ROM_NES_MAGIC, 4) || !h.prg_banks) return "Это не игра NES";
    return size < want ? "Файл игры неполный" : size > 0x200000 ? "Игра больше 2 МБ" : NULL;
}

const char *cart_load(const char *dir, const char *name)
{
    char path[640];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    snprintf(save_path, sizeof save_path, "%s/.%s.sav", dir, name);
    const char *error = check(path);
    if(error) return error;
    pixels = calloc(1, NES_SCREEN_PITCH * H);
    picture = calloc(8, W * H);
    colors = nofrendo_buildpalette(NES_PALETTE_SMOOTH, 16);
    if(!pixels || !picture || !colors || !nes_init(SYS_DETECT, RATE, false, NULL)) {
        release();
        return "Не хватает памяти";
    }
    if(nes_loadfile(path) < 0) {        /* it has shut the emulator down */
        release();
        return "Такой картридж не поддерживается";
    }
    nes_setvidbuf(pixels);
    input_connect(1, NES_JOYPAD);
    rom_t *r = nes_getptr()->cart;
    if(r->battery) {
        rom_loadsram(save_path);
        saved = rg_crc32(0, r->prg_ram, r->prg_ram_banks * ROM_PRG_BANK_SIZE);
    }
    sys_open(&app);
    return NULL;
}
