/* Tanks: one or two players guard the base, also on two devices (duel.h): then step() must do the same on both.
   35 maps, 20 enemies on each. Full screen: 23 x 15 tiles and a panel. */
#include "board.h"
#include "duel.h"
#include "games.h"
#include "sfx.h"
#include "sys.h"
#include "ui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define T     32                        /* tile = tank */
#define C     8                         /* cell: the smallest piece of a wall */
#define W     23
#define H     15
#define CW    (W * T / C)
#define CH    (H * T / C)
#define STEP  33                        /* ms */
#define S(s)  ((int)((s) * 1000) / STEP)
#define TANKS 9                         /* 0 and 1 are the players */
#define MAPS  35
#define BX    11                        /* tile of the base */
#define BY    14

enum { EMPTY, BRICK, STEEL, WATER, BUSH, ICE, BASE, RUIN };
enum { UP, RIGHT, DOWN, LEFT };
enum { BASIC, FAST, POWER, HEAVY, KINDS };
enum { HELMET, CLOCK, SHOVEL, STAR, BLAST, LIFE, GIFTS };
enum { MENU, SEARCH, INTRO, PLAY, TALLY };

typedef struct {
    int x, y, dir, kind, armor;         /* armor 0 = not on the field */
    int stars, born, shield, stun, slide;
    bool bonus;
} tank_t;
typedef struct { int x, y, dir, fast, strong, on; } shot_t;

extern const char tank_maps[MAPS][H][13];
static const int dx[] = {0, 1, 0, -1}, dy[] = {-1, 0, 1, 0};

static uint16_t *ground;                /* picture of the walls */
static uint8_t leaves[T * T * 4];
static uint8_t cells[CH][CW];
static tank_t tanks[TANKS];
static shot_t shots[TANKS][2];
static struct { int x, y, age, size, points; } booms[12];
static int phase, left, clock_;         /* left = ticks of the phase */
static int stage, players = 1, lives[2], score[2], kills[2][KINDS], next_life[2];
static int waiting, sent, spawn, freeze, fort, over, won, boom_n, old_pad[2];
static int gift, gift_x, gift_y, gift_time;
static bool paused, ended, late;
static uint64_t pads[2];
static int pressed;                    /* pressed = keys too short to be seen by tick */
static int choice = 1;                  /* line of the menu: 1 or 2 players, 3 = network */
static uint32_t seed;

static int dice(void)                   /* rand() differs on two devices */
{
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed >> 1;
}

static void dirty(int x, int y, int w, int h)
{
    lv_obj_invalidate_area(game_view, &(lv_area_t){x, y, x + w - 1, y + h - 1});
}

static void panel(void) { dirty(W * T, 0, SCREEN_W - W * T, SCREEN_H); }

/* ---- the field ---- */

static const char *const base_art[2][16] = {
    {"................", ".......##.......", "..#....##....#..", ".#...#.##.#...#.", ".#..#..##..#..#.", ".#..#..##..#..#.", ".#...#.##.#...#.", "..#....##....#..",
     ".......##.......", "......####......", "......#..#......", ".....######.....", ".....#....#.....", "....########....", "..############..", "................"},
    {"................", "................", "................", "............#...", "...#.......#....", "....#...#.......", ".......##..#....", "..#...#.........",
     ".......#...#....", "....#.####......", "...##.#..#..#...", "..#..####.##....", ".....#.##.#.#...", "..#.#######.##..", ".#############..", "................"},
};

static uint32_t pixel(int what, int x, int y)
{
    int k = y / 8 % 2 ? (x + 8) % 16 : x % 16;
    switch(what) {
    case BRICK: return y % 8 == 7 || k == 15 ? 0x3A230C : y % 8 == 0 ? 0xC98438 : k < 8 ? 0xA8651F : 0x955817;
    case STEEL: return x % 16 == 15 || y % 16 == 15 ? 0x3C3C38 : x % 16 > 3 && x % 16 < 11 && y % 16 > 3 && y % 16 < 11 ? 0xE6E6DC : 0x8E8E86;
    case WATER: return (x + (y / 8 % 2) * 8) % 16 < 7 && y % 8 == 3 ? 0x7FE3C4 : 0x0F4A45;
    case ICE: return (x + y) % 16 < 2 ? 0xDDEAEA : 0x8CA3A6;
    case BASE: return base_art[0][y % T / 2][x % T / 2] == '#' ? 0xF6EEDB : 0x0C0B08;
    case RUIN: return base_art[1][y % T / 2][x % T / 2] == '#' ? 0x8A6524 : 0x0C0B08;
    }
    return 0x0C0B08;
}

static void fill(int x, int y, int w, int h, int what)
{
    for(int j = y; j < y + h; j++)
        for(int i = x; i < x + w; i++) {
            cells[j][i] = what;
            for(int b = j * C; b < j * C + C; b++)
                for(int a = i * C; a < i * C + C; a++) ground[b * W * T + a] = lv_color_to_u16(lv_color_hex(pixel(what, a, b)));
        }
    dirty(x * C, y * C, w * C, h * C);
}

