#pragma once
/* Files in a folder of the memory card. Notes are the .txt files of the folder notes. */
#include <stdbool.h>
#include <stddef.h>
#include <time.h>

typedef struct {
    char file[128];
    char title[128]; /* first line with text */
    time_t time;
} note_t;

typedef enum { NOTE_OK, NOTE_MISSING, NOTE_BIG, NOTE_BINARY } note_load_t;

int note_list(const char *dir, note_t *list, int max);  /* newest first; more than max = some are left out */
note_load_t note_load(const char *dir, const char *file, char *text, size_t size);
/* Empty file = new note, gets a name. On failure the old text stays on the card. */
bool note_save(const char *dir, char file[128], const char *text);

typedef struct {
    char name[128];
    bool dir;
    long size;
} file_t;

int file_list(const char *dir, file_t *list, int max); /* folders first; more than max = some are left out */
/* Both return NULL or the reason in words. Only an empty folder can be deleted. */
const char *file_delete(const char *dir, const char *name);
const char *file_rename(const char *dir, const char *name, const char *to);
