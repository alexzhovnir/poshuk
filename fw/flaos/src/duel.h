#pragma once
/* A game for two devices. Both count the same game, only the buttons travel: a packet has the last 8 turns, so lost ones do no harm. */
#include <stdbool.h>
#include <stdint.h>

#define DUEL_DELAY 2                    /* turns between a press and its effect: time for the packet */

enum { DUEL_OFF, DUEL_SEARCH, DUEL_PLAY };

extern int duel_state, duel_me, duel_level; /* me = player 0 or 1, level = the higher of the two */
extern uint32_t duel_seed;              /* the same on both */
extern const char *duel_error;          /* why it ended, when the state goes back to DUEL_OFF */

bool duel_open(uint32_t game, int level); /* only two with the same game find each other. false = no network */
void duel_search(void);                 /* call it often in DUEL_SEARCH */
/* One turn. input() is called when the buttons of a new turn are needed: any 8 bytes. sum = a number that differs when the games differ.
   false = the buttons of the other player are not here yet: call it again soon. */
bool duel_turn(uint64_t (*input)(void), uint32_t sum, uint64_t pads[2]);
bool duel_late(void);                   /* the other player is silent for a while */
void duel_close(void);
