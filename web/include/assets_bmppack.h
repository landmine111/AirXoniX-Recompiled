/* assets_bmppack.h - records extracted from program.exe's BMPPACK resource by
 * analysis/tools/pack2c.ps1 (raw 16bpp RGB565 payloads, record names and
 * dimensions byte-identical to the original pack).
 * src: FUN_004099d0 Init_SpriteTable record format {size,name,w,h,payload}.
 */
#ifndef AIRX_ASSETS_BMPPACK_H
#define AIRX_ASSETS_BMPPACK_H
#include "game_types.h"

typedef struct {
    u32 name;   /* the 4-byte record name as a little-endian dword (the
                 * SpriteFind-compare value) */
    u16 w;
    u16 h;
    u32 off;    /* offset inside g_packBlob */
} AirxPackRec;

extern const AirxPackRec g_packRecs[];
extern const u8          g_packBlob[];
extern const int         g_packCount;

#endif