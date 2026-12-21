/* gameinf.h — persistent game settings (src: FUN_00420e40 defaults /
 * FUN_00420ec0 save / FUN_00420ee0 load). The original keeps a 0x11c-byte
 * blob at DAT_005b21c0 and mirrors it to "gameinf.bin":
 *
 *   +0x00 float music volume   0..1000  (DAT_005b21c0, default 800)
 *   +0x04 float sfx volume     0..1000  (DAT_005b21c4, default 1000)
 *   +0x08 float third slider   0..1000  (DAT_005b21c8, default 800)
 *   +0x0C i32   selected game pack      (DAT_005b21cc, default 0)
 *   +0x10 i32   high-score start page   (DAT_005b21d0)
 *   +0x14 u32   key up    'A' (DAT_005b21d4)
 *   +0x18 u32   key down  'Z' (DAT_005b21d8)
 *   +0x1C u32   key left  'X' (DAT_005b21dc)
 *   +0x20 u32   key right 'C' (DAT_005b21e0)
 *   +0x24 u32   options toggle  (DAT_005b21e4, default 1)
 *   +0x28 10 x 6 dwords save slots (DAT_005b21e8 .. DAT_005b22d8)
 *   +0x118 dword last save slot (DAT_005b22d8, default 0)
 *
 * src: FUN_00420e40 zeroes all ten slot records and the last-slot index; the
 * save routine (FUN_00420ec0) rewrites the whole 0x11c blob, so the slots must
 * travel with every settings save.
 */
#ifndef AIRX_GAMEINF_H
#define AIRX_GAMEINF_H
#include "game_types.h"

extern float g_musicVol;    /* DAT_005b21c0 */
extern float g_sfxVol;      /* DAT_005b21c4 */
extern float g_optValue;    /* DAT_005b21c8 */
extern i32   g_packSel;     /* DAT_005b21cc */
extern i32   g_hsPageCfg;   /* DAT_005b21d0 */
extern u32   g_optToggle;   /* DAT_005b21e4 */
extern u32   g_lastSaveSlot;/* DAT_005b22d8 */

/* one save record (src: DAT_005b21e8 + i*0x18, six dwords) */
typedef struct GameInfSlot {
    u32 used;    /* DAT_005b21e8 + i*0x18  (FUN_00410940 writes 1) */
    u32 pack;    /* DAT_005b21ec  game pack index */
    u32 level;   /* DAT_005b21f0  level number (1-based) */
    u32 v2;      /* DAT_005b21f4  saved score   (DAT_005b22e4) */
    u32 v3;      /* DAT_005b21f8  saved lives   (DAT_005b0498) */
    u32 v4;      /* DAT_005b21fc  saved DAT_005b04a8 */
} GameInfSlot;

#define GAMEINF_SLOTS 10

void GameInf_Defaults(void);   /* src: FUN_00420e40 */
i32  GameInf_Load(void);       /* src: FUN_00420ee0 (0 = file read) */
void GameInf_Save(void);       /* src: FUN_00420ec0 */
GameInfSlot *GameInf_Slot(int i);   /* i 0..9 -> DAT_005b21e8 + i*0x18 */

#endif