static void wall(int what)              /* around the base */
{
    fill(4 * BX - 2, 4 * BY - 2, 8, 2, what);
    fill(4 * BX - 2, 4 * BY, 2, 4, what);
    fill(4 * BX + 4, 4 * BY, 2, 4, what);
}

static void boom(int x, int y, int size, int points)
{
    booms[boom_n].x = x;
    booms[boom_n].y = y;
    booms[boom_n].age = points ? 24 : size > 20 ? 14 : 5;
    booms[boom_n].size = size;
    booms[boom_n].points = points;
    boom_n = (boom_n + 1) % 12;
}

static void place(int p)
{
    tank_t *t = &tanks[p];
    int stars = t->armor ? t->stars : 0; /* a new tank starts without stars */
    *t = (tank_t){(p ? BX + 2 : BX - 2) * T, BY * T, UP, 0, 1, stars, S(0.7), S(4), 0, 0, false};
    dirty(t->x - 8, t->y - 8, T + 16, T + 16);
}

static void load(void)
{
    static const char codes[] = ".#@~%-";
    for(int y = 0; y < H; y++)
        for(int x = 0; x < W; x++) fill(4 * x, 4 * y, 4, 4, strchr(codes, tank_maps[stage % MAPS][y][x < 12 ? x : 22 - x]) - codes);
    wall(BRICK);
    fill(4 * BX, 4 * BY, 4, 4, BASE);
    memset(shots, 0, sizeof shots);
    memset(booms, 0, sizeof booms);
    memset(kills, 0, sizeof kills);
    memset(tanks + 2, 0, sizeof tanks - 2 * sizeof *tanks);
    waiting = 20;
    sent = freeze = fort = over = won = gift_time = clock_ = 0;
    spawn = S(0.5);
    paused = ended = false;
    for(int p = 0; p < players; p++)
        if(lives[p]) place(p);
}

static void enter(int to, int ticks)
{
    phase = to;
    left = ticks;
    lv_obj_invalidate(game_view);
}

static void intro(void)
{
    enter(INTRO, S(2));
    static const int notes[] = {262, 330, 392, 523, 392, 523, 659};
    for(int i = 0; i < 7; i++) sfx(i * 130, notes[i], 0, i == 6 ? 500 : 120, 3000);
}

static void start(void)
{
    if(!ground) ground = malloc(W * T * H * T * 2);
    if(!ground) {
        game_over = "Бракує пам’яті";
        return;
    }
    for(int y = 0; y < T; y++)          /* one tile of a forest, with holes */
        for(int x = 0; x < T; x++) {
            uint8_t *p = leaves + (y * T + x) * 4;
            int a = x % 8, b = (y + x / 8 * 3) % 8, d = abs(a - 3) + abs(b - 3);
            uint32_t c = d < 2 ? 0x4E9A58 : d < 4 ? 0x2F7040 : 0x1E4A2B;
            p[0] = c, p[1] = c >> 8, p[2] = c >> 16, p[3] = d < 6 ? 255 : 0;
        }
    stage = 0;
    duel_error = NULL;
    enter(MENU, 0);
}

static void stop(void)
{
    duel_close();
    free(ground);
    ground = NULL;
    sfx_stop();
}

static void begin(void)
{
    memset(tanks, 0, sizeof tanks);
    memset(old_pad, 0, sizeof old_pad);
    for(int p = 0; p < 2; p++) {
        lives[p] = p < players ? 3 : 0;
        score[p] = 0;
        next_life[p] = 20000;
    }
    intro();
}

/* ---- tanks ---- */

static bool meet(int x, int y, int x2, int y2) { return abs(x - x2) < T && abs(y - y2) < T; }
static bool solid(int c) { return c == BRICK || c == STEEL || c == WATER || c == BASE || c == RUIN; }

static bool blocked(const tank_t *t, int x, int y)
{
    if(x < 0 || y < 0 || x > (W - 1) * T || y > (H - 1) * T) return true;
    for(int j = y / C; j <= (y + T - 1) / C; j++)
        for(int i = x / C; i <= (x + T - 1) / C; i++)
            if(solid(cells[j][i])) return true;
    for(int i = 0; i < TANKS; i++) {    /* tanks that already overlap may part */
        const tank_t *o = &tanks[i];
        if(o != t && o->armor && meet(x, y, o->x, o->y) && !meet(t->x, t->y, o->x, o->y)) return true;
    }
    return false;
}

static bool drive(tank_t *t, int dir, int speed)
{
    if(dir != t->dir) {
        if((dir ^ t->dir) & 1) {        /* a turn puts the tank in line with the walls */
            int x = dir % 2 ? t->x : (t->x + T / 4) / (T / 2) * (T / 2), y = dir % 2 ? (t->y + T / 4) / (T / 2) * (T / 2) : t->y;
            if(!blocked(t, x, y)) t->x = x, t->y = y;
        }
        t->dir = dir;
    }
    for(int i = 0; i < speed; i++) {
        if(blocked(t, t->x + dx[dir], t->y + dy[dir])) return i > 0;
        t->x += dx[dir];
        t->y += dy[dir];
    }
    return true;
}

