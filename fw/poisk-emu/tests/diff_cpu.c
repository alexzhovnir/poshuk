/* Poisk-1 emulator: differential tester for core/cpu8088.c.
 *
 * Reference: the i386 core of tiny386 (fw/third_party/tiny386/i386.c),
 * run in real mode with 16-bit code. This file is compiled twice
 * (tests/diff.mk):
 *   -DDIFF_REF_TU : includes i386.c and exports a tiny ref_* API;
 *   default       : the tester, which links cpu8088.o and the ref object.
 *
 * Method: random 8086 instructions (random prefixes, modrm, displacements,
 * immediates) on random register/flag state, in sequences of up to 8 with
 * state carried over. All memory accesses stay in a 128 KB window
 * (segments 0040h..1000h); after every instruction both cores are compared
 * on registers, segment registers, IP, DEFINED flags, the whole window and
 * the I/O log. Known 8086-vs-386 differences are excluded explicitly (see
 * gen() and compare()); hand-written 8086 cases cover the excluded forms.
 *
 * Usage: build/diff-cpu [steps [seed]]   build/diff-cpu --bench
 */
#include <stdint.h>

typedef struct { uint16_t r[8], s[4], ip, flags; } XState;

#ifdef DIFF_REF_TU
/* ================================================================ ref TU */
#include "../../third_party/tiny386/i386.c"

uint8_t diff_ref_in(int port);
void diff_ref_out(int port, uint8_t v);

static u8 r_in8(void *o, int p) { (void)o; return diff_ref_in(p & 0xFFFF); }
static void r_out8(void *o, int p, u8 v) { (void)o; diff_ref_out(p & 0xFFFF, v); }
/* the 8088 bus does a word port access as two byte accesses, low first */
static u16 r_in16(void *o, int p) { u8 l = r_in8(o, p); return (u16)(l | (r_in8(o, p + 1) << 8)); }
static void r_out16(void *o, int p, u16 v) { r_out8(o, p, (u8)v); r_out8(o, p + 1, (u8)(v >> 8)); }
static int r_irq(void *o) { (void)o; return 8; }

void *ref_new(uint8_t *mem, long size)
{
    CPU_CB *cb;
    CPUI386 *cpu = cpui386_new(3, (char *)mem, size, &cb);
    cb->io_read8 = r_in8; cb->io_write8 = r_out8;
    cb->io_read16 = r_in16; cb->io_write16 = r_out16;
    cb->pic_read_irq = r_irq;
    return cpu;
}

void ref_put(void *v, const XState *s)
{
    CPUI386 *cpu = v;
    for (int i = 0; i < 8; i++) REGi(i) = s->r[i];
    for (int i = 0; i < 6; i++) {
        uword sel = i < 4 ? s->s[i] : 0;
        cpu->seg[i].sel = sel; cpu->seg[i].base = sel << 4;
        cpu->seg[i].limit = 0xffff; cpu->seg[i].flags = 0;
    }
    cpu->ip = cpu->next_ip = s->ip;
    cpu->flags = (s->flags & 0x0FD5u) | 2;
    cpu->cc.mask = 0;
    cpu->halt = false; cpu->intr = false;
    cpu->code16 = true; cpu->sp_mask = 0xffff; cpu->cpl = 0; cpu->cr0 = 0;
}

/* returns nonzero if some register has junk in its upper 16 bits */
int ref_get(void *v, XState *s)
{
    CPUI386 *cpu = v;
    int bad = 0;
    for (int i = 0; i < 8; i++) { s->r[i] = (uint16_t)REGi(i); bad |= (REGi(i) >> 16) != 0; }
    for (int i = 0; i < 4; i++) s->s[i] = (uint16_t)cpu->seg[i].sel;
    s->ip = (uint16_t)cpu->next_ip;
    bad |= (cpu->next_ip >> 16) != 0;
    s->flags = (uint16_t)cpu_getflags(cpu);
    return bad;
}

void ref_step(void *v) { cpui386_step((CPUI386 *)v, 1); }

#else
/* ================================================================ tester */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "cpu8088.h"

void *ref_new(uint8_t *mem, long size);
void ref_put(void *v, const XState *s);
int ref_get(void *v, XState *s);
void ref_step(void *v);

#define WIN_END 0x20000u          /* compared memory window [0, WIN_END) */
#define SEG_LO 0x0040u            /* data/code segments live in SEG_LO..SEG_HI */
#define SEG_HI 0x1000u
#define VEC_SEG 0xF000u           /* vector n -> F000+n:0000 (outside the window) */
#define F_DEF 0x0FD5u
#define F_AR (F_CF | F_PF | F_AF | F_ZF | F_SF | F_OF)

static uint8_t memA[0x100000];          /* ours */
static uint8_t memB[0x110000];          /* ref (386 does not wrap at 1 MB) */
static Bus bus;
static Cpu cpu;
static void *ref;

/* ---- bus + I/O for both cores ---- */
typedef struct { uint16_t port; uint8_t v, out; } IoEv;
static IoEv logA[64], logB[64];
static int nA, nB;
static uint8_t io_salt;

static uint8_t io_val(uint16_t p) { return (uint8_t)(((p * 0x9E37u) >> 7) ^ (p >> 8) ^ io_salt); }

uint8_t bus_mem_rd_slow(void *ctx, uint32_t a) { (void)ctx; return memA[a & 0xFFFFF]; }
void bus_mem_wr_slow(void *ctx, uint32_t a, uint8_t v) { (void)ctx; memA[a & 0xFFFFF] = v; }
uint8_t bus_io_in8(void *ctx, uint16_t p)
{
    (void)ctx;
    if (nA < 64) { logA[nA].port = p; logA[nA].v = io_val(p); logA[nA++].out = 0; }
    return io_val(p);
}
void bus_io_out8(void *ctx, uint16_t p, uint8_t v)
{
    (void)ctx;
    if (nA < 64) { logA[nA].port = p; logA[nA].v = v; logA[nA++].out = 1; }
}
uint8_t bus_irq_ack(void *ctx) { (void)ctx; return 8; }

uint8_t diff_ref_in(int p)
{
    if (nB < 64) { logB[nB].port = (uint16_t)p; logB[nB].v = io_val((uint16_t)p); logB[nB++].out = 0; }
    return io_val((uint16_t)p);
}
void diff_ref_out(int p, uint8_t v)
{
    if (nB < 64) { logB[nB].port = (uint16_t)p; logB[nB].v = v; logB[nB++].out = 1; }
}

