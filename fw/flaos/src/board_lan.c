/* Two flaOS in one network, or two windows on one computer: small UDP packets.
   Every window takes a free port of four and calls all of them. LAN=port: other ports, and only this computer. */
#include "board.h"
#include <arpa/inet.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <unistd.h>

#define PORTS 4

static int sock = -1;
static struct sockaddr_in last, peer;

static int port(void) { return getenv("LAN") ? atoi(getenv("LAN")) : 47810; }

uint32_t board_link(bool on)
{
    if(sock >= 0) close(sock);
    sock = -1;
    if(!on || (sock = socket(AF_INET, SOCK_DGRAM, 0)) < 0) return 0;
    int yes = 1;
    setsockopt(sock, SOL_SOCKET, SO_BROADCAST, &yes, sizeof yes);
    fcntl(sock, F_SETFL, O_NONBLOCK);
    for(int i = 0; i < PORTS; i++) {
        struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(port() + i)};
        a.sin_addr.s_addr = htonl(getenv("LAN") ? INADDR_LOOPBACK : INADDR_ANY);
        if(!bind(sock, (struct sockaddr *)&a, sizeof a)) return arc4random() | 1;
    }
    close(sock);
    sock = -1;
    return 0;
}

static void to(struct sockaddr_in a, const void *data, int size)
{
    sendto(sock, data, size, 0, (struct sockaddr *)&a, sizeof a);
}

static void call(struct in_addr where, const void *data, int size)
{
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_addr = where};
    for(int i = 0; i < PORTS; i++) {
        a.sin_port = htons(port() + i);
        to(a, data, size);
    }
}

void board_send(const void *data, int size, bool all)
{
    struct ifaddrs *list;
    if(sock < 0) return;
    if(!all) {
        to(peer, data, size);
        return;
    }
    call((struct in_addr){htonl(INADDR_LOOPBACK)}, data, size);
    if(getenv("LAN") || getifaddrs(&list)) return;
    for(struct ifaddrs *i = list; i; i = i->ifa_next)
        if(i->ifa_addr && i->ifa_addr->sa_family == AF_INET && i->ifa_flags & IFF_BROADCAST && i->ifa_broadaddr)
            call(((struct sockaddr_in *)i->ifa_broadaddr)->sin_addr, data, size);
    freeifaddrs(list);
}

int board_recv(void *data, int max)
{
    socklen_t n = sizeof last;
    return sock < 0 ? -1 : (int)recvfrom(sock, data, max, 0, (struct sockaddr *)&last, &n);
}

void board_peer(void) { peer = last; }
