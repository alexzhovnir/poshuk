/* Poisk-1 emulator: INT E0h services backend for the host (macOS / Linux).
 * RTC = host local time; power = external, no battery; Wi-Fi is simulated
 * (connected to "host"); TCP, TLS and HTTP(S) GET go through libcurl.
 * net = 0 (--no-net): RTC and power only, the network functions are absent. */
#ifndef POISK_SVC_HOST_H
#define POISK_SVC_HOST_H

#include "svc.h"

typedef struct SvcHost SvcHost;

/* wait_ms: when a poll (22h/23h/29h) finds nothing new on a connection that
 * is still busy, wait up to this long for the network (0 = never wait; the
 * headless runner uses 1 so a turbo-speed guest does not time out). */
SvcHost          *svc_host_create(int net, int wait_ms);
/* After an open or a send, wait up to ms (host time) once for the reply, so a
 * turbo guest does not outrun a slow peer (headless tests). 0 = off. */
void              svc_host_set_reply_wait(SvcHost *h, int ms);
const SvcBackend *svc_host_backend(SvcHost *h);
void              svc_host_destroy(SvcHost *h);

#endif