/* ---- RNG ---- */
static uint64_t rs = 0x9E3779B97F4A7C15ull;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (uint32_t)(rs >> 32); }
static uint16_t rnd16(void)
{
    static const uint16_t sp[] = { 0, 1, 0xFFFF, 0x8000, 0x7FFF, 0x00FF, 0xFF00, 0x0080, 0x0009, 0x0099 };
    uint32_t k = rnd();
    if ((k & 7) == 0) return sp[(k >> 8) % 10];
    return (uint16_t)(k >> 12);
}

/* ---- our core state ---- */
static void a_get(XState *s)
{
    for (int i = 0; i < 8; i++) s->r[i] = cpu.r.w[i];
    for (int i = 0; i < 4; i++) s->s[i] = cpu.sreg[i];
    s->ip = cpu.ip;
    s->flags = cpu_get_flags(&cpu);
}
static void a_put(const XState *s)
{
    for (int i = 0; i < 8; i++) cpu.r.w[i] = s->r[i];
    for (int i = 0; i < 4; i++) cpu_set_sreg(&cpu, i, s->s[i]);
    cpu.ip = s->ip;
    cpu_set_flags(&cpu, s->flags);
    cpu.intr = 0; cpu.halted = 0; cpu.int_shadow = 0;
}
/* One instruction. A REP string op may stop between iterations (budget 1),
 * so call again until IP leaves the instruction. */
static void a_step(int rep)
{
    uint16_t ip0 = cpu.ip, cs0 = cpu.sreg[S_CS];
    cpu_run(&cpu, 1);
    for (int i = 0; rep && i < 400 && cpu.ip == ip0 && cpu.sreg[S_CS] == cs0; i++)
        cpu_run(&cpu, 1);
}

/* ---- instruction generator ---- */
typedef struct {
    uint8_t b[16];
    int len, op, oppos, modrm, hm, seg, rep, reg;
} Insn;

static int has_modrm(int op)
{
    if (op < 0x40) return (op & 7) < 4;
    if (op >= 0x80 && op <= 0x8F) return 1;
    if (op >= 0xC4 && op <= 0xC7) return 1;
    if (op >= 0xD0 && op <= 0xD3) return 1;
    if (op >= 0xD8 && op <= 0xDF) return 1;
    return op == 0xF6 || op == 0xF7 || op == 0xFE || op == 0xFF;
}
static int imm_size(int op, int reg)
{
    if (op < 0x40) { int l = op & 7; return l == 4 ? 1 : l == 5 ? 2 : 0; }
    if (op >= 0x70 && op <= 0x7F) return 1;
    switch (op) {
    case 0x80: case 0x82: case 0x83: case 0xA8: case 0xC6: case 0xCD:
    case 0xD4: case 0xD5: case 0xEB: return 1;
    case 0x81: case 0xA0: case 0xA1: case 0xA2: case 0xA3: case 0xA9:
    case 0xC2: case 0xCA: case 0xC7: case 0xE8: case 0xE9: return 2;
    case 0x9A: case 0xEA: return 4;
    case 0xF6: return reg < 2 ? 1 : 0;
    case 0xF7: return reg < 2 ? 2 : 0;
    }
    if (op >= 0xB0 && op <= 0xB7) return 1;
    if (op >= 0xB8 && op <= 0xBF) return 2;
    if (op >= 0xE0 && op <= 0xE7) return 1;
    return 0;
}
static int is_string(int op) { return (op >= 0xA4 && op <= 0xA7) || (op >= 0xAA && op <= 0xAF); }
static int is_prefix(int op)
{
    return op == 0x26 || op == 0x2E || op == 0x36 || op == 0x3E || op == 0xF0 || op == 0xF2 || op == 0xF3;
}

/* Exclusion statistics (each counted when the generator skips a form). */
enum { X_OP, X_MODRM, X_EA, X_SHCNT, X_IDIV, X_AAA, X_DE, X_REPWRAP, X_REPSELF, X_SEGEND, X_N };
static const char *const xname[X_N] = {
    "excluded opcode (0F POP CS, 54 PUSH SP, 60-6F, C0/C1/C8/C9, D6, F1, ESC, HLT)",
    "excluded modrm form (FF F4 PUSH SP, 8C/8E reg>3, MOV CS, LEA/LDS/LES reg, C6/C7/8F reg!=0, FE/2-7, FF/7, FF/3,5 reg, D0-D3/6, F6/F7/1)",
    "word access at offset FFFC-FFFF (8086 wraps in segment, 386 does not)",
    "shift/rotate count CL>=32 (386 masks to 5 bits) -> CL&=31",
    "IDIV quotient exactly -80h/-8000h (8086 #DE, 386 not)",
    "AAA/AAS AH when AL+6 carries / AL-6 borrows (386 uses AX)",
    "divide error pushed IP (8086 next insn, 386 faulting insn): patched",
    "REP SI/DI moved off the 64K wrap (tiny386 REP fast path does not wrap)",
    "REP store over its own code moved away (budget-1 stepping re-decodes)",
    "sequence ended (segment left the window, TF set, CS changed, IP near FFFF)",
};
static long xcount[X_N];

static int excluded_op(int op)
{
    if (op == 0x0F || op == 0x54 || (op >= 0x60 && op <= 0x6F)) return 1;
    if (op == 0xC0 || op == 0xC1 || op == 0xC8 || op == 0xC9) return 1;
    if (op == 0xD6 || op == 0xF1 || op == 0xF4) return 1;
    if (op >= 0xD8 && op <= 0xDF) return 1;
    return 0;
}
static int excluded_modrm(int op, int modrm)
{
    int reg = (modrm >> 3) & 7, mod = modrm >> 6;
    if (op == 0xFF && modrm == 0xF4) return 1;      /* PUSH SP via FF /6 */
    switch (op) {
    case 0x8C: return reg > 3;
    case 0x8E: return reg > 3 || reg == 1;
    case 0x8D: case 0xC4: case 0xC5: return mod == 3;
    case 0x8F: case 0xC6: case 0xC7: return reg != 0;
    case 0xFE: return reg > 1;
    case 0xFF: return reg == 7 || ((reg == 3 || reg == 5) && mod == 3);
    case 0xD0: case 0xD1: case 0xD2: case 0xD3: return reg == 6;
    case 0xF6: case 0xF7: return reg == 1;
    }
    return 0;
}

