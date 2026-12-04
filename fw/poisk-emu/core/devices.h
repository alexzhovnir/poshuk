/* Poisk-1 emulator: 8259 PIC, 8253 PIT, 8255 PPI.
 * All timing in PIT clocks (CPU clocks / POISK_PIT_DIV), computed lazily
 * from a clock value passed by the machine. */
#ifndef POISK_DEVICES_H
#define POISK_DEVICES_H

#include "platform.h"

/* ---- 8259A (single, edge triggered, 8088 mode) ---- */
typedef struct Pic {
    uint8_t irr, isr, imr;
    uint8_t icw_step;      /* 0 = ready, 2..4 = expecting ICW2..ICW4 */
    uint8_t icw1, icw4, vbase;
    uint8_t read_isr;      /* OCW3 RR/RIS */
    uint8_t lines;         /* current input levels for edge detect */
} Pic;

void    pic_reset(Pic *p);
void    pic_write(Pic *p, int a0, uint8_t v);
uint8_t pic_read(Pic *p, int a0);
void    pic_set_line(Pic *p, int irq, int level);  /* rising edge sets IRR */
int     pic_pending(const Pic *p);                 /* 1 if an unmasked IRR beats ISR priority */
uint8_t pic_ack(Pic *p);                           /* INTA: returns vector, moves IRR->ISR */

/* ---- 8253 (3 channels, modes 0-5, real mode-3 counting) ---- */
typedef struct PitCh {
    uint16_t reload;       /* count register (0 = 65536) */
    uint8_t  mode, rw, bcd;
    uint8_t  gate;
    uint8_t  latched, latch_hi_next, write_hi_next, null_count;
    uint16_t latch;
    uint8_t  wlow;
    uint64_t load_t;       /* PIT clock when counting (re)started */
    uint8_t  armed;        /* counting started after the count was written */
    uint8_t  out_static;   /* OUT when not armed */
} PitCh;

typedef struct Pit {
    PitCh ch[3];
} Pit;

void     pit_reset(Pit *p);
void     pit_write(Pit *p, int port, uint8_t v, uint64_t t);   /* port 0..3 */
uint8_t  pit_read(Pit *p, int port, uint64_t t);
void     pit_set_gate(Pit *p, int ch, int level, uint64_t t);
int      pit_out(const Pit *p, int ch, uint64_t t);           /* OUT level at PIT time t */
/* PIT time of the next OUT rising edge after t, or UINT64_MAX if none. */
uint64_t pit_next_rise(const Pit *p, int ch, uint64_t t);

/* ---- 8255 (mode 0 only; Poisk uses mode 0) ---- */
typedef struct Ppi {
    uint8_t out[3];        /* output latches A, B, C */
    uint8_t ctrl;          /* last mode word */
} Ppi;

void ppi_reset(Ppi *p);
/* Control write (port 3). Mode word clears all output latches; bit set/reset
 * (bit7=0) changes one port-C bit. Returns 1 if it was a mode word. */
int  ppi_ctrl(Ppi *p, uint8_t v);
/* Read port n (0..2): output bits from the latch, input bits from `in`. */
uint8_t ppi_read(const Ppi *p, int n, uint8_t in);
int  ppi_is_input(const Ppi *p, int n, int bit);

#endif
