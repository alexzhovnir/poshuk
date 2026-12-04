/* Poisk-1 emulator: 8259 PIC, 8253 PIT, 8255 PPI.
 * Spec: docs/resolved.md R3, R4, R5, R13, R14.
 *
 * PIT model (lazy): a running channel is described by load_t (the PIT clock
 * at which the count was loaded into the counting element) and reload (N).
 * OUT and the counter value are pure functions of e = t - load_t.
 *   e < 0  : count written, not loaded yet (or a mode 2/3 count change that
 *            takes effect at the end of the current period, see rebase).
 *   gate low in modes 0/2/3/4: counting is frozen; load_t then holds the
 *            frozen e (as a signed value) instead of a time.
 * out_static: OUT when not armed. In modes 2/3 while e < 0: bit1 = rebased
 *            (old cycle still running), bit0 = OUT of the old half-cycle.
 * null_count: 1 = no count written since the mode word (private meaning).
 */
#include "devices.h"
#include "devices_priv.h"

/* ======================= 8259A ======================= */

void pic_reset(Pic *p)
{
    p->irr = p->isr = p->imr = 0;
    p->icw_step = 0;
    p->icw1 = p->icw4 = 0;
    p->vbase = 0x08;
    p->read_isr = 0;
    p->lines = 0;
}

static int lowest_bit(uint8_t v)
{
    for (int i = 0; i < 8; i++)
        if (v & (1u << i)) return i;
    return 8;
}

void pic_write(Pic *p, int a0, uint8_t v)
{
    if (!a0) {
        if (v & 0x10) {                    /* ICW1 */
            p->icw1 = v;
            p->imr = 0;                    /* R14: ICW1 clears IMR */
            p->isr = 0;
            p->irr = 0;
            p->read_isr = 0;
            p->icw_step = 2;
        } else if (v & 0x08) {             /* OCW3 */
            if (v & 0x02) p->read_isr = v & 1;
        } else {                           /* OCW2 */
            int cmd = v >> 5;
            if (cmd == 1 || cmd == 5) {    /* non-specific EOI (rotate ignored) */
                int b = lowest_bit(p->isr);
                if (b < 8) p->isr &= (uint8_t)~(1u << b);   /* empty ISR: no-op */
            } else if (cmd == 3 || cmd == 7) {
                p->isr &= (uint8_t)~(1u << (v & 7));
            }
        }
        return;
    }
    switch (p->icw_step) {
    case 2:
        p->vbase = v & 0xF8;
        if (!(p->icw1 & 0x02)) p->icw_step = 3;            /* cascade: ICW3 */
        else p->icw_step = (p->icw1 & 0x01) ? 4 : 0;
        break;
    case 3:
        p->icw_step = (p->icw1 & 0x01) ? 4 : 0;
        break;
    case 4:
        p->icw4 = v;
        p->icw_step = 0;
        break;
    default:
        p->imr = v;                        /* OCW1 */
        break;
    }
}

uint8_t pic_read(Pic *p, int a0)
{
    if (a0) return p->imr;
    return p->read_isr ? p->isr : p->irr;
}

P_HOT void pic_set_line(Pic *p, int irq, int level)
{
    uint8_t bit = (uint8_t)(1u << (irq & 7));
    if (level) {
        if (!(p->lines & bit)) p->irr |= bit;   /* rising edge */
        p->lines |= bit;
    } else {
        p->lines &= (uint8_t)~bit;
    }
}

P_HOT int pic_pending(const Pic *p)
{
    uint8_t req = p->irr & (uint8_t)~p->imr;
    if (!req) return 0;
    if (!p->isr) return 1;
    return lowest_bit(req) < lowest_bit(p->isr);
}

P_HOT uint8_t pic_ack(Pic *p)
{
    uint8_t req = p->irr & (uint8_t)~p->imr;
    if (!req) return (uint8_t)(p->vbase | 7);       /* spurious IR7 */
    int r = lowest_bit(req);
    uint8_t bit = (uint8_t)(1u << r);
    p->irr &= (uint8_t)~bit;
    if (!(p->icw4 & 0x02)) p->isr |= bit;           /* no AEOI */
    return (uint8_t)(p->vbase + r);
}

/* ======================= 8253 ======================= */

#define NO_EDGE UINT64_MAX

static uint32_t bcd2bin(uint16_t v)
{
    return (uint32_t)((v >> 12) & 15) * 1000 + ((v >> 8) & 15) * 100 + ((v >> 4) & 15) * 10 + (v & 15);
}
static uint16_t bin2bcd(uint32_t v)
{
    v %= 10000;
    return (uint16_t)(((v / 1000) << 12) | (((v / 100) % 10) << 8) | (((v / 10) % 10) << 4) | (v % 10));
}

