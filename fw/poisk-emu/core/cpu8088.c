/* Poisk-1 emulator: Intel 8088 interpreter.
 *
 * Structure (docs/perf.md section 2):
 *  - one big cpu_run() with hot state in locals (ip, code window, budget);
 *  - computed-goto dispatch under __GNUC__, plain switch otherwise
 *    (define CPU_NO_CGOTO to force the switch build);
 *  - lazy flags: the last ALU op keeps result + operands + class (2.3);
 *  - instruction fetch from a host pointer into the current 2 KB code page.
 *    The window [ilo, ihi) of IP values is valid for cptr[]; any IP change
 *    outside it, a CS load or an OUT drops the window (ihi = 0).
 * Code is always read from the bus pages, so self-modifying code works.
 * Cycle counts are 8088 figures (8086 table + 4 per word bus transfer).
 */
#include <stdio.h>
#include <string.h>
#include "cpu8088.h"

#if defined(__BYTE_ORDER__) && defined(__ORDER_LITTLE_ENDIAN__) && \
    __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "cpu8088.c assumes a little-endian host (byte registers alias words)"
#endif

#if defined(__GNUC__) && !defined(CPU_NO_CGOTO)
#define CPU_CGOTO 1
#endif

/* Lazy flag classes; LZ_W marks a 16-bit op. */
enum { LZ_NONE, LZ_ADD, LZ_SUB, LZ_LOGIC, LZ_INC, LZ_DEC };
#define LZ_W 8

#define F_ARITH (F_CF | F_PF | F_AF | F_ZF | F_SF | F_OF)
#define F_FIXED 0xF002u      /* bits always read as 1 on the 8086/8088 */
#define F_VALID 0x0FD5u      /* writable bits */

/* c->int_shadow bits (private) */
#define ST_SHADOW 1          /* no interrupt at the next boundary */
#define ST_TRAP   2          /* single-step trap after the current instruction */

/* prefix state (local pfx) */
#define PFX_SEG   0x04       /* bits 0-1 hold the segment */
#define PFX_REPNE 0x08
#define PFX_REPE  0x10
#define PFX_REP   (PFX_REPNE | PFX_REPE)
#define PFX_ANY   0x20       /* a prefix was seen, ip0 is valid */

/* ---------------------------------------------------------------- tables */

#define PB2(n) n, n ^ 4, n ^ 4, n
#define PB4(n) PB2(n), PB2(n ^ 4), PB2(n ^ 4), PB2(n)
#define PB6(n) PB4(n), PB4(n ^ 4), PB4(n ^ 4), PB4(n)
static P_DRAM const uint8_t parity[256] = { PB6(4), PB6(0), PB6(0), PB6(4) };

/* AL CL DL BL AH CH DH BH -> byte index in r.b[] (little-endian host) */
static P_DRAM const uint8_t reg8_off[8] = { 0, 2, 4, 6, 1, 3, 5, 7 };

/* 8088 EA clocks, index = mod * 8 + rm (mod 0..2) */
static P_DRAM const uint8_t ea_cyc[24] = {
    7, 8, 8, 7, 5, 5, 6, 5,
    11, 12, 12, 11, 9, 9, 9, 9,
    11, 12, 12, 11, 9, 9, 9, 9,
};

/* ---------------------------------------------------------------- flags */

P_INLINE uint32_t lz_cf(const Cpu *c)
{
    unsigned op = c->lz_op;
    switch (op & 7) {
    case LZ_ADD: case LZ_SUB: return (c->lz_res >> ((op & LZ_W) ? 16 : 8)) & 1;
    case LZ_LOGIC: return 0;
    default: return c->flags & F_CF;
    }
}

P_INLINE uint32_t lz_zf(const Cpu *c)
{
    unsigned op = c->lz_op;
    if (op == LZ_NONE) return (c->flags >> 6) & 1;
    return (c->lz_res & ((op & LZ_W) ? 0xFFFFu : 0xFFu)) == 0;
}

static P_HOT uint16_t flags_calc(const Cpu *c)
{
    unsigned op = c->lz_op;
    uint32_t f = c->flags;
    if (op == LZ_NONE) return (uint16_t)f;
    unsigned sh = (op & LZ_W) ? 15 : 7;
    uint32_t r = c->lz_res, a = c->lz_a, b = c->lz_b;
    uint32_t m = (op & LZ_W) ? 0xFFFFu : 0xFFu;
    f &= ~(uint32_t)F_ARITH;
    if (!(r & m)) f |= F_ZF;
    f |= ((r >> sh) & 1) << 7;
    f |= parity[r & 0xFF];
    switch (op & 7) {
    case LZ_ADD:
        f |= ((r >> (sh + 1)) & 1) | ((a ^ b ^ r) & 0x10) |
             ((((a ^ r) & (b ^ r)) >> sh) & 1) << 11;
        break;
    case LZ_SUB:
        f |= ((r >> (sh + 1)) & 1) | ((a ^ b ^ r) & 0x10) |
             ((((a ^ b) & (a ^ r)) >> sh) & 1) << 11;
        break;
    case LZ_INC:
        f |= (c->flags & F_CF) | ((a ^ b ^ r) & 0x10) |
             ((((a ^ r) & (b ^ r)) >> sh) & 1) << 11;
        break;
    case LZ_DEC:
        f |= (c->flags & F_CF) | ((a ^ b ^ r) & 0x10) |
             ((((a ^ b) & (a ^ r)) >> sh) & 1) << 11;
        break;
    default: break;
    }
    return (uint16_t)f;
}

P_INLINE uint16_t flags_sync(Cpu *c)
{
    if (c->lz_op != LZ_NONE) { c->flags = flags_calc(c); c->lz_op = LZ_NONE; }
    return c->flags;
}

/* Make c->flags.CF current before an INC/DEC (they keep CF). */
P_INLINE void cf_sync(Cpu *c)
{
    unsigned k = c->lz_op & 7;
    if (k == LZ_ADD || k == LZ_SUB || k == LZ_LOGIC)
        c->flags = (uint16_t)((c->flags & ~F_CF) | lz_cf(c));
}

#define SET_LZ(k, r, a, b) \
    (c->lz_res = (r), c->lz_a = (a), c->lz_b = (b), c->lz_op = (uint8_t)(k))

/* 8 ALU ops: ADD OR ADC SBB AND SUB XOR CMP. w = 0 or LZ_W. */
P_INLINE uint32_t alu(Cpu *c, unsigned aop, uint32_t a, uint32_t b, unsigned w)
{
    uint32_t r; unsigned k;
    switch (aop) {
    case 0: r = a + b; k = LZ_ADD; break;
    case 1: r = a | b; k = LZ_LOGIC; break;
    case 2: r = a + b + lz_cf(c); k = LZ_ADD; break;
    case 3: r = a - b - lz_cf(c); k = LZ_SUB; break;
    case 4: r = a & b; k = LZ_LOGIC; break;
    case 6: r = a ^ b; k = LZ_LOGIC; break;
    default: r = a - b; k = LZ_SUB; break;          /* SUB, CMP */
    }
    SET_LZ(k | w, r, a, b);
    return r & (w ? 0xFFFFu : 0xFFu);
}

P_INLINE uint32_t szp(uint32_t r, unsigned w16)
{
    uint32_t f = parity[r & 0xFF];
    uint32_t m = w16 ? 0xFFFFu : 0xFFu;
    if (!(r & m)) f |= F_ZF;
    if (r & (w16 ? 0x8000u : 0x80u)) f |= F_SF;
    return f;
}

/* Shift/rotate by n (1..255), O(1), same result and flags as n single
 * steps. Rotates change only CF and OF. Shifts set SZP, CF, OF and keep
 * AF. /6 = SETMO (8088 undocumented): operand := all ones, flags as OR. */
static P_HOT uint32_t shift_op(Cpu *c, unsigned sop, uint32_t v, uint32_t n, unsigned w16)
{
    unsigned w = w16 ? 16 : 8;
    uint32_t m = w16 ? 0xFFFFu : 0xFFu;
    uint32_t f = flags_sync(c);
    uint32_t r, cf, of, k;
    switch (sop) {
    case 0: /* ROL */
        k = n % w;
        r = k ? ((v << k) | (v >> (w - k))) & m : v;
        cf = r & 1; of = ((r >> (w - 1)) ^ cf) & 1;
        f = (f & ~(uint32_t)(F_CF | F_OF)) | cf | (of << 11);
        break;
    case 1: /* ROR */
        k = n % w;
        r = k ? ((v >> k) | (v << (w - k))) & m : v;
        cf = (r >> (w - 1)) & 1; of = (cf ^ (r >> (w - 2))) & 1;
        f = (f & ~(uint32_t)(F_CF | F_OF)) | cf | (of << 11);
        break;
    case 2: { /* RCL: (w+1)-bit rotate of CF:v */
        uint32_t x = v | ((f & F_CF) << w), xm = (m << 1) | 1;
        k = n % (w + 1);
        if (k) x = ((x << k) | (x >> (w + 1 - k))) & xm;
        r = x & m; cf = (x >> w) & 1; of = ((r >> (w - 1)) ^ cf) & 1;
        f = (f & ~(uint32_t)(F_CF | F_OF)) | cf | (of << 11);
        break; }
    case 3: { /* RCR */
        uint32_t x = v | ((f & F_CF) << w), xm = (m << 1) | 1;
        k = n % (w + 1);
        if (k) x = ((x >> k) | (x << (w + 1 - k))) & xm;
        r = x & m; cf = (x >> w) & 1; of = ((r >> (w - 1)) ^ (r >> (w - 2))) & 1;
        f = (f & ~(uint32_t)(F_CF | F_OF)) | cf | (of << 11);
        break; }
    case 4: /* SHL */
        if (n <= w) { r = (v << n) & m; cf = (v >> (w - n)) & 1; }
        else { r = 0; cf = 0; }
        of = ((r >> (w - 1)) ^ cf) & 1;
        f = (f & ~(uint32_t)(F_CF | F_OF | F_ZF | F_SF | F_PF)) | cf | (of << 11) | szp(r, w16);
        break;
    case 5: /* SHR */
        if (n <= w) { r = v >> n; cf = (v >> (n - 1)) & 1; }
        else { r = 0; cf = 0; }
        of = (n == 1) ? (v >> (w - 1)) & 1 : 0;
        f = (f & ~(uint32_t)(F_CF | F_OF | F_ZF | F_SF | F_PF)) | cf | (of << 11) | szp(r, w16);
        break;
    case 7: { /* SAR */
        uint32_t s = (v >> (w - 1)) & 1;
        if (n < w) {
            uint32_t sv = s ? (v | ~m) : v;      /* sign-extend to 32 bits */
            r = (sv >> n) & m; cf = (sv >> (n - 1)) & 1;
        } else { r = s ? m : 0; cf = s; }
        f = (f & ~(uint32_t)(F_CF | F_OF | F_ZF | F_SF | F_PF)) | cf | szp(r, w16);
        break; }
    default: /* 6: SETMO */
        r = m;
        f = (f & ~(uint32_t)F_ARITH) | szp(r, w16);
        break;
    }
    c->flags = (uint16_t)f;
    return r;
}

