#pragma once
/* Arithmetic for the calculator: + - * / ( ) and %. No screen here, so it can be tested. */
#include <stddef.h>

/* Writes the answer to out. Returns NULL or the reason in words. */
const char *eval(const char *expression, char *out, size_t size);
