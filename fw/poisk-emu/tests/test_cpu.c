/* Poisk-1 emulator: 8088 core tests.
 * Standalone: own flat 1 MB RAM and bus_* implementation, links only
 * cpu8088.o. Snippets are hand-encoded machine code (hex strings).
 * Layout: CS=0100 (code at 01000h), DS=3000, ES=4000, SS=2000 SP=1000,
 * interrupt handlers in segment 0080 (00800h). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cpu8088.h"

#define CODE_SEG 0x0100
#define DATA_SEG 0x3000
#define EXTRA_SEG 0x4000
#define STACK_SEG 0x2000
#define HSEG 0x0080
#define F_ARITH (F_CF | F_PF | F_AF | F_ZF | F_SF | F_OF)

static uint8_t mem[0x100000];
static Bus bus;
static Cpu cpu;

/* bus state */
static int slow_reads, slow_writes, nmi_at_write, nmi_port, acks;
static uint8_t irq_vec;
static uint8_t io_in[0x10000];
static struct { uint16_t port; uint8_t v; int out; } iolog[32];
static int niolog;

uint8_t bus_mem_rd_slow(void *ctx, uint32_t a) { (void)ctx; slow_reads++; return mem[a & 0xFFFFF]; }
void bus_mem_wr_slow(void *ctx, uint32_t a, uint8_t v)
{
    (void)ctx;
    mem[a & 0xFFFFF] = v;
    if (++slow_writes == nmi_at_write) cpu.intr |= CPU_INTR_NMI;
}
uint8_t bus_io_in8(void *ctx, uint16_t p)
{
    (void)ctx;
    if (niolog < 32) { iolog[niolog].port = p; iolog[niolog].v = io_in[p]; iolog[niolog++].out = 0; }
    if (p == nmi_port) cpu.intr |= CPU_INTR_NMI;
    return io_in[p];
}
void bus_io_out8(void *ctx, uint16_t p, uint8_t v)
{
    (void)ctx;
    if (niolog < 32) { iolog[niolog].port = p; iolog[niolog].v = v; iolog[niolog++].out = 1; }
    if (p == 0xF0) cpu.intr |= CPU_INTR_STOP;
}
uint8_t bus_irq_ack(void *ctx)
{
    (void)ctx;
    acks++;
    cpu.intr &= (uint8_t)~CPU_INTR_IRQ;     /* PIC drops INT after INTA */
    return irq_vec;
}

/* ---- harness ---- */
static int npass, nfail;
static const char *tname = "";

static void check(int ok, const char *what, int line)
{
    if (ok) npass++;
    else { nfail++; printf("FAIL %s line %d: %s\n", tname, line, what); }
}
static void eq(long got, long want, const char *what, int line)
{
    if (got == want) npass++;
    else { nfail++; printf("FAIL %s line %d: %s = %lX, want %lX\n", tname, line, what, got, want); }
}
#define CHECK(c) check((c), #c, __LINE__)
#define EQ(a, b) eq((long)(a), (long)(b), #a, __LINE__)

#define AXr cpu.r.w[R_AX]
#define CXr cpu.r.w[R_CX]
#define DXr cpu.r.w[R_DX]
#define BXr cpu.r.w[R_BX]
#define SPr cpu.r.w[R_SP]
#define BPr cpu.r.w[R_BP]
#define SIr cpu.r.w[R_SI]
#define DIr cpu.r.w[R_DI]
#define ALr cpu.r.b[0]
#define AHr cpu.r.b[1]
#define CLr cpu.r.b[2]
#define BLr cpu.r.b[6]

static uint32_t lin(uint16_t s, uint16_t o) { return (((uint32_t)s << 4) + o) & 0xFFFFF; }
static uint32_t dsl(uint16_t o) { return lin(DATA_SEG, o); }
static uint32_t esl(uint16_t o) { return lin(EXTRA_SEG, o); }
static uint16_t rdw(uint32_t a) { return (uint16_t)(mem[a] | (mem[(a + 1) & 0xFFFFF] << 8)); }
static void wrw(uint32_t a, uint16_t v) { mem[a] = (uint8_t)v; mem[(a + 1) & 0xFFFFF] = (uint8_t)(v >> 8); }
static uint16_t flags(void) { return cpu_get_flags(&cpu); }

static int put(uint32_t a, const char *h)
{
    int n = 0;
    while (*h) {
        unsigned v;
        while (*h == ' ') h++;
        if (!*h) break;
        if (sscanf(h, "%2x", &v) != 1) { printf("bad hex %s\n", h); exit(2); }
        mem[(a + n++) & 0xFFFFF] = (uint8_t)v;
        h += 2;
    }
    return n;
}

static void setvec(int n, uint16_t off)
{
    wrw((uint32_t)n * 4, off);
    wrw((uint32_t)n * 4 + 2, HSEG);
}

static void env(const char *name)
{
    tname = name;
    memset(mem, 0, sizeof mem);
    memset(&bus, 0, sizeof bus);
    bus_map_rd(&bus, 0, 0x100000, mem);
    bus_map_wr(&bus, 0, 0x100000, mem);
    cpu_init(&cpu, &bus);
    cpu_set_sreg(&cpu, S_CS, CODE_SEG);
    cpu_set_sreg(&cpu, S_DS, DATA_SEG);
    cpu_set_sreg(&cpu, S_ES, EXTRA_SEG);
    cpu_set_sreg(&cpu, S_SS, STACK_SEG);
    cpu.ip = 0;
    SPr = 0x1000;
    cpu_set_flags(&cpu, 0);
    slow_reads = slow_writes = acks = niolog = 0;
    nmi_at_write = -1; nmi_port = -1; irq_vec = 0x20;
    memset(io_in, 0xFF, sizeof io_in);
}

/* reset CPU and bus state only (memory kept), for the big grids */
static void env_cpu(void)
{
    cpu_init(&cpu, &bus);
    cpu_set_sreg(&cpu, S_CS, CODE_SEG);
    cpu_set_sreg(&cpu, S_DS, DATA_SEG);
    cpu_set_sreg(&cpu, S_ES, EXTRA_SEG);
    cpu_set_sreg(&cpu, S_SS, STACK_SEG);
    SPr = 0x1000;
    cpu_set_flags(&cpu, 0);
}

static void code(const char *h) { put(lin(CODE_SEG, 0), h); }

static int run(void)
{
    for (int i = 0; i < 2000 && !cpu.halted; i++) {
        cpu_run(&cpu, 5000);
        if (cpu.intr & CPU_INTR_STOP) break;
    }
    return cpu.halted;
}

/* load + run until HLT */
static void x(const char *h) { code(h); CHECK(run()); }

/* ---------------------------------------------------------------- basic */

static void t_mov(void)
{
    env("mov imm");
    x("B8 34 12 B4 56 B3 78 F4");
    EQ(AXr, 0x5634); EQ(BLr, 0x78); EQ(cpu.ip, 8);

    env("mov r/m");
    x("BB 00 01 C7 07 CD AB 8B 0F 88 2F F4");   /* MOV [BX],ABCD; MOV CX,[BX]; MOV [BX],CH */
    EQ(CXr, 0xABCD); EQ(mem[dsl(0x100)], 0xAB); EQ(mem[dsl(0x101)], 0xAB);

    env("mov acc moffs");
    x("B8 5A A5 A3 10 00 A0 11 00 F4");        /* MOV [0010],AX; MOV AL,[0011] */
    EQ(rdw(dsl(0x10)), 0xA55A); EQ(AXr, 0xA5A5);

    env("mov seg override");
    wrw(esl(0x100), 0x4321);
    x("26 A1 00 01 2E 8B 1E 00 00 F4");        /* MOV AX,ES:[100]; MOV BX,CS:[0] */
    EQ(AXr, 0x4321); EQ(BXr, 0xA126);

    env("xchg");
    x("B8 11 11 BB 22 22 93 B1 0A B5 0B 86 E9 F4");   /* XCHG AX,BX; XCHG CL,CH */
    EQ(AXr, 0x2222); EQ(BXr, 0x1111); EQ(CXr, 0x0A0B);

    env("xchg mem");
    wrw(dsl(0x40), 0xBEEF);
    x("B8 34 12 87 06 40 00 F4");
    EQ(AXr, 0xBEEF); EQ(rdw(dsl(0x40)), 0x1234);

    env("mov sreg");
    x("B8 34 12 8E C0 8C C3 B8 78 56 8E E0 8C E9 F4");   /* MOV ES,AX; MOV BX,ES; 8E E0 = ES alias; 8C E9 = MOV CX,CS alias */
    EQ(cpu.sreg[S_ES], 0x5678); EQ(BXr, 0x1234); EQ(CXr, CODE_SEG);

    env("lea");
    x("BB 00 10 BE 23 00 8D 40 12 BD 10 00 8D 4E FE F4");
    EQ(AXr, 0x1035); EQ(CXr, 0x000E);

    env("lds les");
    put(dsl(0x200), "34 12 78 56");
    x("C4 3E 00 02 C5 36 00 02 F4");
    EQ(DIr, 0x1234); EQ(cpu.sreg[S_ES], 0x5678); EQ(SIr, 0x1234); EQ(cpu.sreg[S_DS], 0x5678);

    env("xlat cbw cwd");
    mem[dsl(0x105)] = 0x82;
    x("BB 00 01 B0 05 D7 98 99 F4");
    EQ(AXr, 0xFF82); EQ(DXr, 0xFFFF);

    env("lahf sahf");
    x("B4 FF 9E B4 00 9F F4");
    EQ(AHr, 0xD7); EQ(flags() & 0xFF, 0xD7);

    env("salc");
    x("F9 D6 88 C3 F8 D6 F4");
    EQ(BLr, 0xFF); EQ(ALr, 0x00);
}

