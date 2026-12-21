/* game.h — campaign field state plus the full game loop and renderer
 * (src: FUN_00417060 game init / FUN_00417130 level loader / FUN_00417ae0
 * game loop and callees).  Covers the 64x64 field, per-level parameters,
 * score/time bases, entities, effects, HUD, intro prelude, cinematics and the
 * exact projected world renderer. */
#ifndef AIRX_GAME_H
#define AIRX_GAME_H
#include "game_types.h"

#define GAME_GRID_W 64
#define GAME_GRID_H 64

/* field cells (src: DAT_0057f33c): 0 = wall/blocked, 0x20 = empty */
extern u8  g_cell[GAME_GRID_W * GAME_GRID_H];
extern u8  g_lvlParam[7];      /* src: the 7 leading level-record bytes */
extern float g_diffScale;      /* DAT_00578338 */
extern int  g_levelCount;      /* DAT_0057833c */
extern int  g_levelNo;         /* DAT_00578368 (1-based) */
extern int  g_lives;           /* DAT_00578360 */
extern int  g_score;           /* DAT_00578370 */
extern u32  g_cellEmpty;       /* DAT_00578354 (count of nonzero cells) */
extern u32  g_targetScore;     /* DAT_00578350 */
extern u32  g_timeLimit;       /* DAT_00578364 (DAT_00578348 << 10) */
extern float g_lev40;          /* _DAT_00578340 (score/time bonus base) */

/* Pause save/load + resume state shared with campaign.c
 * (src: DAT_005b22e0/22dc/04a8/04e4/22e4/048c/0498). */
extern int g_campaignPack;
extern int g_pauseResumeMode;
extern int g_resumeQuota;
extern int g_resumeRequest;
extern int g_resumeScore;
extern int g_resumeLevel;
extern int g_resumeLives;

void Game_Init(float diffScale, int levelCount);   /* src: FUN_00417060 */
int  Game_PickTheme(void);                         /* src: FUN_00420dc0 */
void Game_LoadLevel(const u8 *rec);                /* src: FUN_00417130 */
int  Game_Run(void);                               /* src: FUN_00417ae0 */

/* src: FUN_00408ef0 — decimal formatter, returns length (hlp IntToStr) */
int Airx_IntToStr(int v, char *out);

#endif
