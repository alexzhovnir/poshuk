#pragma once
/* Command line logic without a screen, so it can be tested. */
#include <stddef.h>

typedef enum { SHELL_DONE, SHELL_CLEAR, SHELL_EXIT, SHELL_RUN, SHELL_SSH } shell_t;

/* Runs one line. card = folder of the memory card or NULL. out gets text, may contain several lines.
   For SHELL_RUN and SHELL_SSH arg holds the name of the program or server. */
shell_t shell_run(const char *card, const char *line, void (*out)(const char *), char *arg, size_t size);