static void shoot(int i)
{
    tank_t *t = &tanks[i];
    for(int k = 0; k < (i < 2 && t->stars > 1 ? 2 : 1); k++) {
        if(shots[i][k].on) continue;
        if(k && abs(shots[i][0].x - t->x - T / 2) + abs(shots[i][0].y - t->y - T / 2) < 2 * T) return; /* the second one waits a little */
        shots[i][k] = (shot_t){t->x + T / 2 + C * dx[t->dir], t->y + T / 2 + C * dy[t->dir], t->dir,
                               i < 2 ? t->stars > 0 : t->kind == POWER, i < 2 && t->stars > 2, 1};
        if(i < 2) sfx(0, 900, -5000, 120, 2500);
        return;
    }
}

static void points(int p, int n)
{
    score[p] += n;
    game_score = LV_MAX(game_score, LV_MAX(score[0], score[1]));
    if(score[p] < next_life[p]) return;
    next_life[p] += 20000;
    lives[p]++;
    panel();
}

static void lose(void)
{
    if(!over) over = S(4);
    dirty(0, 0, W * T, H * T);
}

static void destroy(int i, int by)      /* by = the player, -1 = nobody gets points */
{
    tank_t *t = &tanks[i];
    t->armor = 0;
    sfx(0, 0, 0, i < 2 ? 900 : 450, 6000);
    boom(t->x + T / 2, t->y + T / 2, 40, i > 1 && by >= 0 ? 100 * (t->kind + 1) : 0);
    panel();
    if(i > 1) {
        if(by < 0) return;
        kills[by][t->kind]++;
        points(by, 100 * (t->kind + 1));
        return;
    }
    if(--lives[i] > 0) place(i);
    else if(!lives[0] && !lives[1]) lose();
}

static void drop_gift(void)
{
    int tries = 0;
    do {
        gift_x = dice() % (2 * W - 1) * T / 2;
        gift_y = dice() % (2 * H - 3) * T / 2;
    } while(++tries < 100 && blocked(&(tank_t){0}, gift_x, gift_y));
    if(gift_time) lv_obj_invalidate(game_view);
    gift = dice() % GIFTS;
    gift_time = S(20);
    for(int i = 0; i < 4; i++) sfx(i * 60, 600 + i * 150, 0, 60, 2500);
    dirty(gift_x, gift_y, T, T);
}

static void take_gift(int p)
{
    tank_t *t = &tanks[p];
    dirty(gift_x, gift_y, T, T);
    gift_time = 0;
    points(p, 500);
    boom(gift_x + T / 2, gift_y + T / 2, 0, 500);
    for(int i = 0; i < 5; i++) sfx(i * 70, 500 + i * 120, 0, 70, 3000);
    switch(gift) {
    case HELMET: t->shield = S(10); break;
    case CLOCK: freeze = S(10); break;
    case SHOVEL: fort = S(20); wall(STEEL); break;
    case STAR: t->stars = LV_MIN(t->stars + 1, 3); break;
    case LIFE: lives[p]++; panel(); break;
    case BLAST:
        for(int i = 2; i < TANKS; i++)
            if(tanks[i].armor && !tanks[i].born) destroy(i, -1);
    }
}

static void hit_wall(shot_t *s)
{
    int v = !(s->dir % 2), i = s->x / C, j = s->y / C; /* v = flies up or down, between two columns */
    bool hit = false;
    for(int k = -1; k < 1; k++) {
        int c = cells[v ? j : LV_CLAMP(0, j + k, CH - 1)][v ? LV_CLAMP(0, i + k, CW - 1) : i];
        if(c == BASE) {
            fill(4 * BX, 4 * BY, 4, 4, RUIN);
            boom(BX * T + T / 2, BY * T + T / 2, 60, 0);
            sfx(0, 0, 0, 1500, 8000);
            lose();
        }
        hit |= solid(c) && c != WATER;
    }
    if(!hit) return;
    s->on = 0;
    for(int d = 0; d <= s->strong; d++) /* a strip as wide as a tank */
        for(int k = -2; k < 2; k++) {
            int a = v ? i + k : i + d * dx[s->dir], b = v ? j + d * dy[s->dir] : j + k;
            if(a < 0 || b < 0 || a >= CW || b >= CH) continue;
            if(cells[b][a] == BRICK) fill(a, b, 1, 1, EMPTY);
            else if(cells[b][a] == STEEL && s->strong) fill(a & ~1, b & ~1, 2, 2, EMPTY);
        }
    sfx(0, 0, 0, 60, 2000);
}

