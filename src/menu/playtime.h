/**
 * @file playtime.h
 * @brief Play time statistics per game.
 */
#ifndef PLAYTIME_H__
#define PLAYTIME_H__

#include <stdbool.h>
#include <time.h>

/** Set the statistics file and credit the session of the game played last. */
void playtime_init (const char *path, time_t now);
/** Remember that the game at rom_path is being started now. */
void playtime_session_start (const char *rom_path, time_t now);
/** Total seconds played and number of starts for the game at rom_path. */
bool playtime_get (const char *rom_path, int *seconds, int *plays);
/** Format a duration as "3 h 12 min" / "12 min" / "< 1 min". */
void playtime_format (int seconds, char *out, int out_len);

/** True if the menu was started after a game (in-game reset or power cycle in-game). */
bool playtime_returned_from_game (void);

#endif
