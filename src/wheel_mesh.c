/* wheel_mesh.c — the menu/options mesh bake and menu exhibit render pass.
 *
 * src: FUN_00420770: 14 beveled label bands (one Mesh_Band each, cases
 * 0..13 with their own UV windows) followed by the rail lathe (10-point
 * profile revolved 16 segments). FUN_0041f510: the four 8-pair half-circle
 * arm lathes (no light bake - they are re-transformed every frame).
 * FUN_00420380: the animated menu exhibits (title bar/ring/stroke lathes,
 * A/R coin discs, 3D Milka wrapper). FUN_00411310: the per-frame exhibit
 * pass drawn over the scrolling sky before the wheel (3D swinging title,
 * spinning A/R coins, striped ball, orbiting mines, powerups and Milka).
 */
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include "wheel_mesh.h"
#include "render3d.h"
#include "sky.h"
#include "window.h"

Mesh  *BandMesh[14];
float *BandOut[14];
Mesh  *RailMesh;
float *RailOut;
Mesh  *ArmMesh[4];
float *ArmOut[4];

/* Animated menu exhibits (src: FUN_00420380 global pointer tables). */
Mesh  *MenuMesh[7];      /* src: DAT_005803cc[0..6] */
float *MenuOut[7];       /* src: DAT_0057e080[0..6] */
Mesh  *MenuBallMesh;     /* port-only menu prop: striped ball in the "O" */
float *MenuBallOut;
Mesh  *MenuMineMesh;     /* src: DAT_005803bc */
float *MenuMineOut;      /* src: DAT_00579f18 */
Mesh  *MenuPwMesh[6];    /* src: DAT_0057f320..34 (types 0..5) */
float *MenuPwOut[6];     /* src: DAT_0057df4c..60 */
Mesh  *SceneShipMesh;    /* src: DAT_0057e0a4 */
float *SceneShipOut;     /* src: DAT_005803f0 */
Mesh  *SceneSpinMesh;    /* src: DAT_0057e0a0 */
float *SceneSpinOut;     /* src: DAT_0057f338 */
Mesh  *SceneBallMesh;    /* src: DAT_0057e29c */
float *SceneBallOut;     /* src: DAT_005b046c */

/* Aironix-release title letter strokes (see BuildMenuExhibits): thick bars
 * cut from the same green-tube lathe window as the XONIX title bar. */
enum { AUX_ALEG, AUX_LONG, AUX_RLEG, AUX_RSTEM, AUX_CROSS, AUX_COUNT };
static Mesh  *AuxMesh[AUX_COUNT];
static float *AuxOut[AUX_COUNT];

/* float-from-bits: the decompile's raw hex-float literals */
static float BitsF(u32 b) {
    float f;
    memcpy(&f, &b, 4);
    return f;
}

/* src: FUN_00420770 per-case band constants {hw, uL, uR, vT, vB}.
 * Shared: bevel 0x3951b717, hh 0x3a83126f. Cases 0..11 use hw 0x3bc49ba6,
 * the two 40px icons (12/13) use 0x3b03126f. */
static const u32 BAND_DEF[14][5] = {
    { 0x3bc49ba6U, 0x3f008000U, 0x3f7f8000U, 0x3b000000U, 0x3dbc0000U }, /*  0 */
    { 0x3bc49ba6U, 0x3f008000U, 0x3f7f8000U, 0x3dc40000U, 0x3e3e0000U }, /*  1 */
    { 0x3bc49ba6U, 0x3f008000U, 0x3f7f8000U, 0x3e420000U, 0x3e8f0000U }, /*  2 */
    { 0x3bc49ba6U, 0x3f008000U, 0x3f7f8000U, 0x3e910000U, 0x3ebf0000U }, /*  3 */
    { 0x3bc49ba6U, 0x3f008000U, 0x3f7f8000U, 0x3ec10000U, 0x3eef0000U }, /*  4 */
    { 0x3bc49ba6U, 0x3f008000U, 0x3f7f8000U, 0x3ef10000U, 0x3f0f8000U }, /*  5 */
    { 0x3bc49ba6U, 0x3b000000U, 0x3eff0000U, 0x3e810000U, 0x3eaf0000U }, /*  6 */
    { 0x3bc49ba6U, 0x3b000000U, 0x3eff0000U, 0x3eb10000U, 0x3edf0000U }, /*  7 */
    { 0x3bc49ba6U, 0x3b000000U, 0x3eff0000U, 0x3ee10000U, 0x3f078000U }, /*  8 */
    { 0x3bc49ba6U, 0x3f008000U, 0x3f7f8000U, 0x3ef10000U, 0x3f0f8000U }, /*  9 */
    { 0x3bc49ba6U, 0x3f008000U, 0x3f7f8000U, 0x3ec10000U, 0x3eef0000U }, /* 10 */
    { 0x3bc49ba6U, 0x3b000000U, 0x3eff0000U, 0x3f088000U, 0x3f1f8000U }, /* 11 */
    { 0x3b03126fU, 0x3f008000U, 0x3f278000U, 0x3e420000U, 0x3e8f0000U }, /* 12 */
    { 0x3b03126fU, 0x3f288000U, 0x3f4f8000U, 0x3e420000U, 0x3e8f0000U }  /* 13 */
};