static void hit_tank(int i, shot_t *s)
{
    for(int k = 0; k < TANKS; k++) {
        tank_t *t = &tanks[k];
        if(k == i || !t->armor || t->born || (i > 1 && k > 1) || abs(s->x - t->x - T / 2) > 18 || abs(s->y - t->y - T / 2) > 18) continue;
        s->on = 0;
        if(t->shield) return;
        if(i < 2 && k < 2) {            /* a friend only stops for a while */
            t->stun = S(3);
            return;
        }
        if(t->bonus) {
            t->bonus = false;
            drop_gift();
        }
        if(--t->armor) sfx(0, 300, 0, 60, 2500);
        else destroy(k, i);
        return;
    }
    for(int k = 0; k < 2 * TANKS; k++) {
        shot_t *o = &shots[k / 2][k % 2];
        if(o->on && (i < 2) != (k / 2 < 2) && abs(s->x - o->x) < 12 && abs(s->y - o->y) < 12) s->on = o->on = 0;
    }
}

static void fly(int i, shot_t *s)
{
    for(int n = 0; n <= s->fast && s->on; n++) {
        dirty(s->x - 5, s->y - 5, 10, 10);
        s->x += C * dx[s->dir];
        s->y += C * dy[s->dir];
        if(s->x < 0 || s->y < 0 || s->x >= W * T || s->y >= H * T) s->on = 0;
        else hit_wall(s);
        if(s->on) hit_tank(i, s);
        if(!s->on) boom(s->x, s->y, 14, 0);
        dirty(s->x - 5, s->y - 5, 10, 10);
    }
}

static bool on_ice(const tank_t *t) { return cells[(t->y + T / 2) / C][(t->x + T / 2) / C] == ICE; }

static void player(int p)
{
    static const int bits[] = {PAD_UP, PAD_RIGHT, PAD_DOWN, PAD_LEFT};
    tank_t *t = &tanks[p];
    int pad = pads[p], want = -1;
    for(int d = 0; d < 4; d++)
        if(pad & bits[d] && (want < 0 || d == t->dir)) want = d;
    for(int d = 0; d < 4; d++)
        if(pad & ~old_pad[p] & bits[d]) want = d; /* the newest key wins */
    old_pad[p] = pad;
    bool shot = pad & (PAD_A | PAD_B | PAD_SELECT);
    if(t->shield) t->shield--;
    if(t->stun) {
        t->stun--;
        return;
    }
    if(want >= 0) {
        drive(t, want, 3);
        t->slide = on_ice(t) ? S(0.4) : 0;
        if(clock_ % 3 == 0) sfx(0, 70 + p * 8, 0, 60, 900);
    } else if(t->slide) {
        t->slide--;
        drive(t, t->dir, 3);
    }
    if(shot) shoot(p);
    if(gift_time && meet(t->x, t->y, gift_x, gift_y)) take_gift(p);
}

static void appear(void)
{
    static const int from[] = {BX, W - 1, 0};
    int n = 0, i = 0;
    for(int k = 2; k < TANKS; k++)
        if(tanks[k].armor) n++;
        else i = k;
    if(!waiting || n >= (players == 1 ? 5 : 7) || --spawn > 0) return;
    int x = from[sent % 3] * T;
    for(int k = 0; k < TANKS; k++)
        if(tanks[k].armor && meet(x, 0, tanks[k].x, tanks[k].y)) return;
    int r = dice() % 100, s = LV_MIN(stage, 20);
    int kind = r < 2 * s ? HEAVY : r < 3 * s ? POWER : r < 3 * s + 15 ? FAST : BASIC;
    sent++;
    tanks[i] = (tank_t){x, 0, DOWN, kind, kind == HEAVY ? 4 : 1, 0, S(1), 0, 0, 0, sent == 4 || sent == 11 || sent == 18};
    waiting--;
    spawn = LV_MAX(S(0.8), S(3) - 2 * stage);
    panel();
}

static int aim(const tank_t *t, int x, int y) /* one of the two ways to the target */
{
    int a = x - t->x, b = y - t->y;
    return dice() % (abs(a) + abs(b) + 1) < abs(a) ? (a > 0 ? RIGHT : LEFT) : b > 0 ? DOWN : UP;
}

static void enemy(int i)
{
    static const int speeds[] = {2, 4, 2, 2};
    tank_t *t = &tanks[i];
    if(t->x % (T / 2) == 0 && t->y % (T / 2) == 0 && dice() % 12 == 0) {
        tank_t *p = &tanks[tanks[1].armor && (i % 2 || !tanks[0].armor)];
        int mode = clock_ / S(15) % 3;  /* wander, hunt the players, go for the base */
        drive(t, mode == 1 && p->armor ? aim(t, p->x, p->y) : mode == 2 ? aim(t, BX * T, BY * T) : dice() % 4, speeds[t->kind]);
    } else if(!drive(t, t->dir, speeds[t->kind]) && dice() % 4 == 0) drive(t, dice() % 3 ? aim(t, BX * T, BY * T) : dice() % 4, speeds[t->kind]);
    if(dice() % 24 == 0) shoot(i);
}