/* register-only instruction for the slot after MOV SS / POP SS / STI */
static void gen_simple(Insn *in)
{
    static const uint8_t ops[] = { 0x00, 0x01, 0x02, 0x03, 0x08, 0x09, 0x10, 0x11, 0x18,
        0x19, 0x20, 0x21, 0x28, 0x29, 0x30, 0x31, 0x38, 0x39, 0x40, 0x43, 0x48, 0x4E,
        0x90, 0x91, 0x95, 0x98, 0x99, 0x9F, 0xB0, 0xB5, 0xB8, 0xBE, 0xF5, 0xF8, 0xF9 };
    int op = ops[rnd() % sizeof ops];
    memset(in, 0, sizeof *in);
    in->op = op; in->b[0] = (uint8_t)op; in->len = 1;
    if (has_modrm(op)) { in->hm = 1; in->modrm = 0xC0 | (rnd() & 0x3F); in->b[in->len++] = (uint8_t)in->modrm; }
    for (int i = imm_size(op, 0); i > 0; i--) in->b[in->len++] = (uint8_t)rnd();
}

static void gen(Insn *in)
{
    int op, modrm = 0;
    memset(in, 0, sizeof *in);
    in->seg = -1;
    for (;;) {
        op = rnd() & 0xFF;
        if (is_prefix(op)) continue;
        if (excluded_op(op)) { xcount[X_OP]++; continue; }
        if (has_modrm(op)) {
            modrm = rnd() & 0xFF;
            if (excluded_modrm(op, modrm)) { xcount[X_MODRM]++; continue; }
        }
        break;
    }
    /* prefixes */
    uint32_t k = rnd();
    if ((k & 3) == 0) {
        static const uint8_t so[4] = { 0x26, 0x2E, 0x36, 0x3E };
        int n = 1 + ((k >> 2) & 1 ? 1 : 0);
        for (int i = 0; i < n; i++) { int s = (k >> (4 + 2 * i)) & 3; in->b[in->len++] = so[s]; in->seg = s; }
    }
    if (((k >> 10) & 15) == 0) in->b[in->len++] = 0xF0;          /* LOCK */
    if (is_string(op) && ((k >> 14) & 1)) {
        in->rep = (k >> 15) & 1 ? 0xF3 : 0xF2;
        in->b[in->len++] = (uint8_t)in->rep;
    }
    in->oppos = in->len;
    in->op = op;
    in->b[in->len++] = (uint8_t)op;
    if (has_modrm(op)) {
        in->hm = 1; in->modrm = modrm; in->reg = (modrm >> 3) & 7;
        in->b[in->len++] = (uint8_t)modrm;
        int mod = modrm >> 6, rm = modrm & 7;
        int nd = mod == 1 ? 1 : mod == 2 ? 2 : (mod == 0 && rm == 6) ? 2 : 0;
        for (int i = 0; i < nd; i++) in->b[in->len++] = (uint8_t)rnd();
    }
    for (int i = imm_size(op, in->reg); i > 0; i--) in->b[in->len++] = (uint8_t)rnd();
}

/* EA offset and segment of the memory operand, or -1 for a register form */
static long ea_of(const Insn *in, const XState *s, int *seg)
{
    if (!in->hm || in->modrm >= 0xC0) return -1;
    const uint8_t *d = &in->b[in->oppos + 2];
    int mod = in->modrm >> 6, rm = in->modrm & 7;
    uint32_t o = 0; int sg = S_DS;
    const uint16_t *r = s->r;
    switch (rm) {
    case 0: o = r[R_BX] + r[R_SI]; break;
    case 1: o = r[R_BX] + r[R_DI]; break;
    case 2: o = r[R_BP] + r[R_SI]; sg = S_SS; break;
    case 3: o = r[R_BP] + r[R_DI]; sg = S_SS; break;
    case 4: o = r[R_SI]; break;
    case 5: o = r[R_DI]; break;
    case 6: if (mod == 0) o = d[0] | (d[1] << 8); else { o = r[R_BP]; sg = S_SS; } break;
    default: o = r[R_BX]; break;
    }
    if (mod == 1) o += (uint32_t)(int32_t)(int8_t)d[0];
    else if (mod == 2) o += d[0] | (d[1] << 8);
    if (in->seg >= 0) sg = in->seg;
    *seg = sg;
    return (long)(o & 0xFFFF);
}

/* flags that the 8086 manual leaves undefined after this instruction */
static uint16_t undef_flags(const Insn *in, const XState *s)
{
    int op = in->op, reg = in->reg;
    if (op < 0x40 && (op & 7) < 6) {
        int a = op >> 3;
        return (a == 1 || a == 4 || a == 6) ? F_AF : 0;     /* OR AND XOR */
    }
    if ((op >= 0x80 && op <= 0x83)) return (reg == 1 || reg == 4 || reg == 6) ? F_AF : 0;
    switch (op) {
    case 0x84: case 0x85: case 0xA8: case 0xA9: return F_AF;
    case 0x27: case 0x2F: return F_OF;
    case 0x37: case 0x3F: return F_OF | F_SF | F_ZF | F_PF;
    case 0xD4: case 0xD5: return F_OF | F_AF | F_CF;
    case 0xF6: case 0xF7:
        if (reg == 0) return F_AF;
        if (reg == 4 || reg == 5) return F_SF | F_ZF | F_AF | F_PF;
        if (reg >= 6) return F_AR;
        return 0;
    case 0xD0: case 0xD1: case 0xD2: case 0xD3: {
        unsigned n = (op & 2) ? (s->r[R_CX] & 0xFF) : 1;
        uint16_t u = 0;
        if (n == 0) return 0;
        if (n > 1) u |= F_OF;
        if (reg >= 4) u |= F_AF;
        return u;
    }
    }
    return 0;
}

/* IDIV whose quotient is exactly -80h / -8000h (8086 traps, 386 does not) */
static int idiv_edge(const Insn *in, const XState *s)
{
    if (!((in->op == 0xF6 || in->op == 0xF7) && in->reg == 7)) return 0;
    int32_t dv;
    int seg; long ea = ea_of(in, s, &seg);
    if (in->op == 0xF6) {
        uint8_t v = ea < 0 ? (uint8_t)(in->modrm & 4 ? s->r[in->modrm & 3] >> 8 : s->r[in->modrm & 3])
                           : memA[(((uint32_t)s->s[seg] << 4) + (uint32_t)ea) & 0xFFFFF];
        dv = (int8_t)v;
        if (!dv) return 0;
        int32_t n = (int16_t)s->r[R_AX];
        return n / dv == -128 && n % dv == n - (-128 * dv);
    } else {
        uint16_t v;
        if (ea < 0) v = s->r[in->modrm & 7];
        else { uint32_t a = ((uint32_t)s->s[seg] << 4) + (uint32_t)ea; v = (uint16_t)(memA[a & 0xFFFFF] | (memA[(a + 1) & 0xFFFFF] << 8)); }
        dv = (int16_t)v;
        if (!dv) return 0;
        int64_t n = (int32_t)((uint32_t)s->r[R_DX] << 16 | s->r[R_AX]);
        return n / dv == -32768;
    }
}

