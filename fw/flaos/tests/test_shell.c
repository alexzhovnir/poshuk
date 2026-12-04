#include "shell.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char got[20000];
static void out(const char *s) { strcat(strcat(got, s), "\n"); }

static const char *card;
static char arg[64];
static shell_t run(const char *line)
{
    *got = 0;
    return shell_run(card, line, out, arg, sizeof arg);
}

static void save(const char *path, const char *text)
{
    FILE *f = fopen(path, "wb");
    assert(f);
    fputs(text, f);
    fclose(f);
}

int main(void)
{
    assert(run("ls") == SHELL_DONE && !strcmp(got, "Нет карты памяти\n"));

    char dir[] = "/tmp/flaosXXXXXX";
    assert(mkdtemp(dir) && !chdir(dir));
    card = "card";
    mkdir("card", 0755);
    mkdir("card/notes", 0755);
    save("secret.txt", "нельзя");
    assert(run("ls notes") == SHELL_DONE && !strcmp(got, "Пусто\n"));
    save("card/b.txt", "привет\n\n");
    save("card/a b.txt", "пробел");

    run("  ls ");
    assert(!strcmp(got, "a b.txt\nb.txt\nnotes/\n"));
    run("cat b.txt");
    assert(!strcmp(got, "привет\n"));
    run("cat a b.txt");
    assert(!strcmp(got, "пробел\n"));
    run("cat notes");
    assert(!strcmp(got, "Нет такого файла\n"));
    run("ls nowhere");
    assert(!strcmp(got, "Нет такой папки\n"));

    /* the command line must not leave the card */
    const char *bad[] = {"cat ../secret.txt", "cat notes/../../secret.txt", "ls ..", "ls notes/..", "cat //../secret.txt"};
    for(int i = 0; i < 5; i++) {
        run(bad[i]);
        assert(!strcmp(got, "Неверный путь\n"));
    }
    save("card/..b", "две точки в имени");
    run("cat ..b");
    assert(!strcmp(got, "две точки в имени\n"));

    /* a long file is cut between letters */
    static char big[9002] = "x";
    for(int i = 1; i < 9000; i += 2) memcpy(big + i, "я", 2);
    save("card/big", big);
    run("cat big");
    assert(strstr(got, "я\n... показано начало файла\n"));

    assert(run("run notes ") == SHELL_RUN && !strcmp(arg, "notes"));
    assert(run("clear") == SHELL_CLEAR && run("exit") == SHELL_EXIT && run("   ") == SHELL_DONE && !*got);
    run("clearsomethingverylong");
    assert(strstr(got, "Нет такой команды"));
    char line[400];
    memset(line, 'a', 399);
    line[399] = 0;
    run(line);
    assert(strstr(got, "Нет такой команды"));
    puts("shell: ok");
    return 0;
}
