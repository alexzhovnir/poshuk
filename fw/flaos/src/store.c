#include "store.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define PATH 512
#define TMP  ".~fla" /* a file being saved */

static void full(char *p, const char *dir, const char *file, const char *end)
{
    snprintf(p, PATH, "%s/%s%s", dir, file, end);
}

static bool ends(const char *s, const char *end)
{
    size_t n = strlen(s), k = strlen(end);
    return n > k && !strcmp(s + n - k, end);
}

static bool exists(const char *p)
{
    struct stat st;
    return !stat(p, &st);
}

static void title(const char *path, char *out, size_t size)
{
    char buf[256];
    FILE *f = fopen(path, "rb");
    size_t n = f ? fread(buf, 1, sizeof buf - 1, f) : 0;
    if(f) fclose(f);
    buf[n] = 0;
    const char *s = buf + strspn(buf, " \t\r\n");
    n = strcspn(s, "\r\n");
    if(n >= size) n = size - 1;
    while(n && ((unsigned char)s[n] & 0xC0) == 0x80) n--; /* whole letters only */
    snprintf(out, size, "%.*s", (int)n, s);
    if(!n) snprintf(out, size, "Порожня нотатка");
}

static int newer(const void *a, const void *b)
{
    const note_t *x = a, *y = b;
    if(x->time != y->time) return x->time < y->time ? 1 : -1;
    return strcmp(y->file, x->file);
}

/* power was lost between the two steps of a save: finish it */
static void recover(const char *dir)
{
    char path[PATH], from[PATH];
    for(;;) {
        struct dirent *e;
        DIR *d = opendir(dir);
        *from = 0;
        while(d && (e = readdir(d))) {
            if(!ends(e->d_name, TMP)) continue;
            full(from, dir, e->d_name, "");
            snprintf(path, sizeof path, "%.*s", (int)(strlen(from) - strlen(TMP)), from);
            if(!exists(path)) break;
            *from = 0;
        }
        if(d) closedir(d);
        if(!*from || rename(from, path)) return;
    }
}

int note_list(const char *dir, note_t *list, int max)
{
    char path[PATH];
    struct dirent *e;
    int n = 0, all = 0;
    recover(dir);
    DIR *d = opendir(dir);
    if(!d) return 0;
    while((e = readdir(d))) {
        struct stat st;
        if(e->d_name[0] == '.' || !ends(e->d_name, ".txt") || strlen(e->d_name) >= sizeof list->file) continue;
        full(path, dir, e->d_name, "");
        if(stat(path, &st) || S_ISDIR(st.st_mode)) continue;
        all++;
        int k = n;
        if(n < max) n++;
        else { /* full: the oldest one gives its place */
            k = 0;
            for(int i = 1; i < max; i++)
                if(list[i].time < list[k].time) k = i;
            if(list[k].time >= st.st_mtime) continue;
        }
        strcpy(list[k].file, e->d_name);
        list[k].time = st.st_mtime;
        title(path, list[k].title, sizeof list->title);
    }
    closedir(d);
    qsort(list, n, sizeof *list, newer);
    return all;
}

note_load_t note_load(const char *dir, const char *file, char *text, size_t size)
{
    char path[PATH];
    full(path, dir, file, "");
    FILE *f = fopen(path, "rb");
    *text = 0;
    if(!f) return NOTE_MISSING;
    size_t n = fread(text, 1, size, f);
    bool bad = ferror(f);
    fclose(f);
    note_load_t r = bad ? NOTE_MISSING : n == size ? NOTE_BIG : memchr(text, 0, n) ? NOTE_BINARY : NOTE_OK;
    if(r != NOTE_OK) n = 0;
    size_t k = 0;
    for(size_t i = 0; i < n; i++)
        if(text[i] != '\r') text[k++] = text[i];
    text[k] = 0;
    return r;
}

bool note_save(const char *dir, char file[128], const char *text)
{
    char path[PATH], tmp[PATH], name[128];
    mkdir(dir, 0755);
    snprintf(name, sizeof name, "%s", file);
    for(int i = 1; !*file; i++) {
        snprintf(name, sizeof name, "note-%d.txt", i);
        full(path, dir, name, "");
        full(tmp, dir, name, TMP);
        if(!exists(path) && !exists(tmp)) break;
    }
    full(path, dir, name, "");
    full(tmp, dir, name, TMP);

    size_t n = strlen(text);
    FILE *f = fopen(tmp, "wb");
    if(!f) return false;
    bool ok = fwrite(text, 1, n, f) == n && !fflush(f) && !fsync(fileno(f));
    ok = !fclose(f) && ok;
    if(!ok) {
        remove(tmp);
        return false;
    }
    /* FAT cannot rename over a file. If power is lost in between, note_list restores the text. */
    if(rename(tmp, path) && (remove(path) || rename(tmp, path))) return false;
    strcpy(file, name);
    return true;
}

static int by_kind(const void *a, const void *b)
{
    const file_t *x = a, *y = b;
    return x->dir != y->dir ? y->dir - x->dir : strcmp(x->name, y->name);
}

int file_list(const char *dir, file_t *list, int max)
{
    int n = 0, all = 0;
    struct dirent *e;
    recover(dir);
    DIR *d = opendir(dir);
    if(!d) return 0;
    while((e = readdir(d))) {
        char path[PATH];
        struct stat st;
        if(e->d_name[0] == '.' || ends(e->d_name, TMP)) continue;
        all++;
        full(path, dir, e->d_name, "");
        if(n == max || strlen(e->d_name) >= sizeof list->name || stat(path, &st)) continue;
        strcpy(list[n].name, e->d_name);
        list[n].dir = S_ISDIR(st.st_mode);
        list[n++].size = (long)st.st_size;
    }
    closedir(d);
    qsort(list, n, sizeof *list, by_kind);
    return all;
}

const char *file_delete(const char *dir, const char *name)
{
    char path[PATH];
    struct stat st;
    full(path, dir, name, "");
    if(stat(path, &st)) return "Файл не знайдено";
    if(S_ISDIR(st.st_mode)) return !rmdir(path) ? NULL : errno == ENOTEMPTY || errno == EEXIST ? "Папка не порожня" : "Не вдалося видалити";
    full(path, dir, name, TMP); /* or it would come back */
    remove(path);
    full(path, dir, name, "");
    return remove(path) ? "Не вдалося видалити" : NULL;
}

const char *file_rename(const char *dir, const char *name, const char *to)
{
    char path[PATH], next[PATH];
    size_t n = strlen(to);
    if(!strcmp(name, to)) return NULL;
    if(!n || to[0] == '.' || to[0] == ' ' || to[n - 1] == ' ' || to[n - 1] == '.') return "Така назва не підходить";
    if(n > 120) return "Задовга назва";
    if(to[strcspn(to, "\\/:*?\"<>|")]) return "У назві не можна \\ / : * ? \" < > |";
    full(path, dir, name, "");
    full(next, dir, to, "");
    if(exists(next) && strcasecmp(name, to)) return "Така назва вже є"; /* Mac and FAT ignore the case */
    return rename(path, next) ? "Не вдалося перейменувати" : NULL;
}
