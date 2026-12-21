/* globals.h — the module-level globals mirroring the .bss of program.exe.
 * Every global keeps its original Ghidra DAT_ address in a comment so the
 * port stays traceable back to the decompile.
 */
#ifndef AIRX_GLOBALS_H
#define AIRX_GLOBALS_H
#include "game_types.h"

/* --- resfile (src: FUN_00409490 CResFile_Open — 0x18-byte struct) --------- */
typedef struct ResFile {
    char    name[260];
    u32     opened;    /* original +0x?  mode/flag          */
    u32     fh;        /* CreateFileA handle  (unused now)  */
    u32     maphandle; /* CreateFileMappingA (unused now)   */
    u8     *view;      /* original +0x10  mapped view       */
    u32     size;      /* original +0x14  file size         */
} ResFile;

/* music\29.mus (DAT_0044bce8) & music\NN.mus (DAT_00516b0c) */
extern ResFile *g_music29;
extern ResFile *g_musicTrack;
/* WAVEPACK table (DAT_0044bff0 = locked resource pointer) */
extern const u8  *g_wavepackTab; extern u32 g_wavepackLen;
extern u8         *g_bmppackTab;  extern u32 g_bmppackLen;

/* sprite table (DAT_0044b4e8/f0/f4/ec stride-4 arrays -> struct array) */
extern SpriteRec g_sprites[MAX_SPRITES];
extern int       g_spriteCount;

/* sfx table (DAT_0044bcf0/f4/f8 stride-3 arrays -> struct array) */
extern SfxRec    g_sfx[MAX_SFX];
extern int       g_sfxCount;

/* difficulty table (DAT_005b0510, 0x729 dwords) */
extern u32       g_difficulty[DIFF_DWORDS];

/* high scores (DAT_0053fa28 raw blob, entries at DAT_0053fac8) */
extern u32       g_hscore[HSCORE_BYTES / 4];
/* high-score page names (DAT_005b0514, 8 pages x 12B — filled by campaign) */
extern char      g_levelNames[8][12];

/* device config block (DAT_00448ce8 region, stride 0xC9 dwords) */
extern DeviceConfig g_devcfg[MAX_DEVICES];
extern u32          g_devCount;    /* DAT_00448cdc */
extern u32          g_devSel;      /* DAT_00448ce0 */

/* screen runtime (DAT_0044ac68 / DAT_0044ad5c = 640/480) */
extern u32          g_resW, g_resH;

/* the last error string slot (DAT_0044ac6c) */
extern char         g_lastError[128];

/* setup-globals (DAT_00448cc8 / cd4 / cd8 / 004466ac — opaque, opaque persisted) */
extern u32          g_setA, g_setB, g_setFlags, g_setC;
/* derived flags (DAT_004466a8 = flags&0x10, DAT_004466a4 = flags&0xF) */
extern u32          g_flagMipmap, g_flagDetail;

/* setup.bin blob (DAT_0044ae58 .. +0x398) */
extern u8           g_setup[0x398];

/* sound flags (DAT_00516af0 etc) */
extern u32          g_soundEnabled;   /* DAT_00516af0 */

#endif