/* ---- mismatch bookkeeping ---- */
static long mism_by_key[256 * 8];
static int shown_by_key[256 * 8];
static long nsteps, nseq, nmism;

static void show_state(const char *tag, const XState *s)
{
    printf("  %s AX=%04X BX=%04X CX=%04X DX=%04X SP=%04X BP=%04X SI=%04X DI=%04X "
           "ES=%04X CS=%04X SS=%04X DS=%04X IP=%04X F=%04X\n", tag,
           s->r[R_AX], s->r[R_BX], s->r[R_CX], s->r[R_DX], s->r[R_SP], s->r[R_BP],
           s->r[R_SI], s->r[R_DI], s->s[S_ES], s->s[S_CS], s->s[S_SS], s->s[S_DS], s->ip, s->flags);
}

static void report(const Insn *in, const Insn *in2, const XState *pre, const XState *a,
                   const XState *b, uint16_t fmask, const char *why, uint32_t maddr)
{
    int key = in->op * 8 + (in->hm ? in->reg : 0);
    nmism++;
    mism_by_key[key]++;
    if (shown_by_key[key]++ >= 3) return;
    char dis[64];
    a_put(pre);   /* disasm reads code through our bus (memory unchanged) */
    cpu_disasm(&bus, pre->s[S_CS], pre->ip, dis, sizeof dis);
    printf("MISMATCH (%s) op %02X /%d: %s   bytes:", why, in->op, in->reg, dis);
    for (int i = 0; i < in->len; i++) printf(" %02X", in->b[i]);
    if (in2) { printf(" |"); for (int i = 0; i < in2->len; i++) printf(" %02X", in2->b[i]); }
    printf("  fmask=%04X\n", fmask);
    show_state("pre ", pre);
    show_state("ours", a);
    show_state("ref ", b);
    if (why[0] == 'm')
        printf("  mem %05X: ours %02X ref %02X\n", maddr, memA[maddr], memB[maddr]);
    if (why[0] == 'i') {
        printf("  io ours:"); for (int i = 0; i < nA; i++) printf(" %c%04X=%02X", logA[i].out ? 'O' : 'I', logA[i].port, logA[i].v);
        printf("\n  io ref :"); for (int i = 0; i < nB; i++) printf(" %c%04X=%02X", logB[i].out ? 'O' : 'I', logB[i].port, logB[i].v);
        printf("\n");
    }
}

static uint32_t lin(uint16_t s, uint16_t o) { return (((uint32_t)s << 4) + o) & 0xFFFFF; }

/* The code is followed by a NOP: tiny386 fuses CMP/TEST with a Jcc that
 * follows, which would run two instructions in one step. */
static void put_code(uint16_t cs, uint16_t ip, const Insn *in)
{
    for (int i = 0; i <= in->len; i++) {
        uint32_t a = lin(cs, (uint16_t)(ip + i));
        memA[a] = memB[a] = i < in->len ? in->b[i] : 0x90;
    }
}

static int seg_ok(uint16_t s) { return s >= SEG_LO && s <= SEG_HI; }

static void map_bus(int mode)
{
    bus_map_rd(&bus, 0, 0x100000, memA);
    bus_map_wr(&bus, 0, 0x100000, memA);
    if (mode == 1) { bus_map_rd(&bus, 0, 0x100000, NULL); bus_map_wr(&bus, 0, 0x100000, NULL); }
    if (mode == 2)
        for (unsigned p = 0; p < PG_COUNT; p++)
            if (rnd() & 1) { bus.rd[p] = NULL; if (rnd() & 1) bus.wr[p] = NULL; }
}

