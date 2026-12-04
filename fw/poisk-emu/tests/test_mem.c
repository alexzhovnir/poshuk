/* Poisk-1 emulator: memory extension tests (EMS + UMB, docs/memory.md).
 * Env: POISK_BIOS / POISK_BIOS89 = paths of the 1991 / 1989 ROMs
 *      (default: archive copies), POISK_SKIP_BOOT = 1 skips the ROM boots. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "machine.h"

static int g_fail, g_pass;

#define CHECK(cond) do { if (cond) g_pass++; else { g_fail++; \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_EQ(a, b) do { long long _a = (long long)(a), _b = (long long)(b); \
    if (_a == _b) g_pass++; else { g_fail++; \
    printf("FAIL %s:%d: %s = %lld, want %lld\n", __FILE__, __LINE__, #a, _a, _b); } } while (0)

static uint8_t fake_rom[8192];

static Machine *make(int mem_kb, int no_xv)
{
    memset(fake_rom, 0x90, sizeof fake_rom);
    fake_rom[0x1FF0] = 0xFA;           /* FFFF0: CLI; HLT; JMP $-1 */
    fake_rom[0x1FF1] = 0xF4;
    fake_rom[0x1FF2] = 0xEB; fake_rom[0x1FF3] = 0xFD;
    MachineConfig cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.bios = fake_rom;
    cfg.bios_len = sizeof fake_rom;
    cfg.ram_kb = 640;
    cfg.mem_kb = mem_kb;
    cfg.no_xv = no_xv;
    return machine_create(&cfg);
}

static uint8_t rd(Machine *m, uint32_t a) { return bus_rd8(machine_bus(m), a); }
static void wr(Machine *m, uint32_t a, uint8_t v) { bus_wr8(machine_bus(m), a, v); }
static uint8_t in(Machine *m, uint16_t p) { return bus_io_in8(m, p); }
static void out(Machine *m, uint16_t p, uint8_t v) { bus_io_out8(m, p, v); }

static void test_count(void)
{
    static const int mem[] = { 1024, 2048, 4096 };
    static const int pages[] = { 19, 83, 211 };
    for (int i = 0; i < 3; i++) {
        Machine *m = make(mem[i], 0);
        CHECK(m != NULL);
        if (!m) continue;
        CHECK_EQ(in(m, EMS_PORT_CNT), pages[i]);
        CHECK_EQ(machine_ems_pages(m), pages[i]);
        out(m, EMS_PORT_CNT, 0x12);                     /* read-only */
        CHECK_EQ(in(m, EMS_PORT_CNT), pages[i]);
        machine_destroy(m);
    }
    Machine *m = make(0, 0);                             /* no extension */
    CHECK_EQ(machine_ems_pages(m), -1);
    CHECK_EQ(in(m, EMS_PORT_CNT), 0xFF);
    CHECK_EQ(in(m, EMS_PORT), 0xFF);
    CHECK_EQ(rd(m, UMB_LO_BASE), 0xFF);
    machine_destroy(m);
}

static void test_regs(void)
{
    Machine *m = make(2048, 0);
    for (int w = 0; w < 4; w++) CHECK_EQ(in(m, EMS_PORT + w), 0xFF);   /* reset: off */
    for (int w = 0; w < 4; w++) out(m, (uint16_t)(EMS_PORT + w), (uint8_t)(0x10 + w));
    for (int w = 0; w < 4; w++) CHECK_EQ(in(m, EMS_PORT + w), 0x10 + w);
    out(m, EMS_PORT, 0x5A);                              /* driver probe: 5Ah reads back */
    CHECK_EQ(in(m, EMS_PORT), 0x5A);                     /* (out of range, still read back) */
    machine_reset(m);
    for (int w = 0; w < 4; w++) CHECK_EQ(in(m, EMS_PORT + w), 0xFF);
    machine_destroy(m);
}

