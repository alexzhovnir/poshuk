/* Poisk-1 ESP port: heap placement hooks for core/machine.c. */
#ifndef POISK_ALLOC_H
#define POISK_ALLOC_H

#include <stddef.h>

#define POISK_RAM_INTERNAL (128u * 1024u)   /* goal: guest 00000-1FFFF in internal SRAM */
#define POISK_INT_RESERVE  (24u * 1024u)    /* internal heap left free for USB, FATFS, DMA */

typedef struct PoiskAllocInfo {
    void  *machine; size_t machine_size;
    void  *ram;     size_t ram_size;
} PoiskAllocInfo;

void  poisk_alloc_arm(void);                  /* call right before machine_create() */
const PoiskAllocInfo *poisk_alloc_info(void);
void *poisk_calloc(size_t n, size_t sz);
void *poisk_malloc(size_t sz);

#endif