/* src: FUN_0041f510 arm-lathe UV windows per case {u0, u1, v0, v1} */
static const u32 ARM_WIN[4][4] = {
    { 0x3b000000U, 0x3d780000U, 0x3b000000U, 0x3d780000U },
    { 0x3b000000U, 0x3d780000U, 0x3d840000U, 0x3dfc0000U },
    { 0x3d840000U, 0x3dfc0000U, 0x3b000000U, 0x3d780000U },
    { 0x3d840000U, 0x3dfc0000U, 0x3d840000U, 0x3dfc0000U }
};

/* src: FUN_00420770 rail profile - 10 (x,y) pairs, raw float bits */
static const u32 RAIL_PROFILE[20] = {
    0x3a83126fU, 0x3f000000U,   /* (0.001,  0.5 ) */
    0x3d4ccccdU, 0x3ee66666U,   /* (0.05,   0.45) */
    0x3d4ccccdU, 0x3ee147aeU,   /* (0.05,   0.44) */
    0x3ccccccdU, 0x3edc28f6U,   /* (0.025,  0.43) */
    0x3ccccccdU, 0x3ed70a3dU,   /* (0.025,  0.42) */
    0x3ccccccdU, 0xbed70a3dU,   /* (0.025, -0.42) */
    0x3ccccccdU, 0xbedc28f6U,   /* (0.025, -0.43) */
    0x3d4ccccdU, 0xbee147aeU,   /* (0.05,  -0.44) */
    0x3d4ccccdU, 0xbee66666U,   /* (0.05,  -0.45) */
    0x3a83126fU, 0xbf000000U    /* (0.001, -0.5 ) */
};

/* src: FUN_00420380 — bake the animated menu exhibits.  The same lathe UV
 * window (0x3e020000..0x3e1e0000 / 0x3dc40000..0x3dfc0000, the green tube
 * texels) is shared by title meshes 0..3. */