static void play(void)
{
    clock_++;
    for(int i = 0; i < TANKS; i++) {
        tank_t *t = &tanks[i];
        if(!t->armor) continue;
        if(t->born) t->born--;
        else if(i < 2) {
            if(!over) player(i);
        } else if(!freeze) enemy(i);
        dirty(t->x - 8, t->y - 8, T + 16, T + 16);
    }
    for(int i = 0; i < 2 * TANKS; i++)
        if(shots[i / 2][i % 2].on) fly(i / 2, &shots[i / 2][i % 2]);
    for(int i = 0; i < 12; i++)
        if(booms[i].age) {
            booms[i].age--;
            int r = LV_MAX(booms[i].size, 24) + 6;
            dirty(booms[i].x - r, booms[i].y - r, 2 * r, 2 * r);
        }
    appear();
    if(freeze) freeze--;
    if(gift_time) {
        gift_time--;
        dirty(gift_x, gift_y, T, T);
    }
    if(fort && --fort < S(4) && fort % 8 == 0) wall(fort / 8 % 2 ? STEEL : BRICK);
    int n = waiting;
    for(int i = 2; i < TANKS; i++) n += tanks[i].armor > 0;
    if(over) {
        if(!--over) {
            enter(TALLY, 0);
            ended = true;
            if(!duel_state) game_over = "Кінець"; /* games.c waits for Enter */
        }
    } else if(!n && ++won > S(2)) enter(TALLY, S(5));
}

static void next_stage(void)
{
    stage++;
    intro();
}

static void step(void)
{
    bool enter_ = (pads[0] | pads[1]) & PAD_START;
    if(phase == INTRO && !--left) {
        load();
        enter(PLAY, 0);
    } else if(phase == PLAY) {
        if(enter_ && !over) {
            paused = !paused;
            dirty(0, 0, W * T, H * T);
        }
        if(!paused) play();
    } else if(phase == TALLY) {
        if(ended && enter_) begin();
        else if(!ended && (enter_ || !--left)) next_stage();
    }
}

static uint64_t input(void)
{
    int p = (board_pad(0) & ~PAD_START) | pressed;
    pressed = 0;
    return p;
}

static uint32_t sum(void)               /* of everything that matters */
{
    uint32_t s = seed + phase * 31 + stage;
    for(int i = 0; i < TANKS; i++) s = s * 31 + tanks[i].x + tanks[i].y * 1000 + tanks[i].armor;
    return s * 31 + score[0] + score[1] * 7;
}

static int tick(void)
{
    bool turn = phase > SEARCH;
    if(phase == SEARCH) {
        duel_search();
        if(duel_state == DUEL_PLAY) {
            seed = duel_seed;
            stage = duel_level % MAPS;
            players = 2;
            begin();
        }
    } else if(turn && duel_state) {
        turn = duel_turn(input, sum(), pads);
        if(duel_late() != late) {
            late = !late;
            dirty(0, 0, W * T, H * T);
        }
        if(!duel_state) enter(MENU, 0); /* the menu tells why */
    } else if(turn) {
        pads[0] = input();
        pads[1] = board_pad(1) & ~PAD_START;
    }
    if(turn) step();
    sfx_run();
    return turn || phase < INTRO ? STEP : 4;
}

static void menu_enter(void)
{
    pressed = 0;
    late = false;
    if(choice < 3) {
        players = choice;
        seed = rand() | 1;
        begin();
    } else if(duel_open(1, stage)) enter(SEARCH, 0);
    else duel_error = "Немає мережі";
}

static void key(uint32_t k)
{
    if(phase == MENU) {
        if(k == LV_KEY_UP) choice = choice > 1 ? choice - 1 : 3;
        if(k == LV_KEY_DOWN) choice = choice % 3 + 1;
        if(k == LV_KEY_LEFT) stage = (stage + MAPS - 1) % MAPS;
        if(k == LV_KEY_RIGHT) stage = (stage + 1) % MAPS;
        duel_error = NULL;
        lv_obj_invalidate(game_view);
        if(k == LV_KEY_ENTER) menu_enter();
    } else if(phase == SEARCH) {
        if(k != LV_KEY_ENTER) return;
        duel_close();
        enter(MENU, 0);
    } else pressed |= k == ' ' ? PAD_A : k == LV_KEY_ENTER ? PAD_START : 0;
}

static void click(int x, int y)         /* lines of the menu */
{
    if(phase != MENU || x < 270 || x > 520 || y < 168 || y > 340) return;
    int line = (y - 168) / 44 + 1;
    if(line < 4) choice = line;
    else stage = (stage + 1) % MAPS;
}

/* ---- pictures ---- */

static int ox, oy, odir;                /* the tank that part() draws */
static lv_layer_t *layer;

static void part(int x, int y, int w, int h, uint32_t c) /* of a tank that looks up */
{
    int px = odir == UP ? x : odir == RIGHT ? T - y - h : odir == DOWN ? T - x - w : y;
    int py = odir == UP ? y : odir == RIGHT ? x : odir == DOWN ? T - y - h : T - x - w;
    ui_rect(layer, ox + px, oy + py, odir % 2 ? h : w, odir % 2 ? w : h, lv_color_hex(c));
}