/* ---------------------------------------------------------------- ALU */

static int par_even(uint32_t v)
{
    int n = 0;
    for (int i = 0; i < 8; i++) n += (v >> i) & 1;
    return !(n & 1);
}
static uint16_t ref_szp(uint32_t r, int w)
{
    uint32_t m = w ? 0xFFFF : 0xFF;
    uint16_t f = 0;
    if ((r & m) == 0) f |= F_ZF;
    if (r & (w ? 0x8000 : 0x80)) f |= F_SF;
    if (par_even(r & 0xFF)) f |= F_PF;
    return f;
}
static long sx(uint32_t v, int w) { return w ? (long)(int16_t)v : (long)(int8_t)v; }

/* reference ALU: op 0..7 (ADD OR ADC SBB AND SUB XOR CMP) */
static uint32_t ref_alu(int op, uint32_t a, uint32_t b, int cf, int w, uint16_t *f)
{
    uint32_t m = w ? 0xFFFF : 0xFF;
    long lo = w ? -32768 : -128, hi = w ? 32767 : 127, s;
    uint32_t r;
    int c = (op == 2 || op == 3) ? cf : 0;
    *f = 0;
    switch (op) {
    case 0: case 2:
        r = a + b + c;
        if (r > m) *f |= F_CF;
        if ((a & 15) + (b & 15) + c > 15) *f |= F_AF;
        s = sx(a, w) + sx(b, w) + c;
        if (s < lo || s > hi) *f |= F_OF;
        break;
    case 3: case 5: case 7:
        r = a - b - c;
        if (a < b + c) *f |= F_CF;
        if ((a & 15) < (b & 15) + c) *f |= F_AF;
        s = sx(a, w) - sx(b, w) - c;
        if (s < lo || s > hi) *f |= F_OF;
        break;
    case 1: r = a | b; break;
    case 4: r = a & b; break;
    default: r = a ^ b; break;
    }
    r &= m;
    *f |= ref_szp(r, w);
    return r;
}

static void t_alu_hand(void)
{
    env("add 7F+1");
    x("B0 7F 04 01 F4");
    EQ(ALr, 0x80); EQ(flags() & F_ARITH, F_OF | F_SF | F_AF);

    env("add FF+1");
    x("B0 FF 04 01 F4");
    EQ(ALr, 0x00); EQ(flags() & F_ARITH, F_CF | F_ZF | F_AF | F_PF);

    env("add 8000+8000");
    x("B8 00 80 05 00 80 F4");
    EQ(AXr, 0); EQ(flags() & F_ARITH, F_CF | F_OF | F_ZF | F_PF);

    env("sub 0-1");
    x("B0 00 2C 01 F4");
    EQ(ALr, 0xFF); EQ(flags() & F_ARITH, F_CF | F_SF | F_AF | F_PF);

    env("sub 80-1");
    x("B0 80 2C 01 F4");
    EQ(ALr, 0x7F); EQ(flags() & F_ARITH, F_OF | F_AF);

    env("adc");
    x("F9 B0 FF 14 00 F4");
    EQ(ALr, 0); EQ(flags() & (F_CF | F_ZF), F_CF | F_ZF);

    env("adc word");
    x("F9 B8 FF 7F 15 00 00 F4");
    EQ(AXr, 0x8000); EQ(flags() & (F_CF | F_OF | F_SF), F_OF | F_SF);

    env("sbb");
    x("F9 B0 00 1C 00 F4");
    EQ(ALr, 0xFF); EQ(flags() & F_CF, F_CF);

    env("sbb word");
    x("F9 B8 00 00 BB FF FF 19 D8 F4");        /* 0 - FFFF - 1 */
    EQ(AXr, 0x0000); EQ(flags() & (F_CF | F_ZF), F_CF | F_ZF);

    env("cmp keeps operand");
    x("B0 05 3C 07 F4");
    EQ(ALr, 5); EQ(flags() & (F_CF | F_ZF | F_SF), F_CF | F_SF);

    env("logic clears CF OF");
    x("F9 B0 F0 24 0F F4");
    EQ(ALr, 0); EQ(flags() & (F_CF | F_OF | F_ZF | F_PF), F_ZF | F_PF);

    env("or/xor/test");
    x("B0 81 0C 02 88 C3 34 FF A8 80 F4");     /* AL=83, BL=83, AL^=FF -> 7C, TEST AL,80 */
    EQ(BLr, 0x83); EQ(ALr, 0x7C); EQ(flags() & (F_ZF | F_SF), F_ZF);

    env("alu mem dest");
    wrw(dsl(0x50), 0x00FF);
    x("BB 50 00 80 07 01 81 2F 00 01 F4");     /* ADD byte [BX],1 ; SUB word [BX],100 */
    EQ(rdw(dsl(0x50)), 0xFF00); EQ(flags() & F_CF, F_CF);

    env("83 sign-extend");
    x("B8 05 00 83 E8 FF 83 C0 80 F4");        /* SUB AX,-1 ; ADD AX,-128 */
    EQ(AXr, 0xFF86);

    env("82 alias");
    x("B0 10 82 C0 05 F4");
    EQ(ALr, 0x15);

    env("pushf after lazy add");
    x("B0 FF 04 01 9C 5B F4");
    EQ(BXr & 0x0FD5, F_CF | F_ZF | F_AF | F_PF); EQ(BXr & 0xF002, 0xF002);
}

static void t_alu_grid(void)
{
    static const uint32_t v8[] = { 0x00, 0x01, 0x0F, 0x10, 0x7F, 0x80, 0x81, 0xAA, 0xFF };
    static const uint32_t v16[] = { 0x0000, 0x0001, 0x00FF, 0x7FFF, 0x8000, 0x8001, 0xFFFF, 0x0F0F };
    char hx[32];
    int bad = 0, total = 0;
    env("alu grid");
    for (int w = 0; w < 2; w++) {
        const uint32_t *vs = w ? v16 : v8;
        int nv = w ? 8 : 9;
        for (int op = 0; op < 8; op++)
            for (int i = 0; i < nv; i++)
                for (int j = 0; j < nv; j++)
                    for (int cf = 0; cf < 2; cf++) {
                        uint16_t rf, mask = (op == 1 || op == 4 || op == 6) ? (F_ARITH & ~F_AF) : F_ARITH;
                        uint32_t r = ref_alu(op, vs[i], vs[j], cf, w, &rf);
                        env_cpu();
                        /* op AL,BL (r/m,r form) or op AX,BX */
                        snprintf(hx, sizeof hx, "%02X D8 F4", (op << 3) | w);
                        code(hx);
                        if (w) { AXr = (uint16_t)vs[i]; BXr = (uint16_t)vs[j]; }
                        else { ALr = (uint8_t)vs[i]; BLr = (uint8_t)vs[j]; }
                        cpu_set_flags(&cpu, (uint16_t)cf);
                        run();
                        uint32_t got = w ? AXr : ALr;
                        if (op == 7) r = vs[i];
                        total++;
                        if (got != r || (flags() & mask) != (rf & mask)) {
                            if (bad++ < 8)
                                printf("FAIL alu grid w%d op%d %X,%X cf%d: got %X f%03X want %X f%03X\n",
                                       w, op, vs[i], vs[j], cf, got, flags() & mask, r, rf & mask);
                        }
                    }
    }
    npass += total - bad; nfail += bad;
}

