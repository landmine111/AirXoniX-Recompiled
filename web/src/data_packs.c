/* data_packs.c — straight ports of the decompiled pack loaders.
 * Stop conditions, field layout and the lvel/game -2000 adjustments match
 * FUN_004099d0 / FUN_004098b0 / FUN_00420f10 exactly (validated in C.1).
 */
#include <string.h>
#include <stdio.h>
#include "data_packs.h"
#include "globals.h"

static u32 rd32(const u8 *b) {
    return (u32)b[0] | ((u32)b[1] << 8) | ((u32)b[2] << 16) | ((u32)b[3] << 24);
}

/* src: FUN_004099d0 Init_SpriteTable ------------------------------------- */
i32 Init_SpriteTable(const u8 *pack, u32 len) {
    u32 pos = 0;
    int idx = 0;
    while (pos < len && idx < MAX_SPRITES) {
        u32 size = rd32(pack + pos);
        if (size == 0 || pos + size > len) break;   /* same exit as decompile */
        u32 nm = rd32(pack + pos + 4);
        memcpy(g_sprites[idx].name, &nm, 4);
        g_sprites[idx].name[4] = 0;
        g_sprites[idx].name[5] = 0;
        g_sprites[idx].name[6] = 0;
        g_sprites[idx].name[7] = 0;
        g_sprites[idx].w = rd32(pack + pos + 8);
        g_sprites[idx].h = rd32(pack + pos + 12);
        g_sprites[idx].payload      = pack + pos + 16;
        g_sprites[idx].payload_size = size - 16;
        pos += size;
        idx++;
    }
    g_spriteCount = idx;
    return idx;
}

/* src: FUN_004098b0 Init_SfxTable ----------------------------------------- */
i32 Init_SfxTable(const u8 *tab, u32 tabLen, const u8 *bank, u32 bankLen) {
    u32 off = 0;
    int n = 0;
    for (u32 i = 0; i + 8 <= tabLen && n < MAX_SFX; i += 8) {
        u32 nm = rd32(tab + i);
        if (nm == 0) break;                          /* loader stops on zero name */
        u32 sz = rd32(tab + i + 4);
        u32 adj = sz;
        if (nm == 0x6C65766Cu) adj -= 2000;          /* 'lvel' trimmed */
        if (nm == 0x656D6167u) adj -= 2000;          /* 'game' trimmed */
        memcpy(g_sfx[n].name, tab + i, 4);
        g_sfx[n].name[4] = 0; g_sfx[n].name[5] = 0; g_sfx[n].name[6] = 0; g_sfx[n].name[7] = 0;
        g_sfx[n].offset = off;    /* cumulative RAW-size offsets (bank base = view) */
        g_sfx[n].size = adj;      /* stored play size (adjusted like DAT_0044bcf8)  */
        off += sz;
        n++;
    }
    g_sfxCount = n;
    (void)bank; (void)bankLen; /* the bank itself stays mapped via g_music29->view */
    return n;
}

/* src: FUN_00420f10 Init_DifficultyTable ---------------------------------- */
void Init_DifficultyTable(const u8 *sin, u32 len) {
    u32 bytes = len;
    if (bytes > DIFF_DWORDS * 4) bytes = DIFF_DWORDS * 4;
    memcpy(g_difficulty, sin, bytes);
}