static void test_mapping(void)
{
    Machine *m = make(2048, 0);
    /* reset: window off, reads FFh, writes dropped */
    for (uint32_t a = EMS_BASE; a < EMS_BASE + 0x10000u; a += 0x7FF) CHECK_EQ(rd(m, a), 0xFF);
    wr(m, EMS_BASE + 5, 0x12);
    CHECK_EQ(rd(m, EMS_BASE + 5), 0xFF);

    /* page 3 in window 0: fill, then move it to window 2 */
    out(m, EMS_PORT, 3);
    CHECK_EQ(rd(m, EMS_BASE), 0x00);                     /* pool zeroed at create */
    for (uint32_t o = 0; o < EMS_PAGE; o += 0x800) {
        wr(m, EMS_BASE + o, (uint8_t)(o >> 11));
        wr(m, EMS_BASE + o + 0x7FF, (uint8_t)(0xA0 + (o >> 11)));
    }
    out(m, EMS_PORT, 4);                                 /* other page: different content */
    CHECK_EQ(rd(m, EMS_BASE + 0x800), 0x00);
    wr(m, EMS_BASE + 0x800, 0x77);
    out(m, EMS_PORT + 2, 3);
    for (uint32_t o = 0; o < EMS_PAGE; o += 0x800) {
        CHECK_EQ(rd(m, EMS_BASE + 2 * EMS_PAGE + o), o >> 11);
        CHECK_EQ(rd(m, EMS_BASE + 2 * EMS_PAGE + o + 0x7FF), 0xA0 + (o >> 11));
    }
    CHECK_EQ(rd(m, EMS_BASE + 0x800), 0x77);             /* window 0 still page 4 */
    out(m, EMS_PORT, 3);
    CHECK_EQ(rd(m, EMS_BASE + 0x800), 1);

    /* two windows on one page alias */
    wr(m, EMS_BASE + 0x1234, 0xC3);
    CHECK_EQ(rd(m, EMS_BASE + 2 * EMS_PAGE + 0x1234), 0xC3);
    wr(m, EMS_BASE + 2 * EMS_PAGE + 0x3FFF, 0x3C);
    CHECK_EQ(rd(m, EMS_BASE + 0x3FFF), 0x3C);
    CHECK_EQ(machine_peek(m, EMS_BASE + 0x1234), 0xC3);  /* peek sees the window */

    /* last page OK, one past it = off */
    out(m, EMS_PORT + 3, 82);
    wr(m, EMS_BASE + 3 * EMS_PAGE, 0x82);
    CHECK_EQ(rd(m, EMS_BASE + 3 * EMS_PAGE), 0x82);
    out(m, EMS_PORT + 3, 83);
    CHECK_EQ(in(m, EMS_PORT + 3), 83);
    CHECK_EQ(rd(m, EMS_BASE + 3 * EMS_PAGE), 0xFF);
    wr(m, EMS_BASE + 3 * EMS_PAGE, 0x11);
    CHECK_EQ(machine_peek(m, EMS_BASE + 3 * EMS_PAGE), 0xFF);
    out(m, EMS_PORT + 3, 0xFE);                          /* > last page */
    CHECK_EQ(rd(m, EMS_BASE + 3 * EMS_PAGE + 0x2000), 0xFF);
    out(m, EMS_PORT + 3, 82);                            /* dropped writes did not land */
    CHECK_EQ(rd(m, EMS_BASE + 3 * EMS_PAGE), 0x82);

    /* FFh = off; page contents survive */
    out(m, EMS_PORT + 2, 0xFF);
    CHECK_EQ(rd(m, EMS_BASE + 2 * EMS_PAGE + 0x1234), 0xFF);
    out(m, EMS_PORT + 1, 3);
    CHECK_EQ(rd(m, EMS_BASE + EMS_PAGE + 0x1234), 0xC3);

    /* neighbours untouched: conventional RAM below, UMB above */
    wr(m, 0x9FFFF, 0x5A);
    CHECK_EQ(rd(m, 0x9FFFF), 0x5A);
    CHECK_EQ(rd(m, UMB_LO_BASE), 0x00);

    /* reset turns the windows off; pages keep their data */
    machine_reset(m);
    CHECK_EQ(rd(m, EMS_BASE + 0x1234), 0xFF);
    out(m, EMS_PORT, 3);
    CHECK_EQ(rd(m, EMS_BASE + 0x1234), 0xC3);
    machine_destroy(m);

    /* 4 MB: page 210 is the last */
    m = make(4096, 0);
    out(m, EMS_PORT, 210);
    wr(m, EMS_BASE + 0x3FFF, 0xD2);
    CHECK_EQ(rd(m, EMS_BASE + 0x3FFF), 0xD2);
    out(m, EMS_PORT, 211);
    CHECK_EQ(rd(m, EMS_BASE + 0x3FFF), 0xFF);
    machine_destroy(m);
}