static void tank_shape(lv_layer_t *l, int x, int y, int dir, int kind, int stars, int step, uint32_t c, uint32_t dark)
{
    layer = l;
    ox = x, oy = y, odir = dir;
    int wide = kind == HEAVY || stars > 2 ? 9 : kind == FAST ? 6 : 8, top = kind == FAST ? 6 : 3;
    for(int s = 0; s < 2; s++) {
        part(s ? 31 - wide : 1, top, wide, 31 - top, dark);
        for(int k = 0; k < 7 - top / 3; k++) part(s ? 31 - wide : 1, top + k * 4 + step, wide, 2, c); /* the tracks run */
    }
    part(wide + 1, kind == FAST ? 12 : 8, 30 - 2 * wide, kind == FAST ? 14 : 20, c);
    part(wide + 1, 26, 30 - 2 * wide, 2, dark);
    part(11, 13, 10, 10, dark);
    part(12, 12, 8, 9, c);
    int gun = kind == POWER || stars > 2 ? 6 : 4;
    part(16 - gun / 2, 0, gun, 14, c);
    if(kind == POWER || stars > 1) part(12, 0, 8, 3, c);
    if(kind == HEAVY) part(13, 14, 6, 6, 0xF6EEDB);
    if(stars) part(14, 15, 4, 4, 0xF6EEDB);
}

static void draw_tank(lv_layer_t *l, const tank_t *t)
{
    int mid = T / 2;
    if(t->born) {                       /* a spark shows the place */
        int r = 5 + abs(t->born % 12 - 6) * 2;
        ui_rect(l, t->x + mid - r, t->y + mid - 1, 2 * r, 3, C_TEXT);
        ui_rect(l, t->x + mid - 1, t->y + mid - r, 3, 2 * r, C_TEXT);
        ui_rect(l, t->x + mid - 4, t->y + mid - 4, 9, 9, C_TEXT);
        return;
    }
    int i = t - tanks;
    uint32_t c = i == 0 ? 0xFFB13B : i == 1 ? 0x7FE3C4 : 0xB9B9AE, dark = i == 0 ? 0x8A5A14 : i == 1 ? 0x2C7A66 : 0x5A5A54;
    if(i > 1 && t->armor > 1) c = t->armor == 4 ? 0x8FBF6A : t->armor == 3 ? 0xD9C46A : 0xC8A0D8;
    if(t->bonus && clock_ / 4 % 2) c = 0xE8542C, dark = 0x7A2410;
    if(t->stun && clock_ / 4 % 2) return;
    tank_shape(l, t->x, t->y, t->dir, t->kind, t->stars, (t->x + t->y) / 2 % 2 * 2, c, dark);
    if(t->shield && clock_ / 2 % 2)
        for(int k = 0; k < 4; k++) {    /* corners of a frame */
            int x = t->x - 4 + k % 2 * (T + 5), y = t->y - 4 + k / 2 * (T + 5);
            ui_rect(l, k % 2 ? x - 9 : x, y, 12, 3, C_TEXT);
            ui_rect(l, x, k / 2 ? y - 9 : y, 3, 12, C_TEXT);
        }
}

static void draw_gift(lv_layer_t *l, int kind, int x, int y)
{
    static const char *const art[GIFTS][12] = {
        {"............", "....####....", "..########..", ".##########.", ".##########.", ".###....###.", ".##......##.", ".##......##.", ".##......##.", "............", "............", "............"},
        {"....####....", "..##....##..", ".#....#...#.", ".#....#...#.", "#.....#....#", "#.....#....#", "#.....####.#", "#..........#", ".#........#.", ".#........#.", "..##....##..", "....####...."},
        {"........###.", "........#.#.", ".........##.", "........#...", ".......#....", "......#.....", "..##.#......", ".####.......", "######......", "######......", ".####.......", "..##........"},
        {".....##.....", ".....##.....", "....####....", "....####....", "############", ".##########.", "..########..", "...######...", "..########..", "..###..###..", ".##......##.", "............"},
        {".....###....", "....#...#...", "....##......", "...####.....", "..######....", ".########...", ".########...", ".########...", ".########...", "..######....", "...####.....", "............"},
        {".....##.....", ".....##.....", ".##..##..##.", ".##.####.##.", ".##########.", ".##########.", ".##########.", ".##########.", ".##########.", ".##......##.", ".##......##.", "............"},
    };
    ui_rect(l, x, y, T, T, C_TEXT);
    ui_rect(l, x + 2, y + 2, T - 4, T - 4, lv_color_hex(0x7A2410));
    for(int j = 0; j < 12; j++)
        for(int i = 0; i < 12; i++)
            if(art[kind][j][i] == '#') ui_rect(l, x + 4 + i * 2, y + 4 + j * 2, 2, 2, C_TEXT);
}

