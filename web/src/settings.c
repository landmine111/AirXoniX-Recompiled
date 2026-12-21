/* settings.c — setup.bin (0x398 bytes at DAT_0044ae58) and hscore.bin
 * (0x640 bytes at DAT_0053fa28) persistence, mirroring the decompiled
 * save/load cluster FUN_004062d0..FUN_00406670 and FUN_0040e6d0.
 *
 * setup.bin layout (reconstructed from FUN_004063d0/00406490):
 *   +0x00 validity marker (=1, DAT_0044ae58)
 *   +0x04 g_setB     (DAT_00448cd4)
 *   +0x08 g_setFlags (DAT_00448cd8: bit0x10 -> bMipmap, low nibble -> detail)
 *   +0x0C g_setC     (DAT_004466ac)
 *   +0x10 selected device descHash (DAT_0044ae68)
 *   +0x14 device count             (DAT_0044ae6c)
 *   +0x18 per-device records, 24 bytes (6 dwords) each:
 *        {descHash, selW(0x280), opt1, opt2, opt3, opt4}
 *        — opt1..4 = the dialog checkbox flags (controls 0x429/042a/0x427/0x428)
 *   remainder: zero-filled (the original wrote stale memory; ours is deterministic)
 */
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "settings.h"
#include "globals.h"
#include "resfile.h"

static u32 rd32(const u8 *b) {
    return (u32)b[0] | ((u32)b[1] << 8) | ((u32)b[2] << 16) | ((u32)b[3] << 24);
}
static void wr32(u8 *b, u32 v) {
    b[0] = (u8)v; b[1] = (u8)(v >> 8); b[2] = (u8)(v >> 16); b[3] = (u8)(v >> 24);
}
void SetupFillDefaults(void) {
    g_setA = 1; g_setB = 1; g_setFlags = 0x1F; g_setC = 1;   /* default sound checkbox = on */
    g_flagMipmap = (g_setFlags & 0x10) != 0;   /* src: WinMain */
    g_flagDetail = g_setFlags & 0xF;
    g_devSel = 0;
    for (u32 i = 0; i < g_devCount && i < MAX_DEVICES; i++) {
        g_devcfg[i].selW = 640;      /* src: 0x280 */
        g_devcfg[i].selH = 480;      /* src: 0x1E0 */
        g_devcfg[i].opt[0] = 1;      /* bMipmap   */
        g_devcfg[i].opt[1] = 1;      /* bWait     */
        g_devcfg[i].opt[2] = 1;      /* bHQ       */
        g_devcfg[i].opt[3] = 1;      /* bHTxrRes  */
    }
    g_resW = 640; g_resH = 480;
}

void SetupBuffer_Pack(void) {
    memset(g_setup, 0, sizeof(g_setup));
    wr32(g_setup + 0x00, g_setA);
    wr32(g_setup + 0x04, g_setB);
    wr32(g_setup + 0x08, g_setFlags);
    wr32(g_setup + 0x0C, g_setC);
    wr32(g_setup + 0x10, g_devCount ? g_devcfg[g_devSel % MAX_DEVICES].descHash : 0);
    wr32(g_setup + 0x14, g_devCount);
    for (u32 i = 0; i < g_devCount && i < MAX_DEVICES; i++) {
        u8 *rec = g_setup + 0x18 + i * 24;
        wr32(rec +  0, g_devcfg[i].descHash);
        wr32(rec +  4, g_devcfg[i].selW);
        wr32(rec +  8, g_devcfg[i].opt[0]);
        wr32(rec + 12, g_devcfg[i].opt[1]);
        wr32(rec + 16, g_devcfg[i].opt[2]);
        wr32(rec + 20, g_devcfg[i].opt[3]);
    }
}

i32 SettingsLoad(void) {
    u8 blob[0x398];
    if (HeapReadFile("setup.bin", blob, 0x398) != (i32)0x398) return -1;
    if (rd32(blob + 0x00) != 1) return -1;      /* validity marker */
    g_setA = rd32(blob + 0x00);
    g_setB = rd32(blob + 0x04);
    g_setFlags = rd32(blob + 0x08);
    g_setC = rd32(blob + 0x0C);
    g_flagMipmap = (g_setFlags & 0x10) != 0;
    g_flagDetail = g_setFlags & 0xF;
    u32 cnt = rd32(blob + 0x14);
    if (cnt != g_devCount) return -2;           /* device set changed -> defaults */
    u32 hash = rd32(blob + 0x10);
    /* locate the selected device by descHash (index fallback) */
    g_devSel = 0;
    for (u32 i = 0; i < cnt && i < MAX_DEVICES; i++) {
        u8 *rec = blob + 0x18 + i * 24;
        if (rd32(rec) == hash) { g_devSel = i; break; }
    }
    if (g_devcfg[g_devSel].descHash != hash) {
        g_devSel = 0;                            /* fall back, original did similar */
    }
    for (u32 i = 0; i < cnt && i < MAX_DEVICES; i++) {
        u8 *rec = blob + 0x18 + i * 24;
        g_devcfg[i].selW = rd32(rec + 4);
        g_devcfg[i].opt[0] = rd32(rec + 8);
        g_devcfg[i].opt[1] = rd32(rec + 12);
        g_devcfg[i].opt[2] = rd32(rec + 16);
        g_devcfg[i].opt[3] = rd32(rec + 20);
        /* src: FUN_00406490 scanned modes for the 0x280 record; ours scans for selW */
        g_devcfg[i].selH = 480;
        for (u32 m = 0; m < g_devcfg[i].modeCount && m < MAX_DEVICES; m++) {
            if (g_devcfg[i].modes[m].w == g_devcfg[i].selW) {
                g_devcfg[i].selH = g_devcfg[i].modes[m].h;
                break;
            }
        }
    }
    g_resW = g_devcfg[g_devSel].selW;
    g_resH = g_devcfg[g_devSel].selH;
    if (g_resW == 0 || g_resH == 0) { g_resW = 640; g_resH = 480; }
    return 0;
}

void LoadSettings(void) {
    SetupFillDefaults();
    if (SettingsLoad() != 0) SaveSettings();   /* first run persists defaults */
}

void SaveSettings(void) {
    if (getenv("AIRX_BOOT_SMOKE")) return;   /* headless harness: no file pollution */
    SetupBuffer_Pack();
    HeapWriteFile("setup.bin", g_setup, 0x398);
}

/* ---------------------------------------------------------------- hscore */
static int s_hscoreLoaded;   /* only persist a table that was actually loaded */

void HighScore_Load(void) {
    s_hscoreLoaded = 1;
    if (HeapReadFile("hscore.bin", g_hscore, HSCORE_BYTES) != HSCORE_BYTES) {
        /* src: HighScore_Load: fill each of the 8 pages with 10 rows of the
         * 16-char dots string (s_0043d970) and zero scores, then persist. */
        u8 *base = (u8 *)g_hscore;
        for (int page = 0; page < 8; page++) {
            u8 *pg = base + (u32)page * 0xC8;
            for (int i = 0; i < HSCORE_ENTRIES; i++) {
                u8 *row = pg + (u32)i * 16;
                memset(row, '.', 16);
            }
            memset(pg + 0xA0, 0, 40);
        }
        HighScore_Save();
    }
}

void HighScore_Save(void) {
    /* never clobber a valid hscore.bin with the zero BSS image: the table is
     * only written after a screen load (and never from the smoke harness) */
    if (!s_hscoreLoaded || getenv("AIRX_BOOT_SMOKE")) return;
    HeapWriteFile("hscore.bin", g_hscore, HSCORE_BYTES);
}