static void BuildMenuExhibits(void) {
    static const float titleBar[12] = {
        0.01f, 0.5f, 0.07f, 0.4f, 0.07f, 0.39f,
        0.07f, -0.39f, 0.07f, -0.4f, 0.01f, -0.5f
    };
    static const float thinBar[12] = {
        0.01f, 0.5f, 0.09f, 0.4f, 0.09f, 0.39f,
        0.09f, -0.39f, 0.09f, -0.4f, 0.01f, -0.5f
    };
    static const float strokeBar[12] = {
        0.01f, 0.6f, 0.07f, 0.5f, 0.07f, 0.49f,
        0.07f, -0.34f, 0.07f, -0.35f, 0.01f, -0.4f
    };
    static const float coinRim[4] = { 0.023f, 0.002875f, 0.023f, -0.002875f };
    static const float coinProf[4] = { 0.005f, 0.000625f, 0.005f, -0.000625f };
    static const float coneHand[4] = { 0.0003125f, 0.004f, 0.00125f, 0.0f };
    static const float heartPts[24] = {
         0.0f,  3.0f,  2.0f,  5.0f,  4.0f,  5.0f,  5.0f,  3.0f,
         4.0f,  0.0f,  0.1f, -5.0f, -0.1f, -5.0f, -4.0f,  0.0f,
        -5.0f,  3.0f, -4.0f,  5.0f, -2.0f,  5.0f,  0.0f,  3.0f
    };
    static const float clockRing[10] = {
        0.0045f, 0.00075f, 0.0055f, 0.00075f, 0.0055f, -0.00075f,
        0.0045f, -0.00075f, 0.0045f, 0.00075f
    };
    static const float mineProf[4] = { 0.01f, 1.2f, 0.3f, 0.0f };
    static const float sphereProf[18] = {
        0.0f, 1.0f, 0.3826834f, 0.9238795f, 0.7071068f, 0.7071068f,
        0.9238795f, 0.3826834f, 1.0f, 0.0f, 0.9238795f, -0.3826834f,
        0.7071068f, -0.7071068f, 0.3826834f, -0.9238795f, 0.0f, -1.0f
    };
    const float uA = 0.126953125f;   /* 0x3e020000 */
    const float uB = 0.154296875f;   /* 0x3e1e0000 */
    const float vA = 0.095703125f;   /* 0x3dc40000 */
    const float vB = 0.123046875f;   /* 0x3dfc0000 */
    float tor[12];
    float ballProf[16];
    Mat10 mt;
    Mesh *spike, *hand, *helperA, *helperB, *helperC;
    int k;

    /* mesh 0: title bar lathe (radius .07, y -.5..+.5, scale 0.1). */
    Mesh_Reset();
    Mesh_Lathe(titleBar, 6, 1.5707964f, -1.5707964f, 8,
               uA, uB, vA, vB, 0.1f);
    MenuMesh[0] = Mesh_Finalize(1);
    Mesh_TransformLight(MenuMesh[0]);
    MenuOut[0] = Mesh_OutVerts(MenuMesh[0]);

    /* mesh 1: the "O" torus (6-point ring tube, 18 segments, scale 10). */
    for (k = 0; k < 6; k++) {
        float a = (float)k * -1.2566371f;
        tor[2 * k]     = cosf(a) * 0.0007f + 0.0035f;
        tor[2 * k + 1] = sinf(a) * 0.0007f;
    }
    Mesh_Reset();
    Mesh_Lathe(tor, 6, 0.0f, 0.0f, 18, uA, uB, vA, vB, 10.0f);
    MenuMesh[1] = Mesh_Finalize(1);
    Mesh_TransformLight(MenuMesh[1]);
    MenuOut[1] = Mesh_OutVerts(MenuMesh[1]);

    /* mesh 2: thin title bar (radius .09, scale 0.08). */
    Mesh_Reset();
    Mesh_Lathe(thinBar, 6, 1.5707964f, -1.5707964f, 8,
               uA, uB, vA, vB, 0.08f);
    MenuMesh[2] = Mesh_Finalize(1);
    Mesh_TransformLight(MenuMesh[2]);
    MenuOut[2] = Mesh_OutVerts(MenuMesh[2]);

    /* mesh 3: long title stroke bar (radius .07, y -.4..+.6, scale 0.1). */
    Mesh_Reset();
    Mesh_Lathe(strokeBar, 6, 1.5707964f, -1.5707964f, 8,
               uA, uB, vA, vB, 0.1f);
    MenuMesh[3] = Mesh_Finalize(1);
    Mesh_TransformLight(MenuMesh[3]);
    MenuOut[3] = Mesh_OutVerts(MenuMesh[3]);

    /* mesh 4: the spinning "A"/"R" coin discs. */
    Mesh_Reset();
    Mesh_Lathe(coinRim, 2, 0.0f, 0.0f, 16,
               0.3125f, 0.3125f, 0.00390625f, 0.00390625f, 1.0f);
    Mesh_Disc(16, 0.0f, 0.002875f, 0.0f, 0.023f,
              0.3125f, 0.0625f, 0.060546875f, 0);      /* "A" face */
    Mesh_Disc(16, 0.0f, -0.002875f, 0.0f, 0.023f,
              0.3125f, 0.1875f, 0.060546875f, 1);      /* "R" face */
    MenuMesh[4] = Mesh_Finalize(1);
    Mesh_TransformLight(MenuMesh[4]);
    MenuOut[4] = Mesh_OutVerts(MenuMesh[4]);
    /* mesh 5: unused plaque mesh in the XONIX build; here it hosts the
     * first of the Aironix title letter strokes baked below. */
    MenuMesh[5] = NULL;
    MenuOut[5] = NULL;

    /* Aironix title letter strokes: capsule lathes with the same green
     * tube UV window.  Radius .07 and scale .1 give a .007 world radius. */
    {
        static const struct { float half, rad; } auxDef[AUX_COUNT] = {
            { 0.45f, 0.07f },   /* A leg: length .09  */
            { 0.46f, 0.07f },   /* N/X diagonal: .092 */
            { 0.30f, 0.07f },   /* R leg: length .06  */
            { 0.425f, 0.07f },  /* R stem: length .085 */
            { 0.25f, 0.045f }   /* A crossbar: .05 x 0.009 */
        };
        int a;
        for (a = 0; a < AUX_COUNT; a++) {
            float h = auxDef[a].half, r = auxDef[a].rad;
            float cap = r * 1.1f;
            float prof[12] = {
                0.01f, h, r, h - cap, r, h - cap - 0.01f,
                r, -(h - cap - 0.01f), r, -(h - cap), 0.01f, -h
            };
            Mesh_Reset();
            Mesh_Lathe(prof, 6, 1.5707964f, -1.5707964f, 8,
                       uA, uB, vA, vB, 0.1f);
            AuxMesh[a] = Mesh_Finalize(1);
            Mesh_TransformLight(AuxMesh[a]);
            AuxOut[a] = Mesh_OutVerts(AuxMesh[a]);
        }
    }

    /* mesh 6: the bottom-right corner logo quad (168x38 px at 640x480; slot
     * 3 region (0,208)..(160,244) of the baked 'logo' record). */
    Mesh_Reset();
    Mesh_QuadXZ(-0.002625f, 0.0f, -0.00059375f, 0.00525f, 0.0011875f,
                0.0f, 0.625f, 0.8125f, 0.953125f);
    MenuMesh[6] = Mesh_Finalize(1);
    Mesh_TransformLight(MenuMesh[6]);
    MenuOut[6] = Mesh_OutVerts(MenuMesh[6]);

    /* enemy ball style 2 (src: FUN_0041f510 / DAT_00579ed0): striped ball
     * sitting inside the "O" torus. */
    for (k = 0; k < 8; k++) {
        float a = 1.5707964f - (float)k * 0.4430847f - 0.02f;
        ballProf[2 * k]     = cosf(a);
        ballProf[2 * k + 1] = sinf(a);
    }
    Mesh_Reset();
    Mesh_Lathe(ballProf, 8, 1.5707964f, -1.5707964f, 16,
               0.064453f, 0.123047f, 0.001953f, 0.060547f, 0.0048f);
    MenuBallMesh = Mesh_Finalize(1);
    Mesh_TransformLight(MenuBallMesh);
    MenuBallOut = Mesh_OutVerts(MenuBallMesh);

    /* spiky mine (src: FUN_0041ec00 / DAT_005803bc). */
    Mesh_Reset();
    Mesh_Lathe(mineProf, 2, 0.5235988f, 0.5235988f, 4,
               0.2265625f, 0.2265625f, 0.001953125f, 0.029296875f, 0.002f);
    spike = Mesh_Finalize(1);
    Mesh_Reset();
    Mesh_Lathe(sphereProf, 9, 1.5707964f, -1.5707964f, 8,
               0.189453125f, 0.2177734375f, 0.001953125f, 0.029296875f, 0.0033f);
    Mat_Identity(mt);
    Mesh_Append(spike, mt, 0.0f, 0.003f, 0.0f);
    for (k = 0; k < 4; k++) {
        float a = (float)k * 1.5707964f;
        Mat_Identity(mt);
        Mat_RotateZ(mt, 0xffffff00);
        Mat_RotateY(mt, k * 0x200);
        Mesh_Append(spike, mt, cosf(a) * 0.0021213203f,
                    0.0021213203f, sinf(a) * 0.0021213203f);
    }
    for (k = 0; k < 8; k++) {
        float a = (float)k * 0.7853982f;
        Mat_Identity(mt);
        Mat_RotateZ(mt, 0xfffffe00);
        Mat_RotateY(mt, k * 0x100);
        Mesh_Append(spike, mt, cosf(a) * 0.003f, 0.0f, sinf(a) * 0.003f);
    }
    for (k = 0; k < 4; k++) {
        float a = (float)k * 1.5707964f;
        Mat_Identity(mt);
        Mat_RotateZ(mt, 0xfffffd00);
        Mat_RotateY(mt, k * 0x200);
        Mesh_Append(spike, mt, cosf(a) * 0.0021213203f,
                    -0.0021213203f, sinf(a) * 0.0021213203f);
    }
    MenuMineMesh = Mesh_Finalize(1);
    Mesh_TransformLight(MenuMineMesh);
    MenuMineOut = Mesh_OutVerts(MenuMineMesh);
    free(spike);

    /* powerups 0..5 from FUN_0041f700.  Types 0..3 are the menu orbit
     * powerups; types 4 and 5 are the extra $/cross props on the objects
     * page.  Helper meshes are built once up front (as in the original). */
    Mesh_Reset();
    Mesh_Lathe(coneHand, 2, 0.0f, 0.0f, 4,
               0.19921875f, 0.19921875f, 0.05859375f, 0.05859375f, 1.0f);
    hand = Mesh_Finalize(1);

    /* helper A (uVar8): small lathe stem */
    {
        float prof[4] = { BitsF(0x3a5a740dU), BitsF(0x3bf5c28fU),
                          BitsF(0x3a5a740dU), 0.0f };
        Mesh_Reset();
        Mesh_Lathe(prof, 2, 0.0f, 0.0f, 6,
                   BitsF(0x3e640000U), BitsF(0x3e640000U),
                   BitsF(0x3d700000U), BitsF(0x3d700000U), 1.0f);
        helperA = Mesh_Finalize(1);
    }
    /* helper C (uVar4): sweep core */
    {
        float pts[10] = {
            BitsF(0x3b449ba6U), BitsF(0x3a03126fU),
            BitsF(0x3b9374bcU), BitsF(0x3a03126fU),
            BitsF(0x3b9374bcU), BitsF(0xba03126fU),
            BitsF(0x3b449ba6U), BitsF(0xba03126fU),
            BitsF(0x3b449ba6U), BitsF(0x3a03126fU)
        };
        Mesh_Reset();
        Mesh_Sweep(pts, 5, BitsF(0xc020d97cU), BitsF(0x3fc90fdbU), 8,
                   BitsF(0x4016cbe4U), BitsF(0x4016cbe4U),
                   BitsF(0x3e700000U), BitsF(0x3e700000U),
                   BitsF(0x3d700000U), BitsF(0x3d700000U), 1.0f);
        helperC = Mesh_Finalize(1);
    }
    /* helper B (uVar5): small lathe cap */
    {
        float prof[6] = {
            BitsF(0x3883126eU), BitsF(0x3b09a027U),
            BitsF(0x3a23d70aU), BitsF(0x3b03126fU),
            BitsF(0x3ada740dU), 0.0f
        };
        Mesh_Reset();
        Mesh_Lathe(prof, 3, 0.0f, 0.0f, 8,
                   BitsF(0x3e700000U), BitsF(0x3e700000U),
                   BitsF(0x3d700000U), BitsF(0x3d700000U), 1.0f);
        helperB = Mesh_Finalize(1);
    }

    for (k = 0; k < 6; k++) {
        Mesh_Reset();
        if (k == 0) {
            static const float prof[4] = { 0.005f, 0.000625f, 0.005f, -0.000625f };
            Mesh_Lathe(prof, 2, 0.0f, 0.0f, 14,
                       0.126953125f, 0.126953125f, 0.126953125f, 0.126953125f, 1.0f);
            Mesh_Disc(14, 0.0f, 0.000625f, 0.0f, 0.005f,
                      0.1875f, 0.1875f, 0.060546875f, 0);
            Mesh_Disc(14, 0.0f, -0.000625f, 0.0f, 0.005f,
                      0.1875f, 0.1875f, 0.060546875f, 1);
        } else if (k == 1) {
            Mat_Identity(mt);
            Mat_RotateX(mt, -0x100);      /* src: FUN_004011d0(-pi/2) */
            Mesh_Append(hand, mt, 0.0f, 0.0f, 0.0f);
            Mat_Identity(mt);
            Mat_RotateZ(mt, 0x100);       /* src: FUN_00401240(+pi/2) */
            Mesh_Append(hand, mt, 0.0f, 0.0f, 0.0f);
            Mesh_Lathe(clockRing, 5, 2.3561945f, 2.3561945f, 12,
                       0.189453125f, 0.236328125f, 0.03515625f, 0.03515625f, 1.0f);
        } else if (k == 2) {
            Mesh_Extrude(heartPts, 12, 2.3561945f, 0.7853982f, -1.0f, 1.0f,
                         0.2421875f, 0.0546875f, 0.0011f);
        } else if (k == 3) {
            Mesh_Lathe(coinProf, 2, 0.0f, 0.0f, 14,
                       0.001953125f, 0.001953125f, 0.126953125f, 0.126953125f, 1.0f);
            Mesh_Disc(14, 0.0f, 0.000625f, 0.0f, 0.005f,
                      0.0625f, 0.1875f, 0.060546875f, 0);
            Mesh_Disc(14, 0.0f, -0.000625f, 0.0f, 0.005f,
                      0.0625f, 0.1875f, 0.060546875f, 1);
        } else if (k == 4) {
            float prof5f[10] = {
                BitsF(0x3b9374bcU), BitsF(0x3a03126fU),
                BitsF(0x3bb43958U), BitsF(0x3a03126fU),
                BitsF(0x3bb43958U), BitsF(0xba03126fU),
                BitsF(0x3b9374bcU), BitsF(0xba03126fU),
                BitsF(0x3b9374bcU), BitsF(0x3a03126fU)
            };
            Mat_Identity(mt);
            Mat_RotatePairs(mt, 0xfffffe00);
            Mat_RotateY(mt, 0x34c);
            Mesh_Append(helperA, mt, BitsF(0xb951b717U), 0.0f, BitsF(0xbb83126fU));
            Mat_RotateY(mt, 0x168);
            Mesh_Append(helperA, mt, BitsF(0x3951b717U), 0.0f, BitsF(0xbb83126fU));
            Mat_Identity(mt);
            Mat_RotateZ(mt, 0xfffffe00);
            Mat_Scale9(mt, BitsF(0x3f333333U));
            Mesh_Append(helperA, mt, BitsF(0xbb1a0275U), 0.0f, BitsF(0x3a03126fU));
            Mesh_Lathe(prof5f, 5, BitsF(0x4016cbe4U), BitsF(0x4016cbe4U), 12,
                       BitsF(0x3e640000U), BitsF(0x3e640000U),
                       BitsF(0x3d400000U), BitsF(0x3d400000U), 1.0f);
        } else {
            Mat_Identity(mt);
            Mat_RotatePairs(mt, 0xfffffe00);
            Mat_Scale9(mt, BitsF(0x3f4ccccdU));
            Mesh_Append(helperB, mt, 0.0f, 0.0f, BitsF(0x3abe0dedU));
            Mat_Identity(mt);
            Mat_RotatePairs(mt, 0xfffffe00);
            Mesh_Append(helperB, mt, 0.0f, 0.0f, BitsF(0x3bc49ba6U));
            Mat_Identity(mt);
            Mat_RotatePairs(mt, 0);
            Mesh_Append(helperC, mt, 0.0f, 0.0f, BitsF(0xbb656041U));
        }
        MenuPwMesh[k] = Mesh_Finalize(1);
        Mesh_TransformLight(MenuPwMesh[k]);
        MenuPwOut[k] = Mesh_OutVerts(MenuPwMesh[k]);
    }
    free(hand);
    free(helperA);
    free(helperB);
    free(helperC);
}

