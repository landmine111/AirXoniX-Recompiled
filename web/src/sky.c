/* sky.c — the real scrolling 3D background (C.5 step 3).
 *
 * src: FUN_004111a0 @ all_functions.c 11785 (per-frame state + two textured
 * quads) and FUN_00412f00 @ 12569 (one-time quad bake).  Called by the wheel
 * (FUN_00411df0 12150) and the options scene (Scene_MainMenu 12454), always
 * right after BeginScene/ZFUNC-ALWAYS and before the SetTexture(3) ornament
 * pass FUN_00411310.
 *
 * The animated ornament/exhibit pass FUN_00411310 is ported in wheel_mesh.c
 * (BuildMenuExhibits = FUN_00420380 meshes; MenuProps_Draw = FUN_00411310).
 */
/*
 * Render-state helpers around the pass are no-ops in the port:
 *   FUN_004056f0(0/1) = D3DRS_ZFUNC ALWAYS/LESSEQUAL  (port depth test is
 *   fixed; see render3d.c -- the D3D sz compare is the dep value),
 *   FUN_00405b10 = 2px black screen frame (R3D_Border, render3d.c).
 */
#include "sky.h"
#include "render3d.h"
#include "window.h"

/* src: DAT_0043dc58 / DAT_0043dc5c / DAT_0043dc60 (.data defaults verified
 * at file offsets 0x3DC58..0x3DC60: -0.5f 0xBF000000, 0.0004f 0x39D1B717,
 * 0x04000004 -- dc60 is overwritten by __ftol(dc58) before any use). */
float Sky_Dc58 = -0.5f;
float Sky_Dc5c = 0.0004f;
int   Sky_Dc60 = 0x04000004;

/* scroll accumulators (src: DAT_0054007c / DAT_0054021c) */
static float s_scrollA;
static float s_scrollB;

/* Runtime mesh block, exactly the original layout from FUN_00412f00:
 * [count int][4 verts x {x y z u v w}][record 5 dwords][0 terminator].
 * R3D_Draw reads the count and the record words as RAW INT BITS (the dword
 * slot holds an int, not a float value), so they are u32 here.
 * sizeof = 124 = original range 0x540068..0x5400e3 / 0x540208..0x540283. */
typedef struct {
    u32   count;
    float v[4][6];
    u32   rec[6];
} SkyQuad;

/* The original quads are exactly 2 x 1 world units (FUN_00412f00):
 *   ground (x: 0..2, z: 0..1, u: 0..16, v: scroll..scroll+8) with W 1->0
 *   sky    (x: 0..2, y: 0..0.5, z: 1..0, u: 0..8, v: scroll..scroll+4) W 0->1
 * The sky's top edge sits behind the camera and relied on D3D near-plane
 * clipping; the port's clip-less rasterizer needs a real top edge, so the
 * top vertices are cut where the original plane crosses z=0.1 (y=0.45),
 * which lies on the same projection rays.  Both quads are widened in x so
 * the far edge spans past the screen for native aspect ratios; UVs scale
 * with the width so water ripples and clouds keep their original size.
 * The far-vertex W=0 gives the authentic horizon fade to black; no custom
 * gains are applied (the original sky pass sets none). */

/* texture 0 "2500" teal reflective water (src block DAT_00540068) */
static SkyQuad s_ground = {
    4u,
    {
        { -0.15f, 0.0f, 0.1f, -1.2f,  0.0f, 1.0f },   /* 0x54006c */
        { -0.15f, 0.0f, 1.0f, -1.2f,  8.0f, 0.0f },   /* 0x540084 */
        {  2.15f, 0.0f, 1.0f, 17.2f,  8.0f, 0.0f },   /* 0x54009c */
        {  2.15f, 0.0f, 0.1f, 17.2f,  0.0f, 1.0f }    /* 0x5400b4 */
    },
    { 4u, 0x00u, 0x2cu, 0x58u, 0x84u, 0u }            /* 0x5400cc */
};

/* texture 1 "20ks" cloudy sky (src block DAT_00540208) */
static SkyQuad s_sky = {
    4u,
    {
        { -0.15f, 0.0f, 1.0f, -0.6f, 0.0f, 0.0f },     /* 0x54020c */
        { -0.15f, 0.45f, 0.1f, -0.6f, 2.0f, 1.0f },    /* 0x540224 */
        {  2.15f, 0.45f, 0.1f,  8.6f, 2.0f, 1.0f },    /* 0x54023c */
        {  2.15f, 0.0f, 1.0f,  8.6f, 0.0f, 0.0f }      /* 0x540254 */
    },
    { 4u, 0x00u, 0x2cu, 0x58u, 0x84u, 0u }             /* 0x54026c */
};

void Sky_Init(void)
{
    s_scrollA = 0.0f;   /* src: DAT_0054007c = 0 */
    s_scrollB = 0.0f;   /* src: DAT_0054021c = 0 */
}

/* Horizontal widen factor for the baked quads on wider-than-4:3 clients.
 * R3D_Viewport's aspect-fit focal keeps the 4:3 vertical framing and reveals
 * extra world width; the original quads (half-span 1.15 at far z 0.95 after
 * the -1 offset) only cover that for 4:3.  At 4:3 the factor is 1 and the
 * vertices/UVs stay the exact baked constants; on wide windows the x span
 * and UV u range scale symmetrically around x=1 / the UV midpoint, keeping
 * ripple/cloud texel density unchanged. */