static void t_incdec(void)
{
    env("inc keeps CF");
    x("F9 B0 7F FE C0 F4");
    EQ(ALr, 0x80); EQ(flags() & (F_CF | F_OF | F_SF | F_AF | F_ZF), F_CF | F_OF | F_SF | F_AF);

    env("dec keeps CF");
    x("F8 B0 80 FE C8 F4");
    EQ(ALr, 0x7F); EQ(flags() & (F_CF | F_OF | F_AF), F_OF | F_AF);

    env("inc ax wrap");
    x("F9 B8 FF FF 40 F4");
    EQ(AXr, 0); EQ(flags() & (F_CF | F_ZF | F_OF), F_CF | F_ZF);

    env("inc after add CF");
    x("B0 FF 04 01 43 F4");                    /* ADD sets CF lazily, INC must keep it */
    EQ(BXr, 1); EQ(flags() & (F_CF | F_ZF), F_CF);

    env("dec mem word");
    wrw(dsl(0x60), 0x8000);
    x("FF 0E 60 00 F4");
    EQ(rdw(dsl(0x60)), 0x7FFF); EQ(flags() & F_OF, F_OF);

    env("inc mem byte");
    mem[dsl(0x300)] = 0xFF;
    x("FE 06 00 03 F4");
    EQ(mem[dsl(0x300)], 0); EQ(flags() & F_ZF, F_ZF);

    env("neg 0");
    x("B0 00 F6 D8 F4");
    EQ(ALr, 0); EQ(flags() & (F_CF | F_ZF), F_ZF);

    env("neg 80");
    x("B0 80 F6 D8 F4");
    EQ(ALr, 0x80); EQ(flags() & (F_CF | F_OF), F_CF | F_OF);

    env("neg ax 1");
    x("B8 01 00 F7 D8 F4");
    EQ(AXr, 0xFFFF); EQ(flags() & (F_CF | F_SF | F_AF), F_CF | F_SF | F_AF);

    env("not");
    x("F9 B0 0F F6 D0 F4");
    EQ(ALr, 0xF0); EQ(flags() & F_CF, F_CF);

    /* INC/DEC/NEG over a value grid vs the reference */
    {
        static const uint32_t vs[] = { 0x00, 0x01, 0x0F, 0x7F, 0x80, 0xFF };
        int bad = 0, total = 0;
        for (int k = 0; k < 6; k++)
            for (int cf = 0; cf < 2; cf++)
                for (int opn = 0; opn < 3; opn++) {
                    uint16_t rf; uint32_t r;
                    static const char *const ops[3] = { "FE C0 F4", "FE C8 F4", "F6 D8 F4" };
                    env_cpu();
                    code(ops[opn]);
                    ALr = (uint8_t)vs[k];
                    cpu_set_flags(&cpu, (uint16_t)cf);
                    run();
                    if (opn == 0) { r = ref_alu(0, vs[k], 1, 0, 0, &rf); rf = (uint16_t)((rf & ~F_CF) | cf); }
                    else if (opn == 1) { r = ref_alu(5, vs[k], 1, 0, 0, &rf); rf = (uint16_t)((rf & ~F_CF) | cf); }
                    else r = ref_alu(5, 0, vs[k], 0, 0, &rf);
                    total++;
                    if (ALr != r || (flags() & F_ARITH) != rf) {
                        bad++;
                        printf("FAIL incdecneg op%d v%X cf%d: %X f%03X want %X f%03X\n",
                               opn, vs[k], cf, ALr, flags() & F_ARITH, r, rf);
                    }
                }
        npass += total - bad; nfail += bad;
    }
}

/* ---------------------------------------------------------------- shifts */

static void ref_step(int sop, uint32_t *pv, uint16_t *pf, int w)
{
    uint32_t m = w ? 0xFFFF : 0xFF, msb = w ? 0x8000 : 0x80, v = *pv, cf, of = 0;
    uint16_t f = *pf;
    int arith = 1;
    switch (sop) {
    case 0: cf = !!(v & msb); v = ((v << 1) | cf) & m; of = !!(v & msb) ^ cf; arith = 0; break;
    case 1: cf = v & 1; v = (v >> 1) | (cf ? msb : 0); of = !!(v & msb) ^ !!(v & (msb >> 1)); arith = 0; break;
    case 2: { uint32_t oc = f & 1; cf = !!(v & msb); v = ((v << 1) | oc) & m; of = !!(v & msb) ^ cf; arith = 0; break; }
    case 3: { uint32_t oc = f & 1; cf = v & 1; v = (v >> 1) | (oc ? msb : 0); of = !!(v & msb) ^ !!(v & (msb >> 1)); arith = 0; break; }
    case 4: cf = !!(v & msb); v = (v << 1) & m; of = !!(v & msb) ^ cf; break;
    case 5: of = !!(v & msb); cf = v & 1; v >>= 1; break;
    case 7: cf = v & 1; v = (v >> 1) | (v & msb); of = 0; break;
    default: v = m; cf = 0; of = 0; f &= (uint16_t)~F_AF; break;   /* SETMO */
    }
    f = (uint16_t)((f & ~(F_CF | F_OF)) | cf | (of << 11));
    if (arith) f = (uint16_t)((f & ~(F_ZF | F_SF | F_PF)) | ref_szp(v, w));
    *pv = v; *pf = f;
}

static void t_shift_hand(void)
{
    /* SHL AL,CL with AL=81 */
    static const struct { int n; uint8_t r; uint16_t f; } shl[] = {
        { 1, 0x02, F_CF | F_OF }, { 7, 0x80, F_OF | F_SF }, { 8, 0x00, F_CF | F_OF | F_ZF | F_PF },
        { 9, 0x00, F_ZF | F_PF }, { 16, 0x00, F_ZF | F_PF }, { 17, 0x00, F_ZF | F_PF },
    };
    for (unsigned i = 0; i < sizeof shl / sizeof shl[0]; i++) {
        env("shl count");
        code("D2 E0 F4"); ALr = 0x81; CLr = (uint8_t)shl[i].n;
        run();
        EQ(ALr, shl[i].r); EQ(flags() & (F_CF | F_OF | F_ZF | F_SF | F_PF), shl[i].f);
    }
    env("shl count 0 keeps flags");
    code("D2 E0 F4"); ALr = 0x81; CLr = 0; cpu_set_flags(&cpu, F_CF | F_ZF);
    run();
    EQ(ALr, 0x81); EQ(flags() & F_ARITH, F_CF | F_ZF);

    env("shr 81 by 1,7,8,9");
    code("D2 E8 F4"); ALr = 0x81; CLr = 1; run();
    EQ(ALr, 0x40); EQ(flags() & (F_CF | F_OF), F_CF | F_OF);
    env("shr7"); code("D2 E8 F4"); ALr = 0x81; CLr = 7; run(); EQ(ALr, 0x01); EQ(flags() & (F_CF | F_OF), 0);
    env("shr8"); code("D2 E8 F4"); ALr = 0x81; CLr = 8; run(); EQ(ALr, 0x00); EQ(flags() & F_CF, F_CF);
    env("shr9"); code("D2 E8 F4"); ALr = 0x81; CLr = 9; run(); EQ(ALr, 0x00); EQ(flags() & F_CF, 0);

    env("sar 81 by 1,7,8,9");
    code("D2 F8 F4"); ALr = 0x81; CLr = 1; run(); EQ(ALr, 0xC0); EQ(flags() & (F_CF | F_OF), F_CF);
    env("sar7"); code("D2 F8 F4"); ALr = 0x81; CLr = 7; run(); EQ(ALr, 0xFF); EQ(flags() & F_CF, 0);
    env("sar8"); code("D2 F8 F4"); ALr = 0x81; CLr = 8; run(); EQ(ALr, 0xFF); EQ(flags() & F_CF, F_CF);
    env("sar9"); code("D2 F8 F4"); ALr = 0x81; CLr = 9; run(); EQ(ALr, 0xFF); EQ(flags() & F_CF, F_CF);

    env("rol 81 by 1,7,8,9,16,17");
    {
        static const struct { int n; uint8_t r; uint16_t f; } rol[] = {
            { 1, 0x03, F_CF | F_OF }, { 7, 0xC0, F_OF }, { 8, 0x81, F_CF },
            { 9, 0x03, F_CF | F_OF }, { 16, 0x81, F_CF }, { 17, 0x03, F_CF | F_OF },
        };
        for (unsigned i = 0; i < 6; i++) {
            env("rol count");
            code("D2 C0 F4"); ALr = 0x81; CLr = (uint8_t)rol[i].n; run();
            EQ(ALr, rol[i].r); EQ(flags() & (F_CF | F_OF), rol[i].f);
        }
    }
    env("rcl 81 cf0 by 1,7,8,9");
    {
        static const struct { int n; uint8_t r; uint16_t f; } rcl[] = {
            { 1, 0x02, F_CF | F_OF }, { 7, 0xA0, F_OF }, { 8, 0x40, F_CF | F_OF },
            { 9, 0x81, F_OF }, { 16, 0xA0, F_OF }, { 17, 0x40, F_CF | F_OF },
        };
        for (unsigned i = 0; i < 6; i++) {
            env("rcl count");
            code("D2 D0 F4"); ALr = 0x81; CLr = (uint8_t)rcl[i].n; run();
            EQ(ALr, rcl[i].r); EQ(flags() & (F_CF | F_OF), rcl[i].f);
        }
    }
    env("rcr 81 cf0 by 1");
    code("D2 D8 F4"); ALr = 0x81; CLr = 1; run();
    EQ(ALr, 0x40); EQ(flags() & (F_CF | F_OF), F_CF | F_OF);

    env("shl ax,1 / shr ax 16,17");
    x("B8 01 80 D1 E0 F4");
    EQ(AXr, 0x0002); EQ(flags() & (F_CF | F_OF), F_CF | F_OF);
    env("shl16"); code("D3 E0 F4"); AXr = 0x8001; CLr = 16; run(); EQ(AXr, 0); EQ(flags() & F_CF, F_CF);
    env("shl17"); code("D3 E0 F4"); AXr = 0x8001; CLr = 17; run(); EQ(AXr, 0); EQ(flags() & F_CF, 0);

    env("shift mem");
    wrw(dsl(0x70), 0x4001);
    x("B1 03 D3 26 70 00 F4");                 /* SHL word [70],CL */
    EQ(rdw(dsl(0x70)), 0x0008); EQ(flags() & F_CF, 0);

    env("setmo /6");
    x("B0 12 D0 F0 F4");
    EQ(ALr, 0xFF);
}

