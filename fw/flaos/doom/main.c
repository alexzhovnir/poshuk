/* Doom as a process of its own. flaOS starts it, shows the pictures, plays the sound and sends the keys. */
#include "link.h"
#include "../src/duel.h"
#include <pthread.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include "doomstat.h"
#include "d_main.h"
#include "g_game.h"
#include "i_sound.h"
#include "i_system.h"
#include "i_video.h"
#include "m_argv.h"
#include "m_menu.h"
#include "m_misc.h"
#include "mus2mid.h"
#include "oplplayer.h"
#include "r_fps.h"
#include "s_sound.h"
#include "st_stuff.h"
#include "v_video.h"
#include "w_wad.h"
#include "z_zone.h"

#define RATE     24000
#define CHANNELS 8
#define PART     256

int snd_card = 1, mus_card = 1, snd_samplerate = RATE;

static doom_link_t *io;
static const char *dir;
static uint8_t screen[DOOM_W * DOOM_H];
static uint16_t colors[256];

int doom_log(const char *format, va_list args)
{
    return vsnprintf(io->message, sizeof io->message, format, args);
}

int doom_two;
static char wad[640];

void I_SafeExit(int code)
{
    duel_close();
    if(!code) M_SaveDefaults();
    _exit(code);
}

/* ---------- for client.c ---------- */

static void alive(void) { if(io->quit || getppid() == 1) I_SafeExit(0); }

void doom_wait(int why)
{
    io->wait = why;
    alive();
}

void doom_end(const char *why)
{
    snprintf(io->message, sizeof io->message, "%s", why);
    M_SaveDefaults();
    I_SafeExit(2);
}

uint32_t doom_wad(void)                 /* a number that is the same for the same game */
{
    static uint8_t part[65536];
    uint32_t h = 2166136261u;
    FILE *f = fopen(wad, "rb");
    for(size_t n; f && (n = fread(part, 1, sizeof part, f)); ) for(size_t i = 0; i < n; i++) h = (h ^ part[i]) * 16777619u;
    if(f) fclose(f);
    return h;
}

/* ---------- picture ---------- */

void I_StartFrame(void) {}
void I_UpdateNoBlit(void) {}
void I_EndDisplay(void) {}
bool I_StartDisplay(void) { return true; }

void I_FinishUpdate(void)
{
    static int next;                    /* 60 pictures a second are enough */
    int now = I_GetTimeMS();
    if(next > now) usleep((next - now) * 1000);
    next = (next > now ? next : now) + 16;
    uint32_t n = io->frame + 1;
    uint16_t *to = io->picture[n & 1];
    for(int i = 0; i < DOOM_W * DOOM_H; i++) to[i] = colors[screen[i]];
    io->frame = n;
}

void I_SetPalette(int palette)
{
    uint16_t *p = V_BuildPalette(palette, 16);
    memcpy(colors, p, sizeof colors);
    Z_Free(p);
}

void I_InitGraphics(void)
{
    for(int i = 0; i < 3; i++) {
        screens[i].width = screens[i].byte_pitch = SCREENWIDTH;
        screens[i].height = SCREENHEIGHT;
    }
    screens[0].data = screen;
    screens[0].not_on_heap = true;
    screens[4].width = screens[4].byte_pitch = SCREENWIDTH;
    screens[4].height = ST_SCALED_HEIGHT + 1;
}

/* ---------- time and keys ---------- */

int I_GetTimeMS(void)
{
    static time_t start;
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    if(!start) start = t.tv_sec;
    return (t.tv_sec - start) * 1000 + t.tv_nsec / 1000000;
}

int I_GetTime(void) { return (int64_t)I_GetTimeMS() * TICRATE * realtic_clock_rate / 100000; }
void I_uSleep(unsigned long us) { usleep(us); }
const char *I_DoomExeDir(void) { return dir; }

bool doom_asks(void);

static void post(int key, bool up)
{
    event_t e = {.type = up ? ev_keyup : ev_keydown, .data1 = key};
    D_PostEvent(&e);
}

