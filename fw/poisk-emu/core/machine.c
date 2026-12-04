/* Poisk-1 emulator: the machine (memory map, ports, NMI trap, scheduler).
 * Spec: docs/resolved.md R3-R16 and section 2; docs/mame.md 2-7.
 *
 * Time: the CPU clock (cpu.clock) is the master. PIT time = clock / 4.
 * PIT ch0/ch1 rising edges are delivered to the PIC at slice ends; slices
 * end exactly at the next edge, so the delay is at most one instruction.
 * A guest write to ch0/ch1 (count or mode word) can move the next edge
 * earlier, so it ends the slice (CPU_INTR_STOP) and the scheduler
 * recomputes the end.
 * Speaker edges (ch2) are logged with exact clocks when the slice ends.
 */
#include <stdlib.h>
#include <string.h>
#include "machine.h"
#include "devices.h"
#include "devices_priv.h"
#include "svc.h"
#include "svcrom.h"
/* cards.h repeats the Machine/Fdc/Hdc typedefs of machine.h (C11 only). */
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wtypedef-redefinition"
#endif
#include "cards.h"
#if defined(__clang__)
#pragma clang diagnostic pop
#endif

/* #define POISK_PORT202 1   C# tape-loader convenience: port 202h reads 3Fh (R15) */

#define SLICE_MAX   2000
#define BIOS_SIZE   0x2000u
#define BIOS_BASE   0xFE000u
#define CART_BASE   0xC0000u
#define CART_MAX    0x10000u
#define FDCROM_BASE 0xE0000u
#define HDCROM_BASE 0xE2000u
#define OPTROM_MAX  0x2000u
#define HDC_MMIO    0xD0000u
#define HDC_MMIO_SZ 0x1000u
#define TRAP_SIZE   0x4000u          /* B8000-BBFFF */

struct Machine {
    Cpu  cpu;
    Bus  bus;
    Pic  pic;
    Pit  pit;
    Ppi  ppia;                 /* 60h(A) 69h(B) 6Ah(C) ctrl 6Bh */
    Ppi  ppib;                 /* 68h(A) 61h(B) 62h(C) ctrl 63h */

    uint8_t  vram[VRAM_SIZE];
    uint8_t  bios[BIOS_SIZE];
    uint8_t  ffpage[PG_SIZE];  /* open bus reads */
    uint8_t  sink[PG_SIZE];    /* ignored writes */
    uint8_t *ram;
    uint32_t ram_size;
    uint8_t *cart;  uint32_t cart_size;
    uint8_t *fdcrom; uint32_t fdcrom_size;
    uint8_t *hdcrom; uint32_t hdcrom_size;
    uint8_t *svcrom;           /* services ROM copy (E4000h), NULL with no_xv */
    uint8_t *xmem;             /* memory extension: UMB (B0000 32 KB, F0000 48 KB), then
                                  the EMS pool; NULL = no extension (docs/memory.md) */
    uint32_t xmem_size;
    uint8_t  ems_pages;        /* EMS pool size in 16 KB pages */
    uint8_t  ems_reg[EMS_WINDOWS];  /* 208h-20Bh, FFh = window off */

    Fdc *fdc;
    Hdc *hdc;

    uint8_t  latch[3];         /* 28h 29h 2Ah */
    uint8_t  nmi_line;
    uint8_t  trap_mapped;      /* 1 = B8000-BBFFF writes go to the slow path */
    uint8_t  tape_in;
    uint8_t  spk_level;

    uint8_t  has_xv;           /* HD extension present (not on a real Poisk-1) */
    uint8_t  xv;               /* XV register (E8h): bit0 = HD 640x400 */
    uint8_t  xv_seq;           /* E8h unlock: 0 idle, 1 after 50h, 2 after 50h 30h */
    uint8_t  hdcol;            /* E9h */
    Svc      svc;              /* INT E0h services, ports E0h-E7h (svc.h) */

