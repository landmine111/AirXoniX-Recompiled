/* gameinf.c — gameinf.bin persistence (src: FUN_00420e40 / FUN_00420ec0 /
 * FUN_00420ee0). The blob mirrors DAT_005b21c0 exactly; the remappable keys
 * are the same input.c globals the rest of the port uses. The ten save-slot
 * records are live data too: FUN_00420ec0 rewrites the whole blob, so Pack()
 * must carry them instead of clearing the tail. */
#include <string.h>
#include "gameinf.h"
#include "input.h"
#include "resfile.h"

float g_musicVol  = 800.0f;   /* DAT_005b21c0 */
float g_sfxVol    = 1000.0f;  /* DAT_005b21c4 */
float g_optValue  = 800.0f;   /* DAT_005b21c8 */
i32   g_packSel   = 0;        /* DAT_005b21cc */
i32   g_hsPageCfg = 0;        /* DAT_005b21d0 */
u32   g_optToggle = 1;        /* DAT_005b21e4 */
u32   g_lastSaveSlot = 0;     /* DAT_005b22d8 */

static GameInfSlot s_slots[GAMEINF_SLOTS];  /* DAT_005b21e8 .. +0x117 */
static u8 s_blob[0x11c];                    /* the original's DAT_005b21c0 blob */

/* the on-disk slot record must stay 6 dwords (stride 0x18 in gameinf.bin) */
typedef char SlotSizeCheck[(sizeof(GameInfSlot) == 0x18) ? 1 : -1];

GameInfSlot *GameInf_Slot(int i) {
    if (i < 0) i = 0;
    if (i >= GAMEINF_SLOTS) i = GAMEINF_SLOTS - 1;
    return &s_slots[i];
}

/* field <-> blob marshalling (exact offsets above) */
static void Pack(void) {
    memcpy(s_blob + 0x00, &g_musicVol,  4);
    memcpy(s_blob + 0x04, &g_sfxVol,    4);
    memcpy(s_blob + 0x08, &g_optValue,  4);
    memcpy(s_blob + 0x0c, &g_packSel,   4);
    memcpy(s_blob + 0x10, &g_hsPageCfg, 4);
    memcpy(s_blob + 0x14, &g_cfgUp,     4);
    memcpy(s_blob + 0x18, &g_cfgDown,   4);
    memcpy(s_blob + 0x1c, &g_cfgLeft,   4);
    memcpy(s_blob + 0x20, &g_cfgRight,  4);
    memcpy(s_blob + 0x24, &g_optToggle, 4);
    memcpy(s_blob + 0x28, s_slots, sizeof(s_slots));      /* 10 x 0x18 */
    memcpy(s_blob + 0x118, &g_lastSaveSlot, 4);
}

static void Unpack(void) {
    memcpy(&g_musicVol,  s_blob + 0x00, 4);
    memcpy(&g_sfxVol,    s_blob + 0x04, 4);
    memcpy(&g_optValue,  s_blob + 0x08, 4);
    memcpy(&g_packSel,   s_blob + 0x0c, 4);
    memcpy(&g_hsPageCfg, s_blob + 0x10, 4);
    memcpy(&g_cfgUp,     s_blob + 0x14, 4);
    memcpy(&g_cfgDown,   s_blob + 0x18, 4);
    memcpy(&g_cfgLeft,   s_blob + 0x1c, 4);
    memcpy(&g_cfgRight,  s_blob + 0x20, 4);
    memcpy(&g_optToggle, s_blob + 0x24, 4);
    memcpy(s_slots, s_blob + 0x28, sizeof(s_slots));
    memcpy(&g_lastSaveSlot, s_blob + 0x118, 4);
}

/* src: FUN_00420e40 — the exact .data defaults */
void GameInf_Defaults(void) {
    g_musicVol  = 800.0f;      /* 0x44480000 */
    g_sfxVol    = 1000.0f;     /* 0x447a0000 */
    g_optValue  = 800.0f;      /* 0x44480000 */
    g_packSel   = 0;
    g_hsPageCfg = 0;
    g_cfgUp     = 0x41;        /* 'A' */
    g_cfgDown   = 0x5a;        /* 'Z' */
    g_cfgLeft   = 0x58;        /* 'X' */
    g_cfgRight  = 0x43;        /* 'C' */
    g_optToggle = 1;
    memset(s_slots, 0, sizeof(s_slots));   /* FUN_00420e40 slot zero loop */
    g_lastSaveSlot = 0;                    /* DAT_005b22d8 = 0 */
    Pack();
}

/* src: FUN_00420ec0 — HeapWriteFile("gameinf.bin", &DAT_005b21c0, 0x11c) */
void GameInf_Save(void) {
    Pack();
    HeapWriteFile("gameinf.bin", s_blob, sizeof(s_blob));
}

/* src: FUN_00420ee0 — HeapReadFile(...); return 0 -> defaults + save */
i32 GameInf_Load(void) {
    if (HeapReadFile("gameinf.bin", s_blob, sizeof(s_blob)) == 0) {
        GameInf_Defaults();
        GameInf_Save();
        return 1;
    }
    Unpack();
    return 0;
}
