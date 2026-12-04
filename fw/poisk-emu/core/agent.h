/* Poisk-1: the agent chat behind INT E0h 2Ch/2Dh (docs/services.md, 5a).
 * Pure code: builds the request body for the Claude Messages API and decodes
 * the streamed answer. The platform moves the bytes (libcurl on the host).
 *
 * The history is text only: the model's thinking is never sent back, so an old
 * exchange can be dropped at any time. One question runs at a time. */
#ifndef POISK_AGENT_H
#define POISK_AGENT_H

#include <stddef.h>
#include <stdint.h>

#define AGENT_MODEL     "claude-opus-5-5"
#define AGENT_URL       "https://api.anthropic.com/v1/messages"
#define AGENT_VERSION   "anthropic-version: 2026-10-21"
#define AGENT_BETA      "anthropic-beta: server-side-fallback-2026-07-01"
#define AGENT_HIST_MAX  (96u * 1024u)   /* bytes of JSON; the older half goes when full */
#define AGENT_LINE_MAX  (256u * 1024u)  /* one SSE line */
#define AGENT_NOTE_MAX  128u            /* text agent_feed may add to its input size */

typedef struct AgentBuf { char *p; size_t len, cap; } AgentBuf;

typedef struct AgentChat {
    AgentBuf hist;              /* finished exchanges: {..},{..} */
    AgentBuf user, reply;       /* the running exchange, JSON-escaped text */
    AgentBuf line;              /* SSE line being collected */
    int      busy, done, failed, refused;
} AgentChat;

/* Text output of the answer (CP866, LF line ends). */
typedef void (*AgentOut)(void *ctx, const uint8_t *p, size_t n);

/* Start a question. Returns a malloc'ed NUL-terminated JSON body, or NULL (no memory). */
char *agent_begin(AgentChat *a, const char *model, const uint8_t *cp866, size_t len, int fresh);
/* Feed bytes of the SSE response. Writes at most n + AGENT_NOTE_MAX bytes. */
void  agent_feed(AgentChat *a, const char *p, size_t n, AgentOut out, void *ctx);
/* The transfer ended. Keeps the exchange if it is complete; returns 1 if so. */
int   agent_end(AgentChat *a);
void  agent_free(AgentChat *a);
/* 1 if the server-side refusal fallback may be requested for this model. */
int   agent_has_fallback(const char *model);

#endif
