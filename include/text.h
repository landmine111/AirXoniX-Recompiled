/* text.h — the game's cel-grid text system (src: DAT_00516b48 family).
 *
 * The original keeps a 40x15 grid (600 dwords) of text cells, each
 *   (u8)(char - 0x20) << 24 | RGB
 * and renders every cell as a textured quad from the FONT texture
 * (slot 4, sprite "2tnf") in ONE DrawIndexedPrimitive (FVF 0x1c4, 4 verts
 * per cell, diffuse = color through the 32-level ramp table).
 * Cell colors = 0xBBGGRR in the low 3 bytes (src: FUN_0040bab0 writes the
 * caller color verbatim; FUN_0040b8f0 splits B|G<<8|R<<16).
 */
#ifndef AIRX_TEXT_H
#define AIRX_TEXT_H
#include "game_types.h"

#define TEXT_COLS   40
#define TEXT_ROWS   15
#define TEXT_CELLS  (TEXT_COLS * TEXT_ROWS)

/* one-time construction of the ramp/index tables. src: FUN_0040ba00 = \\
 * FUN_0040b680 (ramps + D3DX index list) + FUN_0040b700 (per-glyph UVs) +
 * FUN_0040b770 (cell corner positions, cellW = res*0.025, cellH = res/15) +
 * FUN_0040b9e0(0) */
void Text_Setup(void);

/* src: FUN_0040b9e0 — fill all 600 cells with v (glyph 0 = space). */
void Text_Clear(u32 v);

/* src: FUN_0040bab0 — write len chars at (x, y) with color 0x00BBGGRR.
 * src detail: no clipping (callers keep x+len <= 40); the port guards to
 * stay inside the grid. */
void Text_Write(const char *s, int len, u32 rgb, int x, int y);

/* src: FUN_0040bb00 — recolor one whole row, keeping the glyph bytes. */
void Text_FillRow(u32 rgb, int y);

/* src: FUN_0040bb40 — recolor a single cell, keeping the glyph byte. */
void Text_Retint(u32 rgb, int x, int y);

/* src: FUN_0040ba90 -> FUN_0040b8f0 — rasterize all 600 cells into the
 * framebuffer (MODULATE: texel * diffuse, diffuse = ramp[level][ch]).
 * level in 0..31 (src: callers pass slide >> 6 with the 0x7c0 slide cap). */
void Text_Flush(int level);

/* overlay text: skip blank cells and black font texels, preserving whatever
 * is already in the framebuffer (used by the Game Over plaque). */
void Text_FlushOverlay(int level);

#endif
