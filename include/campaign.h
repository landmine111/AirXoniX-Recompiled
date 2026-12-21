/* campaign.h — C.6 campaign driver + pack/load/save screens.
 * src: FUN_00422af0 (driver), FUN_00410420 (select), FUN_00410d90 (load),
 *      FUN_00410940 (save). The level field/state lives in game.c. */
#ifndef AIRX_CAMPAIGN_H
#define AIRX_CAMPAIGN_H
#include "game_types.h"

void Campaign_Start(void);                                /* FUN_00422af0 */
int  SelectGameScreen(void);                              /* FUN_00410420 */
int  LoadGameScreen(void);                                /* FUN_00410d90 */
void SaveGameScreen(u32 p1, u32 p2, u32 p3, u32 p4, u32 p5); /* FUN_00410940 */

#endif
