#include "duel.h"
#include "board.h"
#include <string.h>
#ifndef duel_ms                         /* Doom has a clock of its own */
#include "lvgl.h"
#define duel_ms lv_tick_get
#endif

#define MAGIC 0x32544C46u               /* FLT2: change the digit when the rules of a game change */
#define RING  64
#define SENT  8
#define BYE   0xFFFFFFFFu

typedef struct {
    uint32_t magic, from, to;           /* to 0 = anybody */
    uint32_t count;                     /* turns with known buttons. pad[k] belongs to the turn count - 1 - k */
    uint32_t turn, sum;
    uint32_t game, level;
    uint64_t pad[SENT];
} packet_t;

int duel_state, duel_me, duel_level;
uint32_t duel_seed;
const char *duel_error;
static uint32_t me, peer, turn, count[2], sums[RING]; /* count[0] = mine */
static uint64_t pads_[2][RING];
static uint32_t heard, sent;            /* time */
static uint32_t game;
static int level;

static uint32_t since(uint32_t t) { return (uint32_t)duel_ms() - t; }

static void out(uint32_t n)
{
    packet_t p = {.magic = MAGIC, .from = me, .to = peer, .count = n, .turn = turn, .sum = sums[turn % RING], .game = game, .level = level};
    for(uint32_t k = 0; k < SENT && n != BYE && k < n; k++) p.pad[k] = pads_[0][(n - 1 - k) % RING];
    board_send(&p, sizeof p, !peer);
    sent = duel_ms();
}

static void end(const char *why)
{
    duel_close();
    duel_error = why;
}

bool duel_open(uint32_t g, int l)
{
    me = board_link(true);
    if(!me) return false;
    peer = turn = 0;
    count[0] = count[1] = DUEL_DELAY;
    memset(pads_, 0, sizeof pads_);
    memset(sums, 0, sizeof sums);
    game = g;
    level = l;
    duel_error = NULL;
    duel_state = DUEL_SEARCH;
    out(0);
    return true;
}

void duel_close(void)
{
    for(int i = 0; i < 4 && duel_state == DUEL_PLAY; i++) out(BYE);
    if(duel_state) board_link(false);
    duel_state = DUEL_OFF;
}

static void in(void)
{
    packet_t p;
    int n;
    while(duel_state && (n = board_recv(&p, sizeof p)) >= 0) {
        if(n != sizeof p || p.magic != MAGIC || p.game != game || p.from == me || (p.to && p.to != me) || (peer && p.from != peer)) continue;
        if(duel_state == DUEL_SEARCH) {
            if(p.count == BYE) continue;
            if(!peer) {
                peer = p.from;
                board_peer();
                heard = duel_ms();
                out(0);                 /* an answer, so the other one can begin */
            }
            if(!p.to) continue;
            duel_state = DUEL_PLAY;     /* it knows about me */
            duel_me = me > peer;
            duel_seed = (me ^ peer) | 1;
            duel_level = level > (int)p.level ? level : (int)p.level;
        }
        if(!p.to) continue;
        heard = duel_ms();
        if(p.count == BYE) {
            end("Другий гравець вийшов");
            return;
        }
        for(int k = SENT - 1; k >= 0; k--) {
            uint32_t t = p.count - 1 - k;
            if(p.count <= (uint32_t)k || t != count[1] || t >= turn + RING / 2) continue;
            pads_[1][t % RING] = p.pad[k];
            count[1]++;
        }
        if(p.count && p.turn < turn && p.turn + RING > turn && p.sum != sums[p.turn % RING]) {
            end("Ігри на пристроях розійшлися");
            return;
        }
    }
}

void duel_search(void)
{
    in();
    if(duel_state != DUEL_SEARCH) return;
    if(peer && since(heard) > 1500) peer = 0; /* it plays with somebody else */
    if(since(sent) > 250) out(0);
}

bool duel_late(void) { return duel_state == DUEL_PLAY && since(heard) > 700; }

bool duel_turn(uint64_t (*input)(void), uint32_t sum, uint64_t pads[2])
{
    in();
    if(duel_state != DUEL_PLAY) return false;
    if(since(heard) > 10000) {
        end("Зв’язок утрачено");
        return false;
    }
    sums[turn % RING] = sum;
    if(count[0] <= turn + DUEL_DELAY) {
        pads_[0][count[0] % RING] = input();
        count[0]++;
        out(count[0]);
    } else if(since(sent) > 30) out(count[0]);
    if(count[1] <= turn) return false;
    pads[duel_me] = pads_[0][turn % RING];
    pads[!duel_me] = pads_[1][turn % RING];
    turn++;
    return true;
}
