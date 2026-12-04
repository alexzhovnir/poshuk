/* This PrBoom has lost its mouse: doom_ticcmd in main.c adds the turns to the keys.
   It has lost its network too: here is a game for two, both devices count the same game. */
#define G_BuildTiccmd     doom_ticcmd
#define D_InitNetGame     alone_init
#define D_BuildNewTiccmds alone_ticcmds
#define TryRunTics        alone_tics
#include "d_client.c"
#undef D_InitNetGame
#undef D_BuildNewTiccmds
#undef TryRunTics
#include "../src/duel.h"
#include "am_map.h"
#include "m_random.h"

extern int doom_two;                    /* 0: alone, 1: together, 2: against each other */
uint32_t doom_wad(void);
void doom_fair(void);
void doom_wait(int why);
void doom_end(const char *why);

void D_InitNetGame(void)
{
    static const byte rules[GAME_OPTION_SIZE] = {1, 1, 0, 1, 0, 1, [9] = 1, [14] = 1, [19] = 128, [21] = 1, 1, 1, 1}; /* as in d_server.c */
    alone_init();
    if(!doom_two) return;
    if(!duel_open(doom_wad() + doom_two, 0)) doom_end("Немає мережі");
    while(duel_state == DUEL_SEARCH) {
        doom_wait(1);
        duel_search();
        I_uSleep(5000);
    }
    if(!duel_state) doom_end(duel_error);
    doom_wait(0);
    doom_fair();
    netgame = playeringame[0] = playeringame[1] = true;
    consoleplayer = displayplayer = duel_me;
    mapcolor_plyr[duel_me] = mapcolor_me;
    mapcolor_plyr[!duel_me] = 88;       /* the other one is grey on both screens */
    /* what the settings of the two may have different */
    compatibility_level = best_compatibility;
    G_Compatibility();
    G_ReadOptions(rules);
    rngseed = duel_seed;
    bodyquesize = 32;
    startskill = sk_medium;
    startepisode = startmap = 1;
    deathmatch = doom_two == 2 ? 2 : 0; /* 2: the things come back */
    nomonsters = doom_two == 2;
}

static uint64_t input(void)
{
    ticcmd_t c;
    uint64_t all;
    _Static_assert(sizeof c == sizeof all, "a turn is 8 bytes");
    I_StartTic();
    maketic = gametic + DUEL_DELAY;     /* the engine makes a check number for this turn */
    doom_ticcmd(&c);
    if((c.buttons & BT_SPECIAL) && ((c.buttons & BT_SPECIALMASK) == BTS_SAVEGAME || (c.buttons & BT_SPECIALMASK) == BTS_LOADGAME)) {
        c.buttons = 0;                  /* it would do the same to the files of the other one */
        doom_printf("No saved games for two players");
    }
    memcpy(&all, &c, sizeof all);
    return all;
}

static uint32_t sum(void)
{
    uint32_t s = gamestate + gamemap * 8;
    for(int i = 0; i < NUMPRCLASS; i++) if(i != pr_misc) s = s * 31 + (uint32_t)rng.seed[i];   /* pr_misc is for sounds and faces */
    for(int i = 0; i < 2; i++) {
        s = s * 31 + players[i].health;
        if(gamestate == GS_LEVEL && players[i].mo) s = (s * 31 + players[i].mo->x) * 31 + players[i].mo->y;
    }
    return s;
}

void D_BuildNewTiccmds(void) { if(!doom_two) alone_ticcmds(); }

void TryRunTics(void)
{
    static int made;
    uint64_t turn[2];
    if(!doom_two) {
        alone_tics();
        return;
    }
    for(;;) {
        int now = I_GetTime();
        if(made < now - 5) made = now - 5;  /* it waited: no need to hurry after that */
        if(made < now && duel_turn(input, sum(), turn)) break;
        if(!duel_state) doom_end(duel_error);
        doom_wait(duel_late() ? 2 : 0);
        if(movement_smooth && gamestate == wipegamestate) {
            WasRenderedInTryRunTics = true;
            D_Display();
        } else I_uSleep(1000);
    }
    made++;
    int n = gametic % BACKUPTICS;
    for(int i = 0; i < 2; i++) memcpy(&netcmds[i][n], &turn[i], sizeof turn[i]);
    M_Ticker();
    tic_vars.start = I_GetTimeMS();     /* as in d_client.c */
    tic_vars.next = (unsigned int)((tic_vars.start * tic_vars.msec + 1.0f) / tic_vars.msec);
    tic_vars.step = tic_vars.next - tic_vars.start;
    G_Ticker();
    gametic++;
}