/* One instruction on both cores and compare. Returns 0 to end the sequence. */
static int step_one(XState *st)
{
    Insn in, in2;
    int shadow, tries = 0;
    for (;;) {
        gen(&in);
        int seg; long ea = ea_of(&in, st, &seg);
        if (ea >= 0xFFFC) { xcount[X_EA]++; if (++tries < 50) continue; return 0; }
        if (in.op >= 0xA0 && in.op <= 0xA3) {
            uint16_t mo = (uint16_t)(in.b[in.oppos + 1] | (in.b[in.oppos + 2] << 8));
            if (mo >= 0xFFFC) { xcount[X_EA]++; continue; }
        }
        break;
    }
    /* state fix-ups, applied to both cores */
    st->r[R_SP] &= 0xFFFE;
    if (in.rep) {
        /* tiny386's REP fast path adds count*size to the linear address
         * without the 16-bit SI/DI wrap (ref bug): keep REP away from it */
        unsigned n = rnd() & 0x3F, sz = 1 + (in.op & 1);
        st->r[R_CX] = (uint16_t)n;
        /* A REP that stores over its own code: on the 8086 the bytes are
         * already decoded, but our budget-1 stepping restarts the
         * instruction after every iteration and would decode the new
         * bytes (as a real 8086 does after an interrupt). Keep them apart. */
        int stores = in.op != 0xA6 && in.op != 0xA7 && in.op < 0xAC;
        for (int pass = 0; pass < 4; pass++) {
            int moved = 0;
            for (int i = R_SI; i <= R_DI; i++) {
                uint32_t v = st->r[i];
                int wraps = (st->flags & F_DF) ? v < n * sz : v + n * sz > 0x10000;
                if (wraps) { xcount[X_REPWRAP]++; st->r[i] = (uint16_t)((st->flags & F_DF) ? 0x8000 : 0x1000); moved = 1; }
            }
            uint32_t c0 = lin(st->s[S_CS], st->ip), d0 = lin(st->s[S_ES], st->r[R_DI]);
            uint32_t lo = (st->flags & F_DF) ? d0 - n * sz : d0, hi = (st->flags & F_DF) ? d0 + sz : d0 + n * sz;
            if (stores && hi > c0 && lo < c0 + 17) {
                xcount[X_REPSELF]++;
                st->r[R_DI] = (uint16_t)(st->r[R_DI] + 0x3000);
                moved = 1;
            }
            if (!moved) break;
        }
    }
    if (is_string(in.op) && (in.op & 1)) { st->r[R_SI] &= 0xFFFE; st->r[R_DI] &= 0xFFFE; }
    if ((in.op == 0xD2 || in.op == 0xD3) && (st->r[R_CX] & 0xE0)) {
        xcount[X_SHCNT]++;
        st->r[R_CX] = (uint16_t)(st->r[R_CX] & 0xFF1F);
    }
    shadow = in.op == 0x17 || in.op == 0xFB || (in.op == 0x8E && in.reg == 2);
    put_code(st->s[S_CS], st->ip, &in);
    if (shadow) { gen_simple(&in2); put_code(st->s[S_CS], (uint16_t)(st->ip + in.len), &in2); }

    XState pre = *st, a, b;
    int skip = idiv_edge(&in, &pre);
    uint16_t fmask = (uint16_t)(F_DEF & ~undef_flags(&in, &pre));
    if (shadow) fmask = (uint16_t)(fmask & ~undef_flags(&in2, &pre));

    a_put(&pre); ref_put(ref, &pre);
    nA = nB = 0;
    a_step(in.rep != 0);
    if (shadow) a_step(0);
    ref_step(ref);
    a_get(&a);
    int junk = ref_get(ref, &b);
    nsteps++;

    if (skip) {
        xcount[X_IDIV]++;
        memcpy(memB, memA, WIN_END);
        *st = a;
        return 0;
    }

    /* AAA/AAS: the 8086 adjusts AL and AH separately, the 386 uses AX */
    if ((in.op == 0x37 || in.op == 0x3F) && ((pre.r[R_AX] & 0x0F) > 9 || (pre.flags & F_AF))) {
        uint8_t al = (uint8_t)pre.r[R_AX];
        if ((in.op == 0x37 && al >= 0xFA) || (in.op == 0x3F && al < 6)) {
            xcount[X_AAA]++;
            b.r[R_AX] = (uint16_t)((b.r[R_AX] & 0xFF) | (a.r[R_AX] & 0xFF00));
        }
    }

    /* pushed FLAGS / IP fix-ups before the memory compare */
    int vecA = (a.s[S_CS] & 0xFF00) == VEC_SEG && a.ip == 0 ? a.s[S_CS] & 0xFF : -1;
    int vecB = (b.s[S_CS] & 0xFF00) == VEC_SEG && b.ip == 0 ? b.s[S_CS] & 0xFF : -1;
    if (vecB >= 0 && b.r[R_SP] == a.r[R_SP]) {
        uint32_t fa = lin(b.s[S_SS], (uint16_t)(b.r[R_SP] + 4));
        uint16_t keep = 0x0FD5;                       /* bits 12-15: 8086 reads 1, 386 IOPL/NT */
        if (vecB == 0) {
            keep &= (uint16_t)~F_AR;                  /* flags undefined after a faulting DIV */
            uint32_t ia = lin(b.s[S_SS], b.r[R_SP]);
            uint16_t pip = (uint16_t)(memB[ia] | (memB[ia + 1] << 8));
            if (vecA == 0 && pip == pre.ip) {
                /* 8086: return address is the next instruction (resolved.md) */
                pip = (uint16_t)(pre.ip + in.len);
                memB[ia] = (uint8_t)pip; memB[ia + 1] = (uint8_t)(pip >> 8);
                xcount[X_DE]++;
            }
            fmask = (uint16_t)(fmask & ~F_AR);
        }
        uint16_t fb = (uint16_t)(memB[fa] | (memB[fa + 1] << 8));
        uint16_t fA = (uint16_t)(memA[fa] | (memA[fa + 1] << 8));
        fb = (uint16_t)((fb & keep) | (fA & ~keep));
        memB[fa] = (uint8_t)fb; memB[fa + 1] = (uint8_t)(fb >> 8);
    }
    if (in.op == 0x9C) {
        uint32_t fa = lin(b.s[S_SS], b.r[R_SP]);
        memB[fa + 1] = (uint8_t)((memB[fa + 1] & 0x0F) | (memA[fa + 1] & 0xF0));
    }

    /* compare */
    const char *why = NULL;
    uint32_t maddr = 0;
    if (junk) why = "upper register bits";
    for (int i = 0; i < 8 && !why; i++) if (a.r[i] != b.r[i]) why = "register";
    for (int i = 0; i < 4 && !why; i++) if (a.s[i] != b.s[i]) why = "segment";
    if (!why && a.ip != b.ip) why = "ip";
    if (!why && ((a.flags ^ b.flags) & fmask)) why = "flags";
    if (!why && memcmp(memA, memB, WIN_END)) {
        why = "memory";
        while (memA[maddr] == memB[maddr]) maddr++;
    }
    if (!why && (nA != nB || memcmp(logA, logB, sizeof(IoEv) * (size_t)nA))) why = "io";
    if (why) {
        report(&in, shadow ? &in2 : NULL, &pre, &a, &b, fmask, why, maddr);
        memcpy(memB, memA, WIN_END);
        *st = a;
        return 0;
    }
    *st = a;    /* continue from our state: undefined flags follow ours */
    if (!seg_ok(a.s[S_ES]) || !seg_ok(a.s[S_CS]) || !seg_ok(a.s[S_SS]) || !seg_ok(a.s[S_DS]) ||
        (a.flags & F_TF) || a.s[S_CS] != pre.s[S_CS] || a.ip > 0xFFE0) {
        xcount[X_SEGEND]++;
        return 0;
    }
    return 1;
}

static void init_mem(void)
{
    for (uint32_t i = 0; i < WIN_END; i++) memA[i] = (uint8_t)rnd();
    for (int n = 0; n < 256; n++) {
        memA[n * 4] = 0; memA[n * 4 + 1] = 0;
        memA[n * 4 + 2] = (uint8_t)n; memA[n * 4 + 3] = (uint8_t)(VEC_SEG >> 8);
    }
    memcpy(memB, memA, sizeof memA);
}

static void diff_run(long steps)
{
    init_mem();
    clock_t t0 = clock();
    while (nsteps < steps) {
        XState st;
        if ((nseq & 1023) == 0) {
            /* re-randomize part of the window so memory stays varied */
            uint32_t base = 0x400 + (rnd() % (WIN_END - 0x1400));
            for (uint32_t i = 0; i < 0x1000; i++) memA[base + i] = memB[base + i] = (uint8_t)rnd();
            io_salt = (uint8_t)rnd();
        }
        map_bus((int)(rnd() % 4 == 0 ? 1 + (rnd() & 1) : 0));
        for (int i = 0; i < 8; i++) st.r[i] = rnd16();
        for (int i = 0; i < 4; i++) st.s[i] = (uint16_t)(SEG_LO + rnd() % (SEG_HI - SEG_LO + 1));
        st.ip = (uint16_t)(rnd() % 0xFFE0);
        st.flags = (uint16_t)(rnd() & (F_AR | F_DF | F_IF));
        nseq++;
        for (int k = 0; k < 8 && step_one(&st); k++) {}
    }
    double dt = (double)(clock() - t0) / CLOCKS_PER_SEC;
    printf("diff: %ld instructions in %ld sequences, %.1f s, %ld mismatches\n", nsteps, nseq, dt, nmism);
    if (nmism) {
        printf("mismatches by opcode /reg:\n");
        for (int k = 0; k < 256 * 8; k++)
            if (mism_by_key[k]) printf("  %02X /%d: %ld\n", k / 8, k % 8, mism_by_key[k]);
    }
    printf("exclusions (count):\n");
    for (int i = 0; i < X_N; i++) printf("  %8ld  %s\n", xcount[i], xname[i]);
}