static void t_shift_grid(void)
{
    static const uint32_t vals8[] = { 0x81, 0x40, 0xFF, 0x00 };
    static const uint32_t vals16[] = { 0x8001, 0x4000, 0xFFFF, 0x1234 };
    static const int counts[] = { 0, 1, 7, 8, 9, 15, 16, 17, 31, 255 };
    char hx[16];
    int bad = 0, total = 0;
    env("shift grid");
    for (int w = 0; w < 2; w++)
        for (int sop = 0; sop < 8; sop++)
            for (int vi = 0; vi < 4; vi++)
                for (int ci = 0; ci < 10; ci++)
                    for (int cf = 0; cf < 2; cf++) {
                        uint32_t v = w ? vals16[vi] : vals8[vi], rv = v;
                        uint16_t f0 = (uint16_t)(0xF002 | cf | (cf ? F_AF : F_ZF | F_SF)), rf = f0;
                        for (int k = 0; k < counts[ci]; k++) ref_step(sop, &rv, &rf, w);
                        env_cpu();
                        snprintf(hx, sizeof hx, "%02X %02X F4", w ? 0xD3 : 0xD2, 0xC0 | (sop << 3));
                        code(hx);
                        if (w) AXr = (uint16_t)v; else ALr = (uint8_t)v;
                        CLr = (uint8_t)counts[ci];
                        cpu_set_flags(&cpu, f0);
                        run();
                        uint32_t got = w ? AXr : ALr;
                        total++;
                        if (got != rv || (flags() & F_ARITH) != (rf & F_ARITH)) {
                            if (bad++ < 10)
                                printf("FAIL shift grid w%d sop%d v%X n%d cf%d: %X f%03X want %X f%03X\n",
                                       w, sop, v, counts[ci], cf, got, flags() & F_ARITH, rv, rf & F_ARITH);
                        }
                    }
    tname = "shift grid";
    npass += total - bad; nfail += bad;
}

/* ---------------------------------------------------------------- mul/div */

/* INT 0 handler at 0080:0000: MOV BP,SP; MOV SI,[BP]; MOV DX,BEEF; IRET */
static void div_handler(void) { setvec(0, 0); put(lin(HSEG, 0), "8B EC 8B 76 00 BA EF BE CF"); }

static void t_muldiv(void)
{
    env("mul8"); x("B0 80 B3 02 F6 E3 F4");
    EQ(AXr, 0x0100); EQ(flags() & (F_CF | F_OF), F_CF | F_OF);
    env("mul8 small"); x("B0 03 B3 04 F6 E3 F4");
    EQ(AXr, 0x000C); EQ(flags() & (F_CF | F_OF), 0);
    env("imul8"); x("B0 FE B3 03 F6 EB F4");
    EQ(AXr, 0xFFFA); EQ(flags() & (F_CF | F_OF), 0);
    env("imul8 big"); x("B0 80 B3 80 F6 EB F4");
    EQ(AXr, 0x4000); EQ(flags() & (F_CF | F_OF), F_CF | F_OF);
    env("mul16"); x("B8 34 12 BB 00 01 F7 E3 F4");
    EQ(DXr, 0x0012); EQ(AXr, 0x3400); EQ(flags() & F_CF, F_CF);
    env("imul16"); x("B8 FF FF BB FF FF F7 EB F4");
    EQ(DXr, 0); EQ(AXr, 1); EQ(flags() & F_CF, 0);
    env("imul16 neg"); x("B8 00 80 BB 02 00 F7 EB F4");
    EQ(DXr, 0xFFFF); EQ(AXr, 0x0000); EQ(flags() & F_OF, F_OF);
    env("mul mem"); wrw(dsl(0x80), 300);
    x("B8 C8 00 F7 26 80 00 F4");               /* 200*300 = 60000 */
    EQ(AXr, 60000); EQ(DXr, 0);

    env("div8"); x("B8 05 01 B3 10 F6 F3 F4");
    EQ(ALr, 0x10); EQ(AHr, 0x05);
    env("div16"); x("BA 01 00 B8 00 00 BB 02 00 F7 F3 F4");
    EQ(AXr, 0x8000); EQ(DXr, 0);
    env("idiv8"); x("B8 F9 FF B3 02 F6 FB F4");
    EQ(ALr, 0xFD); EQ(AHr, 0xFF);
    env("idiv8 -127 ok"); x("B8 81 FF B3 01 F6 FB F4");
    EQ(ALr, 0x81); EQ(AHr, 0);
    env("idiv16"); x("BA FF FF B8 F9 FF BB 02 00 F7 FB F4");
    EQ(AXr, 0xFFFD); EQ(DXr, 0xFFFF);

    env("div by zero"); div_handler();
    x("B8 0A 00 B3 00 F6 F3 B9 07 00 F4");
    EQ(DXr, 0xBEEF); EQ(SIr, 7); EQ(CXr, 7); EQ(AXr, 10); EQ(SPr, 0x1000);
    env("div8 overflow"); div_handler();
    x("B8 01 10 B3 10 F6 F3 F4");
    EQ(DXr, 0xBEEF); EQ(AXr, 0x1001);
    env("idiv8 -128 faults"); div_handler();
    x("B8 80 FF B3 01 F6 FB F4");
    EQ(DXr, 0xBEEF); EQ(SIr, 7);
    env("idiv16 -32768 faults"); div_handler();
    x("BA FF FF B8 00 80 BB 01 00 F7 FB F4");
    EQ(SIr, 11); EQ(DXr, 0xBEEF);
    env("idiv16 -32767 ok"); div_handler();
    x("BA FF FF B8 01 80 BB 01 00 F7 FB F4");
    EQ(AXr, 0x8001); EQ(DXr, 0);
    env("div16 by mem zero"); div_handler();
    x("F7 36 00 01 F4");
    EQ(SIr, 4); EQ(DXr, 0xBEEF);
}

/* ---------------------------------------------------------------- BCD */

static void t_bcd(void)
{
    env("daa 79+35"); x("B0 79 04 35 27 F4");
    EQ(ALr, 0x14); EQ(flags() & (F_CF | F_AF), F_CF | F_AF);
    env("daa 35+47"); x("B0 35 04 47 27 F4");
    EQ(ALr, 0x82); EQ(flags() & F_CF, 0);
    env("daa 99+01"); x("B0 99 04 01 27 F4");
    EQ(ALr, 0x00); EQ(flags() & (F_CF | F_ZF), F_CF | F_ZF);
    env("das 35-47"); x("B0 35 2C 47 2F F4");
    EQ(ALr, 0x88); EQ(flags() & (F_CF | F_AF), F_CF | F_AF);
    env("das 47-35"); x("B0 47 2C 35 2F F4");
    EQ(ALr, 0x12); EQ(flags() & F_CF, 0);
    env("aaa 08+06"); x("B8 08 00 04 06 37 F4");
    EQ(AXr, 0x0104); EQ(flags() & (F_CF | F_AF), F_CF | F_AF);
    env("aaa no adjust"); x("B8 03 00 04 04 37 F4");
    EQ(AXr, 0x0007); EQ(flags() & F_CF, 0);
    env("aas 05-08"); x("B8 05 00 2C 08 3F F4");
    EQ(AXr, 0xFF07); EQ(flags() & F_CF, F_CF);
    env("aam 63"); x("B0 3F D4 0A F4");
    EQ(AXr, 0x0603);
    env("aad 0703"); x("B8 03 07 D5 0A F4");
    EQ(AXr, 0x0049); EQ(flags() & F_ZF, 0);
    env("aam 0 faults"); div_handler();
    x("B0 3F D4 00 F4");
    EQ(DXr, 0xBEEF); EQ(SIr, 4); EQ(ALr, 0x3F);
}