    uint16_t keys[8];          /* bit c = key (row, col) down */

    uint64_t pit_done[2];      /* PIT time up to which ch0/ch1 edges are delivered */
    uint64_t spk_done;         /* PIT time up to which ch2 edges are logged */

    SpkEvent spk[SPK_RING];
    uint32_t spk_wr;

    uint32_t irq0_count;
    uint8_t  resched;          /* CPU_INTR_STOP was set by a PIT write */
};

/* ---------- helpers ---------- */

P_INLINE uint64_t pit_now(const Machine *m) { return m->cpu.clock / POISK_PIT_DIV; }

P_INLINE void update_irq(Machine *m)
{
    if (pic_pending(&m->pic)) m->cpu.intr |= CPU_INTR_IRQ;
    else m->cpu.intr &= (uint8_t)~CPU_INTR_IRQ;
}

P_INLINE void raise_nmi(Machine *m)
{
    if (!m->nmi_line) {
        m->nmi_line = 1;
        m->cpu.intr |= CPU_INTR_NMI;
    }
}

static void spk_push(Machine *m, uint64_t clock, int level)
{
    if (level == m->spk_level) return;
    m->spk_level = (uint8_t)level;
    SpkEvent *e = &m->spk[m->spk_wr & (SPK_RING - 1)];
    e->clock = clock;
    e->level = (uint8_t)level;
    m->spk_wr++;
}

/* Log ch2-driven speaker edges up to PIT time t. */
static void spk_sync(Machine *m, uint64_t t)
{
    if (!(m->ppib.out[1] & 2)) {        /* speaker data off: level stays 0 */
        m->spk_done = t;
        return;
    }
    uint64_t last = m->spk_done;
    int n = 0;
    while (last < t) {
        uint64_t r = pit_next_rise(&m->pit, 2, last);
        uint64_t f = pit_next_fall(&m->pit, 2, last);
        uint64_t e = r < f ? r : f;
        if (e > t) break;
        if (++n > SPK_RING / 4) {       /* ultrasonic: skip to the end */
            last = t;
            break;
        }
        spk_push(m, e * POISK_PIT_DIV, e == r);
        last = e;
    }
    m->spk_done = t;
    spk_push(m, t * POISK_PIT_DIV, pit_out(&m->pit, 2, t));
}

/* Recompute the speaker level after a 61h / PIT ch2 change at time t. */
static void spk_set_now(Machine *m, uint64_t t)
{
    int lv = (m->ppib.out[1] & 2) && pit_out(&m->pit, 2, t);
    spk_push(m, m->cpu.clock, lv);
    m->spk_done = t;
}

/* Deliver PIT ch0/ch1 rising edges up to PIT time t to the PIC. */
static P_HOT void pit_sync(Machine *m, uint64_t t)
{
    int changed = 0;
    for (int ch = 0; ch < 2; ch++) {
        uint64_t last = m->pit_done[ch];
        for (;;) {
            uint64_t r = pit_next_rise(&m->pit, ch, last);
            if (r > t) break;
            int irq = ch ? 6 : 0;
            pic_set_line(&m->pic, irq, 0);
            pic_set_line(&m->pic, irq, 1);
            changed = 1;
            last = r;
        }
        m->pit_done[ch] = t;
    }
    if (changed) update_irq(m);
}

/* NMI memory trap active: 68h bit3 = 0 and HD mode off (HD forces it off). */
P_INLINE int trap_on(const Machine *m)
{
    return !(m->ppib.out[0] & 0x08) && !(m->xv & XV_HD);
}

static void map_trap(Machine *m)
{
    int trap = trap_on(m);
    bus_map_wr(&m->bus, VRAM_BASE, TRAP_SIZE, trap ? NULL : m->vram);
    m->trap_mapped = (uint8_t)trap;
}

static void set_port68(Machine *m, uint8_t v)
{
    m->ppib.out[0] = v;
    if (trap_on(m) != m->trap_mapped) map_trap(m);
}