/* ================================================================ hand cases
 * SingleStepTests-style: initial state + bytes -> expected state, for the
 * 8086 behaviours the 386 reference cannot check. Expected values follow
 * the Intel 8086 Family User's Manual (and resolved.md where it decides). */
static int hpass, hfail;

static void h_env(const char *code, uint16_t ip)
{
    XState s;
    memset(memA, 0, 0x30000);
    map_bus(0);
    memset(&s, 0, sizeof s);
    s.s[S_CS] = 0x0100; s.s[S_DS] = 0x0200; s.s[S_ES] = 0x0300; s.s[S_SS] = 0x0400;
    s.r[R_SP] = 0x1000; s.ip = ip; s.flags = 0;
    a_put(&s);
    for (int i = 0; code[i] && code[i + 1]; i += 2) {
        unsigned v; while (code[i] == ' ') i++;
        sscanf(code + i, "%2x", &v);
        memA[lin(0x0100, ip++)] = (uint8_t)v;
    }
    for (int n = 0; n < 4; n++) { memA[n * 4] = 0; memA[n * 4 + 1] = 0; memA[n * 4 + 2] = (uint8_t)n; memA[n * 4 + 3] = 0xF0; }
}
static void h_eq(const char *name, long got, long want)
{
    if (got == want) hpass++;
    else { hfail++; printf("HAND FAIL %s: got %lX want %lX\n", name, got, want); }
}
static uint16_t h_w(uint32_t a) { return (uint16_t)(memA[a] | (memA[a + 1] << 8)); }

