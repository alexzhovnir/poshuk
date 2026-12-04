/* Poisk-1 emulator: B504 floppy card (FD1793 + C4h latch) and B942 MFM card (WD2010).
 * Spec: docs/periph.md 2.3, 2.4, 4; docs/mame.md 8.2, 8.3.
 * Protocol cross-checked against the option ROMs: FDD ADD BIOS v4.11 and
 * HDD BIOS v1.7 (Kovalenko 1992).
 * Logic partly follows the MIT C# emulator by koshovyi (Poisk1.Core:
 * Devices/Fd1793.cs, Expansion/FddController.cs, Expansion/HddController.cs)
 * and MAME p1_fdc.cpp / p1_hdc.cpp (BSD-3).
 *
 * Timing model: "instant". Every command finishes (or reaches DRQ) at the
 * moment it is written. So a C4h read never finds BUSY without DRQ/INTRQ,
 * which is what the real C4h wait-state would hold the CPU for.
 */
#include <stdlib.h>
#include <string.h>
#include "cards.h"

/* From machine.h. Not included: it re-typedefs Fdc/Hdc/Machine, which
 * clang flags in C99 mode (-Wtypedef-redefinition). */
void machine_set_irq(Machine *m, int irq, int level);
#define CARDS_CPU_HZ 5000000            /* = POISK_CPU_HZ */

#define SECSZ 512

/* Seek to a 512-byte sector and read it; zero-fill past EOF. */
static int img_read(FILE *f, long lba, uint8_t *dst)
{
    size_t n = 0;
    if (fseek(f, lba * (long)SECSZ, SEEK_SET) == 0)
        n = fread(dst, 1, SECSZ, f);
    if (n < SECSZ) memset(dst + n, 0, SECSZ - n);
    clearerr(f);
    return 1;
}

static int img_write(FILE *f, long lba, const uint8_t *src)
{
    if (fseek(f, lba * (long)SECSZ, SEEK_SET) != 0) return 0;
    return fwrite(src, 1, SECSZ, f) == SECSZ;
}

static long img_size(FILE *f)
{
    long s;
    if (fseek(f, 0, SEEK_END) != 0) return -1;
    s = ftell(f);
    fseek(f, 0, SEEK_SET);
    return s;
}

/* =====================================================================
 * B504: FD1793 at C0h-C3h, latch C4h
 * ===================================================================== */

/* status bits */
#define ST_BUSY   0x01
#define ST_DRQ    0x02   /* Type II/III */
#define ST_INDEX  0x02   /* Type I */
#define ST_TRK0   0x04   /* Type I */
#define ST_RNF    0x10   /* Type II/III (SEEK ERR on Type I) */
#define ST_HEAD   0x20   /* Type I head loaded */
#define ST_WPROT  0x40
#define ST_NRDY   0x80

#define FD_SPT    9
#define FD_HEADS  2
#define FD_TRKLEN 6250   /* bytes per MFM track at 250 kbit/s, 300 rpm */

enum { FM_IDLE, FM_READ, FM_WRITE, FM_RDADDR, FM_WRTRK };
enum { WT_GAP, WT_ID, WT_DATA };

typedef struct {
    FILE *f;
    int   ro;
    int   cyls;
    int   phys;          /* physical head cylinder (for TRACK0 only) */
    int   present;       /* a drive is connected (a disk may still be absent) */
} FdDrive;

struct Fdc {
    Machine *m;
    FdDrive  d[2];
    int      drv, side;
    uint8_t  tr, sr, dr, st;
    uint8_t  intrq, drq;
    uint8_t  type1;      /* last command was Type I (or Force Interrupt) */
    uint8_t  mode, multi;
    int8_t   dir;        /* last step direction: +1 in, -1 out */
    uint8_t  rdaddr_sec; /* rotating sector number for Read Address */
    int      pos, len;
    long     wr_lba;
    uint64_t clk;
    /* write-track parser */
    int      wt_count, wt_state, wt_f5, wt_idn, wt_have_id, wt_size;
    uint8_t  wt_id[4];
    uint8_t  buf[SECSZ];
};

static FdDrive *fd_cur(Fdc *f) { return &f->d[f->drv]; }
static int fd_ready(Fdc *f) { return f->d[f->drv].f != NULL; }

/* LBA of (tr, side, sec) on the current disk, or -1 (record not found). */
static long fd_lba(Fdc *f, int sec)
{
    FdDrive *d = fd_cur(f);
    if (!d->f || f->tr >= d->cyls || sec < 1 || sec > FD_SPT) return -1;
    return ((long)f->tr * FD_HEADS + f->side) * FD_SPT + (sec - 1);
}