/* Port E8h write: 50h, 30h, then the new XV value. Any other byte breaks
 * the sequence (back to idle). */
static void xv_write(Machine *m, uint8_t v)
{
    switch (m->xv_seq) {
    case 0: m->xv_seq = (v == XV_UNLOCK1) ? 1 : 0; return;
    case 1: m->xv_seq = (v == XV_UNLOCK2) ? 2 : 0; return;
    default:
        m->xv_seq = 0;
        m->xv = v;
        if (trap_on(m) != m->trap_mapped) map_trap(m);
        return;
    }
}

/* ---------- memory extension (docs/memory.md) ---------- */

#define XMEM_UMB_HI  UMB_LO_SIZE                    /* F0000 part, offset in xmem */
#define XMEM_POOL    (UMB_LO_SIZE + UMB_HI_SIZE)    /* 80 KB: first EMS page */

/* Point window w at its page, or at open bus (reads FFh, writes dropped)
 * when the register is FFh or past the pool. 8 bus pages. */
static void ems_map(Machine *m, int w)
{
    uint32_t base = EMS_BASE + (uint32_t)w * EMS_PAGE;
    uint8_t r = m->ems_reg[w];
    if (r < m->ems_pages) {
        uint8_t *host = m->xmem + XMEM_POOL + (uint32_t)r * EMS_PAGE;
        bus_map_rd(&m->bus, base, EMS_PAGE, host);
        bus_map_wr(&m->bus, base, EMS_PAGE, host);
    } else {
        for (uint32_t a = base; a < base + EMS_PAGE; a += PG_SIZE) {
            bus_map_rd(&m->bus, a, PG_SIZE, m->ffpage);
            bus_map_wr(&m->bus, a, PG_SIZE, m->sink);
        }
    }
}

static void set_port61(Machine *m, uint8_t v)
{
    uint64_t t = pit_now(m);
    spk_sync(m, t);
    m->ppib.out[1] = v;
    pit_set_gate(&m->pit, 2, v & 1, t);
    spk_set_now(m, t);
}

/* Port 62h / 3DAh status (R6). */
static uint8_t status62(Machine *m)
{
    uint32_t line = (uint32_t)((m->cpu.clock % POISK_CLK_PER_FRAME) / POISK_CLK_PER_LINE);
    uint8_t v = 0xC6;
    if (line >= 200) v |= 0x09;
    v |= (uint8_t)(line & 1);
    if (!m->tape_in) v |= 0x10;
    if (pit_out(&m->pit, 2, pit_now(m))) v |= 0x20;
    return v;
}

/* Keyboard columns (12 bits, active low) for the selected rows. */
static uint16_t kbd_cols(Machine *m)
{
    uint8_t rows = ppi_is_input(&m->ppia, 0, 0) ? 0 : m->ppia.out[0];
    uint16_t down = 0;
    for (int r = 0; r < 8; r++)
        if (rows & (1u << r)) down |= m->keys[r];
    return (uint16_t)(~down & 0x0FFF);
}

static int is_crtc_port(uint16_t port)
{
    return port == 0x3D4 || port == 0x3D5 || port == 0x3D8 || port == 0x3D9;
}

/* ---------- bus callbacks ---------- */

P_HOT uint8_t bus_mem_rd_slow(void *ctx, uint32_t addr)
{
    Machine *m = (Machine *)ctx;
    if (m->hdc && addr - HDC_MMIO < HDC_MMIO_SZ) return hdc_mem_rd(m->hdc, addr - HDC_MMIO);
    return 0xFF;
}

P_HOT void bus_mem_wr_slow(void *ctx, uint32_t addr, uint8_t v)
{
    Machine *m = (Machine *)ctx;
    uint32_t off = addr - VRAM_BASE;
    if (off < TRAP_SIZE) {
        m->vram[off] = v;               /* the write lands first (R7) */
        if (trap_on(m)) {
            m->latch[0] = (uint8_t)off;
            m->latch[1] = (uint8_t)(0x80 | ((off >> 8) & 0x3F));
            m->latch[2] = v;
            raise_nmi(m);
        }
        return;
    }
    if (m->hdc && addr - HDC_MMIO < HDC_MMIO_SZ) hdc_mem_wr(m->hdc, addr - HDC_MMIO, v);
}