static int turn, climb;                 /* what the mouse did */

void doom_ticcmd(ticcmd_t *cmd)
{
    G_BuildTiccmd(cmd);
    if(!menuactive) cmd->angleturn -= turn * 24;    /* 0.13 degrees for a point */
    turn = 0;
}

static void mouse(int k, bool up)
{
    if(k & 0x4000) {
        int by = ((k & 0xFFF) ^ 0x800) - 0x800;
        if((k & 0x6000) == MOUSE_X) turn += by;
        else if(menuactive) climb += by;            /* chooses a line of the menu */
        for(; menuactive && abs(climb) >= 40; climb -= climb > 0 ? 40 : -40) {
            post(climb > 0 ? KEYD_DOWNARROW : KEYD_UPARROW, false);
            post(climb > 0 ? KEYD_DOWNARROW : KEYD_UPARROW, true);
        }
        return;
    }
    int play = k == MOUSE_LEFT ? key_fire : key_use, menu = k == MOUSE_LEFT ? KEYD_ENTER : KEYD_ESCAPE;
    if(up) post(play, true), post(menu, true);
    else post(menuactive || doom_asks() ? menu : play, false);
}

void I_StartTic(void)
{
    /* letters that play too, but not in the menu: there they are letters */
    static const struct { int key; int *as; } more[] = {{'w', &key_up}, {'s', &key_down}, {'a', &key_strafeleft}, {'d', &key_straferight}, {'x', &key_fire}};
    alive();
    while(io->key_out != io->key_in) {
        int k = io->key[io->key_out++ % DOOM_KEYS];
        bool up = k & 0x8000;
        k &= 0x7FFF;
        if(k >= 0x1000) {
            mouse(k, up);
            continue;
        }
        if(doom_two && k == key_chat && !menuactive) continue;      /* it would take the letters */
        if(doom_asks() && (k == 'y' || k == 'n')) k = k == 'y' ? KEYD_ENTER : KEYD_ESCAPE; /* it says "press y" but waits for Enter */
        post(k, up);
        for(size_t i = 0; i < sizeof more / sizeof *more; i++)
            if(more[i].key == k && (up || !menuactive)) post(*more[i].as, up);
    }
}

void I_Init(void)
{
    snd_channels = CHANNELS;
    snd_samplerate = RATE;
    movement_smooth = true;             /* pictures between the 35 steps a second. Without it the engine waits at full speed. */
}

/* ---------- sound ---------- */

typedef struct { uint16_t kind, rate, length, zero; uint8_t samples[]; } sound_t;
static struct { const sound_t *s; uint32_t at; int volume, start; } channel[CHANNELS]; /* at: 16 bits after the point */
static const sound_t *sounds[NUMSFX];
static uint32_t lengths[NUMSFX];
static const music_player_t *music = &opl_synth_player;
static const void *song;                /* the engine keeps handles in an int, too small for a pointer */
static bool playing;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

static void render(int16_t *out)
{
    int16_t both[PART * 2] = {0};
    if(playing && snd_MusicVolume) music->render(both, PART);
    for(int i = 0; i < PART; i++) {
        int v = (both[2 * i] + both[2 * i + 1]) / 2;
        for(int c = 0; c < CHANNELS; c++) {
            const sound_t *s = channel[c].s;
            if(!s) continue;
            uint32_t pos = channel[c].at >> 16;
            if(pos >= s->length) channel[c].s = NULL;
            else v += (s->samples[pos] - 128) * channel[c].volume * snd_SfxVolume / 24;
            channel[c].at += ((uint32_t)s->rate << 16) / RATE;
        }
        out[i] = v > 32767 ? 32767 : v < -32768 ? -32768 : v;
    }
}

