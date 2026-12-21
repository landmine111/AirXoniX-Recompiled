/* game_types.h — core runtime types reconstructed from the decompile.
 * Field names follow the Ghidra function map (see analysis/notes/notes_*.md).
 */
#ifndef AIRX_GAME_TYPES_H
#define AIRX_GAME_TYPES_H

typedef unsigned char  u8;
typedef signed char    s8;
typedef unsigned short u16;
typedef unsigned int   u32;
typedef int            i32;

#define AIRX_VERSION_STR "AirXonix  Version 1.35g  (8-Jan-2001)"

/* ---------------------------------------------------------------- sprites
 * src: FUN_004099d0 Init_SpriteTable — BMPPACK walker, max 128 records.
 * The original stores 3 parallel dword arrays (DAT_0044b4e8/f0/f4/ec);
 * we model one struct per record (same data, friendlier layout).
 */
#define MAX_SPRITES 128
typedef struct {
    char name[8];      /* name dword, reversed legible ASCII */
    u32  w, h;         /* from record header fields          */
    const u8 *payload; /* 16bpp RGB565 data                  */
    u32  payload_size; /* w*h*2                               */
} SpriteRec;

/* ------------------------------------------------------- sfx
 * src: FUN_004098b0 Init_SfxTable — WAVEPACK, max 64 records,
 * offsets are CUMULATIVE into the SFX bank (music/29.mus),
 * play size recorded pre-trimmed (-2000) for 'lvel'/'game'
 */
#define MAX_SFX 64
typedef struct {
    char name[8];
    u32  offset;    /* cumulative byte offset into the sfx bank          */
    u32  size;      /* play size (lvel/game entries pre-trimmed -2000)   */
} SfxRec;
/* NOTE: SfxRec.size holds the decompile's adjusted value (DAT_0044bcf8
 * stored size-with-trim); do NOT trim again at use time. */

/* ----------------------------------------------------------- device config
 * src: FUN_00405db0 EnumerateDevices — 804-byte (0xC9 dwords) per-device
 * descriptors, array at DAT_00448ce8, stride 0xC9, count DAT_00448cdc,
 * selected index DAT_00448ce0.
 */
#define MAX_DEVICES 32   /* enums wrote up to 0x20 modes; count stays under win */
typedef struct {
    i32  index;         /* decomp writes piVar6[-1] = index                */
    i32  isHW;          /* piVar6[0]  (0=software, 1=hardware)             */
    u32  descHash;      /* piVar6[1]  (sum of description bytes + 0x10000) */
    char desc[70];      /* from FUN_00405d90 (device description string)   */
    struct {
        u32 idx, w, h, bpp;   /* 16bpp 4/3-filtered modes, 32 max       */
    } modes[MAX_DEVICES];
    u32 modeCount;      /* stored at dword +0x42 of the original struct    */
    u32 selW;           /* remembered selected-mode width  (0x280)         */
    u32 selH;
    u32 opt[4];         /* dialog checkboxes (0x429/0x42a/0x427/0x428)     */
} DeviceConfig;
/* NOTE: for setup.bin byte-compat we keep the raw dword images too; see
 * settings.c which handles the 920-byte blob exactly as FUN_004063d0.     */

/* --------------------------------------------------------------- difficulty
 * src: FUN_00420f10 Init_DifficultyTable — flat copy of 0x729 dwords.
 */
#define DIFF_DWORDS 0x729   /* 1833 dword entries copied to DAT_005b0510 */

/* ------------------------------------------------------------------ scores
 * src: FUN_0040e6d0 HighScore_Load — 0x640 bytes, 10 entries at DAT_0053fac8
 */
#define HSCORE_BYTES 0x640
#define HSCORE_ENTRIES 10

#endif
