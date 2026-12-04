#pragma once
/* What nofrendo wants from retro-go */
#include <stdint.h>
#include <stdio.h>

#ifndef IRAM_ATTR
#define IRAM_ATTR
#endif
#define rg_system_log(...) ((void)0)

static inline uint32_t rg_crc32(uint32_t crc, const uint8_t *p, size_t n)
{
    for(crc = ~crc; n--; p++) {
        crc ^= *p;
        for(int i = 0; i < 8; i++) crc = crc >> 1 ^ (crc & 1 ? 0xEDB88320 : 0);
    }
    return ~crc;
}
