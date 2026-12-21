/* menu.h — C.4: the main menu wheel. */
#ifndef AIRX_MENU_H
#define AIRX_MENU_H

/* src: FUN_00411df0 — post-boot screen: 5-item menu wheel.
 *  0 Igraj igru  -> FUN_00422af0        (campaign)      [campaign.c]
 *  1 Opcije      -> Scene_MainMenu      (FUN_00412440)  [options.c]
 *  2 Rezultati   -> HighScoreScreen     (FUN_0040e830)  [highscore.c]
 *  3 Informacije -> FUN_0040fe00        (rules+objects) [info.c]
 *  4 Izlaz       -> return (shut down)                              */
void MenuWheel_Run(void);

#endif
