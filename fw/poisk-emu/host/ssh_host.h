/* Poisk-1 emulator: SSH client for INT E0h 2Ah/2Bh (docs/services.md, 5a).
 * One background thread per connection (libssh blocks); the functions below
 * never block except ssh_host_wait. Without libssh (HAVE_LIBSSH undefined)
 * ssh_host_open returns NULL.
 *
 * Nothing of the user's own SSH setup is used: no ~/.ssh, no agent, no config.
 * Known server keys and the optional login key are in `dir` (known_hosts,
 * id_ed25519). */
#ifndef POISK_SSH_HOST_H
#define POISK_SSH_HOST_H

#include "svc.h"

typedef struct SshHost SshHost;

SshHost *ssh_host_open(const char *dir, const char *host, uint16_t port, const char *user,
                       const char *pass, uint8_t cols, uint8_t rows);
void     ssh_host_close(SshHost *s);
/* state SVC_ST_*, err = SVC_E_* when SVC_ST_ERROR, avail = bytes to read */
void     ssh_host_status(SshHost *s, int *state, int *err, uint32_t *avail);
uint16_t ssh_host_recv(SshHost *s, uint8_t *buf, uint16_t len);
uint16_t ssh_host_send(SshHost *s, const uint8_t *buf, uint16_t len);
/* SVC_KEYOP_*; NOTREADY before the server has shown its key */
int      ssh_host_key(SshHost *s, int op, char *fp, uint8_t *status);
/* Wait up to ms for data or a state change. */
void     ssh_host_wait(SshHost *s, int ms);

#endif
