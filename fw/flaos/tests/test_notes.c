#include "store.h"
#include "text.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utime.h>

static void put(const char *path, const char *s, size_t n)
{
    FILE *f = fopen(path, "wb");
    assert(f && fwrite(s, 1, n, f) == n);
    fclose(f);
}

static void age(const char *path, time_t t)
{
    struct utimbuf u = {t, t};
    assert(!utime(path, &u));
}

static void test_text(void)
{
    int next;
    assert(text_row("привіт мир", 8, &next) == 12 && next == 13);  /* breaks at the space */
    assert(text_row("привіт мир", 6, &next) == 12 && next == 13);
    assert(text_row("привіт", 4, &next) == 8 && next == 8);        /* long word */
    assert(text_row("привіт", 6, &next) == 12 && next == 0);
    assert(text_row("a\nb", 6, &next) == 1 && next == 2);
    assert(text_row("", 6, &next) == 0 && next == 0);

    const char *s = "один\n\nдва три";
    int row, end = strlen(s);
    assert(text_row_start(s, end, 20, &row) == 10 && row == 2);
    assert(text_row_start("a\n", 2, 20, &row) == 2 && row == 1);
    assert(text_move(s, end, 20, -1) == 9);       /* empty row */
    assert(text_move(s, end, 20, -2) == 8);       /* end of "один" */
    assert(text_move(s, 2, 20, 2) == 12);
    assert(text_move(s, 0, 20, -5) == 0 && text_row_end(s, 0, 20) == 8);
    assert(text_place(s, 20, 2, 3) == 16 && text_place(s, 20, 0, 99) == 8 && text_place(s, 20, 99, 0) == 10);
    /* every place of the text can be reached and no move leaves it */
    for(int cols = 1; cols < 12; cols++)
        for(int p = 0; p <= end; p += p < end ? text_step(s + p) : 1)
            for(int d = -4; d <= 4; d++) {
                int q = text_move(s, p, cols, d);
                assert(q >= 0 && q <= end && ((unsigned char)s[q] & 0xC0) != 0x80);
            }
}

int main(void)
{
    test_text();
    static char text[64];
    static note_t l[3];
    char dir[] = "/tmp/flaosXXXXXX", file[128] = "";
    assert(mkdtemp(dir) && !chdir(dir));
    assert(note_list("no/notes", l, 3) == 0 && !note_save("no/notes", file, "x") && !*file);
    mkdir("c", 0755);
    assert(note_list("c/notes", l, 3) == 0);

    assert(note_save("c/notes", file, "\n Молоко\nхліб") && !strcmp(file, "note-1.txt"));
    assert(note_load("c/notes", file, text, sizeof text) == NOTE_OK && !strcmp(text, "\n Молоко\nхліб"));
    assert(note_save("c/notes", file, "Чай") && note_list("c/notes", l, 3) == 1 && !strcmp(l[0].title, "Чай"));

    /* text that does not fit must not open: saving it would cut the file */
    char big[65];
    memset(big, 'a', 64);
    put("c/notes/big.txt", big, 64);
    assert(note_load("c/notes", "big.txt", text, sizeof text) == NOTE_BIG && !*text);
    put("c/notes/big.txt", big, 63);
    assert(note_load("c/notes", "big.txt", text, sizeof text) == NOTE_OK && strlen(text) == 63);
    put("c/notes/big.txt", "a\0b", 3);
    assert(note_load("c/notes", "big.txt", text, sizeof text) == NOTE_BINARY);
    put("c/notes/big.txt", "a\r\nb", 4);
    assert(note_load("c/notes", "big.txt", text, sizeof text) == NOTE_OK && !strcmp(text, "a\nb"));
    assert(!file_delete("c/notes", "big.txt") && note_load("c/notes", "big.txt", text, sizeof text) == NOTE_MISSING);

    /* power lost while writing: old text stays. Lost after the old file was removed: new text is restored */
    put("c/notes/note-1.txt.~fla", "Полови", 6);
    put("c/notes/note-2.txt.~fla", "Цілий", 10);
    put("c/notes/note-3.txt.~fla", "Теж!", 8);
    assert(note_list("c/notes", l, 3) == 3);
    assert(note_load("c/notes", "note-1.txt", text, sizeof text) == NOTE_OK && !strcmp(text, "Чай"));
    assert(note_load("c/notes", "note-2.txt", text, sizeof text) == NOTE_OK && !strcmp(text, "Цілий"));
    assert(!file_delete("c/notes", "note-1.txt") && note_list("c/notes", l, 3) == 2);

    /* a card that refuses to write keeps the old text */
    strcpy(file, "note-2.txt");
    chmod("c/notes", 0555);
    assert(!note_save("c/notes", file, "Новий"));
    chmod("c/notes", 0755);
    assert(note_load("c/notes", file, text, sizeof text) == NOTE_OK && !strcmp(text, "Цілий"));

    /* more notes than places: the newest are shown, newest first */
    for(int i = 1; i < 7; i++) {
        char p[64];
        snprintf(p, sizeof p, "c/notes/note-%d.txt", i);
        put(p, "", 0);
        age(p, 1000000 + i * 100);
    }
    assert(note_list("c/notes", l, 3) == 6 && !strcmp(l[0].file, "note-6.txt") && !strcmp(l[2].file, "note-4.txt"));
    assert(!strcmp(l[0].title, "Порожня нотатка"));

    static file_t f[20];
    mkdir("c/music", 0755);
    put("c/a.txt", "abc", 3);
    put("c/.hidden", "", 0);
    put("c/b.txt.~fla", "x", 1);
    assert(file_list("c", f, 20) == 4 && f[0].dir && !strcmp(f[1].name, "notes") && !strcmp(f[3].name, "b.txt") && f[2].size == 3);
    assert(file_list("c", f, 2) == 4 && file_list("none", f, 2) == 0);
    /* a rename must never replace another file or leave the folder */
    assert(file_rename("c", "a.txt", "b.txt") && file_rename("c", "a.txt", "notes") && file_rename("c", "a.txt", "../a.txt"));
    assert(file_rename("c", "a.txt", "notes/a.txt") && file_rename("c", "a.txt", "") && file_rename("c", "a.txt", "a "));
    assert(!file_rename("c", "a.txt", "a.txt") && !file_rename("c", "a.txt", "A.txt") && !file_rename("c", "A.txt", "листок.txt"));
    assert(!strcmp(file_delete("c", "notes"), "Папка не порожня") && !file_delete("c", "music") && !file_delete("c", "листок.txt"));
    assert(file_delete("c", "листок.txt") && file_list("c", f, 20) == 2);
    puts("notes: ok");
    return 0;
}