P_HOT uint8_t bus_io_in8(void *ctx, uint16_t port)
{
    Machine *m = (Machine *)ctx;
    switch (port) {
    case 0x20: case 0x21: return pic_read(&m->pic, port & 1);
    case 0x28: m->nmi_line = 0; return m->latch[0];
    case 0x29: return m->latch[1];
    case 0x2A: return m->latch[2];
    case 0x40: case 0x41: case 0x42: return pit_read(&m->pit, port & 3, pit_now(m));
    case 0x43: return 0xFF;
    case 0x60: return ppi_read(&m->ppia, 0, 0xFF);
    case 0x69: return ppi_read(&m->ppia, 1, (uint8_t)kbd_cols(m));
    case 0x6A: return ppi_read(&m->ppia, 2, (uint8_t)(0xF0 | (kbd_cols(m) >> 8)));
    case 0x68: return ppi_read(&m->ppib, 0, 0xFF);
    case 0x61: return ppi_read(&m->ppib, 1, 0xFF);
    case 0x62: return ppi_read(&m->ppib, 2, status62(m));
    case 0x63: case 0x6B: return 0xFF;
    case 0x3DA: return status62(m);
    case XV_PORT:     return m->has_xv ? XV_ID : 0xFF;
    case XV_COL_PORT: return m->has_xv ? m->hdcol : 0xFF;
    case EMS_PORT: case EMS_PORT + 1: case EMS_PORT + 2: case EMS_PORT + 3:
        return m->xmem ? m->ems_reg[port - EMS_PORT] : 0xFF;
    case EMS_PORT_CNT: return m->xmem ? m->ems_pages : 0xFF;
    case 0xE0: case 0xE1: case 0xE2: case 0xE3:
    case 0xE4: case 0xE5: case 0xE6: case 0xE7: {
        uint8_t v = 0xFF;
        svc_in(&m->svc, port, &v);
        return v;
    }
#ifdef POISK_PORT202
    case 0x202: return 0x3F;
#endif
    default: break;
    }
    if (is_crtc_port(port)) {
        m->latch[0] = (uint8_t)port;
        m->latch[1] = 0x43;
        m->latch[2] = 0x00;
        raise_nmi(m);
        return 0x00;
    }
    if (m->fdc && fdc_owns_port(port)) return fdc_in(m->fdc, port, m->cpu.clock);
    return 0xFF;
}