/* ---------------------------------------------------------------- strings */

static void t_string(void)
{
    env("rep movsb");
    put(dsl(0x10), "48 45 4C 4C 4F");
    x("BE 10 00 BF 20 00 B9 05 00 F3 A4 F4");
    CHECK(memcmp(&mem[esl(0x20)], "HELLO", 5) == 0);
    EQ(SIr, 0x15); EQ(DIr, 0x25); EQ(CXr, 0);

    env("rep movsw df=1");
    put(dsl(0x14), "01 02 03 04 05 06");
    x("FD BE 18 00 BF 28 00 B9 03 00 F3 A5 F4");
    EQ(rdw(esl(0x28)), 0x0605); EQ(rdw(esl(0x26)), 0x0403); EQ(rdw(esl(0x24)), 0x0201);
    EQ(rdw(esl(0x22)), 0); EQ(SIr, 0x12); EQ(DIr, 0x22); EQ(CXr, 0);

    env("rep stosb");
    x("B0 AA BF 00 01 B9 04 00 F3 AA F4");
    EQ(rdw(esl(0x100)), 0xAAAA); EQ(rdw(esl(0x102)), 0xAAAA); EQ(mem[esl(0x104)], 0); EQ(DIr, 0x104);

    env("rep stosw df=1");
    x("FD B8 34 12 BF 10 00 B9 03 00 F3 AB F4");
    EQ(rdw(esl(0x10)), 0x1234); EQ(rdw(esl(0x0C)), 0x1234); EQ(rdw(esl(0x0A)), 0); EQ(DIr, 0x0A);

    env("rep cx=0");
    x("B9 00 00 BF 00 01 F3 AA F4");
    EQ(DIr, 0x100); EQ(mem[esl(0x100)], 0);

    env("repe cmpsb");
    put(dsl(0x10), "41 42 43 44"); put(esl(0x20), "41 42 58 44");
    x("BE 10 00 BF 20 00 B9 04 00 F3 A6 F4");
    EQ(CXr, 1); EQ(SIr, 0x13); EQ(DIr, 0x23); EQ(flags() & (F_ZF | F_CF), F_CF);

    env("repne scasb");
    put(esl(0x20), "41 42 43 44");
    x("B0 43 BF 20 00 B9 04 00 F2 AE F4");
    EQ(CXr, 1); EQ(DIr, 0x23); EQ(flags() & F_ZF, F_ZF);

    env("repe scasw all equal");
    put(esl(0x20), "11 11 11 11 11 11");
    x("B8 11 11 BF 20 00 B9 03 00 F3 AF F4");
    EQ(CXr, 0); EQ(DIr, 0x26); EQ(flags() & F_ZF, F_ZF);

    env("cmpsw single");
    wrw(dsl(0x10), 5); wrw(esl(0x20), 7);
    x("BE 10 00 BF 20 00 A7 F4");
    EQ(SIr, 0x12); EQ(DIr, 0x22); EQ(flags() & F_CF, F_CF);

    env("lodsw/lodsb");
    put(dsl(0x30), "34 12 56");
    x("BE 30 00 AD 88 C3 AC F4");
    EQ(BLr, 0x34); EQ(ALr, 0x56); EQ(AHr, 0x12); EQ(SIr, 0x33);

    env("movsb seg override");
    mem[esl(0x10)] = 0x77; mem[dsl(0x10)] = 0x11;
    x("BE 10 00 BF 40 00 26 A4 F4");
    EQ(mem[esl(0x40)], 0x77);

    env("rep movsb cs override");
    put(lin(CODE_SEG, 0x40), "AB CD");
    x("BE 40 00 BF 00 00 B9 02 00 F3 2E A4 F4");
    EQ(rdw(esl(0)), 0xCDAB);
}

/* ---------------------------------------------------------------- memory */

static void t_wrap(void)
{
    env("word at offset FFFF");
    x("C7 06 FF FF 34 12 A1 FF FF F4");
    EQ(mem[dsl(0xFFFF)], 0x34); EQ(mem[dsl(0)], 0x12); EQ(AXr, 0x1234);
    EQ(mem[lin(DATA_SEG, 0) + 0x10000], 0);

    env("push at SP=1 wraps");
    SPr = 1;
    x("B8 CD AB 50 F4");
    EQ(SPr, 0xFFFF); EQ(mem[lin(STACK_SEG, 0xFFFF)], 0xCD); EQ(mem[lin(STACK_SEG, 0)], 0xAB);

    env("20-bit wrap");
    cpu_set_sreg(&cpu, S_DS, 0xFFFF);
    x("C6 06 20 00 55 C7 06 0F 00 66 77 F4");
    EQ(mem[0x10], 0x55); EQ(mem[0xFFFFF], 0x66); EQ(mem[0x00000], 0x77);

    env("slow path word");
    bus.rd[esl(0x7FF) >> PG_SHIFT] = NULL; bus.wr[esl(0x7FF) >> PG_SHIFT] = NULL;
    x("B8 22 11 26 A3 FF 07 26 8B 1E FF 07 F4");   /* word straddles a 2 KB page */
    EQ(mem[esl(0x7FF)], 0x22); EQ(mem[esl(0x800)], 0x11); EQ(BXr, 0x1122); CHECK(slow_writes >= 1);
}

/* ---------------------------------------------------------------- stack */

static void t_stack(void)
{
    env("push sp");
    x("54 F4");
    EQ(SPr, 0x0FFE); EQ(rdw(lin(STACK_SEG, 0x0FFE)), 0x0FFE);

    env("ff /6 push sp");
    x("FF F4 F4");
    EQ(SPr, 0x0FFE); EQ(rdw(lin(STACK_SEG, 0x0FFE)), 0x0FFE);

    env("pop sp");
    wrw(lin(STACK_SEG, 0x1000), 0x1234);
    x("5C F4");
    EQ(SPr, 0x1234);

    env("push/pop");
    x("B8 11 11 BB 22 22 50 53 59 5A 06 1F F4");
    EQ(CXr, 0x2222); EQ(DXr, 0x1111); EQ(cpu.sreg[S_DS], EXTRA_SEG); EQ(SPr, 0x1000);

    env("pop cs");
    put(lin(0x0200, 5), "B8 77 77 F4");
    x("B8 00 02 50 0F");
    EQ(AXr, 0x7777); EQ(cpu.sreg[S_CS], 0x0200); EQ(cpu.ip, 9);

    env("pushf/popf");
    x("B8 D5 0E 50 9D 9C 5B B8 00 00 50 9D 9C 59 F4");
    EQ(BXr, 0xFED7); EQ(CXr, 0xF002);

    env("pop mem / push mem");
    wrw(dsl(0x90), 0xCAFE);
    x("FF 36 90 00 8F 06 92 00 F4");
    EQ(rdw(dsl(0x92)), 0xCAFE); EQ(SPr, 0x1000);

    env("ff /7 push alias");
    x("B8 99 88 FF F8 5B F4");
    EQ(BXr, 0x8899);
}

/* ---------------------------------------------------------------- control flow */