/* src: FUN_0041e730 — objects-page scenery props (player ship, spinning
 * wing and tiny orbiting ball). */
static void BuildSceneryMeshes(void) {
    Mesh *m, *hemi;
    Mat10 mt;
    float prof3[6] = { 0.01f, 3.0f, 0.2f, 2.9f, 0.2f, 2.5f };
    float setProf[4];
    float band1[4] = { 0.7f, 1.5f, 0.7f, 1.0f };
    float band2[4] = { 0.7f, 1.0f, 1.02f, 1.0f };
    float wing[4] = { 0.2f, 2.8f, 1.6f, 2.8f };
    (void)setProf;

    /* player ship: hemisphere shell + body + two bands */
    Mesh_Reset();
    Mesh_HemiSphere(16, BitsF(0x3ba3d70aU),
                    BitsF(0x3e020000U), BitsF(0x3e1e0000U),
                    BitsF(0x3b000000U), BitsF(0x3cf00000U));
    hemi = Mesh_Finalize(1);
    Mesh_Reset();
    Mesh_Lathe(prof3, 3, BitsF(0x3f490fdbU), 0.0f, 8,
               BitsF(0x3e020000U), BitsF(0x3e1e0000U),
               BitsF(0x3d080000U), BitsF(0x3d780000U),
               BitsF(0x3ba3d70aU));
    Mat_Identity(mt);
    Mesh_Append(hemi, mt, 0.0f, BitsF(0x3bf5c28fU), 0.0f);
    Mesh_SpinX(hemi, BitsF(0x40490fdbU));
    Mesh_AppendCopy2(hemi, 0.0f, BitsF(0x3ba57a78U), 0.0f);
    Mesh_Lathe(band1, 2, 0.0f, 0.0f, 14,
               BitsF(0x3e220000U), BitsF(0x3e3e0000U),
               BitsF(0x3b000000U), BitsF(0x3cf00000U),
               BitsF(0x3ba3d70aU));
    Mesh_Lathe(band2, 2, BitsF(0x3fc90fdbU), BitsF(0x3fc90fdbU), 14,
               BitsF(0x3e220000U), BitsF(0x3e3e0000U),
               BitsF(0x3b000000U), BitsF(0x3cf00000U),
               BitsF(0x3ba3d70aU));
    m = Mesh_Finalize(1);
    Mesh_TransformLight(m);
    SceneShipMesh = m;
    SceneShipOut = Mesh_OutVerts(m);
    free(hemi);

    /* spinning wing (two partial sweeps in one scratch) */
    Mesh_Reset();
    Mesh_Sweep(wing, 2, 0.0f, BitsF(0x3f060a92U), 2,
               BitsF(0x3fc90fdbU), BitsF(0x3fc90fdbU),
               BitsF(0x3e020000U), BitsF(0x3e1e0000U),
               BitsF(0x3d080000U), BitsF(0x3d780000U),
               BitsF(0x3ba3d70aU));
    Mesh_Sweep(wing, 2, BitsF(0x40490fdbU), BitsF(0x406a9280U), 2,
               BitsF(0x3fc90fdbU), BitsF(0x3fc90fdbU),
               BitsF(0x3e020000U), BitsF(0x3e1e0000U),
               BitsF(0x3d080000U), BitsF(0x3d780000U),
               BitsF(0x3ba3d70aU));
    m = Mesh_Finalize(1);
    Mesh_TransformLight(m);
    SceneSpinMesh = m;
    SceneSpinOut = Mesh_OutVerts(m);

    /* tiny orbit ball */
    Mesh_Reset();
    Mesh_Sphere(8, BitsF(0x3aebedfaU),
                BitsF(0x3e780000U), BitsF(0x3e780000U),
                BitsF(0x3d100000U), BitsF(0x3d100000U));
    m = Mesh_Finalize(1);
    Mesh_TransformLight(m);
    SceneBallMesh = m;
    SceneBallOut = Mesh_OutVerts(m);
}