static void *player(void *arg)
{
    int64_t made = 0;
    int start = I_GetTimeMS();
    for(;; usleep(4000)) {
        int64_t want = (int64_t)(I_GetTimeMS() - start) * RATE / 1000;
        if(want - made > RATE / 5) made = want;     /* it was asleep */
        for(; made < want; made += PART) {
            int16_t part[PART];
            pthread_mutex_lock(&lock);
            render(part);
            pthread_mutex_unlock(&lock);
            if(io->sound_in - io->sound_out > DOOM_SOUND - PART) continue;
            for(int i = 0; i < PART; i++) io->sound[(io->sound_in + i) % DOOM_SOUND] = part[i];
            io->sound_in += PART;
        }
    }
    return NULL;
}

void I_InitSound(void)
{
    for(int i = 1; i < NUMSFX; i++)
        if(S_sfx[i].lumpnum > 0 && (lengths[i] = W_LumpLength(S_sfx[i].lumpnum)) > 8) {
            const sound_t *s = W_CacheLumpNum(S_sfx[i].lumpnum);
            if(s->length <= lengths[i] - 8) sounds[i] = s;
        }
    music->init(RATE);
    music->setvolume(snd_MusicVolume);
    pthread_t t;
    pthread_create(&t, NULL, player, NULL);
}

int I_StartSound(int id, int wanted, int volume, int side, int pitch, int priority)
{
    int c = 0;
    if(!sounds[id]) return -1;
    pthread_mutex_lock(&lock);
    for(int i = 0; i < CHANNELS; i++) {
        if(!channel[i].s) {
            c = i;
            break;
        }
        if(channel[i].start < channel[c].start) c = i;
    }
    channel[c].s = sounds[id];
    channel[c].at = 0;
    channel[c].volume = volume;
    channel[c].start = gametic;
    pthread_mutex_unlock(&lock);
    return c;
}

void I_StopSound(int c) { if(c >= 0 && c < CHANNELS) channel[c].s = NULL; }
bool I_SoundIsPlaying(int c) { return c >= 0 && c < CHANNELS && channel[c].s; }
void I_UpdateSoundParams(int c, int volume, int side, int pitch) { if(c >= 0 && c < CHANNELS) channel[c].volume = volume; }

bool I_AnySoundStillPlaying(void)
{
    for(int i = 0; i < CHANNELS; i++) if(channel[i].s) return true;
    return false;
}

#define LOCKED(what) pthread_mutex_lock(&lock); what; pthread_mutex_unlock(&lock)
void I_ShutdownSound(void) { LOCKED(playing = false; music->shutdown()); }
void I_PlaySong(int h, int again) { LOCKED(if(song) music->play(song, again); playing = song); }
void I_PauseSong(int h) { LOCKED(music->pause(); playing = false); }
void I_ResumeSong(int h) { LOCKED(music->resume(); playing = song); }
void I_StopSong(int h) { LOCKED(music->stop(); playing = false); }
void I_UnRegisterSong(int h) { LOCKED(if(song) music->unregistersong(song); song = NULL; playing = false); }
void I_SetMusicVolume(int v) { LOCKED(music->setvolume(v)); }

int I_RegisterSong(const void *data, size_t len)
{
    uint8_t *mid = NULL;
    size_t n;
    LOCKED(song = mus2mid(data, len, &mid, &n, 64) ? music->registersong(data, len) : music->registersong(mid, n));
    free(mid);
    return 1;
}

/* doom FOLDER GAME.wad [1 or 2, see doom_two], the shared memory is file 3 */
int main(int argc, char **argv)
{
    static const char *args[] = {"doom", "-save", NULL, "-iwad", NULL, NULL};
    if(argc < 3) return 1;
    io = mmap(NULL, sizeof *io, PROT_READ | PROT_WRITE, MAP_SHARED, 3, 0);
    if(io == MAP_FAILED) return 1;
    args[2] = dir = argv[1];
    args[4] = argv[2];
    snprintf(wad, sizeof wad, "%s/%s", argv[1], argv[2]);
    if(argc > 3) doom_two = atoi(argv[3]);
    myargv = args;
    myargc = 5;
    SCREENWIDTH = DOOM_W;
    SCREENHEIGHT = DOOM_H;
    Z_Init();
    D_DoomMain();
    return 0;
}
