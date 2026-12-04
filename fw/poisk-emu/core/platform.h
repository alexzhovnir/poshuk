/* Poisk-1 emulator: platform macros.
 * On ESP32-S3 hot code goes to IRAM and hot tables to internal DRAM.
 * On a host build these macros are empty. */
#ifndef POISK_PLATFORM_H
#define POISK_PLATFORM_H

#include <stdint.h>
#include <stddef.h>

#if defined(ESP_PLATFORM)
#include "esp_attr.h"
#define P_HOT      IRAM_ATTR          /* functions on the hot path */
#define P_DRAM     DRAM_ATTR          /* tables read on the hot path */
#else
#define P_HOT
#define P_DRAM
#endif

#if defined(__GNUC__)
#define P_LIKELY(x)   __builtin_expect(!!(x), 1)
#define P_UNLIKELY(x) __builtin_expect(!!(x), 0)
#define P_INLINE      static inline __attribute__((always_inline))
#else
#define P_LIKELY(x)   (x)
#define P_UNLIKELY(x) (x)
#define P_INLINE      static inline
#endif

#endif