P_HOT void bus_io_out8(void *ctx, uint16_t port, uint8_t v)
{
    Machine *m = (Machine *)ctx;
    switch (port) {
    case 0x20: case 0x21:
        pic_write(&m->pic, port & 1, v);
        update_irq(m);
        return;
    case 0x40: case 0x41: case 0x42: case 0x43: {
        uint64_t t = pit_now(m);
        pit_sync(m, t);
        spk_sync(m, t);
        pit_write(&m->pit, port & 3, v, t);
        spk_set_now(m, t);
        /* ch0/ch1 reprogrammed (not a latch command): end the slice */
        if (port < 0x42 || (port == 0x43 && (v >> 6) < 2 && (v & 0x30))) {
            m->resched = 1;
            m->cpu.intr |= CPU_INTR_STOP;
        }
        return;
    }
    case 0x60: m->ppia.out[0] = v; return;
    case 0x69: m->ppia.out[1] = v; return;
    case 0x6A: m->ppia.out[2] = v; return;
    case 0x6B: ppi_ctrl(&m->ppia, v); return;
    case 0x68: set_port68(m, v); return;
    case 0x61: set_port61(m, v); return;
    case 0x62: m->ppib.out[2] = v; return;
    case XV_PORT:     if (m->has_xv) xv_write(m, v); return;
    case XV_COL_PORT: if (m->has_xv) m->hdcol = v; return;
    case EMS_PORT: case EMS_PORT + 1: case EMS_PORT + 2: case EMS_PORT + 3:
        if (m->xmem) {
            m->ems_reg[port - EMS_PORT] = v;
            ems_map(m, port - EMS_PORT);
        }
        return;
    case 0xE0: case 0xE1: case 0xE2: case 0xE3:
    case 0xE4: case 0xE5: case 0xE6: case 0xE7:
        svc_out(&m->svc, port, v);       /* E3h runs the call, synchronously */
        return;
    case 0x63: {
        uint8_t o68 = m->ppib.out[0], o61 = m->ppib.out[1];
        uint64_t t = pit_now(m);
        spk_sync(m, t);
        if (ppi_ctrl(&m->ppib, v)) {     /* mode word cleared the latches (R4) */
            uint8_t n68 = m->ppib.out[0], n61 = m->ppib.out[1];
            m->ppib.out[0] = o68;
            set_port68(m, n68);
            m->ppib.out[1] = o61;
            set_port61(m, n61);
        }
        return;
    }
    default: break;
    }
    if (is_crtc_port(port)) {
        m->latch[0] = (uint8_t)port;
        m->latch[1] = 0xC3;
        m->latch[2] = v;
        raise_nmi(m);
        return;
    }
    if (m->fdc && fdc_owns_port(port)) fdc_out(m->fdc, port, v, m->cpu.clock);
}

P_HOT uint8_t bus_irq_ack(void *ctx)
{
    Machine *m = (Machine *)ctx;
    uint8_t req = m->pic.irr & (uint8_t)~m->pic.imr;
    uint8_t vec = pic_ack(&m->pic);
    if (req & 1) m->irq0_count++;        /* IRQ0 has the top priority */
    update_irq(m);
    return vec;
}

/* ---------- guest memory for the services (no side effects) ---------- */

static uint8_t svc_mem_rd(void *ctx, uint32_t addr)
{
    return machine_peek((Machine *)ctx, addr);
}

/* Through the CPU's write map: RAM, UMB, mapped EMS pages and VRAM (the NMI
 * trap does not fire); ROM, MMIO and open bus ignore the write. The map also
 * follows the ESP port's internal-RAM copy of low memory (place_low_ram). */
static void svc_mem_wr(void *ctx, uint32_t addr, uint8_t v)
{
    Machine *m = (Machine *)ctx;
    addr &= ADDR_MASK;
    uint8_t *p = m->bus.wr[addr >> PG_SHIFT];
    if (p) p[addr] = v;
    else if (addr - VRAM_BASE < VRAM_SIZE) m->vram[addr - VRAM_BASE] = v;
}

/* ---------- memory map ---------- */

/* Copy an image into a fresh buffer of `size` bytes padded with FFh. */
static uint8_t *rom_copy(const uint8_t *src, size_t len, uint32_t size)
{
    uint8_t *p = (uint8_t *)malloc(size);
    if (!p) return NULL;
    memset(p, 0xFF, size);
    memcpy(p, src, len < size ? len : size);
    return p;
}

static uint32_t round_pg(size_t len)
{
    return (uint32_t)((len + PG_SIZE - 1) & ~(size_t)(PG_SIZE - 1));
}

