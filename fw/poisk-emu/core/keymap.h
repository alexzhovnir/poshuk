/* Poisk-1 emulator: host key -> keyboard matrix position.
 * The matrix layout differs between the 1989 and 1991 ROMs (docs/resolved.md
 * R12), so the map is built from the scancode table inside the loaded ROM:
 * 1991 table at ROM offset 0x0DC8 (F000:EDC8), 1989 at 0x07BD (F000:E7BD),
 * 96 bytes each, index = row * 12 + col.
 *
 * Host keys are named by PC/AT set-1 scancodes (IBM XT codes, 01 = Esc,
 * 1C = Enter, 39 = Space ...), which is what a PC keyboard produces and what
 * the Poisk BIOS itself emits. Extended keys use 0xE0xx.
 */
#ifndef POISK_KEYMAP_H
#define POISK_KEYMAP_H

#include "platform.h"

typedef struct KeyPos { int8_t row, col; } KeyPos;   /* row = -1: not on the matrix */

typedef struct Keymap {
    KeyPos pos[512];        /* index: set-1 code (0..0x7F) or 0x100 | extended code */
    int    rom_version;     /* 1989 or 1991, 0 = unknown (v91 fallback used) */
} Keymap;

/* Build from the 8 KB system ROM. Returns the detected version. */
int    keymap_build(Keymap *k, const uint8_t *rom, size_t len);
KeyPos keymap_lookup(const Keymap *k, uint16_t set1_code);

#endif