/* Effective count N in clocks. */
static uint32_t ch_n(const PitCh *c)
{
    if (c->bcd) {
        uint32_t n = bcd2bin(c->reload);
        return n ? n : 10000;
    }
    return c->reload ? c->reload : 65536u;
}

static int gate_freezes(int mode) { return mode == 0 || mode == 2 || mode == 3 || mode == 4; }

static int64_t ch_e(const PitCh *c, uint64_t t)
{
    if (!c->gate && gate_freezes(c->mode)) return (int64_t)c->load_t;
    return (int64_t)(t - c->load_t);
}

/* Mode 3 high half length. */
static uint32_t m3_high(uint32_t n) { return (n + 1) >> 1; }

static int ch_out(const PitCh *c, uint64_t t)
{
    if (!c->armed) return c->out_static & 1;
    if (!c->gate && (c->mode == 2 || c->mode == 3)) return 1;
    int64_t e = ch_e(c, t);
    int64_t n = ch_n(c);
    switch (c->mode) {
    case 0:
    case 1:
        if (e < 0) return c->out_static & 1;
        return e >= n;
    case 4:
    case 5:
        if (e < 0) return c->out_static & 1;
        return e != n;
    case 2:
        if (e < 0) return (c->out_static & 2) ? (-e != 1) : 1;
        if (n < 2) return 1;
        return (e % n) != n - 1;
    default: /* 3 */
        if (e < 0) return (c->out_static & 2) ? (c->out_static & 1) : 1;
        return (e % n) < (int64_t)m3_high((uint32_t)n);
    }
}

/* Counting element value (binary, 0..65536 / 0..10000) at time t. */
static uint32_t ch_count(const PitCh *c, uint64_t t)
{
    int64_t n = ch_n(c);
    int64_t m = c->bcd ? 10000 : 65536;
    if (!c->armed) return (uint32_t)n;
    int64_t e = ch_e(c, t);
    int64_t v;
    switch (c->mode) {
    case 0: case 1: case 4: case 5:
        if (e < 0) return (uint32_t)n;
        v = (n - e) % m;
        if (v < 0) v += m;
        return (uint32_t)v;
    case 2:
        if (e < 0) return (c->out_static & 2) ? (uint32_t)(-e) : (uint32_t)n;
        return (uint32_t)(n - e % n);
    default: { /* 3 */
        if (e < 0) {
            /* Rebased: the old half cycle still runs until t_end, counting
             * down by 2. High half (out_static 3): load_t = t_end -
             * m3_high(n), so t_end - t = -e + m3_high(n). Low half
             * (out_static 2): load_t = t_end. */
            if ((c->out_static & 3) == 3)
                return (uint32_t)((2 * (-e) + 2 * (int64_t)m3_high((uint32_t)n)) % m);
            return (c->out_static & 2) ? (uint32_t)((-e * 2) % m) : (uint32_t)n;
        }
        int64_t p = e % n;
        if (n & 1) {
            int64_t h = (n + 1) >> 1;
            return (uint32_t)((n - 1) - 2 * (p < h ? p : p - h));
        }
        int64_t h = n >> 1;
        return (uint32_t)(n - 2 * (p < h ? p : p - h));
    }
    }
}

void pit_reset(Pit *p)
{
    for (int i = 0; i < 3; i++) {
        PitCh *c = &p->ch[i];
        c->reload = 0;
        c->mode = 0;
        c->rw = 3;
        c->bcd = 0;
        c->gate = 1;
        c->latched = c->latch_hi_next = c->write_hi_next = 0;
        c->null_count = 1;
        c->latch = 0;
        c->wlow = 0;
        c->load_t = 0;
        c->armed = 0;
        c->out_static = 0;
    }
}

/* A full count value was written at time t. */
static void ch_load(PitCh *c, uint64_t t)
{
    int first = c->null_count;
    c->null_count = 0;
    switch (c->mode) {
    case 0:
    case 4:
        c->armed = 1;
        c->out_static = c->mode == 4;
        if (c->gate) c->load_t = t + 1;
        else c->load_t = (uint64_t)(int64_t)-1;     /* frozen e = -1 */
        break;
    case 1:
    case 5:
        /* waits for a gate trigger; reload is used on the next trigger */
        break;
    default: /* 2, 3 */
        if (!c->gate) {                 /* starts on the gate rising edge */
            c->armed = 1;
            c->out_static = 1;
            c->load_t = 0;
            break;
        }
        if (first || !c->armed) {
            c->armed = 1;
            c->out_static = 1;
            c->load_t = t + 1;
            break;
        }
        /* Rebase: the new count takes effect at the end of the current
         * period (mode 2) or half period (mode 3). reload already holds
         * the new value, so recompute with the old one. */
        break;
    }
}

