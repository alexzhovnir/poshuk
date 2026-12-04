/* Poisk-1 emulator: private PIT helper shared by devices.c and machine.c. */
#ifndef POISK_DEVICES_PRIV_H
#define POISK_DEVICES_PRIV_H

#include "devices.h"

/* PIT time of the next OUT falling edge after t, or UINT64_MAX if none. */
uint64_t pit_next_fall(const Pit *p, int ch, uint64_t t);

#endif