/* Jcc condition 0..15 (70h-7Fh low nibble). */
P_INLINE uint32_t cond(Cpu *c, unsigned cc)
{
    uint32_t r;
    switch (cc >> 1) {
    case 1: r = lz_cf(c); break;
    case 2: r = lz_zf(c); break;
    default: {
        uint32_t f = flags_sync(c);
        switch (cc >> 1) {
        case 0: r = (f >> 11) & 1; break;
        case 3: r = (f & (F_CF | F_ZF)) != 0; break;
        case 4: r = (f >> 7) & 1; break;
        case 5: r = (f >> 2) & 1; break;
        case 6: r = ((f >> 7) ^ (f >> 11)) & 1; break;
        default: r = (((f >> 7) ^ (f >> 11)) & 1) | ((f >> 6) & 1); break;
        }
    } }
    return r ^ (cc & 1);
}

/* ---------------------------------------------------------------- memory */

P_INLINE uint8_t mrd8(Bus *b, uint32_t base, uint32_t off)
{
    return bus_rd8(b, (base + off) & ADDR_MASK);
}
P_INLINE void mwr8(Bus *b, uint32_t base, uint32_t off, uint8_t v)
{
    bus_wr8(b, (base + off) & ADDR_MASK, v);
}
/* 16-bit access: off must be 0..FFFF. Offset FFFF wraps to 0 of the same
 * segment. The fast case (same page, mapped) is inline; the rest is out of
 * line to keep cpu_run small. */
#if defined(__GNUC__)
#define P_NOINLINE __attribute__((noinline))
#else
#define P_NOINLINE
#endif

static P_HOT P_NOINLINE uint16_t mrd16_slow(Bus *b, uint32_t base, uint32_t off)
{
    uint32_t a = (base + off) & ADDR_MASK, lo, hi;
    lo = bus_rd8(b, a);
    hi = bus_rd8(b, (base + ((off + 1) & 0xFFFF)) & ADDR_MASK);
    return (uint16_t)(lo | (hi << 8));
}
static P_HOT P_NOINLINE void mwr16_slow(Bus *b, uint32_t base, uint32_t off, uint32_t v)
{
    uint32_t a = (base + off) & ADDR_MASK;
    bus_wr8(b, a, (uint8_t)v);
    bus_wr8(b, (base + ((off + 1) & 0xFFFF)) & ADDR_MASK, (uint8_t)(v >> 8));
}
P_INLINE uint16_t mrd16(Bus *b, uint32_t base, uint32_t off)
{
    uint32_t a = (base + off) & ADDR_MASK;
    const uint8_t *p = b->rd[a >> PG_SHIFT];
    if (P_LIKELY(p != NULL && (a & (PG_SIZE - 1)) != PG_SIZE - 1 && off != 0xFFFF))
        return (uint16_t)(p[a] | (p[a + 1] << 8));
    return mrd16_slow(b, base, off);
}
P_INLINE void mwr16(Bus *b, uint32_t base, uint32_t off, uint32_t v)
{
    uint32_t a = (base + off) & ADDR_MASK;
    uint8_t *p = b->wr[a >> PG_SHIFT];
    if (P_LIKELY(p != NULL && (a & (PG_SIZE - 1)) != PG_SIZE - 1 && off != 0xFFFF)) {
        p[a] = (uint8_t)v; p[a + 1] = (uint8_t)(v >> 8);
        return;
    }
    mwr16_slow(b, base, off, v);
}

/* Code window for CS:ip: cptr[ip'] is the byte at CS:ip' for ip' in
 * [lo, hi), the rest of the 2 KB page. An unmapped page gives a one-byte
 * window through c->pad. */
typedef struct { const uint8_t *p; uint32_t lo, hi; } Win;

static P_HOT Win code_window(Cpu *c, uint32_t ip)
{
    Win w;
    uint32_t lin = (c->sbase[S_CS] + ip) & ADDR_MASK;
    const uint8_t *p = c->bus->rd[lin >> PG_SHIFT];
    if (P_LIKELY(p != NULL)) {
        uint32_t pgo = lin & (PG_SIZE - 1);
        uint32_t hi = ip + (PG_SIZE - pgo);
        w.p = p + ((intptr_t)lin - (intptr_t)ip);
        w.lo = ip > pgo ? ip - pgo : 0;
        w.hi = hi > 0x10000u ? 0x10000u : hi;
    } else {
        c->pad = bus_mem_rd_slow(c->bus->ctx, lin);
        w.p = &c->pad - (intptr_t)ip;
        w.lo = ip;
        w.hi = ip + 1;
    }
    return w;
}

/* ---------------------------------------------------------------- misc */

void cpu_set_sreg(Cpu *c, int s, uint16_t v)
{
    c->sreg[s] = v;
    c->sbase[s] = (uint32_t)v << 4;
}

uint16_t cpu_get_flags(Cpu *c) { return flags_sync(c); }

void cpu_set_flags(Cpu *c, uint16_t f)
{
    c->flags = (uint16_t)((f & F_VALID) | F_FIXED);
    c->lz_op = LZ_NONE;
}

void cpu_init(Cpu *c, Bus *bus)
{
    memset(c, 0, sizeof *c);
    c->bus = bus;
    cpu_reset(c);
}

void cpu_reset(Cpu *c)
{
    memset(&c->r, 0, sizeof c->r);
    for (int s = 0; s < 4; s++) cpu_set_sreg(c, s, 0);
    cpu_set_sreg(c, S_CS, 0xFFFF);
    c->ip = 0;
    c->flags = F_FIXED;
    c->lz_op = LZ_NONE;
    c->lz_res = c->lz_a = c->lz_b = 0;
    c->intr = 0;
    c->halted = 0;
    c->int_shadow = 0;
    c->rep_skip = 0;
}

/* Push FLAGS, CS, c->ip; clear IF/TF; load CS:IP from vector n. */
static P_HOT void int_enter(Cpu *c, unsigned n)
{
    Bus *b = c->bus;
    uint32_t ss = c->sbase[S_SS];
    uint16_t sp = c->r.w[R_SP];
    uint16_t f = flags_sync(c);
    sp -= 2; mwr16(b, ss, sp, f);
    sp -= 2; mwr16(b, ss, sp, c->sreg[S_CS]);
    sp -= 2; mwr16(b, ss, sp, c->ip);
    c->r.w[R_SP] = sp;
    c->flags = (uint16_t)(f & ~(F_IF | F_TF));
    c->ip = mrd16(b, 0, (n & 0xFF) * 4);
    cpu_set_sreg(c, S_CS, mrd16(b, 0, (n & 0xFF) * 4 + 2));
}

/* ---------------------------------------------------------------- core */

#define AX c->r.w[R_AX]
#define CX c->r.w[R_CX]
#define DX c->r.w[R_DX]
#define BX c->r.w[R_BX]
#define SP c->r.w[R_SP]
#define BP c->r.w[R_BP]
#define SI c->r.w[R_SI]
#define DI c->r.w[R_DI]
#define AL c->r.b[0]
#define AH c->r.b[1]
#define CL c->r.b[2]
#define RW(n) c->r.w[n]
#define RB(n) c->r.b[reg8_off[n]]
#define REGF ((modrm >> 3) & 7)

#define REFILL() do { Win w_; ip &= 0xFFFFu; w_ = code_window(c, ip); \
    cptr = w_.p; ihi = w_.hi; ilo = w_.lo; } while (0)
#define FETCHB(x) do { if (P_UNLIKELY(ip >= ihi)) REFILL(); (x) = cptr[ip++]; } while (0)
#define FETCHW(x) do { if (P_LIKELY(ip + 1 < ihi)) { \
        (x) = (uint32_t)cptr[ip] | ((uint32_t)cptr[ip + 1] << 8); ip += 2; } \
    else { uint32_t l_, h_; FETCHB(l_); FETCHB(h_); (x) = l_ | (h_ << 8); } } while (0)
#define JUMP(t) do { ip = (uint32_t)(t) & 0xFFFFu; \
    if (ip < ilo || ip >= ihi) ihi = 0; } while (0)
#define FLUSH() (ihi = 0)

#define EA_CALC() do { uint32_t o_; unsigned s_ = S_DS; \
    switch (modrm & 7) { \
    case 0: o_ = (uint32_t)BX + SI; break; \
    case 1: o_ = (uint32_t)BX + DI; break; \
    case 2: o_ = (uint32_t)BP + SI; s_ = S_SS; break; \
    case 3: o_ = (uint32_t)BP + DI; s_ = S_SS; break; \
    case 4: o_ = SI; break; \
    case 5: o_ = DI; break; \
    case 6: if (modrm < 0x40) { FETCHW(o_); } else { o_ = BP; s_ = S_SS; } break; \
    default: o_ = BX; break; } \
    if (modrm >= 0x80) { uint32_t d_; FETCHW(d_); o_ += d_; } \
    else if (modrm >= 0x40) { uint32_t d_; FETCHB(d_); o_ += (uint32_t)(int32_t)(int8_t)d_; } \
    budget -= ea_cyc[((modrm >> 3) & 0x18) | (modrm & 7)]; \
    if (pfx & PFX_SEG) s_ = pfx & 3;   /* override clocks: in the prefix */ \
    ea_off = o_ & 0xFFFFu; ea_base = c->sbase[s_]; } while (0)
