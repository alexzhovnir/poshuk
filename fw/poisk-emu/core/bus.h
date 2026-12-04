/* Poisk-1 emulator: the contract between the CPU core and the machine.
 *
 * Memory: 1 MB guest space in 512 pages of 2 KB. Each page has a read and a
 * write host pointer, BIASED: host = tab[a >> 11] + a (the table entry is
 * host_base - (page << 11)). A NULL entry sends the access to the slow path
 * (bus_mem_rd_slow / bus_mem_wr_slow), which the machine implements
 * (MMIO, the B8000 NMI trap, open bus).
 *
 * I/O: byte ports only. A 16-bit IN/OUT is two byte accesses, low port
 * first, then port+1 (the NMI handler does IN AX,28h and relies on 28h
 * being read before 29h).
 *
 * The machine implements every bus_* function below. The CPU test harness
 * (tests/) links its own implementation.
 */
#ifndef POISK_BUS_H
#define POISK_BUS_H

#include "platform.h"

#define PG_SHIFT 11
#define PG_SIZE  (1u << PG_SHIFT)
#define PG_COUNT (0x100000u >> PG_SHIFT)   /* 512 */
#define ADDR_MASK 0xFFFFFu

typedef struct Bus {
    uint8_t *rd[PG_COUNT];     /* biased read pointers, NULL = slow path  */
    uint8_t *wr[PG_COUNT];     /* biased write pointers, NULL = slow path */
    void    *ctx;              /* Machine* (or test harness state)        */
} Bus;

/* Set a page range [addr, addr+len) to host memory (len and addr 2 KB aligned).
 * host may be NULL to send the range to the slow path. */
P_INLINE void bus_map_rd(Bus *b, uint32_t addr, uint32_t len, uint8_t *host) {
    for (uint32_t a = addr; a < addr + len; a += PG_SIZE)
        b->rd[a >> PG_SHIFT] = host ? host + (a - addr) - a : NULL;
}
P_INLINE void bus_map_wr(Bus *b, uint32_t addr, uint32_t len, uint8_t *host) {
    for (uint32_t a = addr; a < addr + len; a += PG_SIZE)
        b->wr[a >> PG_SHIFT] = host ? host + (a - addr) - a : NULL;
}

/* Slow paths, implemented by the machine (or the test harness). */
uint8_t bus_mem_rd_slow(void *ctx, uint32_t addr);
void    bus_mem_wr_slow(void *ctx, uint32_t addr, uint8_t v);
uint8_t bus_io_in8(void *ctx, uint16_t port);
void    bus_io_out8(void *ctx, uint16_t port, uint8_t v);
/* Called by the CPU when it accepts a maskable interrupt (IF=1 and
 * CPU_INTR_IRQ set). Returns the vector number (8259 INTA). */
uint8_t bus_irq_ack(void *ctx);

/* Fast accessors used by the CPU. addr is already masked to 20 bits. */
P_INLINE uint8_t bus_rd8(Bus *b, uint32_t a) {
    uint8_t *p = b->rd[a >> PG_SHIFT];
    if (P_LIKELY(p != NULL)) return p[a];
    return bus_mem_rd_slow(b->ctx, a);
}
P_INLINE void bus_wr8(Bus *b, uint32_t a, uint8_t v) {
    uint8_t *p = b->wr[a >> PG_SHIFT];
    if (P_LIKELY(p != NULL)) p[a] = v;
    else bus_mem_wr_slow(b->ctx, a, v);
}

#endif
