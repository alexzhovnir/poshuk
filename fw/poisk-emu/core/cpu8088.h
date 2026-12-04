/* Poisk-1 emulator: Intel 8088 (KR1810VM88) CPU core.
 *
 * Real 8088 behaviour, not 186/286: PUSH SP pushes the new SP, shift/rotate
 * counts are not masked, 0F = POP CS, C0/C1/C8/C9 alias C2/C3/CA/CB,
 * D6 = SALC, 60-6F alias 70-7F, DIV/IDIV fault returns to the NEXT
 * instruction (8086 pushes the address after the DIV), an interrupt inside
 * a REP returns to the LAST prefix only (ES: REP MOVSB resumes as REP MOVSB;
 * slice ends are invisible and restart the whole instruction), any segment
 * register load holds off interrupts for one instruction, single-step traps
 * once after a whole REP, word access at offset FFFFh wraps inside the
 * segment, 20-bit address wrap.
 *
 * Timing: cycles per instruction from the 8088 tables (base + EA + 4 per
 * word memory transfer; INT/NMI entry 71, IRQ 81 with INTA; segment
 * override 2, once). No prefetch queue model.
 */
#ifndef POISK_CPU8088_H
#define POISK_CPU8088_H

#include "bus.h"

enum { R_AX, R_CX, R_DX, R_BX, R_SP, R_BP, R_SI, R_DI };
enum { S_ES, S_CS, S_SS, S_DS };

#define F_CF 0x0001
#define F_PF 0x0004
#define F_AF 0x0010
#define F_ZF 0x0040
#define F_SF 0x0080
#define F_TF 0x0100
#define F_IF 0x0200
#define F_DF 0x0400
#define F_OF 0x0800

/* intr bits, set by the machine (from any context that runs on the same
 * thread as cpu_run, e.g. inside a bus_* callback). The CPU checks them at
 * every instruction boundary and between REP iterations. */
#define CPU_INTR_NMI 0x01   /* edge latched: CPU clears it when it takes NMI */
#define CPU_INTR_IRQ 0x02   /* level: the machine sets/clears it from the PIC */
#define CPU_INTR_STOP 0x04  /* ask cpu_run to return at the next boundary */

typedef struct Cpu {
    union { uint16_t w[8]; uint8_t b[16]; } r;  /* AX CX DX BX SP BP SI DI */
    uint16_t sreg[4];                           /* ES CS SS DS */
    uint32_t sbase[4];                          /* sreg << 4 */
    uint16_t ip;
    uint16_t flags;          /* use cpu_get_flags()/cpu_set_flags() outside the core */

    /* lazy flag state (private to cpu8088.c) */
    uint32_t lz_res, lz_a, lz_b;
    uint8_t  lz_op, lz_w;

    uint8_t  intr;           /* CPU_INTR_* (not volatile: written only on the
                              * cpu_run thread, inside calls; no memw on Xtensa) */
    uint8_t  halted;
    uint8_t  int_shadow;     /* private: interrupt inhibit after a sreg load/STI */
    uint8_t  pad;            /* private: one-byte code window for unmapped pages */
    uint8_t  rep_skip;       /* private: interrupted REP returns to IP + rep_skip */

    uint64_t clock;          /* total CPU clocks since reset */
    Bus     *bus;
} Cpu;

void     cpu_init(Cpu *c, Bus *bus);
void     cpu_reset(Cpu *c);                 /* CS=FFFF IP=0000 per 8088 (= FFFF0) */
/* Run for about `cycles` clocks (stops at the first instruction boundary at or
 * past the budget, or earlier on CPU_INTR_STOP). Returns clocks consumed and
 * adds them to c->clock. While halted, returns `cycles` at once (idle).
 * Interrupts (NMI, IRQ with IF=1, TF trap) are taken inside cpu_run. */
int32_t  cpu_run(Cpu *c, int32_t cycles);
uint16_t cpu_get_flags(Cpu *c);             /* materialise lazy flags */
void     cpu_set_flags(Cpu *c, uint16_t f);
void     cpu_set_sreg(Cpu *c, int s, uint16_t v);
/* Disassemble one instruction at seg:off into buf (debug aid, may be short). */
int      cpu_disasm(Bus *b, uint16_t seg, uint16_t off, char *buf, size_t n);

#endif
