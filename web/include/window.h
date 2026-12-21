/* window.h — C.3/C.4: real window, framebuffer, frame-pump shim. */
#ifndef AIRX_WINDOW_H
#define AIRX_WINDOW_H
#include <windows.h>
#include "game_types.h"
#include "atlas.h"

/* src: FUN_00409200 CreateGameWindow — class "AIRXONIX" + CreateWindowExA,
 * client area = g_resW x g_resH from the settings */
int  Win_Create(void);

/* allocates the internal 16bpp framebuffer + 32bpp present DIB
 * (the D3DX context ladder's backbuffer analog) */
int  Win_AllocFrameBuffer(void);

/* src: FramePump_BeginScene (FUN_00405c60) — pump + reactivation shim.
 * Returns 1 when the frame may draw; 0 = quit requested. */
int  Win_Frame(void);

/* frame end (src: FUN_00405cf0): RGB565 -> xRGB + aspect-fit blit */
void Win_EndScene(void);

/* 60 Hz frame cap (replaces the unconditional Sleep(8)) */
void Win_PaceFrame(void);

/* change the internal render resolution; the window may be any size */
void Win_SetRenderSize(int w, int h);

/* 2D blits into the framebuffer (the BeginScene-shim draw surface) */
void Win_Clear(u16 color);
void Win_DrawQuad(int x, int y, int w, int h, u16 color, float alpha);
void Win_DrawSprite(int idx, int dx, int dy);
/* scaled sprite blit (nearest, opaque; BMPPACK sprites carry no alpha) */
void Win_DrawSpriteScaled(int idx, int dx, int dy, int dw, int dh, float alpha);

/* texture-slot accessors (used by the text flush + wheel scene) */
u16 *Win_FB(void);
u32  Win_W(void);
u32  Win_H(void);
/* Aspect-fit 640x480 logical UI helpers (uniform scale, centred). */
float Win_UIScale(void);
float Win_UIX(float x);
float Win_UIY(float y);

/* scaled textured blit from an atlas slot rect (nearest sampling, alpha) */
void Win_DrawAtlasRect(int slot, int sx, int sy, int sw, int sh,
                       int dx, int dy, int dw, int dh, float alpha);

/* same, with an RGB tint (0..255) applied to the sampled texel; used by the
 * death shockwave (FUN_00419f70 color quad) */
void Win_DrawAtlasRectTint(int slot, int sx, int sy, int sw, int sh,
                           int dx, int dy, int dw, int dh, float alpha,
                           int tr, int tg, int tb);

/* src: FUN_0040dea0 — full-frame repeating textured quad used by the
 * Info/HighScore backdrops. UV = (ux,vy) + (x/W*tilesX, y/H*tilesY); the
 * texture wraps and is bilinearly filtered, modulated by RGB=(tint,tint,tint)
 * (tint in 0..255; the game passes slide>>4). Opaque, no colorkey. */
void Win_DrawTiledBackdrop(int slot, float ux, float vy,
                           float tilesX, float tilesY, int tint);

/* releases framebuffer/DIB/GDI attachments (the SHUTDOUN ladder) */
void Win_Destroy(void);

/* the window handle (src: DAT_0044b4dc analog — DSound coop level target) */
HWND Win_GetHwnd(void);

#endif