static void draw_boom(lv_layer_t *l, int i)
{
    int x = booms[i].x, y = booms[i].y, age = booms[i].age, size = booms[i].size;
    if(booms[i].points && (age < 12 || !size)) {
        char s[8];
        snprintf(s, sizeof s, "%d", booms[i].points);
        ui_text(l, &font_small, x, y - 8, LV_TEXT_ALIGN_CENTER, C_TEXT, s);
        return;
    }
    int r = size * (3 - age % 3) / 4;
    for(int k = 0; k < 8; k++) {        /* rays and a hot middle */
        static const int ax[] = {0, 7, 10, 7, 0, -7, -10, -7}, ay[] = {-10, -7, 0, 7, 10, 7, 0, -7};
        ui_line(l, x, y, x + ax[k] * r / 10, y + ay[k] * r / 10, LV_MAX(2, size / 8), k % 2 ? C_AMBER : C_TEXT);
    }
    ui_rect(l, x - r / 3, y - r / 3, r * 2 / 3, r * 2 / 3, C_TEXT);
}

static void image(lv_layer_t *l, const void *data, int cf, int size, int x, int y, int w, int h)
{
    lv_image_dsc_t d = {.header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = cf, .w = w, .h = h, .stride = w * size}, .data_size = w * h * size, .data = data};
    static lv_image_dsc_t keep[2];      /* it is drawn later */
    lv_image_dsc_t *k = &keep[size == 4];
    *k = d;
    lv_draw_image_dsc_t i;
    lv_draw_image_dsc_init(&i);
    i.src = k;
    lv_draw_image(l, &i, &(lv_area_t){x, y, x + w - 1, y + h - 1});
}

static void draw_panel(lv_layer_t *l)
{
    int x = W * T;
    char s[16];
    ui_rect(l, x, 0, SCREEN_W - x, SCREEN_H, C_BAR);
    for(int i = 0; i < waiting; i++) {
        int a = x + 14 + i % 2 * 20, b = 12 + i / 2 * 18;
        ui_rect(l, a, b + 3, 4, 11, C_DIM);
        ui_rect(l, a + 10, b + 3, 4, 11, C_DIM);
        ui_rect(l, a + 4, b + 5, 6, 7, C_DIM);
        ui_rect(l, a + 6, b, 2, 6, C_DIM);
    }
    for(int p = 0; p < players; p++) {
        ui_text(l, &font_ui, x + 32, 210 + p * 62, LV_TEXT_ALIGN_CENTER, p ? C_MINT : C_AMBER, p ? "II" : "I");
        snprintf(s, sizeof s, "%d", lives[p]);
        ui_text(l, &font_mid, x + 32, 232 + p * 62, LV_TEXT_ALIGN_CENTER, C_TEXT, s);
    }
    ui_text(l, &font_small, x + 32, 350, LV_TEXT_ALIGN_CENTER, C_DIM, "Рів.");
    snprintf(s, sizeof s, "%d", stage + 1);
    ui_text(l, &font_mid, x + 32, 370, LV_TEXT_ALIGN_CENTER, C_TEXT, s);
    ui_hint(l, x + 16, 446, C_AMBER, "Esc", LV_KEY_ESC);
}

static void sign(lv_layer_t *l, const char *text)
{
    ui_rect(l, W * T / 2 - 190, 200, 380, 80, C_AMBER);
    ui_text(l, &font_mid, W * T / 2, 226, LV_TEXT_ALIGN_CENTER, C_BACK, text);
}

static void draw_menu(lv_layer_t *l)
{
    char s[32];
    ui_text(l, &font_big, SCREEN_W / 2, 60, LV_TEXT_ALIGN_CENTER, C_AMBER, "Танчики");
    for(int i = 1; i < 4; i++) {
        ui_text(l, &font_mid, 330, 130 + i * 44, LV_TEXT_ALIGN_LEFT, choice == i ? C_TEXT : C_DIM, i == 1 ? "1 гравець" : i == 2 ? "2 гравці" : "Мережею");
        if(choice == i) tank_shape(l, 280, 128 + i * 44, RIGHT, 0, 0, 0, i == 1 ? 0xFFB13B : 0x7FE3C4, i == 1 ? 0x8A5A14 : 0x2C7A66);
    }
    snprintf(s, sizeof s, "Рівень %d", stage + 1);
    ui_text(l, &font_mid, 330, 306, LV_TEXT_ALIGN_LEFT, C_TEXT, s);
    ui_text(l, &font_ui, 520, 310, LV_TEXT_ALIGN_LEFT, C_DIM, "Стрілки вбік змінюють");
    ui_text(l, &font_ui, SCREEN_W / 2, 354, LV_TEXT_ALIGN_CENTER, C_AMBER, choice == 3 ? "Стрілки, вогонь — пробіл або правий Shift" : "Гравець I: стрілки, вогонь — пробіл або правий Shift");
    if(choice < 3) ui_text(l, &font_ui, SCREEN_W / 2, 382, LV_TEXT_ALIGN_CENTER, C_MINT, "Гравець II: W A S D, вогонь — F");
    if(duel_error) ui_text(l, &font_ui, SCREEN_W / 2, 400, LV_TEXT_ALIGN_CENTER, C_TEXT, duel_error);
    int x = ui_hint(l, 250, 430, C_AMBER, "Enter: почати й пауза", LV_KEY_ENTER);
    ui_hint(l, x, 430, C_DIM, "Esc: до ігор", LV_KEY_ESC);
}