static void t_flow(void)
{
    env("call/ret");
    x("E8 03 00 B3 01 F4 B8 11 11 C3");
    EQ(AXr, 0x1111); EQ(BLr, 1); EQ(SPr, 0x1000);

    env("ret alias C1");
    x("E8 03 00 B3 01 F4 B8 11 11 C1");
    EQ(AXr, 0x1111); EQ(BLr, 1); EQ(SPr, 0x1000);

    env("ret n alias C0");
    x("B8 AA 00 50 E8 01 00 F4 C0 02 00");
    EQ(SPr, 0x1000); EQ(cpu.ip, 8);

    env("ret n C2");
    x("B8 AA 00 50 E8 01 00 F4 C2 02 00");
    EQ(SPr, 0x1000);

    env("call far / retf alias C9");
    x("9A 08 00 00 01 F4 90 90 B8 22 22 C9");
    EQ(AXr, 0x2222); EQ(SPr, 0x1000); EQ(cpu.ip, 6);

    env("retf n alias C8");
    x("50 9A 09 00 00 01 F4 90 90 B8 33 33 C8 02 00");
    EQ(AXr, 0x3333); EQ(SPr, 0x1000);

    env("retf CB / jmp far");
    put(lin(0x0300, 0), "B0 0C F4");
    x("EA 00 00 00 03");
    EQ(ALr, 0x0C); EQ(cpu.sreg[S_CS], 0x0300);

    env("jmp short back / near");
    x("EB 03 90 F4 F4 E9 FA FF");               /* jmp +3 -> 5: jmp -6 -> 3: HLT */
    EQ(cpu.ip, 4);

    env("call reg");
    x("BB 06 00 FF D3 F4 B0 07 C3");
    EQ(ALr, 7); EQ(cpu.ip, 6);

    env("jmp mem");
    wrw(dsl(0x300), 7);
    x("FF 26 00 03 F4 F4 F4 B0 09 F4");
    EQ(ALr, 9);

    env("call far mem");
    wrw(dsl(0x310), 6); wrw(dsl(0x312), CODE_SEG);
    x("FF 1E 10 03 F4 90 B0 0A CB");
    EQ(ALr, 0x0A); EQ(cpu.ip, 5); EQ(SPr, 0x1000);

    env("jmp far mem");
    wrw(dsl(0x320), 5); wrw(dsl(0x322), 0x0200);
    put(lin(0x0200, 5), "B0 0B F4");
    x("FF 2E 20 03");
    EQ(ALr, 0x0B); EQ(cpu.sreg[S_CS], 0x0200);

    env("int/iret");
    setvec(0x21, 0); put(lin(HSEG, 0), "B0 21 9C 5A CF");
    cpu_set_flags(&cpu, F_IF);
    x("CD 21 B3 01 F4");
    EQ(ALr, 0x21); EQ(BLr, 1); EQ(SPr, 0x1000); EQ(DXr & F_IF, 0); EQ(flags() & F_IF, F_IF);

    env("int3");
    setvec(3, 0); put(lin(HSEG, 0), "B3 03 CF");
    x("CC F4");
    EQ(BLr, 3);

    env("into");
    setvec(4, 0); put(lin(HSEG, 0), "B3 04 CF");
    x("B0 7F 04 01 CE B7 01 F4");
    EQ(BLr, 4); EQ(cpu.r.b[7], 1);
    env("into no OF");
    setvec(4, 0); put(lin(HSEG, 0), "B3 04 CF");
    x("B0 10 04 01 CE F4");
    EQ(BLr, 0);

    env("loop");
    x("B9 05 00 31 C0 40 E2 FD F4");
    EQ(AXr, 5); EQ(CXr, 0);
    env("loopne");
    x("B9 05 00 BB 00 00 43 83 FB 03 E0 FA F4");
    EQ(BXr, 3); EQ(CXr, 2);
    env("loope");
    x("B9 05 00 31 DB 83 FB 00 E1 FB F4");
    EQ(CXr, 0);
    env("jcxz taken");
    x("31 C9 E3 02 B3 01 F4");
    EQ(BLr, 0);
    env("jcxz not taken");
    x("B9 01 00 E3 02 B3 01 F4");
    EQ(BLr, 1);

    env("60-6F alias");
    x("31 C0 B3 00 64 02 B3 01 F4");
    EQ(BLr, 0);
    env("65 alias not taken");
    x("31 C0 B3 00 65 02 B3 01 F4");
    EQ(BLr, 1);
}

static void t_jcc_grid(void)
{
    static const uint8_t pairs[][2] = {
        { 5, 5 }, { 5, 7 }, { 7, 5 }, { 0x80, 1 }, { 0x7F, 0xFF }, { 0xFF, 0x7F }, { 0, 0x80 }, { 3, 0 },
    };
    char hx[64];
    int bad = 0, total = 0;
    env("jcc grid");
    for (unsigned p = 0; p < sizeof pairs / 2; p++)
        for (int cc = 0; cc < 16; cc++) {
            uint32_t a = pairs[p][0], b = pairs[p][1], r = (a - b) & 0xFF;
            int cf = a < b, zf = r == 0, sf = !!(r & 0x80);
            int of = ((long)(int8_t)a - (long)(int8_t)b) != (long)(int8_t)r;
            int pf = par_even(r), want;
            switch (cc >> 1) {
            case 0: want = of; break;
            case 1: want = cf; break;
            case 2: want = zf; break;
            case 3: want = cf | zf; break;
            case 4: want = sf; break;
            case 5: want = pf; break;
            case 6: want = sf != of; break;
            default: want = zf | (sf != of); break;
            }
            want ^= cc & 1;
            env_cpu();
            /* MOV AL,a; MOV BL,1; CMP AL,b; Jcc +2; MOV BL,0; HLT */
            snprintf(hx, sizeof hx, "B0 %02X B3 01 3C %02X %02X 02 B3 00 F4", a, b, 0x70 + cc);
            x(hx);
            total++;
            if (BLr != want) {
                bad++;
                printf("FAIL jcc %X with %X-%X: got %d want %d\n", 0x70 + cc, a, b, BLr, want);
            }
        }
    tname = "jcc grid";
    npass += total - bad; nfail += bad;
}

/* ---------------------------------------------------------------- misc */

static void t_misc(void)
{
    env("esc consumes modrm");
    x("D8 06 34 12 DB E3 B0 01 F4");
    EQ(ALr, 1); EQ(cpu.ip, 9);

    env("wait nop");
    x("9B B0 03 F4");
    EQ(ALr, 3);

    env("f1 lock alias");
    x("F1 40 F0 40 F4");
    EQ(AXr, 2);

    env("flag ops");
    x("F9 F5 FD FA FB F4");
    EQ(flags() & (F_CF | F_DF | F_IF), F_DF | F_IF);

    env("in/out word order");
    io_in[0x40] = 0x12; io_in[0x41] = 0x34;
    x("E5 40 B8 CD AB E7 60 BA 34 12 B8 02 01 EF EC F4");
    EQ(niolog, 7);
    EQ(iolog[0].port, 0x40); EQ(iolog[1].port, 0x41);
    EQ(iolog[2].port, 0x60); EQ(iolog[2].v, 0xCD); EQ(iolog[3].port, 0x61); EQ(iolog[3].v, 0xAB);
    EQ(iolog[4].port, 0x1234); EQ(iolog[4].v, 0x02); EQ(iolog[5].port, 0x1235); EQ(iolog[5].v, 0x01);
    EQ(iolog[6].port, 0x1234); EQ(iolog[6].out, 0);

    env("ip wrap at FFFF");
    put(lin(CODE_SEG, 0xFFFE), "B8 34"); put(lin(CODE_SEG, 0), "12 F4");
    cpu.ip = 0xFFFE;
    CHECK(run());
    EQ(AXr, 0x1234); EQ(cpu.ip, 2);

    env("fetch across page");
    cpu.ip = 0x07FE;
    put(lin(CODE_SEG, 0x07FE), "B8 78 56 F4");
    CHECK(run());
    EQ(AXr, 0x5678);

    env("self-modifying code");
    x("2E C6 06 0B 00 77 90 90 90 90 B0 11 F4");
    EQ(ALr, 0x77);

    env("code in slow page");
    cpu_set_sreg(&cpu, S_CS, 0x0500);
    bus.rd[0x5000 >> PG_SHIFT] = NULL;
    put(0x5000, "B8 AA 55 43 EB 00 F4");
    CHECK(run());
    EQ(AXr, 0x55AA); EQ(BXr, 1); CHECK(slow_reads >= 7);

    env("fe /4 jmp byte");
    mem[dsl(0x10)] = 0x06;
    put(lin(CODE_SEG, 0xFF06), "F4");
    x("FE 26 10 00 F4");                         /* JMP to FF06h (high byte FF) */
    EQ(cpu.ip, 0xFF07);

    env("mov ss shadow");
    cpu.intr = CPU_INTR_IRQ;
    setvec(0x20, 0); put(lin(HSEG, 0), "89 26 00 05 CF");   /* MOV [0500],SP; IRET */
    x("B8 00 30 FB 8E D0 BC 00 08 F4");         /* STI; MOV SS,AX; MOV SP,0800: IRQ only after */
    EQ(rdw(dsl(0x500)), 0x07FA); EQ(acks, 1);
}

/* ---------------------------------------------------------------- interrupts */

