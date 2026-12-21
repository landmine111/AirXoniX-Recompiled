/* text.c — cel-grid text system port (src: FUN_0040b680/b700/b770/b9e0/
 * bab0/bb00/bb40/ba90/b8f0).
 *
 * Rendering: the original submits 4 TLVERTEX quads per cell (8 dwords:
 * x,y,z,rhw,diffuse,specular,u,v) to ONE DrawIndexedPrimitive(4,0x1c4,...)
 * with the FONT slot (4) texture bound. Vertices are pre-laid at init by
 * FUN_0040b770 (cells of resWidth*0.025 x resHeight/15 = 16x32 on 640x480)
 * and the per-glyph UV rects by FUN_0040b700:
 *   u0 = 0x3bc00000 = 1.5px + col*16, window 0x3d1ccccd = 9.8px wide
 *   v0 = 0x3b800000 = 1.000px + row*18, window 0x3d800000 = 16.0px tall
 *   pitch = 16px horizontally (0.0625), 18px vertically (0.0703125)
 * where col = glyph & 15, row = glyph >> 4 (glyph = char - 0x20, CP1250).
 * The software rasterizer below reproduces that sampling per screen pixel.
 */
#include <string.h>
#include <math.h>
#include "text.h"
#include "atlas.h"
#include "window.h"

static u32 s_cells[TEXT_CELLS];                        /* src: DAT_00516b48 */
static u32 s_ramps[32][256];                           /* src: DAT_00518310 */
static int s_rampsBuilt = 0;

/* Glyph slot geometry — src: FUN_0040b700 constants (see file header). */
#define FONT_U0      1.5f        /* 0x3bc00000 = 0.005859375 * 256      */
#define FONT_V0      1.0f        /* 0x3b800000 * 256                    */
#define FONT_DU      9.8f        /* 0x03d1ccccd * 256 (sample window)   */
#define FONT_DV      16.0f       /* 0x3d800000 * 256                    */
#define FONT_PITCHU  16
#define FONT_PITCHV  18

/* src: FUN_0040b680 — ramps: entry i of level L = (i * L) / 31. The D3DX
 * index-list build (DAT_00534310, capped at uVar1 < 0xa02) has no software
 * analog; the quad submission it feeds is folded into Text_Flush. */
static void BuildRamps(void)
{
    int L, i;
    for (L = 0; L < 32; L++) {
        for (i = 0; i < 256; i++) {
            s_ramps[L][i] = (u32)((i * L) / 31);
        }
    }
    s_rampsBuilt = 1;
}

void Text_Setup(void)   /* src: FUN_0040ba00 */
{
    BuildRamps();
    Text_Clear(0);      /* src: FUN_0040b9e0(0); the UV/corner tables of
                         * FUN_0040b700/FUN_0040b770 are compile-time here */
}

void Text_Clear(u32 v)  /* src: FUN_0040b9e0 */
{
    int i;
    for (i = 0; i < TEXT_CELLS; i++) {
        s_cells[i] = v;
    }
}

void Text_Write(const char *s, int len, u32 rgb, int x, int y)  /* src: FUN_0040bab0 */
{
    int i;
    u32 *dst = &s_cells[x + y * TEXT_COLS];
    u32 color = rgb & 0xffffff;
    for (i = 0; i < len; i++) {
        u32 g = (u32)(u8)(s[i] - 0x20);
        if (&dst[i] < s_cells || &dst[i] >= s_cells + TEXT_CELLS) {
            break;      /* src: writes run past the grid by design; guard */
        }
        dst[i] = color | (g << 24);
    }
}

void Text_FillRow(u32 rgb, int y)   /* src: FUN_0040bb00 */
{
    u32 *dst;
    int i;
    if (y < 0 || y >= TEXT_ROWS) {
        return;
    }
    dst = &s_cells[y * TEXT_COLS];
    for (i = 0; i < TEXT_COLS; i++) {
        dst[i] = (dst[i] & 0xff000000) | (u32)rgb;   /* keeps glyph byte */
    }
}

void Text_Retint(u32 rgb, int x, int y)   /* src: FUN_0040bb40 */
{
    u32 *p;
    if (x < 0 || x >= TEXT_COLS || y < 0 || y >= TEXT_ROWS) {
        return;
    }
    p = &s_cells[x + y * TEXT_COLS];
    *p = (*p & 0xff000000) | (u32)rgb;            /* keeps glyph byte */
}

/* Text_Flush internals: per-cell raster. For each cell:
 *   diffuse = ramps[L][B] | ramps[L][G]<<8 | ramps[L][R]<<16   (cell low 3
 *             bytes, src: FUN_0040b8f0); glyph 0 (cell dword 0) has diffuse
 *             0 -> the quad is black, like the MODULATE on the blank space
 *             texel in the original.
 *   the 16x32 screen cell samples the glyph window with bilinear UVs on the
 *   original; nearest-pixel sampling here (the font is 2-color art). */
