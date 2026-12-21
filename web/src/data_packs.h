/* data_packs.h — the three RT_BIN pack loader ports. */
#ifndef AIRX_DATA_PACKS_H
#define AIRX_DATA_PACKS_H
#include "game_types.h"

/* src: FUN_004099d0 Init_SpriteTable — BMPPACK walk, max 128 records */
i32 Init_SpriteTable(const u8 *pack, u32 len);

/* src: FUN_004098b0 Init_SfxTable — WAVEPACK {name4,size} table;
 * offsets are cumulative into the SFX bank (music/29.mus) */
i32 Init_SfxTable(const u8 *tab, u32 tabLen, const u8 *bank, u32 bankLen);

/* src: FUN_00420f10 Init_DifficultyTable — flat copy of 0x729 dwords */
void Init_DifficultyTable(const u8 *sin, u32 len);

#endif
