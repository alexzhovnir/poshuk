#pragma once
/* Memory shared by flaOS and the process of Doom */
#include <stdatomic.h>
#include <stdint.h>

#define DOOM_W     800
#define DOOM_H     480
#define DOOM_KEYS  256                  /* powers of two */
#define DOOM_SOUND 16384

/* Codes of the mouse */
#define MOUSE_LEFT  0x1001
#define MOUSE_RIGHT 0x1002
#define MOUSE_X     0x4000              /* + points moved, 12 bits with a sign */
#define MOUSE_Y     0x6000

typedef struct {
    _Atomic uint32_t frame;             /* finished pictures; the last one is picture[frame & 1] */
    _Atomic uint32_t key_in, key_out, sound_in, sound_out;
    _Atomic int wait;                   /* 1: looks for the second player, 2: waits for the network */
    _Atomic int quit;                   /* flaOS wants Doom to end */
    uint16_t key[DOOM_KEYS];            /* code of Doom, +0x8000 = went up; or the mouse moved, see below */
    int16_t sound[DOOM_SOUND];
    char message[200];                  /* why it stopped. Exit code 2: the network game is over */
    uint16_t picture[2][DOOM_W * DOOM_H];
} doom_link_t;