/* Mode 2/3 count change while counting. old_n = count before the write. */
static void ch_rebase(PitCh *c, uint64_t t, uint32_t old_n)
{
    int64_t e = (int64_t)(t - c->load_t);
    uint64_t t_end;
    uint32_t n = ch_n(c);
    if (e < 0 && !(c->out_static & 2)) return;   /* first count not loaded yet: replace */
    if (c->mode == 2) {
        if (e < 0) t_end = c->load_t;
        else t_end = t + (old_n - (uint64_t)(e % old_n));
        c->load_t = t_end;
        c->out_static = 3;
        return;
    }
    /* mode 3 */
    int high;
    if (e < 0) {
        high = c->out_static & 1;
        t_end = high ? c->load_t + m3_high(old_n) : c->load_t;
    } else {
        uint64_t p = (uint64_t)e % old_n, h = m3_high(old_n);
        high = p < h;
        t_end = high ? t + (h - p) : t + (old_n - p);
    }
    if (high) {
        c->load_t = t_end - m3_high(n);   /* new cycle's low half starts at t_end */
        c->out_static = 3;
    } else {
        c->load_t = t_end;                /* new cycle's high half starts at t_end */
        c->out_static = 2;
    }
}

void pit_write(Pit *p, int port, uint8_t v, uint64_t t)
{
    port &= 3;
    if (port == 3) {
        int sc = v >> 6;
        if (sc == 3) return;                    /* 8254 read-back: not on 8253 */
        PitCh *c = &p->ch[sc];
        int rw = (v >> 4) & 3;
        if (rw == 0) {                          /* counter latch */
            if (!c->latched) {
                uint32_t cnt = ch_count(c, t);
                c->latch = c->bcd ? bin2bcd(cnt) : (uint16_t)cnt;
                c->latched = 1;
            }
            return;
        }
        int mode = (v >> 1) & 7;
        if (mode > 5) mode -= 4;
        c->rw = (uint8_t)rw;
        c->mode = (uint8_t)mode;
        c->bcd = v & 1;
        c->latched = 0;
        c->latch_hi_next = 0;
        c->write_hi_next = 0;
        c->null_count = 1;
        c->armed = 0;
        c->out_static = mode == 0 ? 0 : 1;
        return;
    }
    PitCh *c = &p->ch[port];
    uint32_t old_n = ch_n(c);
    int was_running = c->armed && !c->null_count && (c->mode == 2 || c->mode == 3) && c->gate;
    switch (c->rw) {
    case 1: c->reload = v; break;
    case 2: c->reload = (uint16_t)(v << 8); break;
    default:
        if (!c->write_hi_next) {
            c->wlow = v;
            c->write_hi_next = 1;
            if (c->mode == 0) {                 /* first byte stops counting, OUT low */
                c->armed = 0;
                c->out_static = 0;
                c->null_count = 1;
            }
            return;
        }
        c->write_hi_next = 0;
        c->reload = (uint16_t)(c->wlow | (v << 8));
        break;
    }
    if (was_running) {
        c->null_count = 0;
        ch_rebase(c, t, old_n);
    } else {
        ch_load(c, t);
    }
}

uint8_t pit_read(Pit *p, int port, uint64_t t)
{
    port &= 3;
    if (port == 3) return 0xFF;
    PitCh *c = &p->ch[port];
    uint16_t v;
    if (c->latched) {
        v = c->latch;
    } else {
        uint32_t cnt = ch_count(c, t);
        v = c->bcd ? bin2bcd(cnt) : (uint16_t)cnt;
    }
    uint8_t r;
    switch (c->rw) {
    case 1: r = (uint8_t)v; c->latched = 0; break;
    case 2: r = (uint8_t)(v >> 8); c->latched = 0; break;
    default:
        if (!c->latch_hi_next) {
            r = (uint8_t)v;
            c->latch_hi_next = 1;
        } else {
            r = (uint8_t)(v >> 8);
            c->latch_hi_next = 0;
            c->latched = 0;
        }
        break;
    }
    return r;
}

void pit_set_gate(Pit *p, int ch, int level, uint64_t t)
{
    PitCh *c = &p->ch[ch];
    level = level ? 1 : 0;
    if (level == c->gate) return;
    if (level) {                                /* rising edge */
        switch (c->mode) {
        case 0: case 4:
            if (c->armed) c->load_t = t - c->load_t;    /* load_t held frozen e */
            break;
        case 1: case 5:
            if (!c->null_count) {
                c->out_static = (uint8_t)ch_out(c, t);
                c->armed = 1;
                c->load_t = t + 1;
            }
            break;
        default: /* 2, 3: reload and restart */
            if (c->armed) {
                c->out_static = 1;
                c->load_t = t + 1;
            }
            break;
        }
        c->gate = 1;
    } else {                                    /* falling edge */
        if (c->armed && gate_freezes(c->mode)) {
            int64_t e = (int64_t)(t - c->load_t);
            if ((c->mode == 2 || c->mode == 3) && e < 0) e = 0;
            c->load_t = (uint64_t)e;
        }
        c->gate = 0;
    }
}