static void test_umb(void)
{
    Machine *m = make(1024, 0);
    static const uint32_t umb[][2] = { { UMB_LO_BASE, UMB_LO_SIZE }, { UMB_HI_BASE, UMB_HI_SIZE } };
    for (int i = 0; i < 2; i++) {
        uint32_t b = umb[i][0], n = umb[i][1];
        for (uint32_t a = b; a < b + n; a += 0x400) CHECK_EQ(rd(m, a), 0x00);  /* zeroed */
        wr(m, b, 0x55); wr(m, b + 1, 0xAA);              /* a fake 55 AA ROM signature */
        wr(m, b + n - 1, 0x42);
        CHECK_EQ(rd(m, b), 0x55);
        CHECK_EQ(rd(m, b + n - 1), 0x42);
        CHECK_EQ(machine_peek(m, b + n - 1), 0x42);
    }
    /* edges stay what they were */
    CHECK_EQ(rd(m, VRAM_BASE), machine_vram(m)[0]);
    CHECK_EQ(rd(m, 0xFC000), 0xFF);                      /* reserved, not RAM */
    wr(m, 0xFC000, 0x00);
    CHECK_EQ(rd(m, 0xFC000), 0xFF);
    CHECK_EQ(rd(m, 0xFE000), fake_rom[0]);               /* BIOS */
    /* the conventional/EMS/UMB contents do not share memory */
    out(m, EMS_PORT, 0);
    CHECK_EQ(rd(m, EMS_BASE), 0x00);
    wr(m, EMS_BASE, 0x99);
    CHECK_EQ(rd(m, UMB_LO_BASE), 0x55);
    CHECK_EQ(rd(m, UMB_HI_BASE), 0x55);
    /* reset zeroes the UMB */
    machine_reset(m);
    CHECK_EQ(rd(m, UMB_LO_BASE), 0x00);
    CHECK_EQ(rd(m, UMB_HI_BASE + 1), 0x00);
    CHECK_EQ(rd(m, UMB_HI_BASE + UMB_HI_SIZE - 1), 0x00);
    machine_destroy(m);
}

static void test_no_xv(void)
{
    Machine *m = make(2048, 1);
    CHECK_EQ(machine_ems_pages(m), -1);
    for (int p = 0; p < 5; p++) CHECK_EQ(in(m, (uint16_t)(EMS_PORT + p)), 0xFF);
    out(m, EMS_PORT, 0x5A);
    CHECK_EQ(in(m, EMS_PORT), 0xFF);
    out(m, EMS_PORT, 0);
    static const uint32_t addrs[] = { EMS_BASE, EMS_BASE + 0xFFFF, UMB_LO_BASE, UMB_LO_BASE + UMB_LO_SIZE - 1,
                                      UMB_HI_BASE, UMB_HI_BASE + UMB_HI_SIZE - 1 };
    for (int i = 0; i < 6; i++) {
        wr(m, addrs[i], 0x00);
        CHECK_EQ(rd(m, addrs[i]), 0xFF);
        CHECK_EQ(machine_peek(m, addrs[i]), 0xFF);
    }
    machine_destroy(m);
}

/* Real-CPU check: code in conventional RAM maps a page, writes through
 * the window, remaps, and reads back (OUT invalidates nothing it should not). */