#define DECODE_MODRM() do { FETCHB(modrm); if (modrm < 0xC0) EA_CALC(); } while (0)

#define RM8_RD(v) do { if (modrm >= 0xC0) (v) = RB(modrm & 7); \
    else (v) = mrd8(bus, ea_base, ea_off); } while (0)
#define RM8_WR(v) do { if (modrm >= 0xC0) RB(modrm & 7) = (uint8_t)(v); \
    else mwr8(bus, ea_base, ea_off, (uint8_t)(v)); } while (0)
#define RM16_RD(v) do { if (modrm >= 0xC0) (v) = RW(modrm & 7); \
    else (v) = mrd16(bus, ea_base, ea_off); } while (0)
#define RM16_WR(v) do { if (modrm >= 0xC0) RW(modrm & 7) = (uint16_t)(v); \
    else mwr16(bus, ea_base, ea_off, (v)); } while (0)
#define ISREG (modrm >= 0xC0)

#define PUSH(v) do { uint16_t sp_ = (uint16_t)(SP - 2); SP = sp_; \
    mwr16(bus, c->sbase[S_SS], sp_, (v)); } while (0)
#define POP(v) do { uint16_t sp_ = SP; (v) = mrd16(bus, c->sbase[S_SS], sp_); \
    SP = (uint16_t)(sp_ + 2); } while (0)

#define DSEG() ((pfx & PFX_SEG) ? c->sbase[pfx & 3] : c->sbase[S_DS])

/* Interrupt entry: 8088 figure = 8086 51 + 5 word transfers (3 pushes,
 * 2 vector reads) * 4 = 71 (INT n 71, INT 3 72, INTO 73, iAPX 88 table).
 * Hardware INTR adds the two INTA bus cycles (CYC_INTA). */
#define CYC_INT  71
#define CYC_INTA 10
#define DO_INT(n, ret) do { c->ip = (uint16_t)(ret); int_enter(c, (n)); \
    ip = c->ip; FLUSH(); budget -= CYC_INT; } while (0)

/* Force a stop at the next instruction boundary (after STI, MOV/POP sreg,
 * POPF, IRET, TF): park the budget in bsave and zero it, so NEXT tests only
 * budget and intr. boundary adds bsave back. */
#define FORCE_BOUNDARY() do { bsave += budget; budget = 0; } while (0)

/* REP: between iterations, stop if the slice is over or an interrupt is
 * due (budget + bsave: under TF the budget is parked, and the REP still
 * runs to the slice end). See rep_break. */
#define REP_CHECK() do { if (P_UNLIKELY((budget + bsave <= 0) | (c->intr & imask))) \
    goto rep_break; } while (0)

/* ip0 = first prefix byte, iplast = last prefix byte */
#define SET_IP0() do { if (!(pfx & PFX_ANY)) ip0 = (ip - 1) & 0xFFFFu; \
    iplast = (ip - 1) & 0xFFFFu; } while (0)

#ifdef CPU_CGOTO
#define OP(x) op_##x:
#define DISPATCH() goto *optab[op]
#define NEXT do { pfx = 0; \
    if (P_UNLIKELY((budget <= 0) | (c->intr & imask))) goto boundary; \
    FETCHB(op); DISPATCH(); } while (0)
#else
#define OP(x) case 0x##x:
#define DISPATCH() goto dispatch
#define NEXT goto next
#endif

