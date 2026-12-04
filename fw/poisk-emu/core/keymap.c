/* Poisk-1 emulator: host key (set-1 code) -> keyboard matrix position.
 * Spec: docs/resolved.md R12, ref/bios-src/SCANINT2.ASM, TBL_KBDP.ASM.
 * The table in ROM is scanned by the BIOS from the last byte backwards with
 * row mask 80h..01h and column mask 800h..001h, so index = row * 12 + col.
 * Table codes (1989): 00 = no key; 01-7F plain; 80h+c = c without autorepeat
 * (C8-D0 get an E0 prefix); DBh = RUS/LAT, DCh = SHIFT2 (not sent);
 * EFh-FFh = GOST key, row ~code of LN_KEY1 (3 entries: none/SHIFT1/SHIFT2,
 * bit7 of an entry = send an inverted Left Shift around the code).
 */
#include <string.h>
#include "keymap_priv.h"

#define ROM_SIZE   0x2000
#define TBL89      0x07BD          /* F000:E7BD, ref/dis/p1989.s: mov di,0xe81c (= end) */
#define TBL91      0x0DC8          /* F000:EDC8, ref/dis/p1991.s: row pointers at EE27 */
#define LNKEY89    0x0C77          /* F000:EC77, LN_KEY1 (15 rows x 3) */
#define LNKEY_ROWS 15

/* Fallback: the 1991 table (= MAME poisk1_keyboard_v91 = koshovyi C#
 * KeyboardMap.cs, MIT). Used when the ROM is not recognised. */
static const uint8_t v91_table[96] = {
    0x1B,0x4C,0x00,0x27,0x4E,0x1C,0x48,0x50,0x0B,0x18,0x0C,0x28,
    0x0D,0x4B,0x52,0x40,0x2B,0x0E,0x47,0x4F,0x09,0x0A,0x19,0x1A,
    0x21,0x49,0x51,0x31,0x20,0x1F,0x2C,0x00,0x32,0x25,0x30,0x22,
    0x3C,0x00,0x00,0x3F,0x3B,0x01,0x29,0x54,0x07,0x08,0x3E,0x3D,
    0x12,0x00,0x3A,0x23,0x11,0x10,0x1E,0x58,0x24,0x17,0x14,0x13,
    0x36,0x55,0x1D,0x2E,0x2D,0x38,0x38,0x2A,0x34,0x33,0x2F,0x39,
    0x00,0x45,0x53,0x00,0x4A,0x43,0x46,0x4D,0x26,0x41,0x35,0x42,
    0x04,0x37,0x0F,0x15,0x03,0x44,0x02,0x56,0x00,0x16,0x06,0x05,
};

/* US set-1 -> ASCII, unshifted and shifted (codes 00-39h). */
static const char us_lo[0x3A] =
    "\0\x1b" "1234567890-=\b\t" "qwertyuiop[]\r\0" "asdfghjkl;'`\0\\" "zxcvbnm,./\0*\0 ";
static const char us_hi[0x3A] =
    "\0\x1b" "!@#$%^&*()_+\b\t" "QWERTYUIOP{}\r\0" "ASDFGHJKL:\"~\0|" "ZXCVBNM<>?\0*\0 ";

char keymap_set1_ascii(uint8_t code, int shifted)
{
    if (code >= 0x3A) return 0;
    return shifted ? us_hi[code] : us_lo[code];
}

typedef struct RomInfo {
    int version;
    const uint8_t *tbl;      /* 96 bytes */
    const uint8_t *lnkey;    /* 45 bytes or NULL */
} RomInfo;

static int table_ok(const uint8_t *t)
{
    int esc = 0, ent = 0, spc = 0;
    for (int i = 0; i < 96; i++) {
        esc |= t[i] == 0x01; ent |= t[i] == 0x1C; spc |= t[i] == 0x39;
    }
    return esc && ent && spc;
}

static void rom_info(RomInfo *ri, const uint8_t *rom, size_t len)
{
    ri->version = 0; ri->tbl = v91_table; ri->lnkey = NULL;
    if (!rom || len < ROM_SIZE) return;
    rom += len - ROM_SIZE;                   /* last 8 KB = F000:E000 */
    uint8_t model = rom[0x1FFE];
    const uint8_t *date = rom + 0x1FF5;      /* "mm/dd/yy" */
    int y88 = !memcmp(date + 6, "88", 2) || !memcmp(date + 6, "89", 2) || !memcmp(date + 6, "90", 2);
    int y91 = !memcmp(date + 6, "91", 2);
    if ((model == 0x00 || y88) && table_ok(rom + TBL89)) {
        ri->version = 1989; ri->tbl = rom + TBL89;
    } else if ((model == 0xFE || y91) && table_ok(rom + TBL91)) {
        ri->version = 1991; ri->tbl = rom + TBL91;
    } else if (table_ok(rom + TBL91)) {
        ri->version = 1991; ri->tbl = rom + TBL91;
    } else if (table_ok(rom + TBL89)) {
        ri->version = 1989; ri->tbl = rom + TBL89;
    }
    if (ri->version == 1989) {
        static const uint8_t sig[6] = { 0x89, 0x04, 0xA9, 0x34, 0x88, 0xB3 };
        if (!memcmp(rom + LNKEY89, sig, 6)) ri->lnkey = rom + LNKEY89;
        else for (size_t i = 0; i + 45 <= ROM_SIZE; i++)
            if (!memcmp(rom + i, sig, 6)) { ri->lnkey = rom + i; break; }
    }
}

