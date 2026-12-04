/* Poisk-1 emulator: the machine (memory map, ports, NMI trap, timing).
 * Spec: fw/poisk-emu/docs/resolved.md (authoritative), then bios.md, mame.md.
 *
 * Clocks: one 15 MHz crystal. CPU 5 MHz. PIT 1.25 MHz = CPU/4.
 * Raster 912 x 262 pixel clocks at 15 MHz = 304 CPU clocks per line,
 * 79 648 CPU clocks per frame (62.78 Hz). Lines 0-199 visible, 200-261 vblank.
 */
#ifndef POISK_MACHINE_H
#define POISK_MACHINE_H

#include <stdio.h>
#include "cpu8088.h"

#define POISK_CPU_HZ        5000000
#define POISK_CLK_PER_LINE  304
#define POISK_LINES         262
#define POISK_CLK_PER_FRAME (POISK_CLK_PER_LINE * POISK_LINES)
#define POISK_PIT_DIV       4          /* CPU clocks per PIT clock */

#define VRAM_BASE 0xB8000u
#define VRAM_SIZE 0x8000u              /* 32 KB, B8000-BFFFF */

typedef struct Fdc Fdc;                /* cards.h */
typedef struct Hdc Hdc;

typedef struct MachineConfig {
    const uint8_t *bios;        /* 8 KB system ROM (mapped at FE000), required */
    size_t         bios_len;
    int            ram_kb;      /* conventional RAM at 0: 96 (stock) .. 640 */
    int            mem_kb;      /* total RAM of the memory extension (docs/memory.md):
                                   0 = none (Poisk-1 map); 1024 / 2048 / 4096 = Poisk-0:
                                   UMB B0000-B7FFF + F0000-FBFFF and an EMS pool of
                                   (mem_kb - 640 - 80) / 16 pages (max 254) behind
                                   window A0000-AFFFF, ports 208h-20Ch. Independent of
                                   ram_kb (normally 640). Ignored with no_xv. */
    const uint8_t *cart;        /* B003 cartridge ROM image, mapped at C0000, or NULL */
    size_t         cart_len;
    const uint8_t *fdc_rom;     /* B504 ROM (2 KB mirrored x4, or 8 KB) at E0000, NULL = no B504 */
    size_t         fdc_rom_len;
    const uint8_t *hdc_rom;     /* B942 ROM at E2000, NULL = no B942 */
    size_t         hdc_rom_len;
    int            cpu_mhz_x10; /* 50 = 5 MHz (only affects real-time pacing, not emulated clocks) */
    int            no_xv;       /* 1 = strict Poisk-1: no HD extension (ports E8h/E9h read FFh),
                                   no INT E0h services (ports E0h-E7h read FFh, no ROM at E4000h);
                                   0 = Poisk-0 / N1 extensions present (docs/hd-mode.md,
                                   docs/services.md) */
} MachineConfig;

/* HD extension ports (Poisk-0 / N1, docs/hd-mode.md). E0h-E7h: services (svc.h). */
#define XV_PORT     0xE8u       /* XV control: read 50h; write 50h, 30h, value */
#define XV_COL_PORT 0xE9u       /* HD colours: low nibble bg, high nibble fg (RGBI) */
#define XV_ID       0x50u       /* read of E8h when the extension exists ('P') */
#define XV_UNLOCK1  0x50u       /* 'P' */
#define XV_UNLOCK2  0x30u       /* '0' */
#define XV_HD       0x01u       /* XV bit0: 640x400 1 bpp linear, NMI memory trap off */
#define XV_COL_RESET 0xF0u      /* white on black */

/* Memory extension (Poisk-0 / N1, docs/memory.md). */
#define EMS_PORT      0x208u    /* 208h-20Bh: page registers of windows 0-3 */
#define EMS_PORT_CNT  0x20Cu    /* read-only: number of EMS pages */
#define EMS_WINDOWS   4
#define EMS_BASE      0xA0000u  /* window w at A0000 + w * 16 KB */
#define EMS_PAGE      0x4000u   /* 16 KB */
#define EMS_OFF       0xFFu     /* register value: window off */
#define EMS_MAX_PAGES 254
#define UMB_LO_BASE   0xB0000u  /* B0000-B7FFF */
#define UMB_LO_SIZE   0x8000u
#define UMB_HI_BASE   0xF0000u  /* F0000-FBFFF */
#define UMB_HI_SIZE   0xC000u

/* Ring of speaker level changes, for the host audio side. */
#ifndef SPK_RING
#define SPK_RING 4096          /* power of two; the ESP build uses 256 */
#endif
typedef struct SpkEvent { uint64_t clock; uint8_t level; } SpkEvent;

typedef struct Machine Machine;

Machine *machine_create(const MachineConfig *cfg);   /* calls machine_reset */
void     machine_destroy(Machine *m);
void     machine_reset(Machine *m);
/* Emulate exactly one raster frame (POISK_CLK_PER_FRAME clocks). */
void     machine_run_frame(Machine *m);
/* Emulate n clocks (any amount; keeps raster position across calls). */
void     machine_run_clocks(Machine *m, int32_t n);

/* Keyboard matrix: row 0..7, col 0..11. Thread: call between frames. */
void     machine_key(Machine *m, int row, int col, int down);
void     machine_keys_clear(Machine *m);

/* Tape input level (1 = high) and output level (PIT ch2 OUT) for a cassette. */
void     machine_tape_in(Machine *m, int level);
int      machine_tape_out(Machine *m);

/* Video state for renderers. */
const uint8_t *machine_vram(const Machine *m);      /* 32 KB at B8000 */
uint8_t  machine_port68(const Machine *m);
uint8_t  machine_port6a(const Machine *m);
uint8_t  machine_xv(const Machine *m);              /* XV register (port E8h), 0 at reset */
uint8_t  machine_hdcol(const Machine *m);           /* port E9h, F0h at reset */

/* Speaker: events since *rd_index (ring of SPK_RING). Returns new index. */
uint32_t machine_spk_events(const Machine *m, uint32_t rd_index, SpkEvent *out, uint32_t max, uint32_t *count);
int      machine_spk_level(const Machine *m);

/* Disks (need the matching card in the config). FILE* stays open, owned by caller.
 * Returns 0 on success. */
int      machine_fdd_insert(Machine *m, int drive, FILE *img, int readonly);
/* Connect an empty drive (drive B without an image). Drive A is always there. */
int      machine_fdd_connect(Machine *m, int drive, int connected);
int      machine_hdd_attach(Machine *m, FILE *img);

/* INT E0h services (svc.h): the platform backend, NULL = none (00h reports
 * caps 0). The backend must outlive the machine or be reset to NULL. */
struct SvcBackend;
void     machine_set_svc_backend(Machine *m, const struct SvcBackend *be);
int      machine_svc_enabled(const Machine *m);     /* 0 with no_xv */
/* Memory extension: EMS page count (0-254), -1 = no extension (no_xv or mem_kb 0). */
int      machine_ems_pages(const Machine *m);

/* Interrupt line from a card (IRQ 2..7), level. */
void     machine_set_irq(Machine *m, int irq, int level);

/* Debug / test access. */
Cpu     *machine_cpu(Machine *m);
Bus     *machine_bus(Machine *m);
uint64_t machine_clock(const Machine *m);
uint8_t  machine_peek(Machine *m, uint32_t addr);   /* no side effects */
uint32_t machine_irq0_count(const Machine *m);      /* IRQ0 accepted by CPU, for tests */

#endif
