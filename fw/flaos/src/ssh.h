#pragma once
/* Command line of another computer: a full-screen terminal over SSH. */
#include <stdbool.h>

/* to = user@server, user@server:port or a number from the list of known servers.
   Empty: goes back to the open connection or shows the list. out gets text. */
void ssh_start(const char *to, void (*out)(const char *));
const char *ssh_server(void);           /* the open connection or NULL */