static void draw_search(lv_layer_t *l)
{
    ui_text(l, &font_big, SCREEN_W / 2, 90, LV_TEXT_ALIGN_CENTER, C_AMBER, "Шукаю другого гравця");
    ui_text(l, &font_ui, SCREEN_W / 2, 210, LV_TEXT_ALIGN_CENTER, C_TEXT, "Відкрий «Танчики» на другому пристрої та вибери «Мережею».");
    ui_text(l, &font_ui, SCREEN_W / 2, 242, LV_TEXT_ALIGN_CENTER, C_DIM, "Обидва пристрої мають бути в одній мережі Wi-Fi.");
    int x = ui_hint(l, 270, 430, C_AMBER, "Enter: скасувати", LV_KEY_ENTER);
    ui_hint(l, x, 430, C_DIM, "Esc: до ігор", LV_KEY_ESC);
}

static void draw_tally(lv_layer_t *l)
{
    char s[64];
    snprintf(s, sizeof s, ended ? "Гру закінчено. Рівень %d" : "Рівень %d пройдено", stage + 1);
    ui_text(l, &font_mid, SCREEN_W / 2, 30, LV_TEXT_ALIGN_CENTER, C_AMBER, s);
    for(int p = 0; p < players; p++) {
        int mid = players == 1 ? SCREEN_W / 2 : 220 + p * 360, all = 0;
        snprintf(s, sizeof s, "Гравець %s: %d", p ? "II" : "I", score[p]);
        ui_text(l, &font_mid, mid, 84, LV_TEXT_ALIGN_CENTER, p ? C_MINT : C_AMBER, s);
        for(int k = 0; k < KINDS; k++) {
            int y = 140 + k * 50;
            tank_shape(l, mid - 16, y, UP, k, 0, 0, 0xB9B9AE, 0x5A5A54);
            snprintf(s, sizeof s, "%d", kills[p][k]);
            ui_text(l, &font_mid, mid - 40, y + 2, LV_TEXT_ALIGN_RIGHT, C_TEXT, s);
            snprintf(s, sizeof s, "%d", kills[p][k] * 100 * (k + 1));
            ui_text(l, &font_mid, mid + 40, y + 2, LV_TEXT_ALIGN_LEFT, C_DIM, s);
            all += kills[p][k];
        }
        snprintf(s, sizeof s, "Разом: %d", all);
        ui_text(l, &font_mid, mid, 350, LV_TEXT_ALIGN_CENTER, C_TEXT, s);
    }
    int x = ui_hint(l, 270, 430, C_AMBER, ended ? "Enter: ще раз" : "Enter: далі", LV_KEY_ENTER);
    ui_hint(l, x, 430, C_DIM, "Esc: до ігор", LV_KEY_ESC);
}

static void draw(lv_layer_t *l)
{
    char s[32];
    if(phase == MENU) draw_menu(l);
    if(phase == SEARCH) draw_search(l);
    if(phase == TALLY) draw_tally(l);
    if(phase == INTRO) {
        snprintf(s, sizeof s, "Рівень %d", stage + 1);
        ui_text(l, &font_big, SCREEN_W / 2, 205, LV_TEXT_ALIGN_CENTER, C_AMBER, s);
        if(duel_state) ui_text(l, &font_mid, SCREEN_W / 2, 280, LV_TEXT_ALIGN_CENTER, duel_me ? C_MINT : C_AMBER, duel_me ? "Твій танк м’ятний" : "Твій танк жовтий");
    }
    if(phase != PLAY || !ground) return;
    image(l, ground, LV_COLOR_FORMAT_RGB565, 2, 0, 0, W * T, H * T);
    for(int i = 0; i < TANKS; i++)
        if(tanks[i].armor) draw_tank(l, &tanks[i]);
    for(int i = 0; i < 2 * TANKS; i++)
        if(shots[i / 2][i % 2].on) ui_rect(l, shots[i / 2][i % 2].x - 3, shots[i / 2][i % 2].y - 3, 6, 6, C_TEXT);
    for(int y = 0; y < H; y++)
        for(int x = 0; x < W; x++)      /* tanks hide in a forest */
            if(cells[4 * y][4 * x] == BUSH) image(l, leaves, LV_COLOR_FORMAT_ARGB8888, 4, x * T, y * T, T, T);
    for(int i = 0; i < 12; i++)
        if(booms[i].age) draw_boom(l, i);
    if(gift_time && (gift_time > S(5) || gift_time / 6 % 2)) draw_gift(l, gift, gift_x, gift_y);
    draw_panel(l);
    if(over) sign(l, "Гру закінчено");
    else if(late) sign(l, "Чекаю на другого гравця");
    else if(paused) sign(l, "Пауза");
}

const game_t game_tanks = {"tanks", "Танчики", "", start, tick, key, draw, click, stop, true};
