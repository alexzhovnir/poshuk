#include "shell.h"
#include <dirent.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define MAX_FILES 128
#define MAX_SHOW  4096

/* Joins the card folder and a user path. Refuses to leave the card. */
static bool full_path(const char *card, const char *arg, char *path, size_t size)
{
    for(const char *p = arg; *p; p += strcspn(p, "/"), p += *p == '/')
        if(!strncmp(p, "..", 2) && (!p[2] || p[2] == '/')) return false;
    return snprintf(path, size, "%s/%s", card, arg) < (int)size;
}

static int by_name(const void *a, const void *b)
{
    return strcmp(*(char *const *)a, *(char *const *)b);
}

static void list(const char *path, void (*out)(const char *))
{
    DIR *d = opendir(path);
    if(!d) {
        out("Немає такої папки");
        return;
    }
    char *names[MAX_FILES];
    int n = 0;
    bool more = false;
    for(struct dirent *e; (e = readdir(d));) {
        if(e->d_name[0] == '.') continue;
        if(n == MAX_FILES) {
            more = true;
            break;
        }
        char full[512];
        struct stat st;
        bool dir = snprintf(full, sizeof full, "%s/%s", path, e->d_name) < (int)sizeof full && !stat(full, &st) && S_ISDIR(st.st_mode);
        size_t len = strlen(e->d_name) + 2;
        if(!(names[n] = malloc(len))) break;
        snprintf(names[n++], len, "%s%s", e->d_name, dir ? "/" : "");
    }
    closedir(d);
    qsort(names, n, sizeof *names, by_name);
    for(int i = 0; i < n; i++) {
        out(names[i]);
        free(names[i]);
    }
    if(!n) out("Порожньо");
    if(more) out("Показано не всі файли");
}

static void show(const char *path, void (*out)(const char *))
{
    struct stat st;
    FILE *f = stat(path, &st) || S_ISDIR(st.st_mode) ? NULL : fopen(path, "rb");
    if(!f) {
        out("Немає такого файлу");
        return;
    }
    char *text = malloc(MAX_SHOW + 1);
    if(text) {
        size_t n = fread(text, 1, MAX_SHOW, f);
        bool more = fgetc(f) != EOF;
        if(more) /* do not cut a UTF-8 letter in half */
            while(n && ((unsigned char)text[n - 1] & 0xC0) == 0x80) n--;
        if(more && n && (unsigned char)text[n - 1] >= 0xC0) n--;
        while(n && (text[n - 1] == '\n' || text[n - 1] == '\r')) n--;
        text[n] = 0;
        out(text);
        if(more) out("... показано початок файлу");
        free(text);
    } else out("Бракує пам’яті");
    fclose(f);
}

shell_t shell_run(const char *card, const char *line, void (*out)(const char *), char *arg, size_t size)
{
    char cmd[16], path[512];
    line += strspn(line, " ");
    size_t n = strcspn(line, " ");
    const char *rest = line + n + strspn(line + n, " ");
    snprintf(arg, size, "%s", rest);
    for(size_t k = strlen(arg); k && arg[k - 1] == ' ';) arg[--k] = 0;
    if(!n) return SHELL_DONE;
    snprintf(cmd, sizeof cmd, "%.*s", n < sizeof cmd ? (int)n : 0, line);

    if(!strcmp(cmd, "help")) {
        out("ls [папка]    файли на карті\n"
            "cat файл      показати текст\n"
            "run назва     відкрити застосунок\n"
            "ssh сервер    командний рядок іншого комп’ютера\n"
            "clear         очистити екран\n"
            "exit          до меню");
    } else if(!strcmp(cmd, "clear")) return SHELL_CLEAR;
    else if(!strcmp(cmd, "exit")) return SHELL_EXIT;
    else if(!strcmp(cmd, "ssh")) return SHELL_SSH;
    else if(!strcmp(cmd, "run")) {
        if(*arg) return SHELL_RUN;
        out("Напиши назву: run console");
    } else if(!strcmp(cmd, "ls") || !strcmp(cmd, "cat")) {
        if(!card) out("Немає карти пам’яті");
        else if(!full_path(card, arg, path, sizeof path)) out("Неправильний шлях");
        else if(cmd[0] == 'l') list(path, out);
        else if(!*arg) out("Напиши назву файлу: cat notes/a.txt");
        else show(path, out);
    } else out("Немає такої команди. Список команд: help");
    return SHELL_DONE;
}
