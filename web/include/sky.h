/* sky.h — the real scrolling 3D background (C.5 step 3).
 *
 * src: FUN_004111a0 (per-frame state + two textured quads, 366 B) baked by
 *      FUN_00412f00 (once at app init).  Shared by the wheel (FUN_00411df0)
 *      and the options scene (Scene_MainMenu) at all_functions.c 12150/12454.
 *
 * The ornament pass FUN_00411310 is implemented in menu_wheel.c (`MenuProps_Draw`);
 * it runs in the wheel and options scenes after the sky pass.
 */
#ifndef AIRX_SKY_H
#define AIRX_SKY_H
#include "game_types.h"

/* src: DAT_0043dc58 / DAT_0043dc5c / DAT_0043dc60 (.data defaults verified
 * at file offset 0x3DC58: -0.5f, +0.0004f, 0x04000004).  The scenes read
 * these directly (wheel camera y/z + roll; exit confirm flips dc5c). */
extern float Sky_Dc58;
extern float Sky_Dc5c;
extern int   Sky_Dc60;

void Sky_Init(void);          /* src: FUN_00412f00 quad bake */
void Sky_Draw(float dtMs);    /* src: FUN_004111a0 */

#endif