static uint8_t fd_type1_status(Fdc *f)
{
    FdDrive *d = fd_cur(f);
    uint8_t s = ST_HEAD;
    /* TR00 comes from the drive: no drive, no TRK0. The B504 ROM detects
     * drive B by Restore + TEST AL,04h (FDD ADD BIOS v4.11, E10C-E152). */
    if (d->present && d->phys == 0) s |= ST_TRK0;
    if (d->f) {
        if (d->ro) s |= ST_WPROT;
        /* index pulse: 200 ms rotation, ~4 ms pulse */
        if ((f->clk % (CARDS_CPU_HZ / 5)) < (CARDS_CPU_HZ / 250)) s |= ST_INDEX;
    }
    return s;
}

static void fd_end(Fdc *f, uint8_t st)
{
    if (f->mode == FM_WRITE || f->mode == FM_WRTRK) fflush(fd_cur(f)->f);
    f->mode = FM_IDLE;
    f->multi = 0;
    f->drq = 0;
    f->intrq = 1;
    f->st = st;
}

static void fdc_hw_reset(Fdc *f)
{
    f->st = 0; f->drq = 0; f->intrq = 0;
    f->mode = FM_IDLE; f->multi = 0;
    f->pos = f->len = 0;
    f->tr = 0; f->sr = 1; f->dir = 1;
    f->type1 = 1;
    f->d[0].phys = f->d[1].phys = 0;   /* chip runs Restore after MR */
}

Fdc *fdc_create(Machine *m)
{
    Fdc *f = (Fdc *)calloc(1, sizeof(Fdc));
    if (!f) return NULL;
    f->m = m;
    f->d[0].present = 1;               /* drive A is always fitted */
    fdc_reset(f);
    return f;
}

void fdc_destroy(Fdc *f) { free(f); }

void fdc_reset(Fdc *f)
{
    f->drv = 0; f->side = 0; f->dr = 0; f->rdaddr_sec = 1;
    fdc_hw_reset(f);
}

int fdc_owns_port(uint16_t port) { return port >= 0xC0 && port <= 0xC7; }

int fdc_insert(Fdc *f, int drive, FILE *img, int readonly)
{
    FdDrive *d;
    long sz;
    if (drive < 0 || drive > 1) return -1;
    d = &f->d[drive];
    if (f->mode != FM_IDLE && drive == f->drv) fd_end(f, ST_NRDY);  /* abort transfer */
    if (!img) { d->f = NULL; return 0; }   /* eject: the drive stays connected */
    d->present = 1;
    sz = img_size(img);
    if (sz <= 0) return -1;
    d->f = img;
    d->ro = readonly;
    d->cyls = (int)(sz / (FD_HEADS * FD_SPT * SECSZ));
    if (d->cyls <= 0) d->cyls = 40;
    if (d->cyls > 255) d->cyls = 255;
    return 0;
}

int fdc_connect(Fdc *f, int drive, int connected)
{
    if (drive < 0 || drive > 1) return -1;
    f->d[drive].present = connected ? 1 : 0;
    if (!connected) f->d[drive].f = NULL;
    return 0;
}

/* Load sector f->sr for a read; returns 0 on RNF. */
static int fd_load(Fdc *f)
{
    long lba = fd_lba(f, f->sr);
    if (lba < 0) return 0;
    img_read(fd_cur(f)->f, lba, f->buf);
    f->pos = 0; f->len = SECSZ;
    return 1;
}

static uint16_t crc16_ccitt(const uint8_t *p, int n, uint16_t crc)
{
    while (n--) {
        crc ^= (uint16_t)(*p++) << 8;
        for (int i = 0; i < 8; i++)
            crc = (crc & 0x8000) ? (uint16_t)((crc << 1) ^ 0x1021) : (uint16_t)(crc << 1);
    }
    return crc;
}

