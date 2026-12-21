/* atlas.h — the game's D3DX CPU-side texture slots.
 *
 * src: five texture objects whose sizes come from the exe-data table at
 * DAT_0043C040: three 64x64 (slot 0/1 terrain pair, slot 2 spare) and two
 * 256x256 (slot 3 = UI atlas, slot 4 = FONT). The original fills the slots by
 * copying sprite rows into the locked texture surface (lock vtable+100 /
 * unlock +0x80); here the slots are plain u16 RGB565 buffers.
 */
#ifndef AIRX_ATLAS_H
#define AIRX_ATLAS_H
#include "game_types.h"

#define ATLAS_SLOTS 5

/* Copy the sprite `name` (4-byte dword, src: FUN_00409a50 SpriteFind value
 * compare) into texture slot `slot` at pixel (x, y). src: FUN_004055c0
 * single record; missing sprite -> skip (the original does the same). */
void Atlas_BindRecord(u32 name, int slot, int x, int y);

/* Walk 4-dword records {name, slot, x, y}, 0-terminated. src: FUN_004055c0. */
void Atlas_BindList(const u32 *recs);

/* Record streams exactly as decoded from the two binders. */
const u32 *Menu_Atlas_List(void);    /* src: FUN_004219d0 (wheel/main-menu)  */
const u32 *Screen_Atlas_List(void);  /* src: FUN_00421ea0 (sub-screen entry) */
const u32 *Options_Atlas_List(void); /* src: FUN_00421bf0 (Opcije screen)    */

const u16 *Atlas_Get(int slot, u32 *w, u32 *h);

/* Monotonic counter that changes whenever any slot pixel is written. */
u32 Atlas_Version(void);

/* Bind one of the 12 in-game texture themes (src: FUN_00420dc0 / the table at
 * DAT_0043e528).  Slot 0 = terrain/border, slot 1 = sky/backdrop, slot 2 =
 * overlay/water.  Out-of-range indexes fall back to theme 6. */
void Atlas_BindGameTheme(int idx);
/* Bind an explicit {sky, terrain, overlay} texture set.  Used for the Lako
 * level-1 reference theme that the static 12-row table cannot express. */
void Atlas_BindGameThemeAssets(u32 sky, u32 terrain, u32 overlay);
/* writes a white radial glow/soft disc (black surround) for 3D billboards */
void Atlas_MakeGlow(int slot, int x, int y, int size);

#endif