void WheelMesh_Build(void) {
    int c;

    R3D_Viewport((int)Win_W(), (int)Win_H());     /* src: FUN_0040bc10 */
    R3D_Light(-0.7853981f, -0.7853981f, 0.7f, 0.3f);   /* bake light   */

    /* src: FUN_00420770 - 14 bands (all cases, indexed by case) */
    for (c = 0; c < 14; c++) {
        Mesh *m;
        Mesh_Reset();                             /* src: FUN_00401000 */
        Mesh_Band(0.0f, 0.0f, 0.0f,
                  BitsF(BAND_DEF[c][0]), BitsF(0x3951b717U),
                  BitsF(0x3a83126fU),
                  BitsF(BAND_DEF[c][1]), BitsF(BAND_DEF[c][2]),
                  BitsF(BAND_DEF[c][3]), BitsF(BAND_DEF[c][4]));
        m = Mesh_Finalize(1);                     /* src: FUN_00401010(1) */
        Mesh_TransformLight(m);                   /* src: FUN_00401570 */
        BandMesh[c] = m;
        BandOut[c] = Mesh_OutVerts(m);            /* src: *(int*)(m+0xc) */
    }

    /* src: FUN_00420770 epilogue - rail lathe (light-baked, unlike arms) */
    {
        float pts[20];
        Mesh *m;
        for (c = 0; c < 20; c++) pts[c] = BitsF(RAIL_PROFILE[c]);
        Mesh_Reset();
        Mesh_Lathe(pts, 10,
                   BitsF(0x3fc90fdbU), BitsF(0xbfc90fdbU), 16,
                   BitsF(0x3b000000U), BitsF(0x3b000000U),
                   BitsF(0x3e810000U), BitsF(0x3e810000U),
                   BitsF(0x3da3d70aU));
        m = Mesh_Finalize(1);
        Mesh_TransformLight(m);
        RailMesh = m;
        RailOut = Mesh_OutVerts(m);
    }

    /* src: FUN_0041f510 - 8-pair half-circle profile, 4 lathe arms */
    for (c = 0; c < 4; c++) {
        float pts[16];
        Mesh *m;
        int i;
        for (i = 0; i < 8; i++) {
            float th = 1.5707964f - (float)i * 0.4430847f - 0.02f;
            pts[2 * i]     = cosf(th);
            pts[2 * i + 1] = sinf(th);
        }
        Mesh_Reset();
        Mesh_Lathe(pts, 8,
                   BitsF(0x3fc90fdbU), BitsF(0xbfc90fdbU), 14,
                   BitsF(ARM_WIN[c][0]), BitsF(ARM_WIN[c][1]),
                   BitsF(ARM_WIN[c][2]), BitsF(ARM_WIN[c][3]),
                   BitsF(0x3ba3d70aU));           /* scale 0.005, nseg 14 */
        m = Mesh_Finalize(1);
        ArmMesh[c] = m;    /* no light bake: arms re-transform per frame   */
        ArmOut[c] = Mesh_OutVerts(m);
    }

    /* src: FUN_00420380 - animated menu exhibits (title, coins, Milka...). */
    BuildMenuExhibits();
    BuildSceneryMeshes();  /* src: FUN_0041e730 */

    Sky_Init();            /* src: FUN_00412f00 (app-init quad bake) */
}