P_HOT int pit_out(const Pit *p, int ch, uint64_t t)
{
    return ch_out(&p->ch[ch], t);
}

P_HOT uint64_t pit_next_rise(const Pit *p, int ch, uint64_t t)
{
    const PitCh *c = &p->ch[ch];
    if (!c->armed) return NO_EDGE;
    if (!c->gate && gate_freezes(c->mode)) return NO_EDGE;
    int64_t e = (int64_t)(t - c->load_t);
    int64_t n = ch_n(c);
    uint64_t base = c->load_t;
    switch (c->mode) {
    case 0:
    case 1:
        if (e < n) return base + (uint64_t)n;
        return NO_EDGE;
    case 4:
    case 5:
        if (e < n + 1) return base + (uint64_t)n + 1;
        return NO_EDGE;
    case 2:
        if (n < 2) return NO_EDGE;
        if (e < 0) return (c->out_static & 2) ? base : base + (uint64_t)n;
        return base + (uint64_t)((e / n + 1) * n);
    default: /* 3 */
        if (n < 2) return NO_EDGE;
        if (e < 0) return ((c->out_static & 2) && !(c->out_static & 1)) ? base : base + (uint64_t)n;
        return base + (uint64_t)((e / n + 1) * n);
    }
}

uint64_t pit_next_fall(const Pit *p, int ch, uint64_t t)
{
    const PitCh *c = &p->ch[ch];
    if (!c->armed) return NO_EDGE;
    if (!c->gate && gate_freezes(c->mode)) return NO_EDGE;
    int64_t e = (int64_t)(t - c->load_t);
    int64_t n = ch_n(c);
    uint64_t base = c->load_t;
    switch (c->mode) {
    case 0:
        return NO_EDGE;
    case 1:
        return (e < 0 && (c->out_static & 1)) ? base : NO_EDGE;
    case 4:
    case 5:
        return e < n ? base + (uint64_t)n : NO_EDGE;
    case 2: {
        if (n < 2) return NO_EDGE;
        if (e < 0) {
            if (c->out_static & 2) return (-e > 1) ? base - 1 : base + (uint64_t)n - 1;
            return base + (uint64_t)n - 1;
        }
        int64_t ph = e % n;
        return ph < n - 1 ? t + (uint64_t)(n - 1 - ph) : t + (uint64_t)n;
    }
    default: { /* 3 */
        if (n < 2) return NO_EDGE;
        int64_t h = m3_high((uint32_t)n);
        if (e < 0) return base + (uint64_t)h;
        int64_t ph = e % n;
        return ph < h ? t + (uint64_t)(h - ph) : t + (uint64_t)(n - ph + h);
    }
    }
}

/* ======================= 8255 ======================= */

void ppi_reset(Ppi *p)
{
    p->out[0] = p->out[1] = p->out[2] = 0;
    p->ctrl = 0x9B;                         /* power-on: all ports input */
}

int ppi_ctrl(Ppi *p, uint8_t v)
{
    if (v & 0x80) {
        p->ctrl = v;
        p->out[0] = p->out[1] = p->out[2] = 0;
        return 1;
    }
    uint8_t bit = (uint8_t)(1u << ((v >> 1) & 7));
    if (v & 1) p->out[2] |= bit;
    else p->out[2] &= (uint8_t)~bit;
    return 0;
}

int ppi_is_input(const Ppi *p, int n, int bit)
{
    switch (n) {
    case 0: return (p->ctrl & 0x10) != 0;
    case 1: return (p->ctrl & 0x02) != 0;
    default: return bit >= 4 ? (p->ctrl & 0x08) != 0 : (p->ctrl & 0x01) != 0;
    }
}

P_HOT uint8_t ppi_read(const Ppi *p, int n, uint8_t in)
{
    uint8_t inmask;
    switch (n) {
    case 0: inmask = (p->ctrl & 0x10) ? 0xFF : 0x00; break;
    case 1: inmask = (p->ctrl & 0x02) ? 0xFF : 0x00; break;
    default:
        inmask = (uint8_t)(((p->ctrl & 0x08) ? 0xF0 : 0) | ((p->ctrl & 0x01) ? 0x0F : 0));
        break;
    }
    return (uint8_t)((p->out[n] & ~inmask) | (in & inmask));
}