P_HOT int32_t cpu_run(Cpu *c, int32_t cycles)
{
#ifdef CPU_CGOTO
#define L16(h) &&op_##h##0, &&op_##h##1, &&op_##h##2, &&op_##h##3, \
    &&op_##h##4, &&op_##h##5, &&op_##h##6, &&op_##h##7, &&op_##h##8, \
    &&op_##h##9, &&op_##h##A, &&op_##h##B, &&op_##h##C, &&op_##h##D, \
    &&op_##h##E, &&op_##h##F
    static P_DRAM const void *const optab[256] = {
        L16(0), L16(1), L16(2), L16(3), L16(4), L16(5), L16(6), L16(7),
        L16(8), L16(9), L16(A), L16(B), L16(C), L16(D), L16(E), L16(F),
    };
#undef L16
#endif
    Bus *const bus = c->bus;
    int32_t budget = cycles;
    const uint64_t clk0 = c->clock;
    /* Keep c->clock exact for I/O callbacks (PIT counter, raster status). */
#define IOSYNC() (c->clock = clk0 + (uint64_t)(int64_t)(cycles - budget - bsave))
    uint32_t ip = c->ip, ihi = 0, ilo = 0;
    const uint8_t *cptr = NULL;
    uint32_t op = 0, modrm = 0, pfx = 0, ip0 = 0, iplast = 0, imask = 0;
    int32_t bsave = 0;       /* budget parked by FORCE_BOUNDARY() */
#ifdef CPU_REP_KEEP_ALL_PREFIXES
    (void)iplast;
#endif
    uint32_t ea_base = 0, ea_off = 0, gv = 0;

    goto boundary;

#ifndef CPU_CGOTO
next:
    pfx = 0;
    if (P_UNLIKELY((budget <= 0) | (c->intr & imask))) goto boundary;
#endif
fetch:
    FETCHB(op);
#ifdef CPU_CGOTO
    DISPATCH();
#else
dispatch:
    switch (op) {
#endif

    /* ---- ALU r/m,r  r,r/m  acc,imm ---- */
    OP(00) OP(08) OP(10) OP(18) OP(20) OP(28) OP(30) OP(38) {
        unsigned aop = op >> 3; uint32_t a, r;
        DECODE_MODRM();
        if (ISREG) {
            a = RB(modrm & 7); r = alu(c, aop, a, RB(REGF), 0);
            if (aop != 7) RB(modrm & 7) = (uint8_t)r;
            budget -= 3;
        } else {
            a = mrd8(bus, ea_base, ea_off); r = alu(c, aop, a, RB(REGF), 0);
            if (aop != 7) { mwr8(bus, ea_base, ea_off, (uint8_t)r); budget -= 16; }
            else budget -= 9;
        }
        NEXT;
    }
    OP(01) OP(09) OP(11) OP(19) OP(21) OP(29) OP(31) OP(39) {
        unsigned aop = op >> 3; uint32_t a, r;
        DECODE_MODRM();
        if (ISREG) {
            a = RW(modrm & 7); r = alu(c, aop, a, RW(REGF), LZ_W);
            if (aop != 7) RW(modrm & 7) = (uint16_t)r;
            budget -= 3;
        } else {
            a = mrd16(bus, ea_base, ea_off); r = alu(c, aop, a, RW(REGF), LZ_W);
            if (aop != 7) { mwr16(bus, ea_base, ea_off, r); budget -= 24; }
            else budget -= 13;
        }
        NEXT;
    }
    OP(02) OP(0A) OP(12) OP(1A) OP(22) OP(2A) OP(32) OP(3A) {
        unsigned aop = op >> 3; uint32_t b, r;
        DECODE_MODRM();
        RM8_RD(b);
        r = alu(c, aop, RB(REGF), b, 0);
        if (aop != 7) RB(REGF) = (uint8_t)r;
        budget -= ISREG ? 3 : 9;
        NEXT;
    }
    OP(03) OP(0B) OP(13) OP(1B) OP(23) OP(2B) OP(33) OP(3B) {
        unsigned aop = op >> 3; uint32_t b, r;
        DECODE_MODRM();
        RM16_RD(b);
        r = alu(c, aop, RW(REGF), b, LZ_W);
        if (aop != 7) RW(REGF) = (uint16_t)r;
        budget -= ISREG ? 3 : 13;
        NEXT;
    }
    OP(04) OP(0C) OP(14) OP(1C) OP(24) OP(2C) OP(34) OP(3C) {
        unsigned aop = op >> 3; uint32_t b, r;
        FETCHB(b);
        r = alu(c, aop, AL, b, 0);
        if (aop != 7) AL = (uint8_t)r;
        budget -= 4;
        NEXT;
    }
    OP(05) OP(0D) OP(15) OP(1D) OP(25) OP(2D) OP(35) OP(3D) {
        unsigned aop = op >> 3; uint32_t b, r;
        FETCHW(b);
        r = alu(c, aop, AX, b, LZ_W);
        if (aop != 7) AX = (uint16_t)r;
        budget -= 4;
        NEXT;
    }

    /* ---- segment push/pop ---- */
    OP(06) OP(0E) OP(16) OP(1E) {
        PUSH(c->sreg[(op >> 3) & 3]);
        budget -= 14;
        NEXT;
    }
    OP(07) OP(0F) OP(17) OP(1F) {          /* 0F = POP CS on the 8088 */
        uint32_t v; unsigned s = (op >> 3) & 3;
        POP(v);
        cpu_set_sreg(c, s, (uint16_t)v);
        if (s == S_CS) FLUSH();
        /* 8086/8088: a load of ANY segment register holds off interrupts
         * for one instruction (SS-only is 286+). */
        c->int_shadow |= ST_SHADOW; FORCE_BOUNDARY();
        budget -= 12;
        NEXT;
    }

    /* ---- prefixes ---- */
    OP(26) OP(2E) OP(36) OP(3E) {
        SET_IP0();
        pfx = (pfx & ~3u) | PFX_SEG | PFX_ANY | ((op >> 3) & 3);
        budget -= 2;
        FETCHB(op); DISPATCH();
    }
    OP(F0) OP(F1) {                        /* LOCK (F1 = alias) */
        SET_IP0();
        pfx |= PFX_ANY;
        budget -= 2;
        FETCHB(op); DISPATCH();
    }
    OP(F2) OP(F3) {
        SET_IP0();
        pfx = (pfx & ~(uint32_t)PFX_REP) | PFX_ANY | (op == 0xF2 ? PFX_REPNE : PFX_REPE);
        budget -= 2;
        FETCHB(op); DISPATCH();
    }

    /* ---- BCD ---- */
    OP(27) {                               /* DAA */
        uint32_t f = flags_sync(c), al = AL, old = al, ocf = f & F_CF;
        f &= ~(uint32_t)(F_CF | F_AF);
        if ((al & 0x0F) > 9 || (c->flags & F_AF)) {
            al += 6; f |= F_AF | ocf | ((al >> 8) & 1); al &= 0xFF;
        }
        if (old > 0x99 || ocf) { al = (al + 0x60) & 0xFF; f |= F_CF; }
        else f &= ~(uint32_t)F_CF;
        AL = (uint8_t)al;
        c->flags = (uint16_t)((f & ~(uint32_t)(F_ZF | F_SF | F_PF)) | szp(al, 0));
        budget -= 4;
        NEXT;
    }
    OP(2F) {                               /* DAS */
        uint32_t f = flags_sync(c), al = AL, old = al, ocf = f & F_CF;
        f &= ~(uint32_t)(F_CF | F_AF);
        if ((al & 0x0F) > 9 || (c->flags & F_AF)) {
            f |= F_AF | ocf | (al < 6 ? 1 : 0); al = (al - 6) & 0xFF;
        }
        if (old > 0x99 || ocf) { al = (al - 0x60) & 0xFF; f |= F_CF; }
        AL = (uint8_t)al;
        c->flags = (uint16_t)((f & ~(uint32_t)(F_ZF | F_SF | F_PF)) | szp(al, 0));
        budget -= 4;
        NEXT;
    }
    OP(37) OP(3F) {                        /* AAA, AAS (8086 forms) */
        uint32_t f = flags_sync(c);
        if ((AL & 0x0F) > 9 || (f & F_AF)) {
            if (op == 0x37) { AL = (uint8_t)(AL + 6); AH = (uint8_t)(AH + 1); }
            else { AL = (uint8_t)(AL - 6); AH = (uint8_t)(AH - 1); }
            f |= F_AF | F_CF;
        } else f &= ~(uint32_t)(F_AF | F_CF);
        AL &= 0x0F;
        c->flags = (uint16_t)f;
        budget -= 8;
        NEXT;
    }

    /* ---- INC/DEC/PUSH/POP r16 ---- */
    OP(40) OP(41) OP(42) OP(43) OP(44) OP(45) OP(46) OP(47) {
        uint32_t a = RW(op & 7), r = a + 1;
        cf_sync(c);
        RW(op & 7) = (uint16_t)r;
        SET_LZ(LZ_INC | LZ_W, r, a, 1);
        budget -= 3;
        NEXT;
    }
    OP(48) OP(49) OP(4A) OP(4B) OP(4C) OP(4D) OP(4E) OP(4F) {
        uint32_t a = RW(op & 7), r = a - 1;
        cf_sync(c);
        RW(op & 7) = (uint16_t)r;
        SET_LZ(LZ_DEC | LZ_W, r, a, 1);
        budget -= 3;
        NEXT;
    }
    OP(50) OP(51) OP(52) OP(53) OP(54) OP(55) OP(56) OP(57) {
        PUSH(RW(op & 7));                  /* PUSH SP pushes the new SP */
        budget -= 15;
        NEXT;
    }
    OP(58) OP(59) OP(5A) OP(5B) OP(5C) OP(5D) OP(5E) OP(5F) {
        uint32_t v;
        POP(v);
        RW(op & 7) = (uint16_t)v;
        budget -= 12;
        NEXT;
    }

    /* ---- Jcc (60-6F alias 70-7F on the 8088) ---- */
    OP(60) OP(61) OP(62) OP(63) OP(64) OP(65) OP(66) OP(67)
    OP(68) OP(69) OP(6A) OP(6B) OP(6C) OP(6D) OP(6E) OP(6F)
    OP(70) OP(71) OP(72) OP(73) OP(74) OP(75) OP(76) OP(77)
    OP(78) OP(79) OP(7A) OP(7B) OP(7C) OP(7D) OP(7E) OP(7F) {
        uint32_t d;
        FETCHB(d);
        if (cond(c, op & 15)) { JUMP(ip + (uint32_t)(int32_t)(int8_t)d); budget -= 16; }
        else budget -= 4;
        NEXT;
    }

    /* ---- group 1: ALU r/m,imm ---- */
    OP(80) OP(82) {
        unsigned aop; uint32_t a, b, r;
        DECODE_MODRM(); aop = REGF;
        RM8_RD(a); FETCHB(b);
        r = alu(c, aop, a, b, 0);
        if (aop != 7) RM8_WR(r);
        budget -= ISREG ? 4 : (aop == 7 ? 10 : 17);
        NEXT;
    }
    OP(81) OP(83) {
        unsigned aop; uint32_t a, b, r;
        DECODE_MODRM(); aop = REGF;
        RM16_RD(a);
        if (op == 0x81) { FETCHW(b); }
        else { FETCHB(b); b = (uint32_t)(int32_t)(int8_t)b & 0xFFFFu; }
        r = alu(c, aop, a, b, LZ_W);
        if (aop != 7) RM16_WR(r);
        budget -= ISREG ? 4 : (aop == 7 ? 14 : 25);
        NEXT;
    }
    OP(84) {
        uint32_t a;
        DECODE_MODRM(); RM8_RD(a);
        alu(c, 4, a, RB(REGF), 0);
        budget -= ISREG ? 3 : 9;
        NEXT;
    }
    OP(85) {
        uint32_t a;
        DECODE_MODRM(); RM16_RD(a);
        alu(c, 4, a, RW(REGF), LZ_W);
        budget -= ISREG ? 3 : 13;
        NEXT;
    }
    OP(86) {
        uint32_t a, r;
        DECODE_MODRM(); RM8_RD(a);
        r = RB(REGF); RM8_WR(r); RB(REGF) = (uint8_t)a;
        budget -= ISREG ? 4 : 17;
        NEXT;
    }
    OP(87) {
        uint32_t a, r;
        DECODE_MODRM(); RM16_RD(a);
        r = RW(REGF); RM16_WR(r); RW(REGF) = (uint16_t)a;
        budget -= ISREG ? 4 : 25;
        NEXT;
    }

    /* ---- MOV ---- */
    OP(88) { DECODE_MODRM(); RM8_WR(RB(REGF)); budget -= ISREG ? 2 : 9; NEXT; }
    OP(89) { DECODE_MODRM(); RM16_WR(RW(REGF)); budget -= ISREG ? 2 : 13; NEXT; }
    OP(8A) { uint32_t v; DECODE_MODRM(); RM8_RD(v); RB(REGF) = (uint8_t)v; budget -= ISREG ? 2 : 8; NEXT; }
    OP(8B) { uint32_t v; DECODE_MODRM(); RM16_RD(v); RW(REGF) = (uint16_t)v; budget -= ISREG ? 2 : 12; NEXT; }
    OP(8C) { DECODE_MODRM(); RM16_WR(c->sreg[REGF & 3]); budget -= ISREG ? 2 : 13; NEXT; }
    OP(8D) {                               /* LEA; reg form uses the last EA */
        DECODE_MODRM();
        RW(REGF) = (uint16_t)ea_off;
        budget -= 2;
        NEXT;
    }
    OP(8E) {
        uint32_t v; unsigned s;
        DECODE_MODRM(); RM16_RD(v);
        s = REGF & 3;
        cpu_set_sreg(c, s, (uint16_t)v);
        if (s == S_CS) FLUSH();
        /* 8086/8088: a load of ANY segment register holds off interrupts
         * for one instruction (SS-only is 286+). */
        c->int_shadow |= ST_SHADOW; FORCE_BOUNDARY();
        budget -= ISREG ? 2 : 12;
        NEXT;
    }
    OP(8F) {
        uint32_t v;
        DECODE_MODRM();
        POP(v); RM16_WR(v);
        budget -= ISREG ? 12 : 25;
        NEXT;
    }

    /* ---- XCHG AX,r / misc one-byte ---- */
    OP(90) { budget -= 3; NEXT; }
    OP(91) OP(92) OP(93) OP(94) OP(95) OP(96) OP(97) {
        uint16_t t = AX; AX = RW(op & 7); RW(op & 7) = t;
        budget -= 3;
        NEXT;
    }
    OP(98) { AX = (uint16_t)(int16_t)(int8_t)AL; budget -= 2; NEXT; }
    OP(99) { DX = (AX & 0x8000) ? 0xFFFF : 0; budget -= 5; NEXT; }
    OP(9A) {
        uint32_t off, seg;
        FETCHW(off); FETCHW(seg);
        PUSH(c->sreg[S_CS]); PUSH(ip & 0xFFFFu);
        cpu_set_sreg(c, S_CS, (uint16_t)seg);
        ip = off; FLUSH();
        budget -= 36;
        NEXT;
    }
    OP(9B) { budget -= 3; NEXT; }          /* WAIT: no 8087 */
    OP(9C) { PUSH(flags_sync(c)); budget -= 14; NEXT; }
    OP(9D) {
        uint32_t v;
        POP(v);
        c->flags = (uint16_t)((v & F_VALID) | F_FIXED); c->lz_op = LZ_NONE;
        FORCE_BOUNDARY();
        budget -= 12;
        NEXT;
    }
    OP(9E) {
        uint32_t f = flags_sync(c);
        c->flags = (uint16_t)((f & 0xFF00) | (AH & 0xD5) | 0x02);
        budget -= 4;
        NEXT;
    }
    OP(9F) { AH = (uint8_t)flags_sync(c); budget -= 4; NEXT; }

    /* ---- MOV acc,moffs ---- */
    OP(A0) { uint32_t o; FETCHW(o); AL = mrd8(bus, DSEG(), o); budget -= 10; NEXT; }
    OP(A1) { uint32_t o; FETCHW(o); AX = mrd16(bus, DSEG(), o); budget -= 14; NEXT; }
    OP(A2) { uint32_t o; FETCHW(o); mwr8(bus, DSEG(), o, AL); budget -= 10; NEXT; }
    OP(A3) { uint32_t o; FETCHW(o); mwr16(bus, DSEG(), o, AX); budget -= 14; NEXT; }

    /* ---- string ops ---- */
    OP(A4) {                               /* MOVSB */
        uint32_t sb = DSEG(), db = c->sbase[S_ES];
        uint16_t d = (c->flags & F_DF) ? 0xFFFF : 1;
        if (!(pfx & PFX_REP)) {
            mwr8(bus, db, DI, mrd8(bus, sb, SI)); SI += d; DI += d;
            budget -= 18; NEXT;
        }
        budget -= 9;
        while (CX) {
            mwr8(bus, db, DI, mrd8(bus, sb, SI)); SI += d; DI += d;
            CX--; budget -= 17;
            if (CX) REP_CHECK();
        }
        NEXT;
    }
    OP(A5) {                               /* MOVSW */
        uint32_t sb = DSEG(), db = c->sbase[S_ES];
        uint16_t d = (c->flags & F_DF) ? 0xFFFE : 2;
        if (!(pfx & PFX_REP)) {
            mwr16(bus, db, DI, mrd16(bus, sb, SI)); SI += d; DI += d;
            budget -= 26; NEXT;
        }
        budget -= 9;
        while (CX) {
            mwr16(bus, db, DI, mrd16(bus, sb, SI)); SI += d; DI += d;
            CX--; budget -= 25;
            if (CX) REP_CHECK();
        }
        NEXT;
    }
    OP(A6) {                               /* CMPSB */
        uint32_t sb = DSEG(), db = c->sbase[S_ES], a, b;
        uint16_t d = (c->flags & F_DF) ? 0xFFFF : 1;
        if (!(pfx & PFX_REP)) {
            a = mrd8(bus, sb, SI); b = mrd8(bus, db, DI);
            alu(c, 7, a, b, 0); SI += d; DI += d;
            budget -= 22; NEXT;
        } else {
            uint32_t want = (pfx & PFX_REPE) ? 1 : 0;
            budget -= 9;
            while (CX) {
                a = mrd8(bus, sb, SI); b = mrd8(bus, db, DI);
                alu(c, 7, a, b, 0); SI += d; DI += d;
                CX--; budget -= 22;
                if (lz_zf(c) != want) break;
                if (CX) REP_CHECK();
            }
        }
        NEXT;
    }
    OP(A7) {                               /* CMPSW */
        uint32_t sb = DSEG(), db = c->sbase[S_ES], a, b;
        uint16_t d = (c->flags & F_DF) ? 0xFFFE : 2;
        if (!(pfx & PFX_REP)) {
            a = mrd16(bus, sb, SI); b = mrd16(bus, db, DI);
            alu(c, 7, a, b, LZ_W); SI += d; DI += d;
            budget -= 30; NEXT;
        } else {
            uint32_t want = (pfx & PFX_REPE) ? 1 : 0;
            budget -= 9;
            while (CX) {
                a = mrd16(bus, sb, SI); b = mrd16(bus, db, DI);
                alu(c, 7, a, b, LZ_W); SI += d; DI += d;
                CX--; budget -= 30;
                if (lz_zf(c) != want) break;
                if (CX) REP_CHECK();
            }
        }
        NEXT;
    }
    OP(A8) { uint32_t b; FETCHB(b); alu(c, 4, AL, b, 0); budget -= 4; NEXT; }
    OP(A9) { uint32_t b; FETCHW(b); alu(c, 4, AX, b, LZ_W); budget -= 4; NEXT; }
    OP(AA) {                               /* STOSB */
        uint32_t db = c->sbase[S_ES];
        uint16_t d = (c->flags & F_DF) ? 0xFFFF : 1;
        if (!(pfx & PFX_REP)) { mwr8(bus, db, DI, AL); DI += d; budget -= 11; NEXT; }
        budget -= 9;
        while (CX) {
            mwr8(bus, db, DI, AL); DI += d;
            CX--; budget -= 10;
            if (CX) REP_CHECK();
        }
        NEXT;
    }
    OP(AB) {                               /* STOSW */
        uint32_t db = c->sbase[S_ES];
        uint16_t d = (c->flags & F_DF) ? 0xFFFE : 2;
        if (!(pfx & PFX_REP)) { mwr16(bus, db, DI, AX); DI += d; budget -= 15; NEXT; }
        budget -= 9;
        while (CX) {
            mwr16(bus, db, DI, AX); DI += d;
            CX--; budget -= 14;
            if (CX) REP_CHECK();
        }
        NEXT;
    }
    OP(AC) {                               /* LODSB */
        uint32_t sb = DSEG();
        uint16_t d = (c->flags & F_DF) ? 0xFFFF : 1;
        if (!(pfx & PFX_REP)) { AL = mrd8(bus, sb, SI); SI += d; budget -= 12; NEXT; }
        budget -= 9;
        while (CX) {
            AL = mrd8(bus, sb, SI); SI += d;
            CX--; budget -= 13;
            if (CX) REP_CHECK();
        }
        NEXT;
    }
    OP(AD) {                               /* LODSW */
        uint32_t sb = DSEG();
        uint16_t d = (c->flags & F_DF) ? 0xFFFE : 2;
        if (!(pfx & PFX_REP)) { AX = mrd16(bus, sb, SI); SI += d; budget -= 16; NEXT; }
        budget -= 9;
        while (CX) {
            AX = mrd16(bus, sb, SI); SI += d;
            CX--; budget -= 17;
            if (CX) REP_CHECK();
        }
        NEXT;
    }
    OP(AE) {                               /* SCASB */
        uint32_t db = c->sbase[S_ES], b;
        uint16_t d = (c->flags & F_DF) ? 0xFFFF : 1;
        if (!(pfx & PFX_REP)) {
            b = mrd8(bus, db, DI); alu(c, 7, AL, b, 0); DI += d;
            budget -= 15; NEXT;
        } else {
            uint32_t want = (pfx & PFX_REPE) ? 1 : 0;
            budget -= 9;
            while (CX) {
                b = mrd8(bus, db, DI); alu(c, 7, AL, b, 0); DI += d;
                CX--; budget -= 15;
                if (lz_zf(c) != want) break;
                if (CX) REP_CHECK();
            }
        }
        NEXT;
    }
    OP(AF) {                               /* SCASW */
        uint32_t db = c->sbase[S_ES], b;
        uint16_t d = (c->flags & F_DF) ? 0xFFFE : 2;
        if (!(pfx & PFX_REP)) {
            b = mrd16(bus, db, DI); alu(c, 7, AX, b, LZ_W); DI += d;
            budget -= 19; NEXT;
        } else {
            uint32_t want = (pfx & PFX_REPE) ? 1 : 0;
            budget -= 9;
            while (CX) {
                b = mrd16(bus, db, DI); alu(c, 7, AX, b, LZ_W); DI += d;
                CX--; budget -= 19;
                if (lz_zf(c) != want) break;
                if (CX) REP_CHECK();
            }
        }
        NEXT;
    }

    /* ---- MOV r,imm ---- */
    OP(B0) OP(B1) OP(B2) OP(B3) OP(B4) OP(B5) OP(B6) OP(B7) {
        uint32_t v; FETCHB(v); RB(op & 7) = (uint8_t)v; budget -= 4; NEXT;
    }
    OP(B8) OP(B9) OP(BA) OP(BB) OP(BC) OP(BD) OP(BE) OP(BF) {
        uint32_t v; FETCHW(v); RW(op & 7) = (uint16_t)v; budget -= 4; NEXT;
    }

    /* ---- RET / RETF (C0/C1/C8/C9 alias C2/C3/CA/CB) ---- */
    OP(C0) OP(C2) {
        uint32_t n, v;
        FETCHW(n); POP(v); SP = (uint16_t)(SP + n);
        JUMP(v);
        budget -= 24;
        NEXT;
    }
    OP(C1) OP(C3) { uint32_t v; POP(v); JUMP(v); budget -= 20; NEXT; }
    OP(C8) OP(CA) {
        uint32_t n, v, s;
        FETCHW(n); POP(v); POP(s); SP = (uint16_t)(SP + n);
        cpu_set_sreg(c, S_CS, (uint16_t)s); ip = v; FLUSH();
        budget -= 33;
        NEXT;
    }
    OP(C9) OP(CB) {
        uint32_t v, s;
        POP(v); POP(s);
        cpu_set_sreg(c, S_CS, (uint16_t)s); ip = v; FLUSH();
        budget -= 34;
        NEXT;
    }
    OP(C4) OP(C5) {                        /* LES, LDS */
        uint32_t o, s;
        DECODE_MODRM();
        o = mrd16(bus, ea_base, ea_off);
        s = mrd16(bus, ea_base, (ea_off + 2) & 0xFFFFu);
        RW(REGF) = (uint16_t)o;
        cpu_set_sreg(c, op == 0xC4 ? S_ES : S_DS, (uint16_t)s);
        budget -= 24;
        NEXT;
    }
    OP(C6) { uint32_t v; DECODE_MODRM(); FETCHB(v); RM8_WR(v); budget -= ISREG ? 4 : 10; NEXT; }
    OP(C7) { uint32_t v; DECODE_MODRM(); FETCHW(v); RM16_WR(v); budget -= ISREG ? 4 : 14; NEXT; }

    /* ---- INT / IRET ---- */
    OP(CC) { DO_INT(3, ip); budget -= 1; NEXT; }
    OP(CD) { uint32_t n; FETCHB(n); DO_INT(n, ip); NEXT; }
    OP(CE) {
        if (flags_sync(c) & F_OF) { DO_INT(4, ip); budget -= 2; }
        else budget -= 4;
        NEXT;
    }
    OP(CF) {
        uint32_t v, s, f;
        POP(v); POP(s); POP(f);
        cpu_set_sreg(c, S_CS, (uint16_t)s); ip = v; FLUSH();
        c->flags = (uint16_t)((f & F_VALID) | F_FIXED); c->lz_op = LZ_NONE;
        FORCE_BOUNDARY();
        budget -= 44;
        NEXT;
    }

    /* ---- shifts / rotates ---- */
    OP(D0) OP(D1) OP(D2) OP(D3) {
        uint32_t v, n, r;
        DECODE_MODRM();
        n = (op & 2) ? CL : 1;
        if (op & 2) budget -= (int32_t)(ISREG ? 8 : ((op & 1) ? 28 : 20)) + 4 * (int32_t)n;
        else budget -= ISREG ? 2 : ((op & 1) ? 23 : 15);
        if (op & 1) { RM16_RD(v); if (n) { r = shift_op(c, REGF, v, n, 1); RM16_WR(r); } }
        else { RM8_RD(v); if (n) { r = shift_op(c, REGF, v, n, 0); RM8_WR(r); } }
        NEXT;
    }
    OP(D4) {                               /* AAM */
        uint32_t b; FETCHB(b);
        if (b == 0) { DO_INT(0, ip); budget -= 32; NEXT; }
        AH = (uint8_t)(AL / b); AL = (uint8_t)(AL % b);
        SET_LZ(LZ_LOGIC, AL, 0, 0);
        budget -= 83;
        NEXT;
    }
    OP(D5) {                               /* AAD */
        uint32_t b, a, m;
        FETCHB(b);
        a = AL; m = (AH * b) & 0xFF;
        AL = (uint8_t)(a + m); AH = 0;
        SET_LZ(LZ_ADD, a + m, a, m);
        budget -= 60;
        NEXT;
    }
    OP(D6) { AL = lz_cf(c) ? 0xFF : 0x00; budget -= 4; NEXT; }   /* SALC */
    OP(D7) { AL = mrd8(bus, DSEG(), (uint32_t)(BX + AL) & 0xFFFFu); budget -= 11; NEXT; }
    OP(D8) OP(D9) OP(DA) OP(DB) OP(DC) OP(DD) OP(DE) OP(DF) {   /* ESC */
        DECODE_MODRM();
        budget -= ISREG ? 2 : 8;
        NEXT;
    }

    /* ---- loops ---- */
    OP(E0) {                               /* LOOPNE */
        uint32_t d; FETCHB(d);
        CX--;
        if (CX && !lz_zf(c)) { JUMP(ip + (uint32_t)(int32_t)(int8_t)d); budget -= 19; }
        else budget -= 5;
        NEXT;
    }
    OP(E1) {                               /* LOOPE */
        uint32_t d; FETCHB(d);
        CX--;
        if (CX && lz_zf(c)) { JUMP(ip + (uint32_t)(int32_t)(int8_t)d); budget -= 18; }
        else budget -= 6;
        NEXT;
    }
    OP(E2) {                               /* LOOP */
        uint32_t d; FETCHB(d);
        CX--;
        if (CX) { JUMP(ip + (uint32_t)(int32_t)(int8_t)d); budget -= 17; }
        else budget -= 5;
        NEXT;
    }
    OP(E3) {                               /* JCXZ */
        uint32_t d; FETCHB(d);
        if (!CX) { JUMP(ip + (uint32_t)(int32_t)(int8_t)d); budget -= 18; }
        else budget -= 6;
        NEXT;
    }

    /* ---- I/O: word = two byte accesses, low port first ---- */
    OP(E4) { uint32_t p; FETCHB(p); IOSYNC(); AL = bus_io_in8(bus->ctx, (uint16_t)p); budget -= 10; NEXT; }
    OP(E5) {
        uint32_t p; FETCHB(p); IOSYNC();
        AL = bus_io_in8(bus->ctx, (uint16_t)p);
        AH = bus_io_in8(bus->ctx, (uint16_t)(p + 1));
        budget -= 14;
        NEXT;
    }
    OP(E6) { uint32_t p; FETCHB(p); IOSYNC(); bus_io_out8(bus->ctx, (uint16_t)p, AL); FLUSH(); budget -= 10; NEXT; }
    OP(E7) {
        uint32_t p; FETCHB(p); IOSYNC();
        bus_io_out8(bus->ctx, (uint16_t)p, AL);
        bus_io_out8(bus->ctx, (uint16_t)(p + 1), AH);
        FLUSH(); budget -= 14;
        NEXT;
    }
    OP(EC) { IOSYNC(); AL = bus_io_in8(bus->ctx, DX); budget -= 8; NEXT; }
    OP(ED) {
        uint16_t p = DX; IOSYNC();
        AL = bus_io_in8(bus->ctx, p);
        AH = bus_io_in8(bus->ctx, (uint16_t)(p + 1));
        budget -= 12;
        NEXT;
    }
    OP(EE) { IOSYNC(); bus_io_out8(bus->ctx, DX, AL); FLUSH(); budget -= 8; NEXT; }
    OP(EF) {
        uint16_t p = DX; IOSYNC();
        bus_io_out8(bus->ctx, p, AL);
        bus_io_out8(bus->ctx, (uint16_t)(p + 1), AH);
        FLUSH(); budget -= 12;
        NEXT;
    }

    /* ---- CALL / JMP ---- */
    OP(E8) {
        uint32_t d; FETCHW(d);
        PUSH(ip & 0xFFFFu);
        JUMP(ip + d);
        budget -= 23;
        NEXT;
    }
    OP(E9) { uint32_t d; FETCHW(d); JUMP(ip + d); budget -= 15; NEXT; }
    OP(EA) {
        uint32_t off, seg;
        FETCHW(off); FETCHW(seg);
        cpu_set_sreg(c, S_CS, (uint16_t)seg); ip = off; FLUSH();
        budget -= 15;
        NEXT;
    }
    OP(EB) { uint32_t d; FETCHB(d); JUMP(ip + (uint32_t)(int32_t)(int8_t)d); budget -= 15; NEXT; }

    /* ---- HLT and flag ops ---- */
    OP(F4) { c->halted = 1; budget -= 2; pfx = 0; goto boundary; }
    OP(F5) { c->flags = (uint16_t)(flags_sync(c) ^ F_CF); budget -= 2; NEXT; }
    OP(F8) { c->flags = (uint16_t)(flags_sync(c) & ~F_CF); budget -= 2; NEXT; }
    OP(F9) { c->flags = (uint16_t)(flags_sync(c) | F_CF); budget -= 2; NEXT; }
    OP(FA) { c->flags &= (uint16_t)~F_IF; budget -= 2; NEXT; }
    OP(FB) { c->flags |= F_IF; c->int_shadow |= ST_SHADOW; FORCE_BOUNDARY(); budget -= 2; NEXT; }
    OP(FC) { c->flags &= (uint16_t)~F_DF; budget -= 2; NEXT; }
    OP(FD) { c->flags |= F_DF; budget -= 2; NEXT; }

    /* ---- group 3 ---- */
    OP(F6) {
        uint32_t v, r;
        DECODE_MODRM();
        RM8_RD(v);
        switch (REGF) {
        case 0: case 1: {                  /* TEST (/1 = alias) */
            uint32_t b; FETCHB(b);
            alu(c, 4, v, b, 0);
            budget -= ISREG ? 5 : 11;
            break; }
        case 2: RM8_WR(~v); budget -= ISREG ? 3 : 16; break;
        case 3:
            r = 0u - v; SET_LZ(LZ_SUB, r, 0, v); RM8_WR(r);
            budget -= ISREG ? 3 : 16;
            break;
        case 4: {
            uint32_t f = flags_sync(c) & ~(uint32_t)(F_CF | F_OF);
            r = (uint32_t)AL * v; AX = (uint16_t)r;
            if (r & 0xFF00) f |= F_CF | F_OF;
            c->flags = (uint16_t)f;
            budget -= ISREG ? 74 : 80;
            break; }
        case 5: {
            uint32_t f = flags_sync(c) & ~(uint32_t)(F_CF | F_OF);
            int32_t s = (int32_t)(int8_t)AL * (int32_t)(int8_t)v;
            AX = (uint16_t)s;
            if (s != (int8_t)s) f |= F_CF | F_OF;
            c->flags = (uint16_t)f;
            budget -= ISREG ? 89 : 95;
            break; }
        case 6: {
            uint32_t a = AX, q;
            budget -= ISREG ? 85 : 91;
            if (v == 0 || (q = a / v) > 0xFF) { DO_INT(0, ip); break; }
            AL = (uint8_t)q; AH = (uint8_t)(a % v);
            break; }
        default: {
            int32_t a = (int16_t)AX, d = (int8_t)v, q;
            budget -= ISREG ? 106 : 112;
            if (d == 0) { DO_INT(0, ip); break; }
            q = a / d;
            if (q > 127 || q < -127) { DO_INT(0, ip); break; }   /* 8088: -128 faults */
            AL = (uint8_t)q; AH = (uint8_t)(a % d);
            break; }
        }
        NEXT;
    }
    OP(F7) {
        uint32_t v, r;
        DECODE_MODRM();
        RM16_RD(v);
        switch (REGF) {
        case 0: case 1: {
            uint32_t b; FETCHW(b);
            alu(c, 4, v, b, LZ_W);
            budget -= ISREG ? 5 : 15;
            break; }
        case 2: RM16_WR(~v & 0xFFFFu); budget -= ISREG ? 3 : 24; break;
        case 3:
            r = 0u - v; SET_LZ(LZ_SUB | LZ_W, r, 0, v); RM16_WR(r & 0xFFFFu);
            budget -= ISREG ? 3 : 24;
            break;
        case 4: {
            uint32_t f = flags_sync(c) & ~(uint32_t)(F_CF | F_OF);
            r = (uint32_t)AX * v; AX = (uint16_t)r; DX = (uint16_t)(r >> 16);
            if (r >> 16) f |= F_CF | F_OF;
            c->flags = (uint16_t)f;
            budget -= ISREG ? 124 : 134;
            break; }
        case 5: {
            uint32_t f = flags_sync(c) & ~(uint32_t)(F_CF | F_OF);
            int32_t s = (int32_t)(int16_t)AX * (int32_t)(int16_t)v;
            AX = (uint16_t)s; DX = (uint16_t)((uint32_t)s >> 16);
            if (s != (int16_t)s) f |= F_CF | F_OF;
            c->flags = (uint16_t)f;
            budget -= ISREG ? 141 : 151;
            break; }
        case 6: {
            uint32_t a = ((uint32_t)DX << 16) | AX, q;
            budget -= ISREG ? 153 : 163;
            if (v == 0 || (q = a / v) > 0xFFFF) { DO_INT(0, ip); break; }
            AX = (uint16_t)q; DX = (uint16_t)(a % v);
            break; }
        default: {
            int64_t a = (int32_t)(((uint32_t)DX << 16) | AX), d = (int16_t)v, q;
            budget -= ISREG ? 174 : 184;
            if (d == 0) { DO_INT(0, ip); break; }
            q = a / d;
            if (q > 32767 || q < -32767) { DO_INT(0, ip); break; }   /* 8088: -32768 faults */
            AX = (uint16_t)q; DX = (uint16_t)(a % d);
            break; }
        }
        NEXT;
    }

    /* ---- group 4/5 ---- */
    OP(FE) {
        uint32_t a, r;
        DECODE_MODRM();
        if (REGF < 2) {                    /* INC/DEC r/m8 */
            RM8_RD(a);
            r = REGF ? a - 1 : a + 1;
            cf_sync(c);
            SET_LZ(REGF ? LZ_DEC : LZ_INC, r, a, 1);
            RM8_WR(r);
            budget -= ISREG ? 3 : 15;
            NEXT;
        }
        /* FE /2-/7: the FF forms with a byte operand; the high byte of
         * the 16-bit value reads as FFh (best guess). */
        if (REGF != 3 && REGF != 5) { RM8_RD(a); gv = a | 0xFF00u; }
        goto grp5;
    }
    OP(FF) {
        uint32_t a, r;
        DECODE_MODRM();
        if (REGF < 2) {                    /* INC/DEC r/m16 */
            RM16_RD(a);
            r = REGF ? a - 1 : a + 1;
            cf_sync(c);
            SET_LZ((REGF ? LZ_DEC : LZ_INC) | LZ_W, r, a, 1);
            RM16_WR(r & 0xFFFFu);
            budget -= ISREG ? 3 : 23;
            NEXT;
        }
        if (REGF != 3 && REGF != 5) {
            RM16_RD(gv);
            if (modrm == 0xF4 && REGF >= 6) gv = (uint16_t)(SP - 2);   /* PUSH SP */
        }
    }
grp5:
    switch (REGF) {
    case 2:                                /* CALL near r/m */
        PUSH(ip & 0xFFFFu); JUMP(gv);
        budget -= ISREG ? 20 : 29;
        break;
    case 3: case 5: {                      /* CALL/JMP far m (reg form: last EA) */
        uint32_t off = mrd16(bus, ea_base, ea_off);
        uint32_t seg = mrd16(bus, ea_base, (ea_off + 2) & 0xFFFFu);
        if (REGF == 3) { PUSH(c->sreg[S_CS]); PUSH(ip & 0xFFFFu); budget -= 53; }
        else budget -= 32;
        cpu_set_sreg(c, S_CS, (uint16_t)seg); ip = off; FLUSH();
        break; }
    case 4:                                /* JMP near r/m */
        JUMP(gv);
        budget -= ISREG ? 11 : 22;
        break;
    default:                               /* /6 PUSH, /7 alias */
        PUSH(gv & 0xFFFFu);
        budget -= ISREG ? 15 : 24;
        break;
    }
    NEXT;

#ifndef CPU_CGOTO
    }   /* switch */
#endif

    /* A REP stopped between iterations. The emulator restarts the whole
     * instruction, with all its prefixes, at the first prefix (ip0): a
     * slice end is invisible to a real CPU. When an interrupt is taken
     * here instead, the return address is the LAST prefix (ip0 +
     * rep_skip), as on a real 8086/8088: only that prefix survives
     * (docs/resolved.md R7, item 2), so ES: REP MOVSB resumes as REP MOVSB
     * (DS source) and REP ES: MOVSB as ES: MOVSB (one more element).
     * rep_skip survives a slice end, so an IRQ that arrives between slices
     * gets the same return address. CPU_REP_KEEP_ALL_PREFIXES gives the
     * 286-style resume at the first prefix.
     * The instruction is not finished, so a pending single-step trap is
     * dropped; boundary sets it again before the REP restarts (TF still 1)
     * and it fires once, after the last iteration. */
rep_break:
    c->int_shadow &= (uint8_t)~ST_TRAP;
#ifndef CPU_REP_KEEP_ALL_PREFIXES
    c->rep_skip = (uint8_t)((iplast - ip0) & 0xFFu);
#endif
    JUMP(ip0);
    /* fall through */

boundary:
    pfx = 0;
    budget += bsave; bsave = 0;
    {
        uint8_t st = c->int_shadow;
        if (st & ST_TRAP) {
            c->int_shadow = (uint8_t)(st & ~ST_TRAP);
            c->halted = 0;
            DO_INT(1, ip);
        }
        if (!(st & ST_SHADOW)) {
            uint8_t in = c->intr;
            if (in & CPU_INTR_NMI) {
                c->intr = (uint8_t)(c->intr & ~CPU_INTR_NMI);
                c->halted = 0;
                ip = (ip + c->rep_skip) & 0xFFFFu; c->rep_skip = 0;
                DO_INT(2, ip);
            } else if ((in & CPU_INTR_IRQ) && (c->flags & F_IF)) {
                uint8_t v;
                c->halted = 0;
                v = bus_irq_ack(bus->ctx);
                ip = (ip + c->rep_skip) & 0xFFFFu; c->rep_skip = 0;
                DO_INT(v, ip);
                budget -= CYC_INTA;
            }
        }
    }
    if (c->intr & CPU_INTR_STOP) goto out;
    if (c->halted) { if (budget > 0) budget = 0; goto out; }
    if (budget <= 0) goto out;
    /* Clear the shadow only when the next instruction really starts: a
     * slice that ends right after MOV SS/POP SS/STI keeps it, so the next
     * cpu_run() does not take an interrupt before that instruction
     * (found by tests/diff_cpu.c hand case "MOV SS shadow"). */
    c->int_shadow &= (uint8_t)~ST_SHADOW;
    c->rep_skip = 0;                       /* the REP restarts in full */
    imask = CPU_INTR_NMI | CPU_INTR_STOP | ((c->flags & F_IF) ? CPU_INTR_IRQ : 0);
    if (c->flags & F_TF) { c->int_shadow |= ST_TRAP; FORCE_BOUNDARY(); }
    goto fetch;

out:
    c->ip = (uint16_t)ip;
    {
        int32_t used = cycles - budget;
        c->clock = clk0 + (uint64_t)(int64_t)used;
        return used;
    }
}