/* Draw one title-local 3D stroke (Rz tilt + title swing) at local (X,Y). */
static void TitlePart(Mesh *mesh, float *out, int rz, float scale,
                      float X, float Y, int xTheta, int xPhi,
                      float f1, float f2, float f3, float f4) {
    Mat10 mt;
    Mat_Identity(mt);
    if (rz) Mat_RotateZ(mt, rz);
    Mat_RotatePairs(mt, xPhi);
    Mat_RotateY(mt, xTheta);
    if (scale != 1.0f) Mat_Scale9(mt, scale);
    Mesh_Transform(mesh, mt);
    R3D_Draw(out,
             X * f1 - (Y * f4) * f2,
             Y * f3,
             X * f2 + (Y * f4) * f1);
}

/* Draw the torus-ring pieces (O and the R bowl): the ring faces the camera. */
static void TitleRing(const float *out, float scale, float X, float Y,
                      int xTheta, int xPhi,
                      float f1, float f2, float f3, float f4) {
    Mat10 mt;
    Mat_Identity(mt);
    Mat_RotatePairs(mt, xPhi - 512);
    Mat_RotateY(mt, xTheta);
    if (scale != 1.0f) Mat_Scale9(mt, scale);
    Mesh_Transform(MenuMesh[1], mt);
    R3D_Draw(out,
             X * f1 - (Y * f4) * f2,
             Y * f3,
             X * f2 + (Y * f4) * f1);
}

