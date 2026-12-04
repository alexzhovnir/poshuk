#pragma once
/* One request to the internet: a web page or a question to the agent. Never waits. */
#include <stdbool.h>
#include <stddef.h>

typedef enum { NET_IDLE, NET_BUSY, NET_DONE, NET_FAIL } net_state_t;

typedef struct {
    int handle;                         /* 0 = no request */
    bool agent;
    char text[16384];                   /* what has come, UTF-8. The app may take it and set len to 0. */
    size_t len;
    const char *error;                  /* after NET_FAIL */
} net_t;

bool net_get(net_t *n, const char *url);        /* false = error is set */
bool net_ask(net_t *n, const char *question);   /* the agent remembers the talk */
bool net_agent(void);                           /* the agent has a key */
net_state_t net_poll(net_t *n);
const char *net_reason(int code);       /* an error of the services in words */
void net_close(net_t *n);
void net_escape(char *out, size_t size, const char *text);      /* for a URL */
