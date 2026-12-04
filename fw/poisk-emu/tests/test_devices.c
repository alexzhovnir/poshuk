/* Poisk-1 emulator: unit tests for PIC/PIT/PPI and the machine.
 * Env: POISK_BIOS = path of the 1991 ROM (default: archive copy).
 *      POISK_SKIP_BOOT = 1 skips the real-ROM boot test. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "devices.h"
#include "machine.h"
#include "video.h"
/* cards.h repeats the Machine typedef of machine.h (C11 only). */
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wtypedef-redefinition"
#endif
#include "cards.h"
#if defined(__clang__)
#pragma clang diagnostic pop
#endif

static int g_fail, g_pass;

#define CHECK(cond) do { if (cond) g_pass++; else { g_fail++; \
    printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_EQ(a, b) do { long long _a = (long long)(a), _b = (long long)(b); \
    if (_a == _b) g_pass++; else { g_fail++; \
    printf("FAIL %s:%d: %s = %lld, want %lld\n", __FILE__, __LINE__, #a, _a, _b); } } while (0)

/* ---------------- PIC ---------------- */

static void pic_init(Pic *p)
{
    pic_reset(p);
    p->imr = 0x5A;
    pic_write(p, 0, 0x13);   /* ICW1: edge, single, ICW4 */
    pic_write(p, 1, 0x08);   /* ICW2 */
    pic_write(p, 1, 0x09);   /* ICW4 */
}

static void test_pic(void)
{
    Pic p;
    pic_init(&p);
    CHECK_EQ(p.imr, 0);                 /* ICW1 clears IMR */
    CHECK_EQ(p.icw_step, 0);
    CHECK_EQ(p.vbase, 0x08);
    CHECK(!pic_pending(&p));

    /* edge: rising sets IRR, holding high does not retrigger */
    pic_set_line(&p, 0, 1);
    CHECK(pic_pending(&p));
    CHECK_EQ(pic_read(&p, 0), 0x01);
    CHECK_EQ(pic_ack(&p), 0x08);
    CHECK_EQ(p.isr, 0x01);
    pic_set_line(&p, 0, 1);
    CHECK(!pic_pending(&p));

    /* lower priority request waits for EOI */
    pic_set_line(&p, 6, 1);
    CHECK(!pic_pending(&p));
    pic_write(&p, 0, 0x20);             /* non-specific EOI */
    CHECK_EQ(p.isr, 0);
    CHECK(pic_pending(&p));
    CHECK_EQ(pic_ack(&p), 0x0E);

    /* higher priority nests over IRQ6 in service */
    pic_set_line(&p, 0, 0);
    pic_set_line(&p, 0, 1);
    CHECK(pic_pending(&p));
    CHECK_EQ(pic_ack(&p), 0x08);
    CHECK_EQ(p.isr, 0x41);
    pic_write(&p, 0, 0x0B);             /* OCW3: read ISR */
    CHECK_EQ(pic_read(&p, 0), 0x41);
    pic_write(&p, 0, 0x0A);             /* back to IRR */
    pic_write(&p, 0, 0x20);
    CHECK_EQ(p.isr, 0x40);
    pic_write(&p, 0, 0x20);
    CHECK_EQ(p.isr, 0);
    pic_write(&p, 0, 0x20);             /* EOI with empty ISR: no-op */
    CHECK_EQ(p.isr, 0);
    CHECK_EQ(p.irr, 0);

    /* simultaneous requests: priority order */
    pic_set_line(&p, 0, 0); pic_set_line(&p, 6, 0);
    pic_set_line(&p, 6, 1); pic_set_line(&p, 3, 1); pic_set_line(&p, 0, 1);
    CHECK_EQ(pic_ack(&p), 0x08);
    pic_write(&p, 0, 0x20);
    CHECK_EQ(pic_ack(&p), 0x0B);
    pic_write(&p, 0, 0x63);             /* specific EOI 3 */
    CHECK_EQ(p.isr, 0);
    CHECK_EQ(pic_ack(&p), 0x0E);
    pic_write(&p, 0, 0x20);

    /* mask */
    pic_write(&p, 1, 0x01);
    CHECK_EQ(pic_read(&p, 1), 0x01);
    pic_set_line(&p, 0, 0); pic_set_line(&p, 0, 1);
    CHECK(!pic_pending(&p));
    pic_write(&p, 1, 0x00);
    CHECK(pic_pending(&p));
    /* spurious */
    pic_ack(&p);
    pic_write(&p, 0, 0x20);
    CHECK_EQ(pic_ack(&p), 0x0F);
    CHECK_EQ(p.isr, 0);
}

/* ---------------- PIT ---------------- */

static void pit_load(Pit *p, int ch, uint8_t ctrl, uint16_t n, uint64_t t)
{
    pit_write(p, 3, ctrl, t);
    pit_write(p, ch, (uint8_t)n, t);
    pit_write(p, ch, (uint8_t)(n >> 8), t);
}

static uint16_t pit_rd16(Pit *p, int ch, uint64_t t)
{
    uint16_t lo = pit_read(p, ch, t);
    return (uint16_t)(lo | (pit_read(p, ch, t) << 8));
}

static void test_pit(void)
{
    Pit p;
    pit_reset(&p);

    /* mode 0: OUT low after the mode word, high N+1 clocks after the write */
    pit_write(&p, 3, 0x30, 0);
    CHECK_EQ(pit_out(&p, 0, 0), 0);
    pit_write(&p, 0, 10, 100);
    pit_write(&p, 0, 0, 100);
    CHECK_EQ(pit_out(&p, 0, 100), 0);
    CHECK_EQ(pit_out(&p, 0, 110), 0);
    CHECK_EQ(pit_out(&p, 0, 111), 1);
    CHECK_EQ(pit_out(&p, 0, 5000), 1);
    CHECK_EQ(pit_next_rise(&p, 0, 100), 111);
    CHECK_EQ(pit_next_rise(&p, 0, 111), UINT64_MAX);
    CHECK_EQ(pit_rd16(&p, 0, 105), 6);
    /* first byte of a new count stops it and drives OUT low */
    pit_write(&p, 0, 5, 200);
    CHECK_EQ(pit_out(&p, 0, 200), 0);
    CHECK_EQ(pit_next_rise(&p, 0, 200), UINT64_MAX);
    pit_write(&p, 0, 0, 210);
    CHECK_EQ(pit_next_rise(&p, 0, 210), 216);

    /* mode 2, N = 5: low for one clock, period 5 */
    pit_load(&p, 0, 0x34, 5, 0);       /* loaded at t = 1 */
    CHECK_EQ(pit_out(&p, 0, 1), 1);
    CHECK_EQ(pit_out(&p, 0, 4), 1);
    CHECK_EQ(pit_out(&p, 0, 5), 0);
    CHECK_EQ(pit_out(&p, 0, 6), 1);
    CHECK_EQ(pit_out(&p, 0, 10), 0);
    CHECK_EQ(pit_next_rise(&p, 0, 0), 6);
    CHECK_EQ(pit_next_rise(&p, 0, 6), 11);
    CHECK_EQ(pit_rd16(&p, 0, 1), 5);
    CHECK_EQ(pit_rd16(&p, 0, 5), 1);
    CHECK_EQ(pit_rd16(&p, 0, 6), 5);

    /* mode 3, even N = 10: counts by 2, 5 high + 5 low */
    pit_load(&p, 1, 0x76, 10, 0);
    for (uint64_t t = 1; t <= 5; t++) CHECK_EQ(pit_out(&p, 1, t), 1);
    for (uint64_t t = 6; t <= 10; t++) CHECK_EQ(pit_out(&p, 1, t), 0);
    CHECK_EQ(pit_out(&p, 1, 11), 1);
    CHECK_EQ(pit_next_rise(&p, 1, 0), 11);
    CHECK_EQ(pit_next_rise(&p, 1, 11), 21);
    CHECK_EQ(pit_rd16(&p, 1, 1), 10);
    CHECK_EQ(pit_rd16(&p, 1, 2), 8);
    CHECK_EQ(pit_rd16(&p, 1, 5), 2);
    CHECK_EQ(pit_rd16(&p, 1, 6), 10);
    CHECK_EQ(pit_rd16(&p, 1, 7), 8);

    /* mode 3, odd N = 5: 3 high + 2 low */
    pit_load(&p, 1, 0x76, 5, 0);
    CHECK_EQ(pit_out(&p, 1, 1), 1);
    CHECK_EQ(pit_out(&p, 1, 3), 1);
    CHECK_EQ(pit_out(&p, 1, 4), 0);
    CHECK_EQ(pit_out(&p, 1, 5), 0);
    CHECK_EQ(pit_out(&p, 1, 6), 1);
    CHECK_EQ(pit_next_rise(&p, 1, 1), 6);
    CHECK_EQ(pit_rd16(&p, 1, 1), 4);
    CHECK_EQ(pit_rd16(&p, 1, 2), 2);
    CHECK_EQ(pit_rd16(&p, 1, 4), 4);

    /* mode 3, count 0 = 65536: the BIOS tick */
    pit_load(&p, 0, 0x36, 0, 1000);
    CHECK_EQ(pit_next_rise(&p, 0, 1000), 1001 + 65536);
    CHECK_EQ(pit_next_rise(&p, 0, 1001 + 65536), 1001 + 2 * 65536);
    CHECK_EQ(pit_out(&p, 0, 1001 + 32767), 1);
    CHECK_EQ(pit_out(&p, 0, 1001 + 32768), 0);

    /* mode 3 count change: takes effect at the end of the half cycle */
    pit_load(&p, 0, 0x36, 10, 0);      /* high t1-5, low t6-10 */
    pit_write(&p, 0, 20, 3);
    pit_write(&p, 0, 0, 3);
    CHECK_EQ(pit_out(&p, 0, 4), 1);
    CHECK_EQ(pit_out(&p, 0, 5), 1);
    CHECK_EQ(pit_out(&p, 0, 6), 0);    /* low half of the new count */
    CHECK_EQ(pit_out(&p, 0, 15), 0);
    CHECK_EQ(pit_out(&p, 0, 16), 1);
    CHECK_EQ(pit_next_rise(&p, 0, 3), 16);
    CHECK_EQ(pit_next_rise(&p, 0, 16), 36);

    /* mode 3 counter reads after a count change in the high half: the old
     * half cycle keeps counting down by 2 until it ends (8253: the new count
     * loads at the end of the half cycle) */
    pit_load(&p, 0, 0x36, 1000, 0);    /* loaded at t = 1, high t1-500 */
    CHECK_EQ(pit_rd16(&p, 0, 51), 900);
    pit_write(&p, 0, 200 & 0xFF, 101);
    pit_write(&p, 0, 200 >> 8, 101);
    CHECK_EQ(pit_rd16(&p, 0, 102), 798);
    CHECK_EQ(pit_rd16(&p, 0, 152), 698);
    CHECK_EQ(pit_rd16(&p, 0, 202), 598);
    CHECK_EQ(pit_rd16(&p, 0, 302), 398);
    CHECK_EQ(pit_rd16(&p, 0, 500), 2);
    CHECK_EQ(pit_out(&p, 0, 500), 1);
    CHECK_EQ(pit_out(&p, 0, 501), 0);  /* low half of the new count */
    CHECK_EQ(pit_rd16(&p, 0, 501), 200);
    CHECK_EQ(pit_rd16(&p, 0, 502), 198);
    CHECK_EQ(pit_next_rise(&p, 0, 101), 601);
    /* count change in the low half: unchanged behaviour */
    pit_load(&p, 0, 0x36, 1000, 0);
    pit_write(&p, 0, 200 & 0xFF, 701);
    pit_write(&p, 0, 200 >> 8, 701);
    CHECK_EQ(pit_rd16(&p, 0, 702), 598);
    CHECK_EQ(pit_rd16(&p, 0, 1000), 2);
    CHECK_EQ(pit_rd16(&p, 0, 1001), 200);

    /* latch command */
    pit_load(&p, 0, 0x34, 1000, 0);
    pit_write(&p, 3, 0x00, 101);       /* e = 100 -> 900 */
    CHECK_EQ(pit_rd16(&p, 0, 500), 900);
    CHECK_EQ(pit_rd16(&p, 0, 501), 500);   /* live again */
    /* LSB-only access */
    pit_write(&p, 3, 0x14, 0);
    pit_write(&p, 0, 50, 0);
    CHECK_EQ(pit_read(&p, 0, 11), 40);
    CHECK_EQ(pit_read(&p, 0, 11), 40);

    /* BCD */
    pit_load(&p, 0, 0x37, 0x0010, 0);
    CHECK_EQ(pit_next_rise(&p, 0, 0), 11);
    CHECK_EQ(pit_rd16(&p, 0, 2), 0x08);

    /* mode 4 strobe */
    pit_load(&p, 0, 0x38, 3, 0);
    CHECK_EQ(pit_out(&p, 0, 3), 1);
    CHECK_EQ(pit_out(&p, 0, 4), 0);
    CHECK_EQ(pit_out(&p, 0, 5), 1);
    CHECK_EQ(pit_next_rise(&p, 0, 0), 5);
    CHECK_EQ(pit_next_rise(&p, 0, 5), UINT64_MAX);

    /* gate, mode 3 (ch2): gate low holds OUT high, rising edge restarts */
    pit_set_gate(&p, 2, 0, 0);
    pit_load(&p, 2, 0xB6, 8, 0);
    CHECK_EQ(pit_out(&p, 2, 20), 1);
    CHECK_EQ(pit_next_rise(&p, 2, 20), UINT64_MAX);
    pit_set_gate(&p, 2, 1, 50);        /* load at 51 */
    CHECK_EQ(pit_out(&p, 2, 55), 0);
    CHECK_EQ(pit_next_rise(&p, 2, 50), 59);
    pit_set_gate(&p, 2, 0, 56);
    CHECK_EQ(pit_out(&p, 2, 56), 1);
    CHECK_EQ(pit_next_rise(&p, 2, 56), UINT64_MAX);

    /* gate, mode 0: counting pauses */
    pit_set_gate(&p, 2, 1, 0);
    pit_load(&p, 2, 0xB0, 10, 0);      /* load at 1 */
    pit_set_gate(&p, 2, 0, 5);         /* e = 4 frozen */
    CHECK_EQ(pit_out(&p, 2, 500), 0);
    CHECK_EQ(pit_rd16(&p, 2, 500), 6);
    pit_set_gate(&p, 2, 1, 100);
    CHECK_EQ(pit_next_rise(&p, 2, 100), 106);
    CHECK_EQ(pit_out(&p, 2, 105), 0);
    CHECK_EQ(pit_out(&p, 2, 106), 1);

    /* mode 1 one-shot on a gate trigger */
    pit_set_gate(&p, 2, 0, 0);
    pit_load(&p, 2, 0xB2, 5, 0);
    CHECK_EQ(pit_out(&p, 2, 5), 1);
    CHECK_EQ(pit_next_rise(&p, 2, 5), UINT64_MAX);
    pit_set_gate(&p, 2, 1, 10);        /* load at 11 */
    CHECK_EQ(pit_out(&p, 2, 11), 0);
    CHECK_EQ(pit_out(&p, 2, 15), 0);
    CHECK_EQ(pit_out(&p, 2, 16), 1);
    CHECK_EQ(pit_next_rise(&p, 2, 10), 16);
}

/* ---------------- PPI ---------------- */

static void test_ppi(void)
{
    Ppi p;
    ppi_reset(&p);
    CHECK_EQ(ppi_ctrl(&p, 0x83), 1);
    p.out[0] = 0x55; p.out[1] = 0x66; p.out[2] = 0x77;
    CHECK_EQ(ppi_read(&p, 0, 0x00), 0x55);       /* A out: latch */
    CHECK_EQ(ppi_read(&p, 1, 0x12), 0x12);       /* B in */
    CHECK_EQ(ppi_read(&p, 2, 0x0A), 0x7A);       /* C hi out, lo in */
    CHECK(ppi_is_input(&p, 2, 0));
    CHECK(!ppi_is_input(&p, 2, 4));
    CHECK_EQ(ppi_ctrl(&p, 0x83), 1);             /* mode word clears latches */
    CHECK_EQ(p.out[0], 0); CHECK_EQ(p.out[1], 0); CHECK_EQ(p.out[2], 0);
    CHECK_EQ(ppi_ctrl(&p, 0x09), 0);             /* set PC4 */
    CHECK_EQ(p.out[2], 0x10);
    CHECK_EQ(ppi_ctrl(&p, 0x0F), 0);             /* set PC7 */
    CHECK_EQ(p.out[2], 0x90);
    CHECK_EQ(ppi_ctrl(&p, 0x08), 0);             /* clear PC4 */
    CHECK_EQ(p.out[2], 0x80);
    CHECK_EQ(p.ctrl, 0x83);
    CHECK_EQ(ppi_ctrl(&p, 0x89), 1);
    CHECK_EQ(ppi_read(&p, 2, 0x5A), 0x5A);       /* C all input */
}

/* ---------------- machine (synthetic ROM: HLT with IF=0) ---------------- */

static uint8_t fake_rom[8192];

static Machine *fake_machine(void)
{
    memset(fake_rom, 0x90, sizeof fake_rom);
    fake_rom[0x1FF0] = 0xFA;           /* FFFF0: CLI; HLT; JMP $-1 */
    fake_rom[0x1FF1] = 0xF4;
    fake_rom[0x1FF2] = 0xEB; fake_rom[0x1FF3] = 0xFD;
    fake_rom[0x0100] = 0xA5;
    MachineConfig cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.bios = fake_rom;
    cfg.bios_len = sizeof fake_rom;
    cfg.ram_kb = 96;
    static uint8_t cart[3000];
    memset(cart, 0x11, sizeof cart);
    cfg.cart = cart;
    cfg.cart_len = sizeof cart;
    return machine_create(&cfg);
}

static void test_machine_map(void)
{
    Machine *m = fake_machine();
    CHECK(m != NULL);
    if (!m) return;
    Bus *b = machine_bus(m);
    void *ctx = b->ctx;
    Cpu *c = machine_cpu(m);

    /* memory map */
    CHECK_EQ(machine_peek(m, 0xFE100), 0xA5);
    bus_wr8(b, 0xFE100, 0x00);
    CHECK_EQ(bus_rd8(b, 0xFE100), 0xA5);          /* ROM is read-only */
    bus_wr8(b, 0x17FFF, 0x5A);
    CHECK_EQ(bus_rd8(b, 0x17FFF), 0x5A);
    bus_wr8(b, 0x18000, 0x5A);
    CHECK_EQ(bus_rd8(b, 0x18000), 0xFF);          /* open bus above RAM */
    CHECK_EQ(bus_rd8(b, 0xFC000), 0xFF);
    CHECK_EQ(bus_rd8(b, 0xC0000), 0x11);          /* cartridge */
    CHECK_EQ(bus_rd8(b, 0xC0BB7), 0x11);
    CHECK_EQ(bus_rd8(b, 0xC0BB8), 0xFF);          /* padding */
    CHECK_EQ(bus_rd8(b, 0xC1000), 0xFF);
    CHECK_EQ(bus_rd8(b, 0xE0000), 0xFF);          /* no B504 */
    CHECK_EQ(bus_rd8(b, 0xD0000), 0xFF);

    /* power-on: 68h = 0 -> memory trap active */
    CHECK_EQ(machine_port68(m), 0);
    c->intr = 0;
    bus_wr8(b, 0xB8123, 0x41);
    CHECK_EQ(machine_vram(m)[0x123], 0x41);       /* write lands */
    CHECK(c->intr & CPU_INTR_NMI);
    CHECK_EQ(bus_io_in8(ctx, 0x28), 0x23);
    CHECK_EQ(bus_io_in8(ctx, 0x29), 0x81);
    CHECK_EQ(bus_io_in8(ctx, 0x2A), 0x41);
    c->intr = 0;
    bus_wr8(b, 0xBC000, 0x77);                    /* BC000+ never traps */
    CHECK_EQ(machine_vram(m)[0x4000], 0x77);
    CHECK(!(c->intr & CPU_INTR_NMI));
    CHECK_EQ(bus_rd8(b, 0xB8123), 0x41);          /* reads never trap */
    CHECK(!(c->intr & CPU_INTR_NMI));
    /* NMI edge: a second trap without reading 28h does not re-raise */
    bus_wr8(b, 0xB8000, 1);
    CHECK(c->intr & CPU_INTR_NMI);
    c->intr = 0;
    bus_wr8(b, 0xB8001, 2);
    CHECK(!(c->intr & CPU_INTR_NMI));
    CHECK_EQ(bus_io_in8(ctx, 0x28), 0x01);        /* drops the line */
    bus_wr8(b, 0xB8002, 3);
    CHECK(c->intr & CPU_INTR_NMI);
    bus_io_in8(ctx, 0x28);

    /* BIOS reset sequence: 63h<-89h, 68h<-88h, 6Bh<-83h */
    bus_io_out8(ctx, 0x63, 0x89);
    bus_io_out8(ctx, 0x68, 0x88);
    bus_io_out8(ctx, 0x6B, 0x83);
    CHECK_EQ(machine_port68(m), 0x88);
    CHECK_EQ(bus_io_in8(ctx, 0x68), 0x88);        /* latch read back (R5) */
    c->intr = 0;
    bus_wr8(b, 0xB8010, 0x42);
    CHECK_EQ(machine_vram(m)[0x10], 0x42);
    CHECK(!(c->intr & CPU_INTR_NMI));             /* bit3 = 1: no trap */
    CHECK(b->wr[0xB8000 >> PG_SHIFT] != NULL);
    bus_io_out8(ctx, 0x68, 0x80);                 /* NMI enable */
    CHECK(b->wr[0xB8000 >> PG_SHIFT] == NULL);
    CHECK(b->wr[0xBC000 >> PG_SHIFT] != NULL);
    bus_io_out8(ctx, 0x68, 0x88);
    /* a 63h mode word clears 68h (own chip), 6Bh does not */
    bus_io_out8(ctx, 0x6B, 0x83);
    CHECK_EQ(machine_port68(m), 0x88);
    bus_io_out8(ctx, 0x63, 0x89);
    CHECK_EQ(machine_port68(m), 0x00);
    CHECK(b->wr[0xB8000 >> PG_SHIFT] == NULL);
    bus_io_out8(ctx, 0x68, 0x88);

    /* I/O trap, not gated by bit3 */
    c->intr = 0;
    CHECK_EQ(bus_io_in8(ctx, 0x3D5), 0x00);
    CHECK(c->intr & CPU_INTR_NMI);
    CHECK_EQ(bus_io_in8(ctx, 0x29), 0x43);
    CHECK_EQ(bus_io_in8(ctx, 0x28), 0xD5);
    c->intr = 0;
    bus_io_out8(ctx, 0x3D9, 0x25);
    CHECK(c->intr & CPU_INTR_NMI);
    CHECK_EQ(bus_io_in8(ctx, 0x29), 0xC3);
    CHECK_EQ(bus_io_in8(ctx, 0x2A), 0x25);
    CHECK_EQ(bus_io_in8(ctx, 0x28), 0xD9);
    c->intr = 0;

    /* status, open ports */
    CHECK_EQ(bus_io_in8(ctx, 0x62) & 0xC6, 0xC6);
    CHECK_EQ(bus_io_in8(ctx, 0x3DA) & 0xC6, 0xC6);
    CHECK_EQ(bus_io_in8(ctx, 0x3DB), 0xFF);
    CHECK_EQ(bus_io_in8(ctx, 0x3D0), 0xFF);
    CHECK_EQ(bus_io_in8(ctx, 0x64), 0xFF);
    CHECK_EQ(bus_io_in8(ctx, 0x202), 0xFF);
    machine_tape_in(m, 0);
    CHECK(bus_io_in8(ctx, 0x62) & 0x10);
    machine_tape_in(m, 1);
    CHECK(!(bus_io_in8(ctx, 0x62) & 0x10));

    /* keyboard matrix */
    bus_io_out8(ctx, 0x60, 0x08);                 /* row 3 */
    CHECK_EQ(bus_io_in8(ctx, 0x60), 0x08);
    CHECK_EQ(bus_io_in8(ctx, 0x69), 0xFF);
    machine_key(m, 3, 5, 1);                      /* Esc (v91) */
    machine_key(m, 2, 9, 1);
    CHECK_EQ(bus_io_in8(ctx, 0x69), 0xDF);
    CHECK_EQ(bus_io_in8(ctx, 0x6A) & 0x0F, 0x0F);
    bus_io_out8(ctx, 0x60, 0x04);
    CHECK_EQ(bus_io_in8(ctx, 0x69), 0xFF);
    CHECK_EQ(bus_io_in8(ctx, 0x6A) & 0x0F, 0x0D);
    bus_io_out8(ctx, 0x60, 0xFF);
    CHECK_EQ(bus_io_in8(ctx, 0x69), 0xDF);
    CHECK_EQ(bus_io_in8(ctx, 0x6A) & 0x0F, 0x0D);
    bus_io_out8(ctx, 0x6A, 0x80);
    CHECK_EQ(machine_port6a(m), 0x80);
    CHECK_EQ(bus_io_in8(ctx, 0x6A), 0x8D);
    machine_keys_clear(m);
    CHECK_EQ(bus_io_in8(ctx, 0x69), 0xFF);

    machine_destroy(m);
}

/* Scheduler: PIT ch0/ch1 -> PIC, with the CPU halted (IF=0), acking by hand. */
static void test_machine_sched(void)
{
    Machine *m = fake_machine();
    if (!m) return;
    void *ctx = machine_bus(m)->ctx;
    Cpu *c = machine_cpu(m);

    bus_io_out8(ctx, 0x20, 0x13);
    bus_io_out8(ctx, 0x21, 0x08);
    bus_io_out8(ctx, 0x21, 0x09);
    bus_io_out8(ctx, 0x43, 0x36); bus_io_out8(ctx, 0x40, 0); bus_io_out8(ctx, 0x40, 0);
    bus_io_out8(ctx, 0x43, 0x76); bus_io_out8(ctx, 0x41, 0); bus_io_out8(ctx, 0x41, 0);

    uint64_t start = machine_clock(m);
    int irq6 = 0;
    while (machine_clock(m) - start < 3 * (uint64_t)POISK_CPU_HZ) {
        machine_run_clocks(m, 10000);
        while (c->intr & CPU_INTR_IRQ) {
            uint8_t v = bus_irq_ack(ctx);
            if (v == 0x0E) irq6++;
            bus_io_out8(ctx, 0x20, 0x20);
        }
    }
    double secs = (double)(machine_clock(m) - start) / POISK_CPU_HZ;
    double hz = machine_irq0_count(m) / secs;
    printf("  sched: %.3f s, IRQ0 %u (%.2f Hz), IRQ6 %d\n", secs, machine_irq0_count(m), hz, irq6);
    CHECK(hz > 18.8 && hz < 19.3);
    CHECK(irq6 >= 56 && irq6 <= 58);

    /* speaker: ch2 mode 3 count 1250 (1 kHz), 61h = 03h for 0.1 s */
    uint32_t rd = 0, n = 0;
    SpkEvent ev[SPK_RING];
    rd = machine_spk_events(m, rd, ev, SPK_RING, &n);
    bus_io_out8(ctx, 0x63, 0x89);                 /* 61h becomes an output */
    bus_io_out8(ctx, 0x43, 0xB6);
    bus_io_out8(ctx, 0x42, 1250 & 0xFF);
    bus_io_out8(ctx, 0x42, 1250 >> 8);
    bus_io_out8(ctx, 0x61, 0x03);
    CHECK_EQ(bus_io_in8(ctx, 0x61), 0x03);
    machine_run_clocks(m, POISK_CPU_HZ / 10);
    bus_io_out8(ctx, 0x61, 0x00);
    rd = machine_spk_events(m, rd, ev, SPK_RING, &n);
    int rises = 0;
    for (uint32_t i = 0; i < n; i++) rises += ev[i].level == 1;
    printf("  speaker: %u events, %d rises in 0.1 s\n", n, rises);
    CHECK(rises >= 99 && rises <= 101);
    CHECK_EQ(machine_spk_level(m), 0);
    int ok_order = 1;
    for (uint32_t i = 1; i < n; i++) if (ev[i].clock < ev[i - 1].clock) ok_order = 0;
    CHECK(ok_order);
    machine_destroy(m);
}

/* A guest PIT write in the middle of a slice: the new (earlier) edge must
 * not wait for the old slice end (SLICE_MAX = 2000 clocks). Code at
 * 0000:1000 programs ch0 mode 0, count 100 (= 400 CPU clocks), then counts
 * loop passes in [0500]; the IRQ0 handler copies the count to [0502]. */
static void test_pit_write_latency(void)
{
    static const uint8_t prog[] = {
        0xFB,                   /* STI */
        0xB0, 0x30, 0xE6, 0x43, /* ch0 mode 0, LSB/MSB */
        0xB0, 0x64, 0xE6, 0x40, /* LSB 100 */
        0x30, 0xC0, 0xE6, 0x40, /* MSB 0: counting starts */
        0xFF, 0x06, 0x00, 0x05, /* L: INC WORD [0500] */
        0xEB, 0xFA,             /* JMP L */
    };
    static const uint8_t isr[] = {
        0xA1, 0x00, 0x05, 0xA3, 0x02, 0x05,   /* MOV AX,[0500]; MOV [0502],AX */
        0xB0, 0x20, 0xE6, 0x20, 0xCF,         /* EOI; IRET */
    };
    for (int pad = 0; pad <= 400; pad += 200) {
        Machine *m = fake_machine();
        if (!m) return;
        Bus *b = machine_bus(m);
        void *ctx = b->ctx;
        Cpu *c = machine_cpu(m);
        uint32_t a = 0x1000;
        bus_io_out8(ctx, 0x20, 0x13);
        bus_io_out8(ctx, 0x21, 0x08);
        bus_io_out8(ctx, 0x21, 0x09);
        bus_io_out8(ctx, 0x21, 0xFE);            /* IRQ0 only */
        for (int i = 0; i < pad; i++) bus_wr8(b, a++, 0x90);
        for (size_t i = 0; i < sizeof prog; i++) bus_wr8(b, a++, prog[i]);
        for (size_t i = 0; i < sizeof isr; i++) bus_wr8(b, 0x1800 + (uint32_t)i, isr[i]);
        bus_wr8(b, 0x20, 0x00); bus_wr8(b, 0x21, 0x18); bus_wr8(b, 0x22, 0); bus_wr8(b, 0x23, 0);
        bus_wr8(b, 0x500, 0); bus_wr8(b, 0x501, 0);
        bus_wr8(b, 0x502, 0xFF); bus_wr8(b, 0x503, 0xFF);
        for (int s = 0; s < 4; s++) cpu_set_sreg(c, s, 0);
        c->ip = 0x1000; c->r.w[R_SP] = 0x0F00; c->halted = 0; c->intr = 0;
        cpu_set_flags(c, 0);
        machine_run_clocks(m, 20000);
        unsigned n = machine_peek(m, 0x502) | (machine_peek(m, 0x503) << 8);
        printf("  pit write latency: pad %d NOPs, %u loop passes before IRQ0\n", pad, n);
        CHECK(n >= 5 && n <= 14);                /* ~400 clocks / ~45 per pass */
        machine_destroy(m);
    }
}

/* ---------------- B504 / B942 ---------------- */

static FILE *zero_img(long size)
{
    FILE *f = tmpfile();
    if (!f) return NULL;
    if (fseek(f, size - 1, SEEK_SET) != 0 || fputc(0, f) == EOF) { fclose(f); return NULL; }
    fflush(f);
    return f;
}

static void test_cards(void)
{
    FILE *img = zero_img(737280);              /* 720K: 80 x 2 x 9 */
    Fdc *f = fdc_create(NULL);
    CHECK(img != NULL && f != NULL);
    if (!img || !f) return;
    CHECK_EQ(fdc_insert(f, 0, img, 0), 0);

    /* drive B absent: Restore ends without TRK0, with Seek Error
     * (the B504 ROM then counts one drive, E10C-E152) */
    fdc_out(f, 0xC4, 0x42, 0);                 /* /RESET high, drive B */
    fdc_out(f, 0xC0, 0x00, 0);                 /* Restore */
    uint8_t st = fdc_in(f, 0xC0, 0);
    CHECK_EQ(st & 0x04, 0);
    CHECK_EQ(st & 0x10, 0x10);
    CHECK_EQ(st & 0x01, 0);
    /* drive A: TRK0, no error */
    fdc_out(f, 0xC4, 0x40, 0);
    fdc_out(f, 0xC0, 0x00, 0);
    st = fdc_in(f, 0xC0, 0);
    CHECK_EQ(st & 0x14, 0x04);
    /* drive B connected but empty: TRK0 */
    CHECK_EQ(fdc_connect(f, 1, 1), 0);
    fdc_out(f, 0xC4, 0x42, 0);
    fdc_out(f, 0xC0, 0x00, 0);
    st = fdc_in(f, 0xC0, 0);
    CHECK_EQ(st & 0x14, 0x04);

    /* multi-sector read from sector 8: sectors 8, 9, then Record Not Found */
    fdc_out(f, 0xC4, 0x40, 0);
    fdc_out(f, 0xC1, 0, 0);
    fdc_out(f, 0xC2, 8, 0);
    fdc_out(f, 0xC0, 0x90, 0);
    int got = 0;
    while (fdc_in(f, 0xC4, 0) && got < 4096) { fdc_in(f, 0xC3, 0); got++; }
    CHECK_EQ(got, 1024);
    st = fdc_in(f, 0xC0, 0);
    CHECK_EQ(st, 0x10);
    /* single-sector read ends cleanly */
    fdc_out(f, 0xC2, 9, 0);
    fdc_out(f, 0xC0, 0x80, 0);
    got = 0;
    while (fdc_in(f, 0xC4, 0) && got < 4096) { fdc_in(f, 0xC3, 0); got++; }
    CHECK_EQ(got, 512);
    CHECK_EQ(fdc_in(f, 0xC0, 0), 0);
    /* multi-sector write from sector 9: one sector, then RNF */
    fdc_out(f, 0xC2, 9, 0);
    fdc_out(f, 0xC0, 0xB0, 0);
    got = 0;
    while (fdc_in(f, 0xC4, 0) && got < 4096) { fdc_out(f, 0xC3, 0xE5, 0); got++; }
    CHECK_EQ(got, 512);
    CHECK_EQ(fdc_in(f, 0xC0, 0), 0x10);
    fdc_destroy(f);
    fclose(img);

    /* WD2010 multi-sector: SC counts down, SN counts up, no carry into the
     * next head: past sector 17 the next ID is not found (IDNF) */
    FILE *hd = zero_img(153L * 4 * 17 * 512);
    Hdc *h = hdc_create(NULL);
    CHECK(hd != NULL && h != NULL);
    if (!hd || !h) return;
    CHECK_EQ(hdc_attach(h, hd), 0);
    hdc_mem_wr(h, 0x802, 2);                   /* count */
    hdc_mem_wr(h, 0x803, 1);                   /* sector */
    hdc_mem_wr(h, 0x804, 0); hdc_mem_wr(h, 0x805, 0);
    hdc_mem_wr(h, 0x806, 0x20);                /* drive 0, head 0 */
    hdc_mem_wr(h, 0x807, 0x20);                /* read */
    for (int s = 0; s < 2; s++) for (uint32_t i = 0; i < 512; i++) hdc_mem_rd(h, i);
    CHECK_EQ(hdc_peek(h, 0x807), 0x50);
    CHECK_EQ(hdc_peek(h, 0x802), 0);
    CHECK_EQ(hdc_peek(h, 0x803), 2);
    hdc_mem_wr(h, 0x802, 3);
    hdc_mem_wr(h, 0x803, 16);
    hdc_mem_wr(h, 0x807, 0x20);
    for (int s = 0; s < 2; s++) for (uint32_t i = 0; i < 512; i++) hdc_mem_rd(h, i);
    CHECK_EQ(hdc_peek(h, 0x807), 0x51);        /* RDY | SC | ERR */
    CHECK_EQ(hdc_peek(h, 0x801), 0x10);        /* IDNF */
    CHECK_EQ(hdc_peek(h, 0x802), 1);
    CHECK_EQ(hdc_peek(h, 0x803), 17);
    /* write: same rule */
    hdc_mem_wr(h, 0x802, 2);
    hdc_mem_wr(h, 0x803, 17);
    hdc_mem_wr(h, 0x807, 0x30);
    for (uint32_t i = 0; i < 512; i++) hdc_mem_wr(h, i, 0xAA);
    CHECK_EQ(hdc_peek(h, 0x807), 0x51);
    CHECK_EQ(hdc_peek(h, 0x802), 1);
    hdc_destroy(h);
    fclose(hd);
}

/* ---------------- real ROM boot ---------------- */

static uint8_t *load_file(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *p = n > 0 ? (uint8_t *)malloc((size_t)n) : NULL;
    if (p && fread(p, 1, (size_t)n, f) != (size_t)n) { free(p); p = NULL; }
    fclose(f);
    *len = p ? (size_t)n : 0;
    return p;
}

static void test_boot(void)
{
    const char *skip = getenv("POISK_SKIP_BOOT");
    if (skip && *skip == '1') { printf("  boot: skipped\n"); return; }
    const char *path = getenv("POISK_BIOS");
    if (!path) path = "../../../poisk-1/archive/refs/koshovyi_Poisk1/Data/poisk1_1991.BIN";
    size_t len;
    uint8_t *rom = load_file(path, &len);
    if (!rom) { printf("  boot: no ROM at %s, skipped\n", path); return; }
    MachineConfig cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.bios = rom;
    cfg.bios_len = len;
    cfg.ram_kb = 96;
    Machine *m = machine_create(&cfg);
    CHECK(m != NULL);
    if (!m) { free(rom); return; }
    Cpu *c = machine_cpu(m);

    /* run 1 s, then time IRQ0 acks in fine steps over the next 2 s */
    machine_run_clocks(m, POISK_CPU_HZ);
    uint32_t c0 = 0, c1 = 0, last = machine_irq0_count(m);
    uint64_t t0 = 0, t1 = 0;
    while (machine_clock(m) < 3ull * POISK_CPU_HZ) {
        machine_run_clocks(m, 1000);
        uint32_t k = machine_irq0_count(m);
        if (k != last) {
            if (!t0) { t0 = machine_clock(m); c0 = k; }
            t1 = machine_clock(m); c1 = k;
            last = k;
        }
    }
    uint32_t irq_end = machine_irq0_count(m);
    double hz = (t1 > t0) ? (c1 - c0) / ((double)(t1 - t0) / POISK_CPU_HZ) : 0.0;
    uint8_t p68 = machine_port68(m);
    uint16_t flags = cpu_get_flags(c);
    uint32_t ticks = machine_peek(m, 0x46C) | (machine_peek(m, 0x46D) << 8);
    printf("  boot: clock %llu, IRQ0 total %u, rate(1-3 s) %.3f Hz, 68h=%02X 6Ah=%02X, CS:IP=%04X:%04X halted=%d IF=%d, ticks=%u mem=%u\n",
           (unsigned long long)machine_clock(m), irq_end, hz, p68, machine_port6a(m),
           c->sreg[S_CS], c->ip, c->halted, (flags & F_IF) != 0, ticks,
           machine_peek(m, 0x413) | (machine_peek(m, 0x414) << 8));
    CHECK(hz > 18.8 && hz < 19.3);                       /* (a) */
    uint8_t mb = p68 & (uint8_t)~0x09;                   /* ignore trap bit and the 1991 bit0 toggle */
    CHECK(p68 == 0x88 || mb == 0x60 || mb == 0x40 || mb == 0xC0 || mb == 0x20 || mb == 0x28 || mb == 0x80);  /* (b) */
    CHECK(!(c->halted && !(flags & F_IF)));              /* (c) not dead in HLT */
    CHECK(ticks > 40);                                   /* INT 8 handler is running */
    CHECK_EQ(machine_peek(m, 0x413) | (machine_peek(m, 0x414) << 8), 96);
    machine_destroy(m);
    free(rom);
}

/* ---------------- HD extension (E8h / E9h, docs/hd-mode.md) ---------------- */

static void test_xv(void)
{
    Machine *m = fake_machine();
    CHECK(m != NULL);
    if (!m) return;
    Bus *b = machine_bus(m);
    void *ctx = b->ctx;
    Cpu *c = machine_cpu(m);

    /* reset state, detection */
    CHECK_EQ(machine_xv(m), 0);
    CHECK_EQ(machine_hdcol(m), 0xF0);
    CHECK_EQ(bus_io_in8(ctx, 0xE8), 0x50);
    CHECK_EQ(bus_io_in8(ctx, 0xE9), 0xF0);
    CHECK_EQ(bus_io_in8(ctx, 0xE0), 0x53);        /* E0h: services (test_svc.c) */
    CHECK_EQ(bus_io_in8(ctx, 0xE7), 0xFF);
    CHECK_EQ(bus_io_in8(ctx, 0xEA), 0xFF);

    /* E9h: plain read/write, no unlock */
    bus_io_out8(ctx, 0xE9, 0x1E);
    CHECK_EQ(machine_hdcol(m), 0x1E);
    CHECK_EQ(bus_io_in8(ctx, 0xE9), 0x1E);

    /* wrong sequences do not change XV */
    bus_io_out8(ctx, 0xE8, 0x01);                 /* no unlock */
    CHECK_EQ(machine_xv(m), 0);
    bus_io_out8(ctx, 0xE8, 0x30);                 /* order swapped */
    bus_io_out8(ctx, 0xE8, 0x50);
    bus_io_out8(ctx, 0xE8, 0x01);                 /* 50h, 01h: breaks */
    CHECK_EQ(machine_xv(m), 0);
    bus_io_out8(ctx, 0xE8, 0x01);
    CHECK_EQ(machine_xv(m), 0);
    bus_io_out8(ctx, 0xE8, 0x50);
    bus_io_out8(ctx, 0xE8, 0x50);                 /* 50h, 50h: breaks */
    bus_io_out8(ctx, 0xE8, 0x30);
    bus_io_out8(ctx, 0xE8, 0x01);
    CHECK_EQ(machine_xv(m), 0);
    bus_io_in8(ctx, 0xE8);                        /* reads leave the sequence alone */
    CHECK_EQ(machine_xv(m), 0);

    /* power-on 68h = 0: memory trap on */
    CHECK(b->wr[0xB8000 >> PG_SHIFT] == NULL);

    /* correct sequence: HD on, trap forced off */
    bus_io_out8(ctx, 0xE8, 0x50);
    bus_io_in8(ctx, 0xE8);                        /* a read between writes is harmless */
    bus_io_out8(ctx, 0xE8, 0x30);
    CHECK_EQ(machine_xv(m), 0);
    bus_io_out8(ctx, 0xE8, 0x81);                 /* reserved bit7 is stored */
    CHECK_EQ(machine_xv(m), 0x81);
    CHECK(b->wr[0xB8000 >> PG_SHIFT] != NULL);
    c->intr = 0;
    bus_wr8(b, 0xB8123, 0x5A);
    CHECK_EQ(machine_vram(m)[0x123], 0x5A);
    CHECK(!(c->intr & CPU_INTR_NMI));
    /* 68h writes with bit3 = 0 keep the trap off while HD is on */
    bus_io_out8(ctx, 0x68, 0x80);
    CHECK(b->wr[0xB8000 >> PG_SHIFT] != NULL);
    bus_wr8(b, 0xB8124, 0x5B);
    CHECK(!(c->intr & CPU_INTR_NMI));
    /* I/O traps are unchanged */
    bus_io_out8(ctx, 0x3D8, 0x09);
    CHECK(c->intr & CPU_INTR_NMI);
    CHECK_EQ(bus_io_in8(ctx, 0x29), 0xC3);
    CHECK_EQ(bus_io_in8(ctx, 0x28), 0xD8);
    c->intr = 0;
    /* a 63h mode word (clears 68h) keeps the trap off too */
    bus_io_out8(ctx, 0x63, 0x89);
    CHECK(b->wr[0xB8000 >> PG_SHIFT] != NULL);
    /* a single byte without the unlock does not switch HD off */
    bus_io_out8(ctx, 0xE8, 0x00);
    CHECK_EQ(machine_xv(m), 0x81);

    /* HD off: the trap follows 68h bit3 again (68h = 0 now: trap on) */
    bus_io_out8(ctx, 0xE8, 0x50);
    bus_io_out8(ctx, 0xE8, 0x30);
    bus_io_out8(ctx, 0xE8, 0x00);
    CHECK_EQ(machine_xv(m), 0);
    CHECK(b->wr[0xB8000 >> PG_SHIFT] == NULL);
    c->intr = 0;
    bus_wr8(b, 0xB8010, 0x42);
    CHECK(c->intr & CPU_INTR_NMI);
    CHECK_EQ(bus_io_in8(ctx, 0x28), 0x10);
    c->intr = 0;
    /* with 68h bit3 = 1 the trap stays off after HD off */
    bus_io_out8(ctx, 0x68, 0x88);
    bus_io_out8(ctx, 0xE8, 0x50); bus_io_out8(ctx, 0xE8, 0x30); bus_io_out8(ctx, 0xE8, 0x01);
    CHECK(b->wr[0xB8000 >> PG_SHIFT] != NULL);
    bus_io_out8(ctx, 0xE8, 0x50); bus_io_out8(ctx, 0xE8, 0x30); bus_io_out8(ctx, 0xE8, 0x00);
    CHECK(b->wr[0xB8000 >> PG_SHIFT] != NULL);
    bus_io_out8(ctx, 0x68, 0x80);
    CHECK(b->wr[0xB8000 >> PG_SHIFT] == NULL);

    /* reset: XV = 0, E9h = F0h, sequence idle */
    bus_io_out8(ctx, 0xE8, 0x50); bus_io_out8(ctx, 0xE8, 0x30); bus_io_out8(ctx, 0xE8, 0x01);
    bus_io_out8(ctx, 0xE9, 0x00);
    bus_io_out8(ctx, 0xE8, 0x50);                 /* half a sequence */
    machine_reset(m);
    CHECK_EQ(machine_xv(m), 0);
    CHECK_EQ(machine_hdcol(m), 0xF0);
    CHECK(b->wr[0xB8000 >> PG_SHIFT] == NULL);
    bus_io_out8(ctx, 0xE8, 0x30);
    bus_io_out8(ctx, 0xE8, 0x01);
    CHECK_EQ(machine_xv(m), 0);
    machine_destroy(m);

    /* real Poisk-1 (no extension): E8h/E9h read FFh, writes do nothing */
    static uint8_t rom[0x2000];
    memset(rom, 0x90, sizeof rom);
    rom[0x1FF0] = 0xFA; rom[0x1FF1] = 0xF4; rom[0x1FF2] = 0xEB; rom[0x1FF3] = 0xFD;
    MachineConfig cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.bios = rom; cfg.bios_len = sizeof rom; cfg.ram_kb = 96; cfg.no_xv = 1;
    m = machine_create(&cfg);
    CHECK(m != NULL);
    if (!m) return;
    ctx = machine_bus(m)->ctx;
    CHECK_EQ(bus_io_in8(ctx, 0xE8), 0xFF);
    CHECK_EQ(bus_io_in8(ctx, 0xE9), 0xFF);
    bus_io_out8(ctx, 0xE8, 0x50); bus_io_out8(ctx, 0xE8, 0x30); bus_io_out8(ctx, 0xE8, 0x01);
    bus_io_out8(ctx, 0xE9, 0x12);
    CHECK_EQ(machine_xv(m), 0);
    CHECK_EQ(machine_hdcol(m), 0xF0);
    machine_destroy(m);
}

/* HD pattern: line y byte i = (y & 1) ? 0x0F : 0xF0 for y < 200, and 0xAA
 * for y >= 200, except the last line = 0x80 at byte 79 (rightmost-but-7). */
static void test_video_hd(void)
{
    Machine *m = fake_machine();
    CHECK(m != NULL);
    if (!m) return;
    Bus *b = machine_bus(m);
    void *ctx = b->ctx;
    bus_io_out8(ctx, 0x68, 0x88);
    bus_io_out8(ctx, 0xE9, 0x41);                 /* fg red (4), bg blue (1) */
    bus_io_out8(ctx, 0xE8, 0x50); bus_io_out8(ctx, 0xE8, 0x30); bus_io_out8(ctx, 0xE8, 0x01);
    for (int y = 0; y < 400; y++)
        for (int i = 0; i < 80; i++) {
            uint8_t v = y < 200 ? ((y & 1) ? 0x0F : 0xF0) : 0xAA;
            if (y == 399) v = (i == 79) ? 0x80 : 0x00;
            bus_wr8(b, 0xB8000u + (uint32_t)y * 80 + (uint32_t)i, v);
        }
    CHECK_EQ(machine_vram(m)[399 * 80 + 79], 0x80);

    static VideoLut lut;
    video_lut_update(&lut, machine_port68(m), machine_port6a(m), machine_xv(m), machine_hdcol(m));
    CHECK_EQ(lut.kind, 3);
    CHECK_EQ(lut.lines, 400);
    CHECK_EQ(lut.rep, 1);
    uint16_t fg = lut.pal[4], bg = lut.pal[1];
    CHECK(fg != bg);
    CHECK_EQ(lut.px[0][0], bg);                   /* border colour = E9h bg */
    CHECK(video_lut_same(&lut, 0x00, 0x00, 0x01, 0x41));   /* 68h/6Ah do not matter */
    CHECK(!video_lut_same(&lut, 0x88, 0x00, 0x01, 0x42));  /* E9h does */
    CHECK(!video_lut_same(&lut, 0x88, 0x00, 0x00, 0x41));  /* XV does */

    static uint16_t line[VID_W];
    video_render_line(&lut, machine_vram(m), machine_port68(m), 0, line);
    CHECK_EQ(line[0], fg); CHECK_EQ(line[3], fg); CHECK_EQ(line[4], bg); CHECK_EQ(line[639], bg);
    video_render_line(&lut, machine_vram(m), machine_port68(m), 1, line);   /* linear, not interlaced */
    CHECK_EQ(line[0], bg); CHECK_EQ(line[4], fg); CHECK_EQ(line[639], fg);
    video_render_line(&lut, machine_vram(m), machine_port68(m), 250, line);
    CHECK_EQ(line[0], fg); CHECK_EQ(line[1], bg); CHECK_EQ(line[638], fg); CHECK_EQ(line[639], bg);
    video_render_line(&lut, machine_vram(m), machine_port68(m), 399, line);
    CHECK_EQ(line[631], bg); CHECK_EQ(line[632], fg); CHECK_EQ(line[633], bg);
    /* bank bit (68h bit6) is ignored in HD */
    video_render_line(&lut, machine_vram(m), 0xC8, 0, line);
    CHECK_EQ(line[0], fg); CHECK_EQ(line[4], bg);

    /* columns: 400 real lines, no doubling, same pixels as the lines */
    static uint16_t col[VID_H_HD * 2];
    int bad = 0;
    for (int x = 0; x < VID_W; x += 37) {
        video_render_column(&lut, machine_vram(m), machine_port68(m), x, 0, lut.lines, lut.rep, col);
        for (int y = 0; y < 400; y++) {
            video_render_line(&lut, machine_vram(m), machine_port68(m), y, line);
            if (col[y] != line[x]) bad++;
        }
    }
    CHECK_EQ(bad, 0);
    video_render_column(&lut, machine_vram(m), machine_port68(m), 632, 390, 10, 2, col);
    CHECK_EQ(col[0], fg); CHECK_EQ(col[17], fg); CHECK_EQ(col[18], fg); CHECK_EQ(col[19], fg);
    video_render_column(&lut, machine_vram(m), machine_port68(m), 633, 398, 2, 2, col);
    CHECK_EQ(col[0], bg); CHECK_EQ(col[3], bg);   /* 0xAA, 0x80: bit6 clear */
    /* n past line 399 is clamped: no VRAM read past 32 KB, no extra output */
    for (int i = 0; i < VID_H_HD * 2; i++) col[i] = 0x1234;
    video_render_column(&lut, machine_vram(m), machine_port68(m), 632, 390, 20, 1, col);
    CHECK_EQ(col[9], fg); CHECK_EQ(col[10], 0x1234);

    /* colour change rebuilds the LUT */
    bus_io_out8(ctx, 0xE9, 0x2F);
    video_lut_update(&lut, machine_port68(m), machine_port6a(m), machine_xv(m), machine_hdcol(m));
    video_render_line(&lut, machine_vram(m), machine_port68(m), 0, line);
    CHECK_EQ(line[0], lut.pal[2]); CHECK_EQ(line[4], lut.pal[15]);

    /* HD off: back to the Poisk 640x200 kind, 200 lines doubled */
    bus_io_out8(ctx, 0x6A, 0x80);
    bus_io_out8(ctx, 0xE8, 0x50); bus_io_out8(ctx, 0xE8, 0x30); bus_io_out8(ctx, 0xE8, 0x00);
    video_lut_update(&lut, machine_port68(m), machine_port6a(m), machine_xv(m), machine_hdcol(m));
    CHECK_EQ(lut.kind, 1);
    CHECK_EQ(lut.lines, 200);
    CHECK_EQ(lut.rep, 2);
    /* Poisk line 1 = offset 2000h (interlaced): byte at 2000h = line 102 even row = 0xF0 */
    video_render_line(&lut, machine_vram(m), machine_port68(m), 1, line);
    CHECK_EQ(line[0], lut.pal[15]); CHECK_EQ(line[4], lut.pal[0]);
    /* a Poisk LUT with an HD-sized n (torn LUT seen by the ESP ISR): n is
     * clamped to 200 lines; bank 1 + 400 lines would read up to 9E7Fh */
    for (int i = 0; i < VID_H_HD * 2; i++) col[i] = 0x1234;
    video_render_column(&lut, machine_vram(m), 0xC0, 0, 0, 400, 1, col);
    CHECK(col[199] != 0x1234); CHECK_EQ(col[200], 0x1234);
    for (int i = 0; i < VID_H_HD * 2; i++) col[i] = 0x1234;
    video_render_column(&lut, machine_vram(m), 0xC0, 0, 150, 400, 2, col);
    CHECK(col[99] != 0x1234); CHECK_EQ(col[100], 0x1234);
    machine_destroy(m);
}

int main(void)
{
    printf("test-devices\n");
    test_pic();
    test_pit();
    test_ppi();
    test_machine_map();
    test_xv();
    test_video_hd();
    test_machine_sched();
    test_pit_write_latency();
    test_cards();
    test_boot();
    printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
