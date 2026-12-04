#pragma once
/* Turns the bytes of a TXT or FB2 book (UTF-8 or Windows-1251) into plain UTF-8 text. No screen here. */
#include <stddef.h>

char *book_text(const char *raw, size_t size);          /* free() it; NULL = no memory */
int book_back(const char *text, int pos, int cols);     /* start of the row before the row at pos */
