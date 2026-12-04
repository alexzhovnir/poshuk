/* The SSH client of the emulator. It calls itself vt100, our terminal knows colours and more keys. */
#ifdef HAVE_LIBSSH
#include <libssh/libssh.h>
#define ssh_channel_request_pty_size(c, name, w, h) ssh_channel_request_pty_size(c, "xterm-256color", w, h)
#endif
#include "../../poisk-emu/host/ssh_host.c"