static void test_cpu(void)
{
    Machine *m = make(2048, 0);
    static const uint8_t prog[] = {
        0xBA, 0x08, 0x02,       /* mov dx,208h */
        0xB0, 0x05,             /* mov al,5 */
        0xEE,                   /* out dx,al */
        0xB8, 0x00, 0xA0,       /* mov ax,A000h */
        0x8E, 0xC0,             /* mov es,ax */
        0x26, 0xC6, 0x06, 0x10, 0x00, 0x6B,   /* mov byte [es:10h],6Bh */
        0x42,                   /* inc dx (209h) */
        0xB0, 0x05,             /* mov al,5 */
        0xEE,                   /* out dx,al: page 5 in window 1 too */
        0x26, 0xA0, 0x10, 0x40, /* mov al,[es:4010h] */
        0xA2, 0x00, 0x05,       /* mov [500h],al */
        0xF4,                   /* hlt */
    };
    Cpu *c = machine_cpu(m);
    for (size_t i = 0; i < sizeof prog; i++) bus_wr8(machine_bus(m), 0x1000 + (uint32_t)i, prog[i]);
    cpu_set_sreg(c, S_CS, 0x0100);
    c->ip = 0;
    c->halted = 0;
    machine_run_clocks(m, 2000);
    CHECK_EQ(machine_peek(m, 0x500), 0x6B);
    CHECK_EQ(in(m, EMS_PORT + 1), 5);
    machine_destroy(m);
}

static uint8_t *load_file(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *p = n > 0 ? malloc((size_t)n) : NULL;
    if (p && fread(p, 1, (size_t)n, f) != (size_t)n) { free(p); p = NULL; }
    fclose(f);
    *len = p ? (size_t)n : 0;
    return p;
}

/* POST must report the same memory with and without the extension: the
 * windows are off at reset, so the RAM probe stops at A0000. */
static int boot_mem(const uint8_t *rom, size_t len, int ram_kb, int mem_kb, int no_xv)
{
    MachineConfig cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.bios = rom; cfg.bios_len = len;
    cfg.ram_kb = ram_kb; cfg.mem_kb = mem_kb; cfg.no_xv = no_xv;
    Machine *m = machine_create(&cfg);
    if (!m) return -1;
    machine_run_clocks(m, 4 * POISK_CPU_HZ);
    int kb = machine_peek(m, 0x413) | (machine_peek(m, 0x414) << 8);
    machine_destroy(m);
    return kb;
}

static void test_boot(void)
{
    const char *skip = getenv("POISK_SKIP_BOOT");
    if (skip && *skip == '1') { printf("  boot: skipped\n"); return; }
    const char *env[2] = { getenv("POISK_BIOS"), getenv("POISK_BIOS89") };
    const char *def[2] = { "../../../poisk-1/archive/refs/koshovyi_Poisk1/Data/poisk1_1991.BIN",
                           "../../../poisk-1/archive/refs/koshovyi_Poisk1/Data/poisk1_1989.bin" };
    for (int r = 0; r < 2; r++) {
        const char *path = env[r] ? env[r] : def[r];
        size_t len;
        uint8_t *rom = load_file(path, &len);
        if (!rom) { printf("  boot: no ROM at %s, skipped\n", path); continue; }
        int base640 = boot_mem(rom, len, 640, 0, 0);
        int base96 = boot_mem(rom, len, 96, 0, 0);
        int k[5] = { boot_mem(rom, len, 640, 1024, 0), boot_mem(rom, len, 640, 2048, 0),
                     boot_mem(rom, len, 640, 4096, 0), boot_mem(rom, len, 96, 2048, 0),
                     boot_mem(rom, len, 640, 2048, 1) };
        printf("  boot %s: mem 640/none %d, 96/none %d, 640/1M %d, 640/2M %d, 640/4M %d, 96/2M %d, no-xv %d\n",
               r ? "1989" : "1991", base640, base96, k[0], k[1], k[2], k[3], k[4]);
        if (!r) CHECK_EQ(base640, 640);              /* the 1989 POST counts 608 */
        CHECK_EQ(base96, 96);
        CHECK_EQ(k[0], base640);
        CHECK_EQ(k[1], base640);
        CHECK_EQ(k[2], base640);
        CHECK_EQ(k[3], base96);
        CHECK_EQ(k[4], base640);
        free(rom);
    }
}

int main(void)
{
    test_count();
    test_regs();
    test_mapping();
    test_umb();
    test_no_xv();
    test_cpu();
    test_boot();
    printf("test_mem: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
