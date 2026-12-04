#pragma once
/* Everything that depends on the hardware. One board_*.c per device. */
#include <stdbool.h>
#include <stdint.h>

struct SvcBackend;

#ifndef SCREEN_W          /* 4.3" panel; the exact part is not chosen yet */
#define SCREEN_W 800
#define SCREEN_H 480
#endif

typedef struct {
    int battery;          /* percent, -1 = unknown */
    bool wifi, bluetooth; /* connected */
    const char *module;   /* name of the plugged module, NULL = none */
} board_status_t;

void board_init(void);                  /* creates the LVGL display and keyboard */
bool board_run(void);                   /* one step of the main loop, false = power off */
void board_keys(bool all);              /* true: Ctrl, Tab and F1-F12 arrive too, see KEY_RAW in sys.h */
void board_status(board_status_t *s);
void board_bright(int percent);          /* 0 = the light is off */
const struct SvcBackend *board_net(void); /* internet and the agent, NULL = no network. See ../poisk-emu/core/svc.h */
/* Buttons of the game pad that are down now */
enum { PAD_A = 1, PAD_B = 2, PAD_SELECT = 4, PAD_START = 8, PAD_UP = 16, PAD_DOWN = 32, PAD_LEFT = 64, PAD_RIGHT = 128 };
int board_pad(int player);              /* player 0 or 1 */
/* Another flaOS nearby. Packets are small and can get lost. */
uint32_t board_link(bool on);           /* a random number of this device, 0 = no network */
void board_send(const void *data, int size, bool all); /* to everybody, or to the peer */
int board_recv(void *data, int max);    /* -1 = nothing */
void board_peer(void);                  /* the sender of the last packet is the peer from now on */
#define BOARD_RATE 24000
void board_sound(const int16_t *samples, int count); /* mono, does not wait */
void board_beep(void);                  /* a short sound, does not wait */
bool board_space(uint64_t *free, uint64_t *all); /* bytes on the card, false = no card */
const char *board_card(void);           /* folder of the memory card, NULL = no card */