static void fd_command(Fdc *f, uint8_t cmd)
{
    FdDrive *d = fd_cur(f);
    int hi = cmd >> 4;
    f->intrq = 0;

    if (hi == 0x0D) {                       /* Force Interrupt */
        if (f->mode == FM_WRITE || f->mode == FM_WRTRK) fflush(d->f);
        f->mode = FM_IDLE; f->multi = 0; f->drq = 0;
        f->type1 = 1;
        f->st = fd_type1_status(f);
        f->intrq = 1;                       /* C# model: always (INTRQ is not wired to the PIC) */
        return;
    }

    if (hi <= 0x07) {                       /* Type I */
        int step = 0, upd = 1;
        f->mode = FM_IDLE; f->drq = 0; f->type1 = 1;
        switch (hi) {
        case 0x0:                                                    /* Restore */
            if (!d->present) {
                /* no TR00 after 255 step pulses: Seek Error, TR stays 0 */
                f->tr = 0; d->phys = 255;
                f->st = (uint8_t)(fd_type1_status(f) | ST_RNF);
                f->intrq = 1;
                return;
            }
            f->tr = 0; d->phys = 0; break;
        case 0x1: d->phys += (int)f->dr - (int)f->tr; f->tr = f->dr; break; /* Seek */
        case 0x2: case 0x3: step = f->dir; upd = cmd & 0x10; break;  /* Step */
        case 0x4: case 0x5: step = f->dir = 1; upd = cmd & 0x10; break;   /* Step-in */
        default:  step = f->dir = -1; upd = cmd & 0x10; break;        /* Step-out */
        }
        if (step) {
            d->phys += step;
            if (upd) f->tr = (uint8_t)(f->tr + step);
        }
        if (d->phys < 0) { d->phys = 0; if (step < 0 && upd) f->tr = 0; }
        if (d->phys > 85) d->phys = 85;
        f->st = fd_type1_status(f);
        f->intrq = 1;
        return;
    }

    f->type1 = 0;
    f->drq = 0;
    if (!fd_ready(f)) { fd_end(f, ST_NRDY); return; }   /* no disk: fail at once */

    switch (hi) {
    case 0x8: case 0x9:                     /* Read Sector(s) */
        if (!fd_load(f)) { fd_end(f, ST_RNF); return; }
        f->mode = FM_READ; f->multi = (cmd & 0x10) != 0;
        f->drq = 1; f->st = ST_BUSY | ST_DRQ;
        return;
    case 0xA: case 0xB:                     /* Write Sector(s) */
        if (d->ro) { fd_end(f, ST_WPROT); return; }
        f->wr_lba = fd_lba(f, f->sr);
        if (f->wr_lba < 0) { fd_end(f, ST_RNF); return; }
        f->mode = FM_WRITE; f->multi = (cmd & 0x10) != 0;
        f->pos = 0; f->len = SECSZ;
        f->drq = 1; f->st = ST_BUSY | ST_DRQ;
        return;
    case 0xC: {                             /* Read Address */
        uint8_t id[8] = { 0xA1, 0xA1, 0xA1, 0xFE, 0, 0, 0, 2 };
        uint16_t crc;
        if (f->tr >= d->cyls) { fd_end(f, ST_RNF); return; }
        id[4] = f->tr; id[5] = (uint8_t)f->side; id[6] = f->rdaddr_sec;
        crc = crc16_ccitt(id, 8, 0xFFFF);
        memcpy(f->buf, id + 4, 4);
        f->buf[4] = (uint8_t)(crc >> 8); f->buf[5] = (uint8_t)crc;
        f->rdaddr_sec = (uint8_t)(f->rdaddr_sec % FD_SPT + 1);
        f->sr = f->tr;                      /* WD179x: track goes to SR */
        f->pos = 0; f->len = 6;
        f->mode = FM_RDADDR; f->drq = 1; f->st = ST_BUSY | ST_DRQ;
        return;
    }
    case 0xE:                               /* Read Track: no data (not modelled) */
        fd_end(f, 0);
        return;
    default:                                /* 0xF Write Track (format) */
        if (d->ro) { fd_end(f, ST_WPROT); return; }
        f->mode = FM_WRTRK;
        f->wt_count = 0; f->wt_state = WT_GAP; f->wt_f5 = 0; f->wt_have_id = 0;
        f->drq = 1; f->st = ST_BUSY | ST_DRQ;
        return;
    }
}

/* One sector transferred: next sector (multi) or end. */
static void fd_sector_done(Fdc *f)
{
    if (f->multi) {
        f->sr++;
        if (f->mode == FM_READ && fd_load(f)) return;
        if (f->mode == FM_WRITE && (f->wr_lba = fd_lba(f, f->sr)) >= 0) { f->pos = 0; return; }
        /* WD179x: the multi-record command searches for the next ID and
         * ends with Record Not Found past the last sector of the track */
        fd_end(f, ST_RNF);
        return;
    }
    fd_end(f, 0);
}