static void hand_cases(void)
{
    /* PUSH SP: the 8086 pushes the decremented SP */
    h_env("54", 0); a_step(0);
    h_eq("PUSH SP value", h_w(lin(0x400, 0x0FFE)), 0x0FFE);
    /* SHL AX,CL with CL=33: no count masking, 33 shifts -> 0, CF=0 */
    h_env("D3 E0", 0); cpu.r.w[R_AX] = 1; cpu.r.b[2] = 33; a_step(0);
    h_eq("SHL AX,33 result", cpu.r.w[R_AX], 0); h_eq("SHL AX,33 CF", cpu_get_flags(&cpu) & F_CF, 0);
    h_eq("SHL AX,33 ZF", cpu_get_flags(&cpu) & F_ZF, F_ZF);
    /* SHL AX,CL with CL=16, AX=1: 16th shift moves bit 0 (now bit 15) to CF */
    h_env("D3 E0", 0); cpu.r.w[R_AX] = 1; cpu.r.b[2] = 16; a_step(0);
    h_eq("SHL AX,16 CF", cpu_get_flags(&cpu) & F_CF, F_CF);
    /* SHR AL,8 with AL=80h: last bit out is bit 7 -> CF=1, AL=0 */
    h_env("D2 E8", 0); cpu.r.b[0] = 0x80; cpu.r.b[2] = 8; a_step(0);
    h_eq("SHR AL,8 AL", cpu.r.b[0], 0); h_eq("SHR AL,8 CF", cpu_get_flags(&cpu) & F_CF, F_CF);
    /* SAR AL,40 with AL=80h: fills with sign, CF = sign */
    h_env("D2 F8", 0); cpu.r.b[0] = 0x80; cpu.r.b[2] = 40; a_step(0);
    h_eq("SAR AL,40 AL", cpu.r.b[0], 0xFF); h_eq("SAR AL,40 CF", cpu_get_flags(&cpu) & F_CF, F_CF);
    /* ROL AL,8 with AL=81h: value unchanged, CF = bit 0 of result */
    h_env("D2 C0", 0); cpu.r.b[0] = 0x81; cpu.r.b[2] = 8; a_step(0);
    h_eq("ROL AL,8 AL", cpu.r.b[0], 0x81); h_eq("ROL AL,8 CF", cpu_get_flags(&cpu) & F_CF, F_CF);
    /* RCL AX,17: a 17-bit rotate by 17 is the identity */
    h_env("D3 D0", 0); cpu.r.w[R_AX] = 0x1234; cpu.r.b[2] = 17; a_step(0);
    h_eq("RCL AX,17 AX", cpu.r.w[R_AX], 0x1234); h_eq("RCL AX,17 CF", cpu_get_flags(&cpu) & F_CF, 0);
    /* POP CS (0F) */
    h_env("0F", 0); memA[lin(0x400, 0x1000)] = 0x22; memA[lin(0x400, 0x1001)] = 0x22; a_step(0);
    h_eq("POP CS CS", cpu.sreg[S_CS], 0x2222); h_eq("POP CS IP", cpu.ip, 1); h_eq("POP CS SP", cpu.r.w[R_SP], 0x1002);
    /* C0 = RET imm16 alias, C1 = RET alias */
    h_env("C0 04 00", 0); memA[lin(0x400, 0x1000)] = 0x34; memA[lin(0x400, 0x1001)] = 0x12; a_step(0);
    h_eq("C0 IP", cpu.ip, 0x1234); h_eq("C0 SP", cpu.r.w[R_SP], 0x1006);
    h_env("C1", 0); memA[lin(0x400, 0x1000)] = 0x78; memA[lin(0x400, 0x1001)] = 0x56; a_step(0);
    h_eq("C1 IP", cpu.ip, 0x5678); h_eq("C1 SP", cpu.r.w[R_SP], 0x1002);
    /* C8/C9 = RETF imm / RETF aliases */
    h_env("C9", 0);
    memA[lin(0x400, 0x1000)] = 0x10; memA[lin(0x400, 0x1002)] = 0x50; a_step(0);
    h_eq("C9 IP", cpu.ip, 0x0010); h_eq("C9 CS", cpu.sreg[S_CS], 0x0050);
    /* D6 SALC */
    h_env("D6", 0); cpu_set_flags(&cpu, F_CF); a_step(0); h_eq("SALC CF=1", cpu.r.b[0], 0xFF);
    h_env("D6", 0); cpu.r.b[0] = 0x55; a_step(0); h_eq("SALC CF=0", cpu.r.b[0], 0x00);
    /* 60-6F alias 70-7F: 60 = JO */
    h_env("60 10", 0); cpu_set_flags(&cpu, F_OF); a_step(0); h_eq("60 JO taken", cpu.ip, 0x12);
    h_env("6F 10", 0); a_step(0); h_eq("6F JG taken", cpu.ip, 0x12);
    /* IDIV giving exactly -128: the 8086 raises INT 0 */
    h_env("F6 FB", 0); cpu.r.w[R_AX] = 0xFF00; cpu.r.b[6] = 2; a_step(0);
    h_eq("IDIV -256/2 -> INT0 CS", cpu.sreg[S_CS], 0xF000);
    h_env("F7 FB", 0); cpu.r.w[R_DX] = 0xFFFF; cpu.r.w[R_AX] = 0x0000; cpu.r.w[R_BX] = 2; a_step(0);
    h_eq("IDIV -65536/2 -> INT0 CS", cpu.sreg[S_CS], 0xF000);
    /* IDIV -254/2 = -127 does not trap */
    h_env("F6 FB", 0); cpu.r.w[R_AX] = 0xFF02; cpu.r.b[6] = 2; a_step(0);
    h_eq("IDIV -254/2 AL", cpu.r.b[0], 0x81);
    /* DIV by zero: INT 0, pushed IP = next instruction, with a prefix */
    h_env("26 F6 F3", 0x20); cpu.r.b[6] = 0; a_step(0);
    h_eq("DIV0 CS", cpu.sreg[S_CS], 0xF000); h_eq("DIV0 pushed IP", h_w(lin(0x400, 0x0FFA)), 0x23);
    h_eq("DIV0 pushed CS", h_w(lin(0x400, 0x0FFC)), 0x0100);
    /* AAM 0: INT 0, return to next instruction */
    h_env("D4 00", 0); a_step(0); h_eq("AAM0 CS", cpu.sreg[S_CS], 0xF000);
    h_eq("AAM0 pushed IP", h_w(lin(0x400, 0x0FFA)), 2);
    /* AAA with AL=FAh: 8086 AL=(AL+6)&0F, AH+1 (no carry into AH) */
    h_env("37", 0); cpu.r.w[R_AX] = 0x01FA; a_step(0);
    h_eq("AAA FA AX", cpu.r.w[R_AX], 0x0200);
    h_eq("AAA FA CF|AF", cpu_get_flags(&cpu) & (F_CF | F_AF), F_CF | F_AF);
    /* AAS with AL=02h, AF=1: AL=(AL-6)&0F, AH-1 */
    h_env("3F", 0); cpu.r.w[R_AX] = 0x0502; cpu_set_flags(&cpu, F_AF); a_step(0);
    h_eq("AAS 02 AX", cpu.r.w[R_AX], 0x040C);
    /* DAA/DAS examples (Intel manual) */
    h_env("27", 0); cpu.r.b[0] = 0xAE; a_step(0);
    h_eq("DAA AE AL", cpu.r.b[0], 0x14); h_eq("DAA AE CF", cpu_get_flags(&cpu) & F_CF, F_CF);
    h_env("2F", 0); cpu.r.b[0] = 0xEE; cpu_set_flags(&cpu, F_CF | F_AF); a_step(0);
    h_eq("DAS EE AL", cpu.r.b[0], 0x88); h_eq("DAS EE CF", cpu_get_flags(&cpu) & F_CF, F_CF);
    /* D0 /6 SETMO: operand becomes FFh */
    h_env("D0 F0", 0); cpu.r.b[0] = 0x12; a_step(0); h_eq("SETMO AL", cpu.r.b[0], 0xFF);
    /* 8C /4 = MOV r/m,ES (reg field taken mod 4) */
    h_env("8C E0", 0); a_step(0); h_eq("8C/4 AX", cpu.r.w[R_AX], 0x0300);
    /* F6 /1 = TEST r/m8,imm8 */
    h_env("F6 C8 0F", 0); cpu.r.b[0] = 0xF0; a_step(0);
    h_eq("F6/1 ZF", cpu_get_flags(&cpu) & F_ZF, F_ZF); h_eq("F6/1 IP", cpu.ip, 3);
    /* word read at offset FFFF wraps to offset 0 of the same segment */
    h_env("A1 FF FF", 0); memA[lin(0x200, 0xFFFF)] = 0x34; memA[lin(0x200, 0)] = 0x12; a_step(0);
    h_eq("MOV AX,[FFFF]", cpu.r.w[R_AX], 0x1234);
    /* word write at FFFF wraps too */
    h_env("A3 FF FF", 0); cpu.r.w[R_AX] = 0xBEEF; a_step(0);
    h_eq("MOV [FFFF],AX lo", memA[lin(0x200, 0xFFFF)], 0xEF); h_eq("MOV [FFFF],AX hi", memA[lin(0x200, 0)], 0xBE);
    /* PUSHF: bits 12-15 read as 1 on the 8086 */
    h_env("9C", 0); a_step(0); h_eq("PUSHF hi nibble", h_w(lin(0x400, 0x0FFE)) & 0xF000, 0xF000);
    /* IP wraps inside CS: MOV AL,imm8 at FFFF takes the imm from CS:0000 */
    h_env("", 0); cpu.ip = 0xFFFF; memA[lin(0x100, 0xFFFF)] = 0xB0; memA[lin(0x100, 0)] = 0x5A; a_step(0);
    h_eq("IP wrap AL", cpu.r.b[0], 0x5A); h_eq("IP wrap IP", cpu.ip, 1);
    /* MOV SS shadow: an IRQ pending with IF=1 is held for one instruction */
    h_env("8E D0 90 90", 0); cpu_set_flags(&cpu, F_IF); cpu.r.w[R_AX] = 0x0400;
    cpu_run(&cpu, 1);              /* MOV SS; the slice ends in its shadow */
    h_eq("MOV SS shadow IP", cpu.ip, 2);
    cpu.intr = CPU_INTR_IRQ;       /* IRQ arrives now: held until after the NOP */
    cpu_run(&cpu, 1);
    h_eq("MOV SS shadow then IRQ", h_w(lin(0x400, 0x0FFA)), 3);
    cpu.intr = 0;
    /* 8086/8088: a load of ANY segment register sets the same shadow (SS-only
     * is 286+; the 386 reference cannot check this, so these are hand cases) */
    h_env("8E D8 90 90", 0); cpu_set_flags(&cpu, F_IF); cpu.r.w[R_AX] = 0x0300;
    cpu_run(&cpu, 1);              /* MOV DS,AX */
    h_eq("MOV DS shadow IP", cpu.ip, 2);
    cpu.intr = CPU_INTR_IRQ;
    cpu_run(&cpu, 1);
    h_eq("MOV DS shadow then IRQ", h_w(lin(0x400, 0x0FFA)), 3);
    cpu.intr = 0;
    h_env("06 07 90 90", 0); cpu_set_flags(&cpu, F_IF);
    cpu_run(&cpu, 1); cpu_run(&cpu, 1);   /* PUSH ES; POP ES */
    h_eq("POP ES shadow IP", cpu.ip, 2);
    cpu.intr = CPU_INTR_IRQ;
    cpu_run(&cpu, 1);
    h_eq("POP ES shadow then IRQ", h_w(lin(0x400, 0x0FFA)), 3);
    cpu.intr = 0;
    /* REP MOVSB with ES: override... segment override on the source survives
     * a restart between iterations (budget 1 forces one iteration per call) */
    h_env("F3 2E A4", 0); cpu.r.w[R_CX] = 3; cpu.r.w[R_SI] = 0x100; cpu.r.w[R_DI] = 0;
    memA[lin(0x100, 0x100)] = 1; memA[lin(0x100, 0x101)] = 2; memA[lin(0x100, 0x102)] = 3;
    a_step(1);
    h_eq("REP CS:MOVSB [ES:0]", memA[lin(0x300, 0)], 1); h_eq("REP CS:MOVSB [ES:2]", memA[lin(0x300, 2)], 3);
    h_eq("REP CS:MOVSB CX", cpu.r.w[R_CX], 0); h_eq("REP CS:MOVSB IP", cpu.ip, 3);
    /* MUL: CF=OF=1 iff the high half is nonzero */
    h_env("F6 E3", 0); cpu.r.b[0] = 0x10; cpu.r.b[6] = 0x10; a_step(0);
    h_eq("MUL 10*10 AX", cpu.r.w[R_AX], 0x0100); h_eq("MUL CF|OF", cpu_get_flags(&cpu) & (F_CF | F_OF), F_CF | F_OF);
    /* IMUL: CF=OF=0 iff the result fits the sign-extended low half */
    h_env("F6 EB", 0); cpu.r.b[0] = 0xFF; cpu.r.b[6] = 0x80; a_step(0);
    h_eq("IMUL -1*-128 AX", cpu.r.w[R_AX], 0x0080); h_eq("IMUL CF|OF", cpu_get_flags(&cpu) & (F_CF | F_OF), F_CF | F_OF);
    printf("hand cases: %d passed, %d failed\n", hpass, hfail);
}