static void t_intr(void)
{
    env("irq with IF=0 ignored");
    cpu.intr = CPU_INTR_IRQ;
    setvec(0x20, 0); put(lin(HSEG, 0), "CF");
    x("43 43 F4");
    EQ(BXr, 2); EQ(acks, 0); CHECK(cpu.intr & CPU_INTR_IRQ);

    env("sti shadow then irq");
    cpu.intr = CPU_INTR_IRQ;
    setvec(0x20, 0); put(lin(HSEG, 0), "89 1E 00 05 CF");   /* MOV [0500],BX; IRET */
    x("FB 43 43 F4");
    EQ(rdw(dsl(0x500)), 1); EQ(BXr, 2); EQ(acks, 1); EQ(SPr, 0x1000);

    env("irq vector from ack");
    irq_vec = 0x0E;
    cpu.intr = CPU_INTR_IRQ; cpu_set_flags(&cpu, F_IF);
    setvec(0x0E, 0x10); put(lin(HSEG, 0x10), "B1 EE CF");
    x("90 F4");
    EQ(CLr, 0xEE);

    env("nmi with IF=0");
    cpu.intr = CPU_INTR_NMI;
    setvec(2, 0x10); put(lin(HSEG, 0x10), "FE 06 02 05 CF");
    x("43 F4");
    EQ(mem[dsl(0x502)], 1); EQ(BXr, 1); EQ(cpu.intr & CPU_INTR_NMI, 0);

    env("nmi right after IN");
    nmi_port = 0x28; mem[dsl(0x504)] = 0x77;
    setvec(2, 0x10); put(lin(HSEG, 0x10), "88 1E 04 05 CF");  /* MOV [0504],BL */
    x("E5 28 B3 01 F4");
    EQ(mem[dsl(0x504)], 0); EQ(BLr, 1); EQ(niolog, 2); EQ(iolog[0].port, 0x28); EQ(iolog[1].port, 0x29);

    env("tf trap");
    setvec(1, 0x20);
    put(lin(HSEG, 0x20), "8B EC 8B 76 00 80 66 05 FE FF 06 06 05 CF");
    x("9C 58 80 CC 01 50 9D 43 43 F4");
    EQ(SIr, 8); EQ(rdw(dsl(0x506)), 1); EQ(BXr, 2); EQ(flags() & F_TF, 0);

    env("tf steps every instruction");
    setvec(1, 0x20);
    put(lin(HSEG, 0x20), "FF 06 06 05 CF");      /* count, keep TF */
    x("9C 58 80 CC 01 50 9D 43 43 43 9C 58 80 E4 FE 50 9D 90 90 F4");
    /* trapped after: INC,INC,INC,PUSHF,POP,AND,PUSH,POPF(clears TF) = 8 */
    EQ(rdw(dsl(0x506)), 8); EQ(BXr, 3);

    env("hlt and wake");
    setvec(0x20, 0); put(lin(HSEG, 0), "CF");
    code("FB F4 B9 05 00 F4");
    CHECK(run());
    EQ(cpu.ip, 2);
    EQ(cpu_run(&cpu, 1234), 1234);
    CHECK(cpu.halted);
    cpu.intr |= CPU_INTR_IRQ;
    cpu_run(&cpu, 1000);
    EQ(CXr, 5); CHECK(cpu.halted); EQ(acks, 1); EQ(cpu.ip, 6);

    env("hlt woken by nmi with IF=0");
    setvec(2, 0); put(lin(HSEG, 0), "CF");
    code("F4 B9 06 00 F4");
    CHECK(run());
    cpu.intr |= CPU_INTR_NMI;
    cpu_run(&cpu, 1000);
    EQ(CXr, 6);

    env("stop");
    code("E6 F0 43 F4");
    EQ(cpu_run(&cpu, 1000), 10);
    EQ(BXr, 0); EQ(cpu.ip, 2);
    EQ(cpu_run(&cpu, 1000), 0);                  /* STOP still set: returns at once */
    cpu.intr = 0;
    CHECK(run());
    EQ(BXr, 1);

    /* Real 8086/8088: an interrupted REP resumes at the LAST prefix only
     * (docs/resolved.md R7 item 2); the other prefixes are lost. */
    env("rep es: movsw interrupted resumes at the last prefix");
    {
        int i, ok = 1;
        uint32_t pg = esl(0x200) >> PG_SHIFT;
        bus.rd[pg] = NULL; bus.wr[pg] = NULL;    /* ES page through the slow path */
        for (i = 0; i < 8; i++) { wrw(esl(0x100 + 2 * i), (uint16_t)(0xE000 + i)); wrw(dsl(0x100 + 2 * i), 0xDDDD); }
        nmi_at_write = 5;                        /* NMI during iteration 3 */
        setvec(2, 0x10);
        put(lin(HSEG, 0x10), "8B EC 8B 46 00 A3 0A 05 FF 06 08 05 CF");
        x("BE 00 01 BF 00 02 B9 08 00 F3 26 A5 F4");
        /* 3 elements by REP, NMI returns to 26 (ES: MOVSW, no REP): one more */
        for (i = 0; i < 4; i++) if (rdw(esl(0x200 + 2 * i)) != 0xE000 + i) ok = 0;
        for (i = 4; i < 8; i++) if (rdw(esl(0x200 + 2 * i)) != 0) ok = 0;
        CHECK(ok);
        EQ(CXr, 5); EQ(SIr, 0x108); EQ(DIr, 0x208);
        EQ(rdw(dsl(0x508)), 1); EQ(rdw(dsl(0x50A)), 0x0A);
    }

    env("es: rep movsw interrupted loses the override");
    {
        int i, ok = 1;
        uint32_t pg = esl(0x200) >> PG_SHIFT;
        bus.rd[pg] = NULL; bus.wr[pg] = NULL;
        for (i = 0; i < 8; i++) { wrw(esl(0x100 + 2 * i), (uint16_t)(0xE000 + i)); wrw(dsl(0x100 + 2 * i), 0xDDDD); }
        nmi_at_write = 5;
        setvec(2, 0x10);
        put(lin(HSEG, 0x10), "8B EC 8B 46 00 A3 0A 05 FF 06 08 05 CF");
        x("BE 00 01 BF 00 02 B9 08 00 26 F3 A5 F4");
        /* resumes at F3 (REP MOVSW): the rest of the copy reads DS:SI */
        for (i = 0; i < 3; i++) if (rdw(esl(0x200 + 2 * i)) != 0xE000 + i) ok = 0;
        for (i = 3; i < 8; i++) if (rdw(esl(0x200 + 2 * i)) != 0xDDDD) ok = 0;
        CHECK(ok);
        EQ(CXr, 0); EQ(SIr, 0x110); EQ(DIr, 0x210);
        EQ(rdw(dsl(0x508)), 1); EQ(rdw(dsl(0x50A)), 0x0A);
    }

    env("es: rep movsw in tiny slices keeps every prefix");
    {
        int i, ok = 1, calls = 0;
        for (i = 0; i < 64; i++) { wrw(esl(0x100 + 2 * i), (uint16_t)(0xE000 + i)); wrw(dsl(0x100 + 2 * i), 0xDDDD); }
        code("BE 00 01 BF 00 02 B9 40 00 26 F3 A5 F4");
        while (!cpu.halted && calls < 10000) { cpu_run(&cpu, 40); calls++; }
        for (i = 0; i < 64; i++) if (rdw(esl(0x200 + 2 * i)) != 0xE000 + i) ok = 0;
        CHECK(ok); CHECK(calls > 20); EQ(CXr, 0);
    }

    env("es: rep movsw, irq between slices returns to the last prefix");
    {
        int i, ok = 1, n;
        setvec(0x20, 0x10);
        put(lin(HSEG, 0x10), "8B EC 8B 46 00 A3 0A 05 FF 06 08 05 CF");
        cpu_set_flags(&cpu, F_IF);
        for (i = 0; i < 64; i++) { wrw(esl(0x100 + 2 * i), (uint16_t)(0xE000 + i)); wrw(dsl(0x100 + 2 * i), 0xDDDD); }
        code("BE 00 01 BF 00 02 B9 40 00 26 F3 A5 F4");
        cpu_run(&cpu, 200);                      /* slice ends inside the REP */
        EQ(cpu.ip, 9);                           /* restart point: first prefix */
        n = 64 - CXr;
        CHECK(n > 0 && n < 64);
        cpu.intr |= CPU_INTR_IRQ;
        CHECK(run());
        EQ(rdw(dsl(0x50A)), 0x0A);               /* IRQ returned to F3 */
        for (i = 0; i < n; i++) if (rdw(esl(0x200 + 2 * i)) != 0xE000 + i) ok = 0;
        for (i = n; i < 64; i++) if (rdw(esl(0x200 + 2 * i)) != 0xDDDD) ok = 0;
        CHECK(ok); EQ(CXr, 0);
    }

    /* TF=1: one trap after the whole REP, whatever the slice size
     * (handler: [50A] = pushed IP, [50C] = CX, [506]++, clear TF). */
    env("tf rep stosb in small slices traps once");
    {
        int calls = 0, ok = 1;
        setvec(1, 0x20);
        put(lin(HSEG, 0x20), "8B EC 8B 46 00 A3 0A 05 89 0E 0C 05 FF 06 06 05 80 66 05 FE CF");
        code("BF 00 00 B9 E8 03 9C 58 80 CC 01 50 9D F3 AA F4");
        while (!cpu.halted && calls < 10000) { cpu_run(&cpu, 200); calls++; }
        /* AL = low byte of the flags word that set TF (the handler clobbers AX) */
        for (int i = 1; i < 1000; i++) if (mem[esl((uint16_t)i)] != mem[esl(0)]) ok = 0;
        CHECK(ok); CHECK(mem[esl(0)] & 2); EQ(mem[esl(1000)], 0); CHECK(calls > 10);
        EQ(rdw(dsl(0x506)), 1); EQ(rdw(dsl(0x50A)), 0x0F); EQ(rdw(dsl(0x50C)), 0);
        EQ(CXr, 0); EQ(DIr, 1000);
    }

    env("tf rep stosb: irq mid-rep is taken, trap still once");
    {
        int calls = 0;
        setvec(1, 0x20);
        put(lin(HSEG, 0x20), "8B EC 8B 46 00 A3 0A 05 89 0E 0C 05 FF 06 06 05 80 66 05 FE CF");
        setvec(0x20, 0x40); put(lin(HSEG, 0x40), "FF 06 0E 05 CF");
        cpu_set_flags(&cpu, F_IF);
        code("BF 00 00 B9 E8 03 9C 58 80 CC 01 50 9D F3 AA F4");
        cpu_run(&cpu, 300);
        CHECK(CXr > 0 && CXr < 1000);
        cpu.intr |= CPU_INTR_IRQ;
        while (!cpu.halted && calls < 10000) { cpu_run(&cpu, 200); calls++; }
        EQ(acks, 1); EQ(rdw(dsl(0x50E)), 1);
        EQ(rdw(dsl(0x506)), 1); EQ(rdw(dsl(0x50A)), 0x0F); EQ(rdw(dsl(0x50C)), 0);
        EQ(CXr, 0);
    }

    /* 8086/8088: any segment register load holds off interrupts for one
     * instruction. The slice ends right after the load; the IRQ raised
     * then must wait for the next instruction (INC BX). */
    env("shadow after mov ds");
    setvec(0x20, 0); put(lin(HSEG, 0), "89 1E 00 05 CF");   /* MOV [0500],BX */
    cpu_set_flags(&cpu, F_IF);
    code("B8 00 30 8E D8 43 43 F4");
    cpu_run(&cpu, 1); cpu_run(&cpu, 1);
    EQ(cpu.ip, 5);
    cpu.intr |= CPU_INTR_IRQ;
    CHECK(run());
    EQ(rdw(dsl(0x500)), 1); EQ(BXr, 2); EQ(acks, 1);

    env("shadow after pop es");
    setvec(0x20, 0); put(lin(HSEG, 0), "89 1E 00 05 CF");
    cpu_set_flags(&cpu, F_IF);
    code("06 07 43 43 F4");
    cpu_run(&cpu, 1); cpu_run(&cpu, 1);
    EQ(cpu.ip, 2);
    cpu.intr |= CPU_INTR_IRQ;
    CHECK(run());
    EQ(rdw(dsl(0x500)), 1); EQ(BXr, 2); EQ(acks, 1);

    env("rep stosb in tiny slices");
    {
        int calls = 0, ok = 1;
        code("B0 5A BF 00 00 B9 E8 03 F3 AA F4");
        while (!cpu.halted && calls < 10000) { cpu_run(&cpu, 50); calls++; }
        for (int i = 0; i < 1000; i++) if (mem[esl((uint16_t)i)] != 0x5A) ok = 0;
        CHECK(ok); CHECK(calls > 100); EQ(CXr, 0); EQ(DIr, 1000); EQ(mem[esl(1000)], 0);
    }

    env("rep stos irq mid-way");
    {
        int ok = 1;
        setvec(0x20, 0); put(lin(HSEG, 0), "FF 06 0C 05 CF");
        cpu_set_flags(&cpu, F_IF);
        code("B8 11 22 BF 00 00 B9 64 00 F3 AB F4");
        cpu_run(&cpu, 400);                      /* part of the REP */
        CHECK(CXr > 0 && CXr < 100);
        cpu.intr |= CPU_INTR_IRQ;
        CHECK(run());
        for (int i = 0; i < 100; i++) if (rdw(esl((uint16_t)(2 * i))) != 0x2211) ok = 0;
        CHECK(ok); EQ(rdw(dsl(0x50C)), 1); EQ(CXr, 0);
    }
}