static void build_map(Machine *m)
{
    Bus *b = &m->bus;
    for (uint32_t a = 0; a < 0x100000u; a += PG_SIZE) {
        bus_map_rd(b, a, PG_SIZE, m->ffpage);
        bus_map_wr(b, a, PG_SIZE, m->sink);
    }
    bus_map_rd(b, 0, m->ram_size, m->ram);
    bus_map_wr(b, 0, m->ram_size, m->ram);
    bus_map_rd(b, VRAM_BASE, VRAM_SIZE, m->vram);
    bus_map_wr(b, VRAM_BASE, VRAM_SIZE, m->vram);
    bus_map_rd(b, BIOS_BASE, BIOS_SIZE, m->bios);
    if (m->cart) bus_map_rd(b, CART_BASE, m->cart_size, m->cart);
    if (m->fdcrom) bus_map_rd(b, FDCROM_BASE, m->fdcrom_size, m->fdcrom);
    if (m->hdcrom) bus_map_rd(b, HDCROM_BASE, m->hdcrom_size, m->hdcrom);
    if (m->svcrom) bus_map_rd(b, SVC_ROM_BASE, SVC_ROM_SIZE, m->svcrom);   /* read-only */
    if (m->xmem) {
        bus_map_rd(b, UMB_LO_BASE, UMB_LO_SIZE, m->xmem);
        bus_map_wr(b, UMB_LO_BASE, UMB_LO_SIZE, m->xmem);
        bus_map_rd(b, UMB_HI_BASE, UMB_HI_SIZE, m->xmem + XMEM_UMB_HI);
        bus_map_wr(b, UMB_HI_BASE, UMB_HI_SIZE, m->xmem + XMEM_UMB_HI);
        for (int w = 0; w < EMS_WINDOWS; w++) ems_map(m, w);
    }
    if (m->hdc) {
        bus_map_rd(b, HDC_MMIO, HDC_MMIO_SZ, NULL);
        bus_map_wr(b, HDC_MMIO, HDC_MMIO_SZ, NULL);
    }
    map_trap(m);
}

/* ---------- public API ---------- */

Machine *machine_create(const MachineConfig *cfg)
{
    if (!cfg || !cfg->bios || !cfg->bios_len) return NULL;
    Machine *m = (Machine *)calloc(1, sizeof *m);
    if (!m) return NULL;

    int kb = cfg->ram_kb ? cfg->ram_kb : 96;
    if (kb < 16) kb = 16;
    if (kb > 640) kb = 640;
    kb &= ~1;
    m->ram_size = (uint32_t)kb * 1024u;
    m->ram = (uint8_t *)calloc(1, m->ram_size);
    if (!m->ram) { free(m); return NULL; }

    /* Memory extension: UMB + EMS pool in one block. The 3rd calloc, so the
     * ESP port puts it in PSRAM (poisk_alloc.c). */
    if (!cfg->no_xv && cfg->mem_kb >= 1024) {
        int pages = (cfg->mem_kb - 640 - 80) / 16;
        if (pages > EMS_MAX_PAGES) pages = EMS_MAX_PAGES;
        m->ems_pages = (uint8_t)pages;
        m->xmem_size = XMEM_POOL + (uint32_t)pages * EMS_PAGE;
        m->xmem = (uint8_t *)calloc(1, m->xmem_size);
        if (!m->xmem) { free(m->ram); free(m); return NULL; }
    }
    memset(m->ems_reg, EMS_OFF, sizeof m->ems_reg);

    memset(m->ffpage, 0xFF, sizeof m->ffpage);
    memset(m->bios, 0xFF, sizeof m->bios);
    if (cfg->bios_len >= BIOS_SIZE)          /* the ROM sits at the top: take the last 8 KB */
        memcpy(m->bios, cfg->bios + cfg->bios_len - BIOS_SIZE, BIOS_SIZE);
    else
        memcpy(m->bios + BIOS_SIZE - cfg->bios_len, cfg->bios, cfg->bios_len);

    if (cfg->cart && cfg->cart_len) {
        size_t len = cfg->cart_len < CART_MAX ? cfg->cart_len : CART_MAX;
        m->cart_size = round_pg(len);
        m->cart = rom_copy(cfg->cart, len, m->cart_size);
    }
    if (cfg->fdc_rom && cfg->fdc_rom_len) {
        m->fdcrom_size = OPTROM_MAX;
        m->fdcrom = rom_copy(cfg->fdc_rom, cfg->fdc_rom_len, OPTROM_MAX);
        if (m->fdcrom && cfg->fdc_rom_len <= PG_SIZE)        /* 2 KB image: mirror x4 */
            for (uint32_t o = PG_SIZE; o < OPTROM_MAX; o += PG_SIZE)
                memcpy(m->fdcrom + o, m->fdcrom, PG_SIZE);
        m->fdc = fdc_create(m);
    }
    if (cfg->hdc_rom && cfg->hdc_rom_len) {
        size_t len = cfg->hdc_rom_len < OPTROM_MAX ? cfg->hdc_rom_len : OPTROM_MAX;
        m->hdcrom_size = round_pg(len);
        m->hdcrom = rom_copy(cfg->hdc_rom, len, m->hdcrom_size);
        m->hdc = hdc_create(m);
    }

    m->has_xv = cfg->no_xv ? 0 : 1;
    if (m->has_xv)        /* a copy: GCC rejects biased page pointers into a const array */
        m->svcrom = rom_copy(svcrom_bin, svcrom_bin_len, SVC_ROM_SIZE);
    {
        SvcMem mem = { m, svc_mem_rd, svc_mem_wr };
        svc_init(&m->svc, m->has_xv, &mem);  /* --no-xv: a real Poisk-1, no services */
    }
    m->bus.ctx = m;
    cpu_init(&m->cpu, &m->bus);
    m->trap_mapped = 2;                      /* force the first map_trap */
    build_map(m);
    machine_reset(m);
    return m;
}

