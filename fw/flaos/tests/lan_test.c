/* The network of the tests loses LOSS percent of the packets */
#include <stdlib.h>
#include <sys/socket.h>
static ssize_t lossy(int s, const void *d, size_t n, int f, const struct sockaddr *a, socklen_t l)
{
    return getenv("LOSS") && (int)arc4random_uniform(100) < atoi(getenv("LOSS")) ? (ssize_t)n : sendto(s, d, n, f, a, l);
}
#define sendto lossy
#include "../src/board_lan.c"