/* Output of matrix entry t pressed with Shift state s (Latin register):
 * set-1 code (0 = none / not a plain key) and the effective Shift. */
static uint8_t key_output(const RomInfo *ri, uint8_t t, int s, int *eff)
{
    *eff = s;
    if (t == 0) return 0;
    if (t >= 0xEF) {                                  /* GOST key */
        unsigned r = (uint8_t)~t;
        if (!ri->lnkey || r >= LNKEY_ROWS) return 0;
        uint8_t e = ri->lnkey[r * 3 + (s ? 1 : 0)];
        if (e & 0x80) *eff = !s;
        return e & 0x7F;
    }
    if (t >= 0xDB) return 0;                          /* RUS/LAT, SHIFT2 */
    return t & 0x7F;
}

static void set_pos(Keymap *k, unsigned idx, int row, int col)
{
    if (k->pos[idx].row < 0) { k->pos[idx].row = (int8_t)row; k->pos[idx].col = (int8_t)col; }
}

int keymap_build(Keymap *k, const uint8_t *rom, size_t len)
{
    RomInfo ri;
    rom_info(&ri, rom, len);
    for (int i = 0; i < 512; i++) { k->pos[i].row = -1; k->pos[i].col = -1; }
    k->rom_version = ri.version;

    /* Pass 1: plain table entries. */
    for (int i = 0; i < 96; i++) {
        uint8_t t = ri.tbl[i];
        int row = i / 12, col = i % 12;
        if (t == 0 || t >= 0xEF) continue;
        if (t == 0xDB) { set_pos(k, 0x15B, row, col); set_pos(k, 0x5B, row, col); continue; } /* RUS/LAT: Win keys */
        if (t == 0xDC) { set_pos(k, 0x15C, row, col); set_pos(k, 0x5C, row, col); continue; } /* SHIFT2 */
        set_pos(k, t & 0x7F, row, col);
    }
    /* Pass 2 (1989): GOST keys. Prefer an entry that gives the code with
     * the host's own Shift (no inversion), unshifted first. */
    for (int pass = 0; pass < 3; pass++)
        for (int i = 0; i < 96; i++) {
            uint8_t t = ri.tbl[i];
            if (t < 0xEF) continue;
            for (int s = 0; s < 2; s++) {
                int eff;
                uint8_t c = key_output(&ri, t, s, &eff);
                if (!c) continue;
                int ok = pass == 0 ? (s == 0 && eff == 0) : pass == 1 ? (eff == s) : 1;
                if (ok) set_pos(k, c, i / 12, i % 12);
            }
        }
    /* Extended host keys fall back to their keypad / left twins. */
    static const uint8_t ext[] = { 0x1C, 0x1D, 0x35, 0x38, 0x47, 0x48, 0x49, 0x4B,
                                   0x4D, 0x4F, 0x50, 0x51, 0x52, 0x53 };
    for (size_t i = 0; i < sizeof ext; i++) {
        KeyPos p = k->pos[ext[i]];
        if (p.row >= 0) set_pos(k, 0x100 | ext[i], p.row, p.col);
    }
    /* Right Shift -> Left Shift position if the matrix has only one code. */
    if (k->pos[0x36].row < 0 && k->pos[0x2A].row >= 0) k->pos[0x36] = k->pos[0x2A];
    if (k->pos[0x2A].row < 0 && k->pos[0x36].row >= 0) k->pos[0x2A] = k->pos[0x36];
    return ri.version;
}

KeyPos keymap_lookup(const Keymap *k, uint16_t set1_code)
{
    KeyPos none = { -1, -1 };
    if (set1_code >= 0xE000) set1_code = (uint16_t)(0x100 | (set1_code & 0xFF));
    if (set1_code >= 512) return none;
    return k->pos[set1_code];
}

int keymap_chars_build(KeyChars *kc, const uint8_t *rom, size_t len)
{
    RomInfo ri;
    rom_info(&ri, rom, len);
    for (int i = 0; i < 128; i++) { kc->ch[i].row = -1; kc->ch[i].col = -1; kc->ch[i].shift = 0; }
    kc->shift.row = kc->shift.col = -1;
    for (int i = 0; i < 96 && kc->shift.row < 0; i++)
        if ((ri.tbl[i] & 0x7F) == 0x2A && ri.tbl[i] < 0xDB) { kc->shift.row = (int8_t)(i / 12); kc->shift.col = (int8_t)(i % 12); }
    for (int i = 0; i < 96 && kc->shift.row < 0; i++)
        if (ri.tbl[i] == 0x36) { kc->shift.row = (int8_t)(i / 12); kc->shift.col = (int8_t)(i % 12); }

    /* Unshifted chords first, plain keys before GOST keys. */
    for (int s = 0; s < 2; s++)
        for (int gost = 0; gost < 2; gost++)
            for (int i = 0; i < 96; i++) {
                uint8_t t = ri.tbl[i];
                if ((t >= 0xEF) != gost) continue;
                int eff;
                uint8_t c = key_output(&ri, t, s, &eff);
                char a = keymap_set1_ascii(c, eff);
                if (!a || (unsigned char)a >= 128) continue;
                KeyChord *ch = &kc->ch[(unsigned char)a];
                if (ch->row >= 0) continue;
                ch->row = (int8_t)(i / 12); ch->col = (int8_t)(i % 12); ch->shift = (int8_t)s;
            }
    kc->ch['\n'] = kc->ch['\r'];
    return ri.version;
}
