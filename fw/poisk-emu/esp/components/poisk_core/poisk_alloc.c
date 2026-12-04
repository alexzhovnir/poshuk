/* Poisk-1 ESP port: heap placement for core/machine.c (docs/perf.md 3.1).
 * The component CMakeLists compiles machine.c with -Dcalloc=poisk_calloc
 * -Dmalloc=poisk_malloc, so its allocations land here:
 *   1st calloc after poisk_alloc_arm() = struct Machine (VRAM, BIOS, page
 *       tables): internal RAM, because the LCD ISR reads VRAM;
 *   2nd calloc = guest RAM: PSRAM. After the panel and USB have taken their
 *       internal buffers, app_main.c maps as much of the low 128 KB as fits
 *       onto a separate internal block (place_low_ram);
 *   3rd calloc (only with the memory extension, docs/memory.md) = UMB +
 *       EMS pool, up to 3.4 MB: phase 0, so PSRAM first like the rest;
 *   malloc (option ROM copies) and later callocs: PSRAM first.
 * Every fallback goes to whatever heap has room. */
#include <stdlib.h>
#include <string.h>
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "poisk_alloc.h"

static int phase;                       /* 0 idle, 1 = next is Machine, 2 = next is RAM */
static PoiskAllocInfo info;

void poisk_alloc_arm(void) { phase = 1; memset(&info, 0, sizeof info); }
const PoiskAllocInfo *poisk_alloc_info(void) { return &info; }

static void *alloc_caps(size_t n, uint32_t first, uint32_t second)
{
    void *p = heap_caps_calloc(1, n, first | MALLOC_CAP_8BIT);
    if (!p) p = heap_caps_calloc(1, n, second | MALLOC_CAP_8BIT);
    return p;
}

void *poisk_calloc(size_t n, size_t sz)
{
    size_t total = n * sz;
    void *p;
    if (phase == 1) {
        p = alloc_caps(total, MALLOC_CAP_INTERNAL, MALLOC_CAP_SPIRAM);
        info.machine = p; info.machine_size = total;
        phase = 2;
    } else if (phase == 2) {
        p = alloc_caps(total, MALLOC_CAP_SPIRAM, MALLOC_CAP_INTERNAL);
        info.ram = p; info.ram_size = total;
        phase = 0;
    } else {
        p = alloc_caps(total, MALLOC_CAP_SPIRAM, MALLOC_CAP_INTERNAL);
    }
    return p;
}

void *poisk_malloc(size_t sz)
{
    return poisk_calloc(1, sz);
}