void machine_destroy(Machine *m)
{
    if (!m) return;
    if (m->fdc) fdc_destroy(m->fdc);
    if (m->hdc) hdc_destroy(m->hdc);
    free(m->cart);
    free(m->fdcrom);
    free(m->hdcrom);
    free(m->svcrom);
    free(m->xmem);
    free(m->ram);
    free(m);
}

void machine_reset(Machine *m)
{
    cpu_reset(&m->cpu);
    pic_reset(&m->pic);
    pit_reset(&m->pit);
    ppi_reset(&m->ppia);
    ppi_reset(&m->ppib);                     /* 68h = 00h at power-on (R7) */
    m->xv = 0;
    m->xv_seq = 0;
    m->hdcol = XV_COL_RESET;
    memset(m->svc.latch, 0, sizeof m->svc.latch);
    map_trap(m);
    if (m->xmem) {             /* windows off (POST must not find RAM at A0000), UMB zeroed */
        memset(m->ems_reg, EMS_OFF, sizeof m->ems_reg);
        for (int w = 0; w < EMS_WINDOWS; w++) ems_map(m, w);
        memset(m->xmem, 0, XMEM_POOL);
    }
    m->latch[0] = m->latch[1] = m->latch[2] = 0;
    m->nmi_line = 0;
    m->tape_in = 1;
    m->cpu.intr = 0;
    m->resched = 0;
    uint64_t t = pit_now(m);
    m->pit_done[0] = m->pit_done[1] = t;
    m->spk_done = t;
    pit_set_gate(&m->pit, 2, 0, t);           /* 61h bit0 = 0 */
    spk_push(m, m->cpu.clock, 0);
    if (m->fdc) fdc_reset(m->fdc);
    if (m->hdc) hdc_reset(m->hdc);
}

P_HOT void machine_run_clocks(Machine *m, int32_t n)
{
    uint64_t target = m->cpu.clock + (uint64_t)(n > 0 ? n : 0);
    while (m->cpu.clock < target) {
        uint64_t now = m->cpu.clock;
        uint64_t t = now / POISK_PIT_DIV;
        uint64_t end = target;
        if (end > now + SLICE_MAX) end = now + SLICE_MAX;
        for (int ch = 0; ch < 2; ch++) {
            uint64_t r = pit_next_rise(&m->pit, ch, m->pit_done[ch] < t ? m->pit_done[ch] : t);
            if (r != UINT64_MAX) {
                uint64_t rc = r * POISK_PIT_DIV;
                if (rc < end) end = rc;
            }
        }
        if (end > now) cpu_run(&m->cpu, (int32_t)(end - now));
        if (m->resched) {
            m->resched = 0;
            m->cpu.intr &= (uint8_t)~CPU_INTR_STOP;
        }
        t = m->cpu.clock / POISK_PIT_DIV;
        pit_sync(m, t);
        spk_sync(m, t);
    }
}