/* Write Track: parse the MFM byte stream; data fields go to the image. */
static void fd_wrtrk_byte(Fdc *f, uint8_t b)
{
    switch (f->wt_state) {
    case WT_GAP:
        if (b == 0xF5) { f->wt_f5++; break; }
        if (f->wt_f5 && b == 0xFE) { f->wt_state = WT_ID; f->wt_idn = 0; }
        else if (f->wt_f5 && (b == 0xFB || b == 0xF8) && f->wt_have_id) {
            f->wt_state = WT_DATA; f->pos = 0;
            f->wt_size = 128 << (f->wt_id[3] & 3);
        }
        f->wt_f5 = 0;
        break;
    case WT_ID:
        f->wt_id[f->wt_idn++] = b;
        if (f->wt_idn == 4) { f->wt_have_id = 1; f->wt_state = WT_GAP; }
        break;
    default:                                /* WT_DATA */
        if (f->pos < SECSZ) f->buf[f->pos] = b;
        if (++f->pos >= f->wt_size) {
            if (f->wt_size == SECSZ) {
                long lba = fd_lba(f, f->wt_id[2]);
                if (lba >= 0) img_write(fd_cur(f)->f, lba, f->buf);
            }
            f->wt_have_id = 0; f->wt_state = WT_GAP;
        }
        break;
    }
    if (++f->wt_count >= FD_TRKLEN) fd_end(f, 0);
}

P_HOT uint8_t fdc_in(Fdc *f, uint16_t port, uint64_t clock)
{
    f->clk = clock;
    switch (port) {
    case 0xC0: {                            /* status; read clears INTRQ */
        uint8_t s = f->type1 ? (uint8_t)((f->st & (ST_BUSY | ST_NRDY | ST_RNF)) | fd_type1_status(f)) : f->st;
        f->intrq = 0;
        return s;
    }
    case 0xC1: return f->tr;
    case 0xC2: return f->sr;
    case 0xC3:
        if (P_LIKELY(f->drq) && (f->mode == FM_READ || f->mode == FM_RDADDR)) {
            f->dr = f->buf[f->pos++];
            if (f->pos >= f->len) {
                if (f->mode == FM_RDADDR) fd_end(f, 0);
                else fd_sector_done(f);
            }
        }
        return f->dr;
    case 0xC4:
        /* Real card holds the CPU (IOCHRDY) while BUSY without DRQ/INTRQ.
         * The instant model never leaves that state; if it ever does,
         * finish the command so the ROM loop exits cleanly. */
        if (P_UNLIKELY((f->st & ST_BUSY) && !f->drq && !f->intrq))
            fd_end(f, f->st & (uint8_t)~ST_BUSY);
        return f->drq;
    case 0xC6: return 0x00;                 /* motor status: always on (MAME) */
    default:   return 0xFF;                 /* C5, C7 */
    }
}

P_HOT void fdc_out(Fdc *f, uint16_t port, uint8_t v, uint64_t clock)
{
    f->clk = clock;
    switch (port) {
    case 0xC0: fd_command(f, v); break;
    case 0xC1: f->tr = v; break;
    case 0xC2: f->sr = v; break;
    case 0xC3:
        f->dr = v;
        if (P_LIKELY(f->drq)) {
            if (f->mode == FM_WRITE) {
                f->buf[f->pos++] = v;
                if (f->pos >= SECSZ) {
                    img_write(fd_cur(f)->f, f->wr_lba, f->buf);
                    fd_sector_done(f);
                }
            } else if (f->mode == FM_WRTRK) {
                fd_wrtrk_byte(f, v);
            }
        }
        break;
    case 0xC4:
        /* D1 drive B (else A), D2/D3 motors, D4 side, D5 density, D6 /RESET */
        if (!(v & 0x40)) fdc_hw_reset(f);
        f->drv = (v & 0x02) ? 1 : 0;
        f->side = (v >> 4) & 1;
        break;
    default: break;                         /* C5-C7 ignored */
    }
}

uint8_t fdc_peek(Fdc *f, uint16_t port)
{
    switch (port) {
    case 0xC0: return f->type1 ? (uint8_t)((f->st & (ST_BUSY | ST_NRDY | ST_RNF)) | fd_type1_status(f)) : f->st;
    case 0xC1: return f->tr;
    case 0xC2: return f->sr;
    case 0xC3: return (f->drq && f->pos < f->len && (f->mode == FM_READ || f->mode == FM_RDADDR))
                      ? f->buf[f->pos] : f->dr;
    case 0xC4: return f->drq;
    case 0xC6: return 0x00;
    default:   return 0xFF;
    }
}

