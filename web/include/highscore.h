/* highscore.h — the HighScore screen (src: HighScoreScreen @ FUN_0040e830).
 *
 * enterScore: score to offer for insertion (0 = browse only, the menu call
 *             passes 0; the campaign end passes the player's score).
 * page:       initial high-score page (0..7). The menu passes DAT_005b21d0
 *             (0 at boot).
 */
#ifndef AIRX_HIGHSCORE_H
#define AIRX_HIGHSCORE_H
#include "game_types.h"

void HighScoreScreen(u32 enterScore, int page);

/* src: IntToStr @ 0x40e5f0-ish helper (all_functions.c 5424) — unsigned
 * decimal render, returns the length, NUL-terminated. */
int IntToStr(u32 v, char *out);

#endif