#undef IOSYNC

/* ---------------------------------------------------------------- disasm */

typedef struct { Bus *b; uint32_t base; uint16_t off; int n; const char *seg; } Dis;

static const char *const d_r16[8] = { "AX", "CX", "DX", "BX", "SP", "BP", "SI", "DI" };
static const char *const d_r8[8] = { "AL", "CL", "DL", "BL", "AH", "CH", "DH", "BH" };
static const char *const d_sr[4] = { "ES", "CS", "SS", "DS" };
static const char *const d_sp[4] = { "ES:", "CS:", "SS:", "DS:" };
static const char *const d_alu[8] = { "ADD", "OR", "ADC", "SBB", "AND", "SUB", "XOR", "CMP" };
static const char *const d_sh[8] = { "ROL", "ROR", "RCL", "RCR", "SHL", "SHR", "SETMO", "SAR" };
static const char *const d_jcc[16] = { "JO", "JNO", "JB", "JAE", "JZ", "JNZ", "JBE", "JA",
                                       "JS", "JNS", "JP", "JNP", "JL", "JGE", "JLE", "JG" };
static const char *const d_g3[8] = { "TEST", "TEST", "NOT", "NEG", "MUL", "IMUL", "DIV", "IDIV" };
static const char *const d_g5[8] = { "INC", "DEC", "CALL", "CALL FAR", "JMP", "JMP FAR", "PUSH", "PUSH" };
static const char *const d_str[16] = { "MOVSB", "MOVSW", "CMPSB", "CMPSW", "", "", "STOSB", "STOSW",
                                       "LODSB", "LODSW", "SCASB", "SCASW", "", "", "", "" };

