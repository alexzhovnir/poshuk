#include "games.h"
#include "cart.h"
#include "doom.h"
#include "board.h"
#include "store.h"
#include "sys.h"
#include "ui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#define COUNT 5
#define CARTS 200
#define FILE_NAME "games.txt"

static const game_t *const games[COUNT] = {&game_snake, &game_blocks, &game_2048, &game_mines, &game_tanks};
static int best[COUNT];
static ui_list_t list;
static file_t *carts;                   /* games of the NES and Doom, after the built-in ones. The size of a .wad is the way to play it, see doom.h */
static const char *error;
static const game_t *game;              /* NULL = the list is shown */
lv_obj_t *game_view;
static lv_timer_t *timer;
int game_score;
const char *game_over;

static void load(void)
{
    char s[256];
    if(!board_card() || note_load(board_card(), FILE_NAME, s, sizeof s) != NOTE_OK) return;
    for(char *p = strtok(s, "\n"); p; p = strtok(NULL, "\n"))
        for(int i = 0; i < COUNT; i++) {
            size_t n = strlen(games[i]->id);
            if(!strncmp(p, games[i]->id, n) && p[n] == '=') best[i] = atoi(p + n + 1);
        }
}

static void record(void)
{
    if(game_score <= best[list.sel]) return;
    best[list.sel] = game_score;
    char s[256] = "", file[128] = FILE_NAME;
    for(int i = 0; i < COUNT; i++) snprintf(s + strlen(s), sizeof s - strlen(s), "%s=%d\n", games[i]->id, best[i]);
    if(board_card()) note_save(board_card(), file, s);
}

static void tick(lv_timer_t *t)
{
    if(!game || !game->tick || game_over) return;
    lv_timer_set_period(t, game->tick());
    if(game_over) record();
    if(!game->full) lv_obj_invalidate(game_view);
}

static const char *dir(const char *name)
{
    static char path[512];
    snprintf(path, sizeof path, "%s/%s", board_card(), name);
    return path;
}

static bool is(const char *file, const char *ext)
{
    size_t n = strlen(file);
    return n > 4 && !strcasecmp(file + n - 4, ext);
}

static void find(const char *folder, const char *ext)
{
    int have = list.count - COUNT, n = carts ? LV_MIN(file_list(dir(folder), carts + have, CARTS - have), CARTS - have) : 0;
    for(int i = have; i < have + n; i++)
        if(!carts[i].dir && is(carts[i].name, ext)) carts[list.count++ - COUNT] = carts[i];
}

static void network(void)               /* every Doom takes three lines */
{
    int n = list.count - COUNT;
    if(n * 3 > CARTS) return;
    for(int i = n * 3 - 1; i >= 0; i--) {
        carts[i] = carts[i / 3];
        carts[i].size = i % 3;
    }
    list.count = COUNT + n * 3;
}

static void start(void)
{
    if(list.sel >= COUNT) {
        const file_t *f = &carts[list.sel - COUNT];
        const char *name = f->name;
        error = is(name, ".wad") ? doom_load(dir("doom"), name, f->size) : cart_load(dir("nes"), name);
        return;
    }
    game = games[list.sel];
    game_score = 0;
    game_over = NULL;
    sys_full(game->full);
    game->start();
    lv_timer_set_period(timer, 400);
    lv_timer_reset(timer);
}

static void leave(void)
{
    record();
    if(game->stop) game->stop();
    game = NULL;
    sys_full(false);
}

static void draw(lv_event_t *e)
{
    lv_layer_t *l = lv_event_get_layer(e);
    char s[128];
    int x = 16, y;
    if(!game) {
        for(int i = 0; i < COUNT; i++) {
            *s = 0;
            if(best[i]) snprintf(s, sizeof s, "рекорд %d", best[i]);
            ui_list_row(l, &list, i, C_TEXT, games[i]->name, s);
        }
        for(int i = COUNT; i < list.count; i++) {
            static const char *const how[] = {"", ": вдвоём по сети", ": дуэль по сети"};
            const file_t *f = &carts[i - COUNT];
            bool wad = is(f->name, ".wad");
            snprintf(s, sizeof s, "%.*s%s", (int)LV_MIN(strlen(f->name) - 4, sizeof s - 40), f->name, wad ? how[f->size] : "");
            ui_list_row(l, &list, i, C_TEXT, s, wad ? "" : "NES");
        }
        y = ui_foot(l, error ? C_AMBER : C_DIM, error ? error : "Игры с карты: папки nes и doom");
        x = ui_hint(l, x, y, C_DIM, "Enter: играть", LV_KEY_ENTER);
        ui_hint(l, x, y, C_DIM, "Esc: в меню", LV_KEY_ESC);
        return;
    }
    game->draw(l);
    if(game->full) return;
    snprintf(s, sizeof s, "Очки: %d", game_score);
    y = ui_foot(l, C_TEXT, s);
    if(game_over) {
        x = ui_hint(l, x, y, C_AMBER, game_over, 0);
        x = ui_hint(l, x, y, C_AMBER, "Enter: ещё раз", LV_KEY_ENTER);
    } else x = ui_hint(l, x, y, C_DIM, game->hint, 0);
    ui_hint(l, x, y, C_DIM, "Esc: к играм", LV_KEY_ESC);
}

static void key(lv_event_t *e)
{
    uint32_t k = lv_event_get_key(e);
    if(!game || !game->full) lv_obj_invalidate(game_view);
    error = NULL;
    if(!game) {
        if(!ui_list_key(&list, k) && k == LV_KEY_ENTER) start();
    } else if(k == LV_KEY_ESC) {
        leave();
        lv_event_stop_processing(e);
    } else if(game_over) {
        if(k == LV_KEY_ENTER) start();
    } else {
        game->key(k);
        if(game_over) record();
    }
}

static void click(int x, int y)
{
    lv_obj_invalidate(game_view);
    if(game) {
        if(!game_over && game->click) game->click(x, y);
        if(game_over) record();
        return;
    }
    int k = ui_list_at(&list, y);
    if(k < 0) return;
    list.sel = k;
    start();
}

void games_open(lv_obj_t *body)
{
    srand(time(NULL));
    load();
    game = NULL;
    error = NULL;
    list.count = COUNT;
    carts = board_card() ? malloc(CARTS * sizeof *carts) : NULL;
    find("doom", ".wad");
    network();
    find("nes", ".nes");
    ui_list_fix(&list);
    game_view = sys_canvas(body, draw, key, click);
    timer = lv_timer_create(tick, 400, NULL);
}

void games_close(void)
{
    if(game) leave();
    lv_timer_delete(timer);
    free(carts);
}