static float Sky_Widen(void)
{
    float hw = (float)(Win_W() >> 1);
    float f = R3D_Focal();
    float px, k;
    if (hw <= 0.0f || f <= 0.0f) return 1.0f;
    px = (hw - 1.0f) / f;                /* right screen edge in camera x/z */
    k = px * (0.95f / 1.15f) * 1.05f;    /* far-edge half-span 1.15 @ z=.95 */
    if (k < 1.0f) k = 1.0f;
    if (k > 6.0f) k = 6.0f;
    return k;
}

static void Sky_ApplyWidth(float k)
{
    float gx0, gx1, gu0, gu1, su0, su1;
    if (k > 1.0f) {
        gx0 = 1.0f + (-0.15f - 1.0f) * k;
        gx1 = 1.0f + ( 2.15f - 1.0f) * k;
        gu0 = 8.0f + (-1.2f - 8.0f) * k;
        gu1 = 8.0f + (17.2f - 8.0f) * k;
        su0 = 4.0f + (-0.6f - 4.0f) * k;
        su1 = 4.0f + ( 8.6f - 4.0f) * k;
    } else {
        gx0 = -0.15f; gx1 = 2.15f;
        gu0 = -1.2f;  gu1 = 17.2f;
        su0 = -0.6f;  su1 = 8.6f;
    }
    s_ground.v[0][0] = gx0; s_ground.v[0][3] = gu0;
    s_ground.v[1][0] = gx0; s_ground.v[1][3] = gu0;
    s_ground.v[2][0] = gx1; s_ground.v[2][3] = gu1;
    s_ground.v[3][0] = gx1; s_ground.v[3][3] = gu1;
    s_sky.v[0][0] = gx0; s_sky.v[0][3] = su0;
    s_sky.v[1][0] = gx0; s_sky.v[1][3] = su0;
    s_sky.v[2][0] = gx1; s_sky.v[2][3] = su1;
    s_sky.v[3][0] = gx1; s_sky.v[3][3] = su1;
}

void Sky_Draw(float dtMs)
{
    float hh = (float)(Win_H() >> 1);
    float f = R3D_Focal();
    float nearZ = 0.1f;                     /* baked near-edge z (pre -0.05) */
    float nearV = 0.0f;                     /* baked near-edge v offset */

    /* src 11788-11793: wind-up state and camera roll.  a6 = ftol(dc58);
     * the scene replaces the camera right after this pass. */
    Sky_Dc58 += dtMs * Sky_Dc5c;
    if (Sky_Dc58 > 0.0f) Sky_Dc58 = 0.0f;
    Sky_Dc60 = (int)Sky_Dc58;              /* __ftol truncation */
    R3D_Camera(0.0f, 0.0f, 0.0f, 0, 0, Sky_Dc60);

    /* src 11794-11807: per-quad v writes.  The verts 1/2 pair shares one
     * value (+8 ground / +4 sky); verts 0/3 share the raw scroll. */
    s_scrollA += dtMs * 0.0003f;
    if (s_scrollA > 1.0f) s_scrollA -= 1.0f;    /* single subtract, not loop */
    s_scrollB -= dtMs * 0.0001f;
    if (s_scrollB < 0.0f) s_scrollB += 1.0f;

    /* Taller-than-4:3 windows (fit-width focal < half height) expose the
     * ground quad's baked near edge below the horizon; extend that edge
     * toward the camera just far enough to project at the bottom row and
     * stretch its v coordinate at the same texel-per-z density. */
    if (hh > f && f > 0.0f) {
        float zw = 0.05f * f / (hh - 1.0f);   /* target world z at bottom row */
        if (zw < 0.0015f) zw = 0.0015f;
        nearZ = zw + 0.05f;
        nearV = 8.0f * (nearZ - 0.1f) / 0.9f;
    }
    s_ground.v[0][2] = nearZ; s_ground.v[3][2] = nearZ;
    s_ground.v[0][4] = s_scrollA + nearV;       /* src: DAT_0054007c */
    s_ground.v[1][4] = s_scrollA + 8.0f;        /* src: DAT_00540094 */
    s_ground.v[3][4] = s_ground.v[0][4];        /* src: DAT_005400c4 */
    s_ground.v[2][4] = s_ground.v[1][4];        /* src: DAT_005400ac */

    s_sky.v[0][4] = s_scrollB;                  /* src: DAT_0054021c */
    s_sky.v[1][4] = s_scrollB + 4.0f;           /* src: DAT_00540234 */
    s_sky.v[3][4] = s_sky.v[0][4];              /* src: DAT_00540264 */
    s_sky.v[2][4] = s_sky.v[1][4];              /* src: DAT_0054024c */

    /* Aspect-fit extension: widen x/UV for wide clients (no-op at 4:3). */
    Sky_ApplyWidth(Sky_Widen());

    /* src 11808-11811: ground at slot 0, sky at slot 1, both translated
     * (-1, -0.05, -0.05).  src 11812 FUN_00405b10 is the 2px black frame,
     * painted by R3D_Border() after the batch flush (render3d.c). */
    R3D_SetTexture(0);
    R3D_Draw((const float *)&s_ground, -1.0f, -0.05f, -0.05f);
    R3D_SetTexture(1);
    R3D_Draw((const float *)&s_sky, -1.0f, -0.05f, -0.05f);
}
