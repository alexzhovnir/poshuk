/* Poisk-1 emulator: keymap extras for host code (not part of the core contract).
 * Character-level map: ASCII -> matrix key + required Shift state. Needed for
 * the 1989 ROM, where digits and most punctuation are GOST keys (LN_KEY1)
 * whose output depends on Shift in a non-PC way (e.g. '1' = Shift + key). */
#ifndef POISK_KEYMAP_PRIV_H
#define POISK_KEYMAP_PRIV_H

#include "keymap.h"

typedef struct KeyChord {
    int8_t row, col;     /* row = -1: no key gives this character */
    int8_t shift;        /* 1 = hold matrix Shift, 0 = Shift must be up */
} KeyChord;

typedef struct KeyChars {
    KeyChord ch[128];    /* index: ASCII; '\n' and '\r' = Enter, '\b' = BS, '\t' = Tab, 27 = Esc */
    KeyPos   shift;      /* matrix position of the (left) Shift key */
} KeyChars;

/* Build from the same ROM as keymap_build. Returns the detected version. */
int keymap_chars_build(KeyChars *kc, const uint8_t *rom, size_t len);

/* US layout: set-1 code -> ASCII (0 = none). shifted selects the upper row. */
char keymap_set1_ascii(uint8_t code, int shifted);

#endif