/* ---------------------------------------------------------------- cycles */

static void t_cycles(void)
{
    env("cycles loop");
    code("B9 0A 00 E2 FE E6 F0");
    EQ(cpu_run(&cpu, 100000), 4 + 9 * 17 + 5 + 10);

    env("cycles rep stosw");
    code("B9 64 00 F3 AB E6 F0");
    EQ(cpu_run(&cpu, 100000), 4 + 2 + 9 + 14 * 100 + 10);

    env("cycles in");
    code("EC E4 10 E6 F0");
    EQ(cpu_run(&cpu, 1000), 8 + 10 + 10);

    env("cycles int");
    setvec(0x20, 0); put(lin(HSEG, 0), "E6 F0");
    code("CD 20");
    EQ(cpu_run(&cpu, 1000), 71 + 10);           /* 8088 INT n = 71 */

    env("cycles int 3");
    setvec(3, 0); put(lin(HSEG, 0), "E6 F0");
    code("CC");
    EQ(cpu_run(&cpu, 1000), 72 + 10);

    env("cycles into taken");
    setvec(4, 0); put(lin(HSEG, 0), "E6 F0");
    cpu_set_flags(&cpu, F_OF);
    code("CE");
    EQ(cpu_run(&cpu, 1000), 73 + 10);

    env("cycles nmi entry");
    setvec(2, 0); put(lin(HSEG, 0), "E6 F0");
    cpu.intr = CPU_INTR_NMI;
    code("90");
    EQ(cpu_run(&cpu, 1000), 71 + 10);

    env("cycles irq entry");
    setvec(0x20, 0); put(lin(HSEG, 0), "E6 F0");
    cpu.intr = CPU_INTR_IRQ; cpu_set_flags(&cpu, F_IF);
    code("90");
    EQ(cpu_run(&cpu, 1000), 71 + 10 + 10);     /* + two INTA cycles */

    env("cycles shift cl");
    code("B1 05 D2 E0 E6 F0");
    EQ(cpu_run(&cpu, 1000), 4 + 8 + 20 + 10);

    env("cycles ea + override");
    code("26 8B 47 02 E6 F0");                   /* MOV AX,ES:[BX+2]: prefix 2 + 12 + EA 9 */
    EQ(cpu_run(&cpu, 1000), 2 + 12 + 9 + 10);    /* override charged once */

    env("cycles moffs + override");
    code("26 A0 00 01 E6 F0");                   /* MOV AL,ES:[0100]: 2 + 10 */
    EQ(cpu_run(&cpu, 1000), 2 + 10 + 10);

    env("cycles mul within range");
    code("F6 E3 E6 F0");
    {
        int32_t c = cpu_run(&cpu, 1000) - 10;
        CHECK(c >= 70 && c <= 77);
    }

    env("clock accumulates");
    code("90 90 E6 F0");
    cpu_run(&cpu, 1000);
    EQ(cpu.clock, 16);

    env("budget boundary");
    code("90 90 90 90 90 90 F4");
    EQ(cpu_run(&cpu, 7), 9);                     /* stops at the first boundary past 7 */
    EQ(cpu.ip, 3);
}

/* ---------------------------------------------------------------- disasm */

static void t_disasm(void)
{
    char b[80];
    int n;
    env("disasm");
    put(0x1000, "B8 34 12");
    n = cpu_disasm(&bus, 0x0100, 0, b, sizeof b); EQ(n, 3); CHECK(strcmp(b, "MOV AX,1234") == 0);
    put(0x1000, "26 8B 47 02");
    n = cpu_disasm(&bus, 0x0100, 0, b, sizeof b); EQ(n, 4); CHECK(strcmp(b, "MOV AX,ES:[BX+02]") == 0);
    put(0x1000, "F3 AB");
    n = cpu_disasm(&bus, 0x0100, 0, b, sizeof b); EQ(n, 2); CHECK(strcmp(b, "REP STOSW") == 0);
    put(0x1000, "81 3F AA 55");
    n = cpu_disasm(&bus, 0x0100, 0, b, sizeof b); EQ(n, 4); CHECK(strcmp(b, "CMP WORD [BX],55AA") == 0);
    put(0x1000, "E8 FD FF");
    n = cpu_disasm(&bus, 0x0100, 0, b, sizeof b); EQ(n, 3); CHECK(strcmp(b, "CALL 0000") == 0);
    put(0x1000, "D3 E8");
    n = cpu_disasm(&bus, 0x0100, 0, b, sizeof b); EQ(n, 2); CHECK(strcmp(b, "SHR AX,CL") == 0);
    put(0x1000, "C4 5E FE");
    n = cpu_disasm(&bus, 0x0100, 0, b, sizeof b); EQ(n, 3); CHECK(strcmp(b, "LES BX,[BP-02]") == 0);
}

int main(void)
{
    t_mov();
    t_alu_hand();
    t_alu_grid();
    t_incdec();
    t_shift_hand();
    t_shift_grid();
    t_muldiv();
    t_bcd();
    t_string();
    t_wrap();
    t_stack();
    t_flow();
    t_jcc_grid();
    t_misc();
    t_intr();
    t_cycles();
    t_disasm();
    printf("test-cpu: %d passed, %d failed\n", npass, nfail);
    return nfail ? 1 : 0;
}