static void Text_FlushMode(int level, int overlay)
{
    const u16 *font;
    u32 fw, fh;
    u16 *fb;
    u32 w, h;
    int c, L;
    float S, ox, oy, cellWF, cellHF;

    if (!s_rampsBuilt) {
        BuildRamps();               /* src: FUN_0040b680 runs at setup */
    }
    L = level;
    if (L < 0)   { L = 0; }         /* src: ramp index 0..31 */
    if (L > 31)  { L = 31; }

    fb = Win_FB();
    if (fb == 0) {
        return;
    }
    w = Win_W();
    h = Win_H();
    /* 40x15 grid over the aspect-fit 640x480 logical canvas: cell size stays
     * 16x32 in logical units, scaled uniformly and centred (no stretching on
     * 16:9 fullscreen / maximized windows). */
    S = Win_UIScale();
    ox = Win_UIX(0.0f);
    oy = Win_UIY(0.0f);
    cellWF = 16.0f * S;
    cellHF = 32.0f * S;
    font = Atlas_Get(4, &fw, &fh);  /* src: SetTexture(slot 4) for the draw */
    if (font == 0 || fw != 256 || fh != 256) {
        return;
    }

    for (c = 0; c < TEXT_CELLS; c++) {
        u32  cell = s_cells[c];
        u32  glyph = cell >> 24;
        u32  dr = s_ramps[L][(cell >> 16) & 0xff];   /* src: R channel high */
        u32  dg = s_ramps[L][(cell >> 8) & 0xff];    /* G */
        u32  db = s_ramps[L][cell & 0xff];           /* B */
        int  cx = c % TEXT_COLS;
        int  cy = c / TEXT_COLS;
        int  x0 = (int)floorf(ox + (float)cx * cellWF + 0.5f);
        int  x1 = (int)floorf(ox + (float)(cx + 1) * cellWF + 0.5f);
        int  y0 = (int)floorf(oy + (float)cy * cellHF + 0.5f);
        int  y1 = (int)floorf(oy + (float)(cy + 1) * cellHF + 0.5f);
        int  cw = x1 - x0, ch = y1 - y0;
        int  px, py, px0, px1, py0, py1;
        float srcX0, srcY0, fu, fv;
        int  col, row;

        if (cw <= 0 || ch <= 0) continue;
        if (x1 <= 0 || y1 <= 0 || x0 >= (int)w || y0 >= (int)h) continue;
        px0 = x0 < 0 ? 0 : x0;
        py0 = y0 < 0 ? 0 : y0;
        px1 = x1 > (int)w ? (int)w : x1;
        py1 = y1 > (int)h ? (int)h : y1;

        if (cell == 0 || glyph == 0) {
            /* black quad (diffuse 0 x blank texel) — the original paints a
             * fully opaque block for every cell, ink or not */
            if (overlay) continue;    /* overlay: leave the scene visible */
            for (py = py0; py < py1; py++) {
                memset(&fb[(u32)py * w + px0], 0, (size_t)(px1 - px0) * 2);
            }
            continue;
        }

        col = (int)(glyph & 15);
        row = (int)(glyph >> 4);
        srcX0 = FONT_U0 + (float)(col * FONT_PITCHU);
        srcY0 = FONT_V0 + (float)(row * FONT_PITCHV);
        fu = FONT_DU / (float)cw;
        fv = FONT_DV / (float)ch;

        for (py = py0; py < py1; py++) {
            u16 *line = &fb[(u32)py * w];
            int tx, ty;
            ty = (int)(srcY0 + ((float)(py - y0) + 0.5f) * fv);
            if (ty < 0) { ty = 0; }
            if (ty > 255) { ty = 255; }
            for (px = px0; px < px1; px++) {
                u16 t;
                u32 ir, ig, ib;
                tx = (int)(srcX0 + ((float)(px - x0) + 0.5f) * fu);
                if (tx < 0) { tx = 0; }
                if (tx > 255) { tx = 255; }
                t = font[(u32)ty * 256u + (u32)tx];
                if (overlay && t == 0) continue;   /* colorkey font texel */
                /* MODULATE: diffuse x texel per channel (8.8 ramp x 565) */
                ir = ((dr >> 3) * (u32)((t >> 11) & 31)) / 31;
                ig = ((dg >> 2) * (u32)((t >> 5) & 63)) / 63;
                ib = ((db >> 3) * (u32)(t & 31)) / 31;
                if (ir > 31) { ir = 31; }
                if (ig > 63) { ig = 63; }
                if (ib > 31) { ib = 31; }
                line[px] = (u16)((ir << 11) | (ig << 5) | ib);
            }
        }
    }
}

void Text_Flush(int level)   /* src: FUN_0040ba90 -> FUN_0040b8f0 */
{
    Text_FlushMode(level, 0);
}

/* Overlay variant: only inked cells/texels, so a message can sit on top of
 * a live 3D frame (the authored Game Over plaque uses this). */
void Text_FlushOverlay(int level)
{
    Text_FlushMode(level, 1);
}