/* =====================================================================
 * B942: WD2010 task file in MMIO D0000-D0FFF, IRQ5
 *   000-1FF sector buffer (byte 1FF triggers the next sector)
 *   800-807 task file (mirrored through 8FF), C00 control/status
 * ===================================================================== */

#define HD_HEADS 4
#define HD_SPT   17
#define HD_CYLSZ ((long)HD_HEADS * HD_SPT * SECSZ)

#define WS_ERR  0x01
#define WS_DRQ  0x08
#define WS_SC   0x10
#define WS_RDY  0x40
#define WE_IDNF 0x10

enum { HM_IDLE, HM_READ, HM_WRITE, HM_FORMAT };

struct Hdc {
    Machine *m;
    FILE    *f;
    int      cyls;       /* accessible cylinders */
    uint8_t  nib;        /* C00 low nibble: ~drive-type index */
    uint8_t  reg[8];     /* task file as written */
    uint8_t  err, st, drq, irq, mode;
    int      count, fmt_c, fmt_h;
    long     lba;
    uint8_t  buf[SECSZ];
};

static void hd_irq(Hdc *h, int level)
{
    if (h->irq == level) return;
    h->irq = (uint8_t)level;
    if (h->m) machine_set_irq(h->m, 5, level);
}

static void hd_complete(Hdc *h)
{
    if (h->mode == HM_WRITE || h->mode == HM_FORMAT) fflush(h->f);
    h->mode = HM_IDLE; h->drq = 0;
    h->st = WS_RDY | WS_SC;
    hd_irq(h, 1);
}

static void hd_fail(Hdc *h, uint8_t e)
{
    if (h->mode == HM_WRITE || h->mode == HM_FORMAT) fflush(h->f);
    h->mode = HM_IDLE; h->drq = 0;
    h->err = e;
    h->st = WS_RDY | WS_SC | WS_ERR;
    hd_irq(h, 1);
}

Hdc *hdc_create(Machine *m)
{
    Hdc *h = (Hdc *)calloc(1, sizeof(Hdc));
    if (!h) return NULL;
    h->m = m;
    h->nib = 0x0F;                          /* table entry 0: 615 x 4 */
    hdc_reset(h);
    return h;
}

void hdc_destroy(Hdc *h)
{
    if (h && h->f) fflush(h->f);
    free(h);
}

void hdc_reset(Hdc *h)
{
    memset(h->reg, 0, sizeof h->reg);
    h->err = 0; h->drq = 0; h->mode = HM_IDLE;
    h->st = WS_RDY | WS_SC;
    hd_irq(h, 0);
}

int hdc_attach(Hdc *h, FILE *img)
{
    long sz;
    int c, idx, tc;
    if (h->mode != HM_IDLE) hd_fail(h, WE_IDNF);   /* abort transfer */
    if (!img) { h->f = NULL; return 0; }
    sz = img_size(img);
    if (sz < 0) return -1;
    c = (int)(sz / HD_CYLSZ);
    /* Pick a 4-head entry of the ROM v1.7 drive table (index = ~C00 & 0Fh). */
    if (c <= 153)      { idx = 9; tc = 153; }
    else if (c <= 306) { idx = 3; tc = 306; }
    else               { idx = 0; tc = 615; }
    if (c < tc) c = tc;                     /* reads past EOF give zeros, writes extend */
    if (c > 1024) c = 1024;
    h->f = img;
    h->cyls = c;
    h->nib = (uint8_t)(~idx & 0x0F);
    return 0;
}

