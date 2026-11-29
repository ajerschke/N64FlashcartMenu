/**
 * @file playtime.c
 * @brief Play time statistics per game.
 *
 * When a game is started the menu stores the game and the RTC time. On the
 * next menu start (in-game reset or power cycle) the difference is credited
 * to the game. Sessions longer than PLAYTIME_MAX_SESSION are discarded since
 * the console was most likely switched off in-game and started much later.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "ini_parser.h"
#include "i18n.h"
#include "playtime.h"

#define PLAYTIME_MAX_SESSION    (6 * 60 * 60)
#define PLAYTIME_MIN_TIME       (946684800)     // 2000-01-01, RTC not set below this

static char *playtime_path = NULL;
static bool returned_from_game = false;

// One-entry cache so the details screen can ask every frame without SD access.
static char cache_key[16] = "";
static int cache_seconds = 0;
static int cache_plays = 0;

static void game_key (const char *rom_path, char *key, size_t len) {
    // Key by file name (FNV-1a) so moving a game to another folder keeps its stats.
    const char *name = strrchr(rom_path, '/');
    name = name ? name + 1 : rom_path;
    uint32_t h = 2166136261u;
    for (const char *c = name; *c; c++) {
        h ^= (uint8_t) *c;
        h *= 16777619u;
    }
    snprintf(key, len, "%08lx", (unsigned long) h);
}

void playtime_init (const char *path, time_t now) {
    free(playtime_path);
    playtime_path = strdup(path);
    ini_t *ini = ini_try_load(playtime_path);
    if (!ini) {
        return;
    }
    const char *game = ini_get_string(ini, "session", "game", "");
    int start = ini_get_int(ini, "session", "start", 0);
    if (game[0]) {
        returned_from_game = true;
        long elapsed = (long) now - (long) start;
        if (start >= PLAYTIME_MIN_TIME && now >= PLAYTIME_MIN_TIME && elapsed > 0 && elapsed <= PLAYTIME_MAX_SESSION) {
            char key[16];
            snprintf(key, sizeof(key), "%s", game);
            ini_set_int(ini, "time", key, ini_get_int(ini, "time", key, 0) + (int) elapsed);
        }
        ini_set_string(ini, "session", "game", "");
        ini_set_int(ini, "session", "start", 0);
        ini_save(ini, playtime_path);
    }
    ini_free(ini);
}

void playtime_session_start (const char *rom_path, time_t now) {
    if (!playtime_path || !rom_path || !rom_path[0]) {
        return;
    }
    ini_t *ini = ini_try_load(playtime_path);
    if (!ini) {
        return;
    }
    char key[16];
    game_key(rom_path, key, sizeof(key));
    cache_key[0] = '\0';
    ini_set_int(ini, "plays", key, ini_get_int(ini, "plays", key, 0) + 1);
    ini_set_string(ini, "session", "game", key);
    ini_set_int(ini, "session", "start", (int) now);
    ini_save(ini, playtime_path);
    ini_free(ini);
}

bool playtime_get (const char *rom_path, int *seconds, int *plays) {
    *seconds = 0;
    *plays = 0;
    if (!playtime_path || !rom_path) {
        return false;
    }
    char key[16];
    game_key(rom_path, key, sizeof(key));
    if (strcmp(key, cache_key) != 0) {
        ini_t *ini = ini_try_load(playtime_path);
        if (!ini) {
            return false;
        }
        snprintf(cache_key, sizeof(cache_key), "%s", key);
        cache_seconds = ini_get_int(ini, "time", key, 0);
        cache_plays = ini_get_int(ini, "plays", key, 0);
        ini_free(ini);
    }
    *seconds = cache_seconds;
    *plays = cache_plays;
    return *plays > 0;
}

void playtime_format (int seconds, char *out, int out_len) {
    int minutes = seconds / 60;
    if (minutes < 1) {
        snprintf(out, out_len, "%s", tr("< 1 min"));
    } else if (minutes < 60) {
        snprintf(out, out_len, tr("%d min"), minutes);
    } else {
        snprintf(out, out_len, "%d:%02d h", minutes / 60, minutes % 60);
    }
}

bool playtime_returned_from_game (void) {
    return returned_from_game;
}
