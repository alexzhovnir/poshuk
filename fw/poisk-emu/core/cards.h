/* Poisk-1 emulator: expansion cards B504 (floppy, FD1793) and B942 (MFM HDD).
 * Spec: docs/periph.md section 2.3, 2.4, 4; docs/mame.md 8.2, 8.3.
 * The machine owns address decoding and calls these hooks; it maps the
 * option ROMs itself (B504 ROM at E0000, B942 ROM at E2000, B003 cart at C0000).
 */
#ifndef POISK_CARDS_H
#define POISK_CARDS_H

#include <stdio.h>
#include "platform.h"

typedef struct Machine Machine;

/* ---- B504: FD1793 at ports C0h-C3h, control/status latch C4h ---- */
typedef struct Fdc Fdc;
Fdc    *fdc_create(Machine *m);
void    fdc_destroy(Fdc *f);
void    fdc_reset(Fdc *f);
int     fdc_owns_port(uint16_t port);                 /* 1 for the B504 port range */
uint8_t fdc_in(Fdc *f, uint16_t port, uint64_t clock);
void    fdc_out(Fdc *f, uint16_t port, uint8_t v, uint64_t clock);
uint8_t fdc_peek(Fdc *f, uint16_t port);              /* no side effects */
/* img: raw sector image 360K/720K (2 heads, 9 spt; cylinders from size). */
int     fdc_insert(Fdc *f, int drive, FILE *img, int readonly);
/* Drive A is always connected; drive B is connected by fdc_insert() or by
 * fdc_connect(f, 1, 1) (empty drive). An absent drive never shows TRK0, so
 * the B504 ROM counts one drive and DOS makes B: a phantom of A:. */
int     fdc_connect(Fdc *f, int drive, int connected);

/* ---- B942: WD2010-style MFM controller, MMIO D0000-D0FFF, IRQ5 ---- */
typedef struct Hdc Hdc;
Hdc    *hdc_create(Machine *m);                      /* raises IRQ via machine_set_irq(m,5,..) */
void    hdc_destroy(Hdc *h);
void    hdc_reset(Hdc *h);
uint8_t hdc_mem_rd(Hdc *h, uint32_t off);            /* off = addr - D0000, 0..FFF */
void    hdc_mem_wr(Hdc *h, uint32_t off, uint8_t v);
uint8_t hdc_peek(Hdc *h, uint32_t off);
int     hdc_attach(Hdc *h, FILE *img);               /* raw image, 4 heads, 17 spt */

#endif