static void hd_command(Hdc *h, uint8_t cmd)
{
    int head = h->reg[6] & 7;
    int drive = (h->reg[6] >> 3) & 3;
    int sec = h->reg[3];
    int cyl = h->reg[4] | ((h->reg[5] & 3) << 8);
    int ok = (drive == 0 && h->f != NULL);

    hd_irq(h, 0);
    h->drq = 0; h->err = 0;
    h->mode = HM_IDLE;
    h->count = h->reg[2] ? h->reg[2] : 256;
    if (ok && (cmd & 0xE0) == 0x20 &&       /* read/write: check the ID */
        (cyl >= h->cyls || head >= HD_HEADS || sec < 1 || sec > HD_SPT)) {
        hd_fail(h, WE_IDNF); return;
    }
    if (ok && (cmd & 0xF0) == 0x50 && (cyl >= h->cyls || head >= HD_HEADS)) {
        hd_fail(h, WE_IDNF); return;
    }
    h->lba = ((long)cyl * HD_HEADS + head) * HD_SPT + (sec - 1);

    switch (cmd & 0xF0) {
    case 0x10:                              /* Restore */
    case 0x70:                              /* Seek */
        if (ok) hd_complete(h); else hd_fail(h, WE_IDNF);
        break;
    case 0x20:                              /* Read sector(s) */
        if (!ok) { hd_fail(h, WE_IDNF); break; }
        img_read(h->f, h->lba, h->buf);
        h->mode = HM_READ; h->drq = 1; h->st = WS_RDY | WS_SC | WS_DRQ;
        break;
    case 0x30:                              /* Write sector(s) */
        if (!ok) { hd_fail(h, WE_IDNF); break; }
        h->mode = HM_WRITE; h->drq = 1; h->st = WS_RDY | WS_SC | WS_DRQ;
        break;
    case 0x50:                              /* Format track: wait for the ID table */
        if (!ok) { hd_fail(h, WE_IDNF); break; }
        h->fmt_c = cyl; h->fmt_h = head;
        h->mode = HM_FORMAT; h->drq = 1; h->st = WS_RDY | WS_SC | WS_DRQ;
        break;
    default:                                /* Scan ID, set parameter, ...: acknowledge */
        hd_complete(h);
        break;
    }
}

/* One sector done. WD2010: SC (reg 2) counts down; while sectors remain,
 * SN (reg 3) counts up inside the current track. There is no carry into
 * the next head or cylinder: past sector HD_SPT the next ID is not found
 * (IDNF). The B942 ROM splits requests at track ends itself (periph.md 2.4).
 * Returns 1 when another sector follows. */
static int hd_advance(Hdc *h)
{
    h->reg[2]--;
    if (--h->count <= 0) { hd_complete(h); return 0; }
    if (h->reg[3] >= HD_SPT) { hd_fail(h, WE_IDNF); return 0; }
    h->reg[3]++;
    h->lba++;
    return 1;
}

static void hd_next_read(Hdc *h)
{
    if (hd_advance(h)) img_read(h->f, h->lba, h->buf);   /* DRQ stays set */
}

static void hd_buffer_full(Hdc *h)
{
    if (h->mode == HM_FORMAT) {
        long l0 = ((long)h->fmt_c * HD_HEADS + h->fmt_h) * HD_SPT;
        memset(h->buf, 0, SECSZ);
        for (int s = 0; s < HD_SPT; s++) img_write(h->f, l0 + s, h->buf);
        hd_complete(h);
        return;
    }
    if (!img_write(h->f, h->lba, h->buf)) { hd_fail(h, WE_IDNF); return; }
    hd_advance(h);
}

P_HOT uint8_t hdc_mem_rd(Hdc *h, uint32_t off)
{
    off &= 0xFFF;
    if (P_LIKELY(off < SECSZ)) {
        uint8_t v = h->buf[off];
        if (off == SECSZ - 1 && h->mode == HM_READ) hd_next_read(h);
        return v;
    }
    if ((off & 0xF00) == 0x800) {
        switch (off & 7) {
        case 1: return h->err;
        case 7: hd_irq(h, 0); return h->st;     /* status read clears INTRQ */
        default: return h->reg[off & 7];
        }
    }
    if (off == 0xC00) return (uint8_t)((h->drq ? 0x80 : 0) | 0x30 | h->nib);
    return 0xFF;
}

P_HOT void hdc_mem_wr(Hdc *h, uint32_t off, uint8_t v)
{
    off &= 0xFFF;
    if (P_LIKELY(off < SECSZ)) {
        h->buf[off] = v;
        if (off == SECSZ - 1 && (h->mode == HM_WRITE || h->mode == HM_FORMAT)) hd_buffer_full(h);
        return;
    }
    if ((off & 0xF00) == 0x800) {
        h->reg[off & 7] = v;                /* reg 1 = write precomp */
        if ((off & 7) == 7) hd_command(h, v);
    }
    /* C00 writes: drive/head select latch, no effect here */
}

uint8_t hdc_peek(Hdc *h, uint32_t off)
{
    off &= 0xFFF;
    if (off < SECSZ) return h->buf[off];
    if ((off & 0xF00) == 0x800) {
        switch (off & 7) {
        case 1: return h->err;
        case 7: return h->st;
        default: return h->reg[off & 7];
        }
    }
    if (off == 0xC00) return (uint8_t)((h->drq ? 0x80 : 0) | 0x30 | h->nib);
    return 0xFF;
}