/* ================================================================ bench */
static void bench(void)
{
    /* Typical BIOS/DOS-style loop at 0100:0000 (copy/compare/arith/stack/call):
     *   L0: MOV CX,1000
     *   L1: MOV AX,[SI] / ADD AX,BX / MOV [DI],AX / INC SI / INC DI / SHL AX,1 /
     *       CMP AX,1234h / JZ +2 / NEG AX / PUSH AX / POP DX / CALL S /
     *       MOV BL,[BP+SI+4] / AND AL,0Fh / LOOP L1 / JMP L0
     *   S:  XCHG AX,DX / RET                                                   */
    static const char *code =
        "B9 E8 03"
        "8B 04 03 C3 89 05 46 47 D1 E0 3D 34 12 74 02 F7 D8 50 5A E8 09 00"
        "8A 5A 04 24 0F E2 E3 EB DE"
        "92 C3";
    XState s;
    memset(memA, 0, sizeof memA);
    for (int fast = 1; fast >= 0; fast--) {
        map_bus(fast ? 0 : 1);
        memset(&s, 0, sizeof s);
        s.s[S_CS] = 0x0100; s.s[S_DS] = 0x2000; s.s[S_ES] = 0x2000; s.s[S_SS] = 0x3000;
        s.r[R_SP] = 0xFFF0; s.r[R_DI] = 0x8000;
        a_put(&s);
        uint16_t ip = 0;
        for (int i = 0; code[i]; i++) {
            unsigned v;
            if (code[i] == ' ') continue;
            sscanf(code + i, "%2x", &v); i++;
            memA[lin(0x100, ip++)] = (uint8_t)v;
        }
        /* calibrate: budget 1 runs exactly one instruction per call;
         * check that it stays inside the loop and visits every IP */
        long n = 2000000; uint64_t c0 = cpu.clock;
        uint8_t seen[0x24] = { 0 }; int inloop = 1, nseen = 0;
        for (long i = 0; i < n; i++) {
            cpu_run(&cpu, 1);
            if (cpu.sreg[S_CS] != 0x100 || cpu.ip >= 0x24) inloop = 0;
            else if (!seen[cpu.ip]) { seen[cpu.ip] = 1; nseen++; }
        }
        if (!inloop || nseen != 19) printf("bench: loop check FAILED (inloop %d, %d IPs)\n", inloop, nseen);
        double cpi = (double)(cpu.clock - c0) / (double)n;
        /* timed run in 20 ms-sized slices (100 000 clocks at 5 MHz) */
        clock_t t0 = clock(); c0 = cpu.clock;
        while (clock() - t0 < CLOCKS_PER_SEC * 2) for (int k = 0; k < 100; k++) cpu_run(&cpu, 100000);
        double dt = (double)(clock() - t0) / CLOCKS_PER_SEC;
        double cyc = (double)(cpu.clock - c0);
        printf("bench (%s bus): %.2f clocks/insn, %.1f M insn/s, %.1f emulated MHz (%.0fx a 5 MHz Poisk-1)\n",
               fast ? "mapped" : "slow-path", cpi, cyc / cpi / dt / 1e6, cyc / dt / 1e6, cyc / dt / 5e6);
    }
}

int main(int argc, char **argv)
{
    long steps = 2000000;
    bus.ctx = NULL;
    cpu_init(&cpu, &bus);
    if (argc > 1 && !strcmp(argv[1], "--bench")) { bench(); return 0; }
    if (argc > 1) steps = atol(argv[1]);
    if (argc > 2) rs = strtoull(argv[2], NULL, 0) | 1;
    ref = ref_new(memB, sizeof memB);
    hand_cases();
    diff_run(steps);
    return (nmism || hfail) ? 1 : 0;
}
#endif