static uint32_t d_b(Dis *d)
{
    return bus_rd8(d->b, (d->base + (uint16_t)(d->off + d->n++)) & ADDR_MASK);
}
static uint32_t d_w(Dis *d) { uint32_t l = d_b(d); return l | (d_b(d) << 8); }

/* r/m operand; sz: 0 none, 1 BYTE, 2 WORD (size hint for memory forms) */
static void d_rm(Dis *d, uint32_t modrm, int w, int sz, char *o, size_t n)
{
    static const char *const base[8] = { "BX+SI", "BX+DI", "BP+SI", "BP+DI", "SI", "DI", "BP", "BX" };
    const char *hint = sz == 1 ? "BYTE " : sz == 2 ? "WORD " : "";
    const char *seg = d->seg ? d->seg : "";
    uint32_t mod = modrm >> 6, rm = modrm & 7;
    if (mod == 3) { snprintf(o, n, "%s", w ? d_r16[rm] : d_r8[rm]); return; }
    if (mod == 0 && rm == 6) { snprintf(o, n, "%s%s[%04X]", hint, seg, (unsigned)d_w(d)); return; }
    if (mod == 0) { snprintf(o, n, "%s%s[%s]", hint, seg, base[rm]); return; }
    if (mod == 1) {
        int v = (int8_t)d_b(d);
        snprintf(o, n, "%s%s[%s%c%02X]", hint, seg, base[rm], v < 0 ? '-' : '+', (unsigned)(v < 0 ? -v : v));
        return;
    }
    snprintf(o, n, "%s%s[%s+%04X]", hint, seg, base[rm], (unsigned)d_w(d));
}

