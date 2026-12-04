/* Included before every file of PrBoom: a bigger screen, and errors that flaOS can show */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "doomdef.h"
#include "i_main.h"
#undef MAX_SCREENWIDTH
#undef MAX_SCREENHEIGHT
#define MAX_SCREENWIDTH  800
#define MAX_SCREENHEIGHT 480
int doom_log(const char *format, va_list args);
#define vprintf doom_log
#define abort() I_SafeExit(1)