void machine_run_frame(Machine *m)
{
    machine_run_clocks(m, POISK_CLK_PER_FRAME);
}

void machine_key(Machine *m, int row, int col, int down)
{
    if (row < 0 || row > 7 || col < 0 || col > 11) return;
    if (down) m->keys[row] |= (uint16_t)(1u << col);
    else m->keys[row] &= (uint16_t)~(1u << col);
}

void machine_keys_clear(Machine *m)
{
    memset(m->keys, 0, sizeof m->keys);
}

void machine_tape_in(Machine *m, int level) { m->tape_in = level ? 1 : 0; }
int  machine_tape_out(Machine *m) { return pit_out(&m->pit, 2, pit_now(m)); }

const uint8_t *machine_vram(const Machine *m) { return m->vram; }
uint8_t machine_port68(const Machine *m) { return m->ppib.out[0]; }
uint8_t machine_port6a(const Machine *m) { return m->ppia.out[2]; }
uint8_t machine_xv(const Machine *m) { return m->xv; }
uint8_t machine_hdcol(const Machine *m) { return m->hdcol; }

uint32_t machine_spk_events(const Machine *m, uint32_t rd_index, SpkEvent *out, uint32_t max, uint32_t *count)
{
    uint32_t wr = m->spk_wr;
    if (wr - rd_index > SPK_RING) rd_index = wr - SPK_RING;
    uint32_t n = 0;
    while (rd_index != wr && n < max) {
        out[n++] = m->spk[rd_index & (SPK_RING - 1)];
        rd_index++;
    }
    if (count) *count = n;
    return rd_index;
}

int machine_spk_level(const Machine *m) { return m->spk_level; }

int machine_fdd_insert(Machine *m, int drive, FILE *img, int readonly)
{
    if (!m->fdc) return -1;
    return fdc_insert(m->fdc, drive, img, readonly);
}

int machine_fdd_connect(Machine *m, int drive, int connected)
{
    if (!m->fdc) return -1;
    return fdc_connect(m->fdc, drive, connected);
}

int machine_hdd_attach(Machine *m, FILE *img)
{
    if (!m->hdc) return -1;
    return hdc_attach(m->hdc, img);
}

void machine_set_irq(Machine *m, int irq, int level)
{
    if (irq < 2 || irq > 7 || irq == 6) return;   /* IR0/IR6 = PIT, IR1 never (R12) */
    pic_set_line(&m->pic, irq, level);
    update_irq(m);
}

void machine_set_svc_backend(Machine *m, const struct SvcBackend *be)
{
    svc_set_backend(&m->svc, be);
}

int machine_svc_enabled(const Machine *m) { return m->svc.enabled; }

int machine_ems_pages(const Machine *m) { return m->xmem ? m->ems_pages : -1; }

Cpu *machine_cpu(Machine *m) { return &m->cpu; }
Bus *machine_bus(Machine *m) { return &m->bus; }
uint64_t machine_clock(const Machine *m) { return m->cpu.clock; }
uint32_t machine_irq0_count(const Machine *m) { return m->irq0_count; }

uint8_t machine_peek(Machine *m, uint32_t addr)
{
    addr &= ADDR_MASK;
    uint8_t *p = m->bus.rd[addr >> PG_SHIFT];
    if (p) return p[addr];
    if (m->hdc && addr - HDC_MMIO < HDC_MMIO_SZ) return hdc_peek(m->hdc, addr - HDC_MMIO);
    return 0xFF;
}