int cpu_disasm(Bus *b, uint16_t seg, uint16_t off, char *buf, size_t n)
{
    Dis d = { b, (uint32_t)seg << 4, off, 0, NULL };
    char pre[24] = "", ops[64] = "", t[48];
    uint32_t op, m;
    for (;;) {
        op = d_b(&d);
        if (d.n > 6) break;                /* cap long prefix chains */
        if ((op & 0xE7) == 0x26) { d.seg = d_sp[(op >> 3) & 3]; continue; }
        if (op == 0xF0 || op == 0xF1) { strcat(pre, "LOCK "); continue; }
        if (op == 0xF2) { strcat(pre, "REPNE "); continue; }
        if (op == 0xF3) { strcat(pre, "REP "); continue; }
        break;
    }
#define O(...) snprintf(ops, sizeof ops, __VA_ARGS__)
    if (op < 0x40 && (op & 7) < 6) {
        const char *mn = d_alu[op >> 3];
        switch (op & 7) {
        case 0: case 1: m = d_b(&d); d_rm(&d, m, op & 1, 0, t, sizeof t);
            O("%s %s,%s", mn, t, (op & 1) ? d_r16[(m >> 3) & 7] : d_r8[(m >> 3) & 7]); break;
        case 2: case 3: m = d_b(&d); d_rm(&d, m, op & 1, 0, t, sizeof t);
            O("%s %s,%s", mn, (op & 1) ? d_r16[(m >> 3) & 7] : d_r8[(m >> 3) & 7], t); break;
        case 4: O("%s AL,%02X", mn, (unsigned)d_b(&d)); break;
        default: O("%s AX,%04X", mn, (unsigned)d_w(&d)); break;
        }
    } else if (op < 0x40) {
        static const char *const misc[8] = { "", "", "", "", "DAA", "DAS", "AAA", "AAS" };
        if ((op & 7) == 6) O("PUSH %s", d_sr[(op >> 3) & 3]);
        else if ((op & 0xE7) == 0x07) O("POP %s", d_sr[(op >> 3) & 3]);
        else O("%s", misc[op >> 3]);
    } else if (op < 0x60) {
        static const char *const mn[4] = { "INC", "DEC", "PUSH", "POP" };
        O("%s %s", mn[(op >> 3) & 3], d_r16[op & 7]);
    } else if (op < 0x80) {
        int v = (int8_t)d_b(&d);
        O("%s %04X", d_jcc[op & 15], (unsigned)(uint16_t)(off + d.n + v));
    } else switch (op) {
    case 0x80: case 0x81: case 0x82: case 0x83:
        m = d_b(&d); d_rm(&d, m, op & 1, (op & 1) ? 2 : 1, t, sizeof t);
        if (op == 0x81) O("%s %s,%04X", d_alu[(m >> 3) & 7], t, (unsigned)d_w(&d));
        else if (op == 0x83) O("%s %s,%04X", d_alu[(m >> 3) & 7], t, (unsigned)(uint16_t)(int8_t)d_b(&d));
        else O("%s %s,%02X", d_alu[(m >> 3) & 7], t, (unsigned)d_b(&d));
        break;
    case 0x84: case 0x85: case 0x86: case 0x87: case 0x88: case 0x89:
        m = d_b(&d); d_rm(&d, m, op & 1, 0, t, sizeof t);
        O("%s %s,%s", op < 0x86 ? "TEST" : op < 0x88 ? "XCHG" : "MOV", t,
          (op & 1) ? d_r16[(m >> 3) & 7] : d_r8[(m >> 3) & 7]);
        break;
    case 0x8A: case 0x8B:
        m = d_b(&d); d_rm(&d, m, op & 1, 0, t, sizeof t);
        O("MOV %s,%s", (op & 1) ? d_r16[(m >> 3) & 7] : d_r8[(m >> 3) & 7], t);
        break;
    case 0x8C: m = d_b(&d); d_rm(&d, m, 1, 0, t, sizeof t); O("MOV %s,%s", t, d_sr[(m >> 3) & 3]); break;
    case 0x8D: m = d_b(&d); d.seg = NULL; d_rm(&d, m, 1, 0, t, sizeof t); O("LEA %s,%s", d_r16[(m >> 3) & 7], t); break;
    case 0x8E: m = d_b(&d); d_rm(&d, m, 1, 0, t, sizeof t); O("MOV %s,%s", d_sr[(m >> 3) & 3], t); break;
    case 0x8F: m = d_b(&d); d_rm(&d, m, 1, 2, t, sizeof t); O("POP %s", t); break;
    case 0x90: O("NOP"); break;
    case 0x98: O("CBW"); break;
    case 0x99: O("CWD"); break;
    case 0x9A: { uint32_t o = d_w(&d); O("CALL %04X:%04X", (unsigned)d_w(&d), (unsigned)o); break; }
    case 0x9B: O("WAIT"); break;
    case 0x9C: O("PUSHF"); break;
    case 0x9D: O("POPF"); break;
    case 0x9E: O("SAHF"); break;
    case 0x9F: O("LAHF"); break;
    case 0xA0: O("MOV AL,%s[%04X]", d.seg ? d.seg : "", (unsigned)d_w(&d)); break;
    case 0xA1: O("MOV AX,%s[%04X]", d.seg ? d.seg : "", (unsigned)d_w(&d)); break;
    case 0xA2: O("MOV %s[%04X],AL", d.seg ? d.seg : "", (unsigned)d_w(&d)); break;
    case 0xA3: O("MOV %s[%04X],AX", d.seg ? d.seg : "", (unsigned)d_w(&d)); break;
    case 0xA8: O("TEST AL,%02X", (unsigned)d_b(&d)); break;
    case 0xA9: O("TEST AX,%04X", (unsigned)d_w(&d)); break;
    case 0xC0: case 0xC2: O("RET %04X", (unsigned)d_w(&d)); break;
    case 0xC1: case 0xC3: O("RET"); break;
    case 0xC4: case 0xC5: m = d_b(&d); d_rm(&d, m, 1, 0, t, sizeof t);
        O("%s %s,%s", op == 0xC4 ? "LES" : "LDS", d_r16[(m >> 3) & 7], t); break;
    case 0xC6: m = d_b(&d); d_rm(&d, m, 0, 1, t, sizeof t); O("MOV %s,%02X", t, (unsigned)d_b(&d)); break;
    case 0xC7: m = d_b(&d); d_rm(&d, m, 1, 2, t, sizeof t); O("MOV %s,%04X", t, (unsigned)d_w(&d)); break;
    case 0xC8: case 0xCA: O("RETF %04X", (unsigned)d_w(&d)); break;
    case 0xC9: case 0xCB: O("RETF"); break;
    case 0xCC: O("INT 3"); break;
    case 0xCD: O("INT %02X", (unsigned)d_b(&d)); break;
    case 0xCE: O("INTO"); break;
    case 0xCF: O("IRET"); break;
    case 0xD0: case 0xD1: case 0xD2: case 0xD3:
        m = d_b(&d); d_rm(&d, m, op & 1, (op & 1) ? 2 : 1, t, sizeof t);
        O("%s %s,%s", d_sh[(m >> 3) & 7], t, (op & 2) ? "CL" : "1"); break;
    case 0xD4: O("AAM %02X", (unsigned)d_b(&d)); break;
    case 0xD5: O("AAD %02X", (unsigned)d_b(&d)); break;
    case 0xD6: O("SALC"); break;
    case 0xD7: O("XLAT"); break;
    case 0xE0: case 0xE1: case 0xE2: case 0xE3: {
        static const char *const mn[4] = { "LOOPNE", "LOOPE", "LOOP", "JCXZ" };
        int v = (int8_t)d_b(&d);
        O("%s %04X", mn[op & 3], (unsigned)(uint16_t)(off + d.n + v)); break; }
    case 0xE4: O("IN AL,%02X", (unsigned)d_b(&d)); break;
    case 0xE5: O("IN AX,%02X", (unsigned)d_b(&d)); break;
    case 0xE6: O("OUT %02X,AL", (unsigned)d_b(&d)); break;
    case 0xE7: O("OUT %02X,AX", (unsigned)d_b(&d)); break;
    case 0xE8: { uint32_t v = d_w(&d); O("CALL %04X", (unsigned)(uint16_t)(off + d.n + v)); break; }
    case 0xE9: { uint32_t v = d_w(&d); O("JMP %04X", (unsigned)(uint16_t)(off + d.n + v)); break; }
    case 0xEA: { uint32_t o = d_w(&d); O("JMP %04X:%04X", (unsigned)d_w(&d), (unsigned)o); break; }
    case 0xEB: { int v = (int8_t)d_b(&d); O("JMP SHORT %04X", (unsigned)(uint16_t)(off + d.n + v)); break; }
    case 0xEC: O("IN AL,DX"); break;
    case 0xED: O("IN AX,DX"); break;
    case 0xEE: O("OUT DX,AL"); break;
    case 0xEF: O("OUT DX,AX"); break;
    case 0xF4: O("HLT"); break;
    case 0xF5: O("CMC"); break;
    case 0xF8: O("CLC"); break;
    case 0xF9: O("STC"); break;
    case 0xFA: O("CLI"); break;
    case 0xFB: O("STI"); break;
    case 0xFC: O("CLD"); break;
    case 0xFD: O("STD"); break;
    case 0xF6: case 0xF7:
        m = d_b(&d); d_rm(&d, m, op & 1, (op & 1) ? 2 : 1, t, sizeof t);
        if (((m >> 3) & 7) < 2) {
            if (op & 1) O("TEST %s,%04X", t, (unsigned)d_w(&d));
            else O("TEST %s,%02X", t, (unsigned)d_b(&d));
        } else O("%s %s", d_g3[(m >> 3) & 7], t);
        break;
    case 0xFE: case 0xFF:
        m = d_b(&d); d_rm(&d, m, op & 1, (op & 1) ? 2 : 1, t, sizeof t);
        O("%s %s", d_g5[(m >> 3) & 7], t);
        break;
    default:
        if (op >= 0x91 && op <= 0x97) O("XCHG AX,%s", d_r16[op & 7]);
        else if (op >= 0xA4 && op <= 0xAF) O("%s%s", d_str[op - 0xA4], d.seg ? " (seg)" : "");
        else if (op >= 0xB0 && op <= 0xB7) O("MOV %s,%02X", d_r8[op & 7], (unsigned)d_b(&d));
        else if (op >= 0xB8 && op <= 0xBF) O("MOV %s,%04X", d_r16[op & 7], (unsigned)d_w(&d));
        else if (op >= 0xD8 && op <= 0xDF) { m = d_b(&d); d_rm(&d, m, 1, 0, t, sizeof t); O("ESC %s", t); }
        else O("DB %02X", (unsigned)op);
        break;
    }
#undef O
    snprintf(buf, n, "%s%s", pre, ops);
    return d.n;
}
