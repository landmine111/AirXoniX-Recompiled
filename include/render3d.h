/* render3d.h — the wheel's software transform + raster pipeline (C.4c).
 *
 * src: FUN_0040bb70 init (sin/cos table, scratch pool),
 *      FUN_0040bc10 viewport (focal/cx/cy/plane terms),
 *      FUN_0040bc90 diffuse gains (p * fade),
 *      FUN_0040bd20 camera rows, FUN_0040de50 light vector,
 *      FUN_0040be20 draw (transform -> outcodes -> clip -> pack -> mill ->
 *      the D3D2 indexed-pri call we replace with the own rasterizer).
 * Light/table state is shared with mesh.c via the accessors below.
 */
#ifndef AIRX_RENDER3D_H
#define AIRX_RENDER3D_H
#include "game_types.h"

void  R3D_Init(void);                    /* src: FUN_0040bb70 */
void  R3D_Viewport(int w, int h);        /* src: FUN_0040bc10 + 4:3 aspect-fit focal */
float R3D_Focal(void);                   /* active projection focal in pixels */
void  R3D_SetTexture(int slot);          /* src: FUN_004056c0 analog */
void  R3D_SetShadow(int slot);           /* 252-255: untextured shadow slots; 255 uses vertex W */
void  R3D_SetColorKey(int on);           /* 1: treat black texels as transparent (corner logo) */
void  R3D_SetBlendAdd(int on);           /* src: FUN_00405730 — D3D7 additive blend ONE+ONE */
void  R3D_Gains(float r, float g, float b);            /* src: FUN_0040bc90 */
void  R3D_SetSceneGain(float v);         /* separate scene-wide gain multiplier */
void  R3D_Camera(float x, float y, float z, int a4, int a5, int a6);  /* FUN_0040bd20 */
void  R3D_Light(float a1, float a2, float len, float amb);           /* FUN_0040de50 */
void  R3D_ClearZ(void);
void  R3D_Flush(void);                   /* present + reset the queued batch */
void  R3D_Border(void);                  /* src: FUN_00405b10 2px black frame */
void  R3D_FadeRamp(float dt);            /* src: the DAT_00536118 ramp site   */
void  R3D_SetFade(float v);              /* src: DAT_00536118 direct writer   */
void  R3D_Draw(const float *outVerts, float tx, float ty, float tz);  /* FUN_0040be20 */

/* Screen-space projection of a world point through the current camera.
 * Returns 0 when the point is at/behind the near plane.  Used by the
 * screen-space debris renderer (src: FUN_0040dbf0 depth/projection math). */
int   R3D_ProjectPoint(float x, float y, float z,
                       float *sx, float *sy, float *depth);

/* accessors used by mesh.c (src: DAT_00538240..250 light, DAT_00538254 tab) */
void  R3D_LightGet(float *lx, float *ly, float *lz, float *amb);
void  R3D_TblSinCos(int idx, float *s, float *c);

#endif