/* src: FUN_00411310 - the animated menu exhibit pass, using the Aironix
 * release's 7-letter AIRONIX title layout (all seven letters are built from
 * the same green-tube lathe strokes and torus as the XONIX title) plus the
 * two small spiky mines above the I letters.  The striped ball, lower
 * foreground mine, dimmed powerup ring and 3D wrapper are unchanged.
 * Time bases, rotations, scales and offsets are the decompiled ones. */
void MenuProps_Draw(float dtMs) {
    static float a0, a4, a8;
    static int spin;
    Mat10 mt;
    float w, theta, phi, f1, f2, f3, f4;
    int dtI = (int)dtMs;
    float dtF = (float)dtI;
    int xTheta, xPhi;

    a0 += dtF * 0.001f;
    a4 += dtF * 0.0015f;
    a8 += dtF * 0.0002f;
    if (a0 > 6.2831855f) a0 -= 6.2831855f;
    if (a4 > 6.2831855f) a4 -= 6.2831855f;
    if (a8 > 6.2831855f) a8 -= 6.2831855f;
    w = (cosf(a8) + 1.0f) * 0.25f;
    theta = 2.0f * cosf(a0) * w;
    phi = sinf(a4) * w;
    f1 = cosf(theta); f2 = sinf(theta);
    f3 = cosf(phi);   f4 = sinf(phi);
    xTheta = (int)(theta * 325.94931f);
    xPhi = (int)(phi * 325.94931f);

    R3D_Camera(0.0f, -0.13f, Sky_Dc58 - 0.3f, 0, 0, Sky_Dc60);
    R3D_Light(0.7853981f, -0.7853981f, 0.7f, 0.3f);
    R3D_SetTexture(3);
    R3D_Gains(255.0f, 255.0f, 255.0f);

    /* 1. AIRONIX — A: two slanted legs meeting at the rounded apex, plus
     * the thin horizontal crossbar. */
    TitlePart(AuxMesh[AUX_ALEG], AuxOut[AUX_ALEG], -97, 1.0f,
              -0.22f - 0.0135f, 0.0025f, xTheta, xPhi, f1, f2, f3, f4);
    TitlePart(AuxMesh[AUX_ALEG], AuxOut[AUX_ALEG],  97, 1.0f,
              -0.22f + 0.0135f, 0.0025f, xTheta, xPhi, f1, f2, f3, f4);
    TitlePart(AuxMesh[AUX_CROSS], AuxOut[AUX_CROSS], 0x200, 1.0f,
              -0.22f, -0.013f, xTheta, xPhi, f1, f2, f3, f4);

    /* 2. I (first) — upright capsule. */
    TitlePart(MenuMesh[2], MenuOut[2], 0, 1.0f,
              -0.16f, 0.0f, xTheta, xPhi, f1, f2, f3, f4);

    /* 3. R — vertical stem, torus bowl (0.65 scale, left side merged into
     * the stem) and the slanted leg. */
    TitlePart(AuxMesh[AUX_RSTEM], AuxOut[AUX_RSTEM], 0, 1.0f,
              -0.121f, 0.003f, xTheta, xPhi, f1, f2, f3, f4);
    TitleRing(MenuOut[1], 0.65f, -0.09825f, 0.027f,
              xTheta, xPhi, f1, f2, f3, f4);
    TitlePart(AuxMesh[AUX_RLEG], AuxOut[AUX_RLEG], 193, 1.0f,
              -0.0715f, -0.0145f, xTheta, xPhi, f1, f2, f3, f4);

    /* 4. O — the full-size torus, centred. */
    TitleRing(MenuOut[1], 1.0f, 0.0f, 0.0f, xTheta, xPhi, f1, f2, f3, f4);

    /* 5. N — two upright bars and the slanted diagonal. */
    TitlePart(MenuMesh[2], MenuOut[2], 0, 1.0f,
              0.065f, 0.0f, xTheta, xPhi, f1, f2, f3, f4);
    TitlePart(MenuMesh[2], MenuOut[2], 0, 1.0f,
              0.125f, 0.0f, xTheta, xPhi, f1, f2, f3, f4);
    TitlePart(AuxMesh[AUX_LONG], AuxOut[AUX_LONG], 213, 1.0f,
              0.095f, 0.0f, xTheta, xPhi, f1, f2, f3, f4);

    /* 6. I (second) — upright capsule. */
    TitlePart(MenuMesh[2], MenuOut[2], 0, 1.0f,
              0.16f, 0.0f, xTheta, xPhi, f1, f2, f3, f4);

    /* 7. X — two crossed diagonals. */
    TitlePart(AuxMesh[AUX_LONG], AuxOut[AUX_LONG], -205, 1.0f,
              0.22f, 0.0f, xTheta, xPhi, f1, f2, f3, f4);
    TitlePart(AuxMesh[AUX_LONG], AuxOut[AUX_LONG],  205, 1.0f,
              0.22f, 0.0f, xTheta, xPhi, f1, f2, f3, f4);

    /* 8. Striped ball inside the central "O". */
    spin = (spin + dtI) & 0x7ff;
    Mat_Identity(mt);
    Mat_RotatePairs(mt, spin * 2);
    Mat_RotateZ(mt, spin);
    Mat_RotatePairs(mt, xPhi);
    Mat_RotateY(mt, xTheta);
    Mat_Scale9(mt, 3.0f);
    Mesh_Transform(MenuBallMesh, mt);
    R3D_Draw(MenuBallOut, 0.0f, 0.0f, 0.0f);

    /* 8b. Two small spiky mines above the two I letters (scale 3.5). */
    Mat_Identity(mt);
    Mat_RotateY(mt, spin);
    Mat_RotatePairs(mt, xPhi);
    Mat_RotateY(mt, xTheta);
    Mat_Scale9(mt, 3.5f);
    Mesh_Transform(MenuMineMesh, mt);
    R3D_Draw(MenuMineOut,
             -0.16f * f1 - (0.059f * f4) * f2,
             0.059f * f3,
             -0.16f * f2 + (0.059f * f4) * f1);

    Mat_Identity(mt);
    Mat_RotateY(mt, -spin);
    Mat_RotatePairs(mt, xPhi);
    Mat_RotateY(mt, xTheta);
    Mat_Scale9(mt, 3.5f);
    Mesh_Transform(MenuMineMesh, mt);
    R3D_Draw(MenuMineOut,
             0.16f * f1 - (0.059f * f4) * f2,
             0.059f * f3,
             0.16f * f2 + (0.059f * f4) * f1);

    /* 9. Lower foreground mine (slow rotation, scale 1). */
    Mat_Identity(mt);
    Mat_RotateZ(mt, (int)(a8 * 3183.0989f));
    Mat_RotatePairs(mt, -500);
    Mesh_Transform(MenuMineMesh, mt);
    R3D_Draw(MenuMineOut,
             cosf(2.0f * a8) * 0.03f,
             -0.15f,
             sinf(2.0f * a8) * 0.03f - 0.25f);

    /* 10-11. Dimmed-light powerup ring: $ coin, clock, "!", then heart. */
    R3D_Light(0.7853981f, -0.7853981f, 0.5f, 0.2f);
    Mat_Identity(mt);
    Mat_RotateZ(mt, (int)(a8 * 9549.2959f));
    Mat_RotatePairs(mt, 500);
    {
        float th;
        th = -3.0f * a8;
        Mesh_Transform(MenuPwMesh[0], mt);
        R3D_Draw(MenuPwOut[0], cosf(th) * 0.14f, -0.15f,
                 sinf(th) * 0.07f - 0.15f);

        th = 1.5707964f - 3.0f * a8;
        Mesh_Transform(MenuPwMesh[1], mt);
        R3D_Draw(MenuPwOut[1], cosf(th) * 0.14f, -0.15f,
                 sinf(th) * 0.07f - 0.15f);

        th = 4.712389f - 3.0f * a8;
        Mesh_Transform(MenuPwMesh[3], mt);
        R3D_Draw(MenuPwOut[3], cosf(th) * 0.14f, -0.15f,
                 sinf(th) * 0.07f - 0.15f);
    }
    Mat_Identity(mt);
    Mat_RotateY(mt, (int)(a8 * 9549.2959f));
    {
        float th = 3.1415927f - 3.0f * a8;
        Mesh_Transform(MenuPwMesh[2], mt);
        R3D_Draw(MenuPwOut[2], cosf(th) * 0.14f, -0.15f,
                 sinf(th) * 0.07f - 0.15f);
    }

    /* 12-13. Restore the title light and draw the RealArcade corner logo. */
    R3D_Light(0.7853981f, -0.7853981f, 0.7f, 0.3f);
    R3D_SetTexture(3);
    Mat_Identity(mt);
    Mat_RotatePairs(mt, -0x200);
    Mesh_Transform(MenuMesh[6], mt);
    R3D_SetColorKey(1);
    R3D_Draw(MenuOut[6], 0.007297f, -0.136906f, -0.29f);
    R3D_SetColorKey(0);
}
