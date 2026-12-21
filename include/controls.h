/* controls.h — the Kontrol key-rebinding screen (C.5 step 2). */
#ifndef AIRX_CONTROLS_H
#define AIRX_CONTROLS_H
#include "game_types.h"

/* src: FUN_0040fe70 @ 0x40fe70 (1452 B) — called from Scene_MainMenu
 * FUN_00412440's row-4 path ("Kontrol"); returns when the slide-out
 * finishes, then the caller re-binds the options atlas and slides back in. */
void ControlsScreen(void);

#endif
