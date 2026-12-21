/* game.c — campaign field state and the real game loop.
 *
 * Ported 1:1 from the decompile:
 *   FUN_00413ce0  six 4-dword view records, first dword 0.5f
 *   FUN_0040a090  view/light basis trig (globals DAT_0044c130..168)
 *   FUN_0040a110  angle-table basis (globals DAT_0044c148..15c)
 *   FUN_00417060  per-game constants (lives 3, time base 0x3c, tuning dwords)
 *   FUN_00417130  the 64x64 field: borders, five obstacle records, empty-cell
 *                 count, target score, time limit, entity init
 *   FUN_00413a80  ball speed constants from level param 5
 *   FUN_00413460  drifting trail emitter setup from level param 6
 *   FUN_004141d0  enemy-ball init
 *   FUN_00414740  enemy-ball update (move, wall bounce, trail erase, bumps)
 *   FUN_00414e00  mine init           FUN_00414ec0  mine reset
 *   FUN_00414f10  mine cell probe     FUN_00414f80  mine update
 *   FUN_00415d90  powerup spawn      FUN_00415f50  powerup update
 *   FUN_00416420  powerup break      FUN_004164f0  break animation timer
 *   FUN_00413ad0  homing orb update  FUN_00413570  drift emitter update
 *   FUN_00413d00  powerup effect
 *   FUN_00416790  flood fill         FUN_00416800  region fill
 *   FUN_00416940  fill/fade/wobble/speed maintenance
 *   FUN_004179b0  dt from the tick counter
 *   FUN_004179e0  captured-cell count, percent and score
 *   FUN_004177a0  keyboard input
 *   FUN_00417ae0  the game loop (movement substeps, trail carving, timer,
 *                 death / level-clear / win state transitions, return codes)
 *   FUN_0041af90  level intro (fade up, ball drop-in, music rotation)
 *
 * The 3D presentation, particle/effect passes, HUD, cinematic death/clear/win
 * sequences, save/load dialogs, quit confirm, intro prelude and shadow passes
 * are ported here (see the function map in PORT_STATUS.md).  AIRX_2D keeps a
 * flat RGB565 field view of the same cells for debugging.
 *
 * The DAT_00544c2c save-integrity check is still skipped: that object is not
 * part of the port and the shipped data passes it.
 */
#include <windows.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "game.h"
#include "globals.h"
#include "window.h"
#include "text.h"
#include "input.h"
#include "sound.h"
#include "render3d.h"
#include "mesh.h"
#include "log.h"
#include "gameinf.h"
#include "atlas.h"
#include "campaign.h"

/* Campaign/pause resume state (src: DAT_005b22e0 / 22dc / 04a8 / 04e4 /
 * 22e4 / 048c / 0498).  Shared with campaign.c across Game_Run returns. */
int g_campaignPack = -1;      /* DAT_005b22e0 */
int g_pauseResumeMode = 0;    /* DAT_005b22dc */
int g_resumeQuota = 5;        /* DAT_005b04a8 */
int g_resumeRequest = 0;      /* DAT_005b04e4 */
int g_resumeScore = 0;        /* DAT_005b22e4 */
int g_resumeLevel = 0;        /* DAT_005b048c (saved level - 1) */
int g_resumeLives = 0;        /* DAT_005b0498 */
static int s_resumeFlag = 0;  /* DAT_00578428 */
static int s_savedScoreStart = 0;  /* DAT_00578448 */
static int s_savedLivesStart = 0;  /* DAT_00578444 */

u8  g_cell[GAME_GRID_W * GAME_GRID_H];   /* DAT_0057f33c */
u8  g_lvlParam[7];
float g_diffScale = 1.0f;                /* DAT_00578338 */
int  g_levelCount = 0;                   /* DAT_0057833c */
int  g_levelNo = 0;                      /* DAT_00578368 */
int  g_lives = 3;                        /* DAT_00578360 */
int  g_score = 0;                        /* DAT_00578370 */
u32  g_cellEmpty = 0;                    /* DAT_00578354 */
u32  g_targetScore = 0;                  /* DAT_00578350 */
u32  g_timeLimit = 0;                    /* DAT_00578364 */
float g_lev40 = 0.0f;                    /* _DAT_00578340 */

/* --- src globals not exposed outside the game module -------------------- */
static float G_845c[6][4];               /* DAT_0057845c, stride 0x10 (FUN_00413ce0) */
static float G_cellVal[64][6];           /* DAT_0054793c, stride 0x18 */

/* player / field state (all src => DAT_005783xx unless noted) */
static float G_7837c, G_78380, G_78384, G_78388, G_7838c;  /* prev/cur cell, frac */
static float G_78390;                    /* _DAT_00578390 ball speed, cells/ms */
static float G_78398, G_783a0;           /* world x/y */
static float G_7839c;                    /* ball height */
static float G_783a8, G_783ac, G_783b0;  /* 2D view x / camera z / 2D view z */
static int   G_783b8;                    /* camera centre x (int by src) */
static int   G_783bc;                    /* 0xfffffed2 camera offset dword */
static int   G_78364;                    /* time left (scaled ms) */
static int   G_7836c;                    /* percent complete */
static int   G_78374;                    /* progress accumulator */
static int   G_78358;                    /* last nonzero-cell count */
static int   G_78348;                    /* time base 0x3c */
static float G_7834c;                    /* slow-motion factor */
static float G_783d4;                    /* camera tilt */
static int   G_783c0;                    /* src DAT_005783c0 */
static int   G_783c4;                    /* src DAT_005783c4 trail active flag */
static int   G_783d0;                    /* src DAT_005783d0 */
static float G_783e0;                    /* mine mesh angle */
static float G_783e4;                    /* ball spin angle */
static float G_783e8;                    /* ball pulse */
static float G_783ec;                    /* cosmetic accumulator */
static int   G_78400, G_78404, G_78408, G_7840c, G_78410, G_78414;
static int   G_78418, G_7841c;           /* trail-hit cell */
static float G_7842c;                    /* speed wobble offset */
static float G_78430;                    /* speed wobble rate */
static float G_78434;                    /* max ball speed (0.03) */
static float G_78438;                    /* camera shake amount (float, src _DAT_00578438) */
static float G_7843c;                    /* camera shake angle */
static int   G_78440;                    /* src DAT_00578440 camera roll (shake table units) */
static float G_78d20;                    /* fade rate */
static float G_536118;                   /* DAT_00536118 current fade */
static int   G_544b70;                   /* bonus counter */
static u32   G_hudTime, G_hudScore;      /* src: DAT_005b04e0 / DAT_005b04dc */
static u32   G_hudPulse;                 /* src: DAT_005b2310 */

/* homing orb (FUN_00413a80 / FUN_00413ad0): 544c00 x, 04 y, 08 z, 0c speed */
static float G_544c00, G_544c04, G_544c08, G_544c0c, G_544c10;
static float G_544c14;                   /* glow spin accumulator */
static float G_544c1c, G_544c20;         /* normalized chase direction */
static float G_544c24;                   /* respawn accumulator */

/* drifting trail emitter (FUN_00413460 / FUN_00413570) */
static float G_544bd8, G_544bdc, G_544be0, G_544be4, G_544be8;
static float G_544bec, G_544bf4;
static int   G_544bfc;

/* directional input flags (src DAT_005783f0/f4/f8/fc) */
static int G_783f0, G_783f4, G_783f8, G_783fc;
static float G_kickX, G_kickZ;                  /* src _DAT_00578420/_DAT_00578424 */

/* trail and entities */
#define MAX_BALLS  64
#define MAX_MINES  32
#define MAX_TRAIL  4096
typedef struct { u8 x, age, y, hit; } TrailSeg;       /* src DAT_00578520 */
typedef struct {
    float cellX, cellY;   /* [0]/[1] */
    float vx, vy;         /* [2]/[3] */
    int   speed;          /* [4] */
    int   angle;          /* [5] draw matrix component */
    int   spin;           /* [7] draw matrix component */
    float worldX, worldY; /* [8]/[9] */
    float spinF;          /* fractional part of the src [7] roll accumulator */
} EnemyBall;                                  /* src base 0x578d28, 0x50 B */
typedef struct {
    float x, y, vx, vy, timer, wx, wy;        /* src base 0x548238, 7 floats */
} Mine;
typedef struct {
    int timer;            /* [0] */
    int cellX, cellY;     /* [1]/[2] */
    float wx;             /* [3] */
    float height;         /* [4] */
    float wy;             /* [5] */
    int loopCh;           /* src channel table 0x43e390 */
} Powerup;                                    /* src base 0x544b40, 6 dwords */
static EnemyBall g_ball[MAX_BALLS];
static Mat10 g_ballMatrix[MAX_BALLS];
static int g_ballMatrixValid[MAX_BALLS];
static int  g_ballCount;                      /* DAT_00548318 */
static Mine g_mine[MAX_MINES];
static int  g_mineCount;                      /* DAT_00544c28 */
static Powerup g_pw[6];
static int  g_pwBreak[6];                     /* DAT_00544b24 */
static float g_fillH[16];                     /* fill animation heights 1..15 */
static TrailSeg g_trail[MAX_TRAIL];
static int  g_trailCount;                     /* DAT_00544b08 */
static float s_trailHitTimer;                 /* DAT_00579e30 */
static int  g_trailLoop;                      /* DAT_00579e40 */
static int  g_warnLoop;                       /* DAT_0043e384 */
static int  g_playerDir;                      /* local_14 */

/* FUN_00419f70/FUN_00413ec0 death burst.  The original uses five small
 * effect meshes; these are the same atlas glow sprite used by the port's
 * trail dots, with the original five radial channels and lifetimes kept in
 * this compact presentation state. */
static int   g_deathFx;

/* src: FUN_0042ec1f is now sound.c Sound_Rand(), shared with the music
 * rotation exactly like DAT_0043f670 in the original. */

static int GridAt(int x, int y) {
    if (x < 0 || x >= 64 || y < 0 || y >= 64) return 0;
    return g_cell[y * 64 + x];
}
static void GridSet(int x, int y, int v) {
    if (x < 0 || x >= 64 || y < 0 || y >= 64) return;
    g_cell[y * 64 + x] = (u8)v;
}
static int RoundI(float v) { return (int)floorf(v + 0.5f); }

/* src: FUN_00408ef0 IntToStr — decimal, no padding; returns the length */
int Airx_IntToStr(int v, char *out) {
    char tmp[16];
    int n = 0, i = 0;
    unsigned int u;
    if (v == 0) { out[0] = '0'; return 1; }
    if (v < 0) { out[i++] = '-'; u = (unsigned int)(-v); }
    else       { u = (unsigned int)v; }
    while (u) { tmp[n++] = (char)('0' + (u % 10)); u /= 10; }
    while (n) out[i++] = tmp[--n];
    return i;
}

/* src: FUN_00413ce0 — first dword of six stride-4 records = 0.5f */
static void ViewRecordsReset(void) {
    int i;
    for (i = 0; i < 6; i++) G_845c[i][0] = 0.5f;
}

/* HUD sprites as bound by FUN_00421170.  The digit strip is "2tnc" placed at
 * (64,0) in the 256x256 slot 3; its 0..9 cells are the orange HUD numbers. */
static const u32 s_hudAtlas[] = {
    0x636E7432u, 3, 0x40, 0x00,    /* "2tnc" 0-9 strip -> (64,0)  */
    0x767A7276u, 3, 0xF0, 0x20,    /* "vrzv" glow orb  -> (240,32) */
    0x68656172u, 3, 0x40, 0x20,    /* "raeh" heart     -> (64,32) */
    0x636C636Bu, 3, 0x60, 0x20,    /* "kclc" clock     -> (96,32) */
    0x6C65766Cu, 3, 0x80, 0x20,    /* "lvel" label     -> (128,32) */
    0x73636F72u, 3, 0xC0, 0x20,    /* "rocs" score icon -> (192,32) */
    0x70657263u, 3, 0xD8, 0x20,    /* "crep" label     -> (216,32) */
    0x696E6624u, 3, 0x00, 0x40,    /* "$fni" info row  -> (0,64)   */
    0x696E6674u, 3, 0x40, 0x40,    /* "tfni" info row  -> (64,64)  */
    0x696E666Cu, 3, 0x80, 0x40,    /* "lfni" info row  -> (128,64) */
    0x696E6673u, 3, 0xC0, 0x40,    /* "sfni" info row  -> (192,64) */
    0x746F7574u, 3, 0x00, 0x58,    /* "tuot" title     -> (0,88)   */
    0x676D3031u, 3, 0x00, 0x88,    /* "10mg" quit      -> (0,136)  */
    0x676D3032u, 3, 0x80, 0x88,    /* "20mg" save      -> (128,136)*/
    0x676D3033u, 3, 0x00, 0xA0,    /* "30mg" return    -> (0,160)  */
    0x676D3034u, 3, 0x40, 0xB8,    /* "40mg" load      -> (64,184) */
    0x6C767A72u, 3, 0xC0, 0xA0,    /* "rzvl" shockwave -> (192,160) */
    /* The original 3D ball meshes sample this same slot-3 atlas:
     * llab (0,0), inox (32,0), eeps (0,32), ynom (32,32), aaaa (64,0),
     * rrrr (64,32).  The HUD binder does not clear the slot, but bind them
     * explicitly so the field also works when entered without the menu. */
    0x62616C6Cu, 3, 0x00, 0x00,    /* "llab" ball palette */
    0x786F6E69u, 3, 0x20, 0x00,    /* "inox" ball strip   */
    0x73706565u, 3, 0x00, 0x20,    /* "eeps"              */
    0x6D6F6E79u, 3, 0x20, 0x20,    /* "ynom"              */
    0x696E6661u, 3, 0x00, 0x70,    /* "afni" Game Over caption -> (0,112) */
    0x676F7665u, 3, 0x80, 0x70,    /* "evog" Game Over plaque -> (128,112) */
    0x70617573u, 3, 0x40, 0x70,    /* "paus" pause plaque -> (64,112) */
    0x786F6E31u, 3, 0x00, 0xE0,    /* "1nox" XONIX outer-wall logo -> (0,224) */
    0x636F6D70u, 3, 0x80, 0x58,    /* "comp" COMPLETE slab -> (128,88) */
    0x67616D65u, 3, 0x00, 0xB8,    /* "game" GAME slab -> (0,184) */
    0x666E7432u, 4, 0x00, 0x00,    /* "2tnf" font      -> slot 4 */
    0
};

/* src: FUN_00420dc0 — pick the (rand&7)+1-th least-used of the twelve game
 * themes.  The counters live at DAT_0043e534 and start zeroed, so the first
 * pick is always one of themes 1..8 (index 0 is only reachable after wrap). */
static u32 s_themeUse[12];

int Game_PickTheme(void) {
    u32 minv = 1000, r, n, seen = 0;
    int i;
    for (i = 0; i < 12; i++) if (s_themeUse[i] < minv) minv = s_themeUse[i];
    r = Sound_Rand();
    n = (r & 7) + 1;
    i = 0;
    for (;;) {
        i++;
        if (i == 12) i = 0;
        if (s_themeUse[i] == minv) {
            seen++;
            if (seen >= n) break;
        }
    }
    s_themeUse[i]++;
    return i;
}

/* The original player ball is built by FUN_0041e730: a 12/16-segment UV
 * sphere (FUN_004020d0, radius .005) plus two lathe rings, all sampling the
 * slot-3 texture window x=32..62, y=0..8 (the "inox" strip).  Enemy balls
 * are separate meshes: FUN_0041f510 builds four UV spheres (radius .0048),
 * one per style, each sampling a 16x16 quadrant of the "llab" tile. */
static Mesh *s_playerMesh;static Mesh *s_enemyMesh[4];
static Mesh *s_mineMesh;
static Mesh *s_trailMesh;
static Mesh *s_trailHitMesh;
static Mesh *s_bandMesh;
static Mesh *s_pearlMesh;
static Mesh *s_pwMesh[6];
static float s_bandAngle;
static float s_bandBase[6 * 32];
static int s_bandVerts;
static Mesh *s_orbMesh;
static Mesh *s_orbTipMesh;
static float s_orbBob;
static Mesh *s_emitterMesh;
static Mesh *s_emitterTipMesh;
static float s_tipBase[6 * 64];
static int s_tipVerts;
static float s_emitterParts[128][6]; /* src: DAT_00579230 128x6 emitter spray pool */
static int G_544bf8;                 /* src: DAT_00544bf8 spray write cursor */
static int G_544bf0;               /* emitter tip spin index (src: DAT_00544bf0) */
static float s_ballCenterY;
static Mesh *s_deathMesh[6];
static Mesh *s_deathPlaque;
/* src: FUN_0041a1f0 terminal Game-Over plaque overlay (drawn between the
 * world pass and the entity pass while the watermark slides in). */
static int   s_plaqueOverlay;
static float s_plaqueCreep, s_plaqueSpin;
static float s_deathX[6], s_deathZ[6], s_deathClock[6];
static int s_deathActive[6];
static int s_deathCueCycle;        /* src: DAT_00579ea0 (persists across deaths) */
static float s_sceneDt;
static float s_deathGain = 255.0f;
/* Overlay wash (pause / quit-confirm): overrides Draw3DScene's default
 * terminal-countdown gains for the field pass, src FUN_0040bc90 calls. */
static int   s_sceneWashOn;
static float s_sceneWashR = 255.0f, s_sceneWashG = 255.0f, s_sceneWashB = 255.0f;

/* src: FUN_00415b80/FUN_00415cd0 sparkle pool (DAT_00547938, 96 x 6 floats)
 * and FUN_00416420/FUN_004164f0 firework pool (DAT_00540308, 6 groups of
 * 128 x 6 floats).  Both are screen-space particle quads after R3D_Flush. */
static float s_spark[96][6];
static float s_fw[6][128][6];
static Mesh *s_clearSlab, *s_gameSlab;   /* src: DAT_00579f28 / DAT_00579f3c */
static Mesh *s_pausePlaque;             /* src: DAT_00579efc (mesh index 2) */
static Mesh *s_introSlab;               /* src: Fun_0041b560 top-down intro slab */
static u32   s_digitBuf[256];           /* src: FUN_0040e510 direct outVerts block */
/* Scene pass gating (prelude vs regular intro vs gameplay). */
enum { SCENE_GAMEPLAY = 0, SCENE_INTRO_PRELUDE = 1, SCENE_INTRO = 2 };
static int   s_sceneMode = SCENE_GAMEPLAY;
/* src: FUN_0041df20 backdrop scroll phase (DAT_0057df7c/c4/94/ac). */
static float s_bgPhase, s_bgPhaseC4, s_bgPhase94, s_bgPhaseAC;
static void BackdropPhaseUpdate(float dt);
/* src: FUN_00420120 indices 4/6/7/8 — exit-confirm option plates
 * DAT_00579f38/A "10mg", DAT_00579f40/B "20mg", DAT_00579f44/C "30mg",
 * DAT_00579f48/D "40mg". */
static Mesh *s_optSlabA, *s_optSlabB, *s_optSlabC, *s_optSlabD;
static int s_clearCycle;                 /* src: DAT_00579e98 */
static int s_sparkSfxCycle;              /* src: DAT_00579e3c */
static DWORD s_sparkSfxTick;             /* src: DAT_00579e90 */

/* src: FUN_004165d0/FUN_00416660 — the burst at the end of the death
 * bounce is a 480-particle spray (three 160-particle colour batches:
 * green, red, white).  Positions/velocities are kept as six floats per
 * particle exactly like DAT_00544c38. */
#define DEATH_PARTS 480
static float s_deathPart[DEATH_PARTS][6];
static int   s_deathPartOn;

/* src: FUN_0041a1f0's bVar4 ghost: the player mesh is drawn a second time
 * at the impact point while it spirals upward. */
static int   s_dGhostOn;
static float s_dGhostX, s_dGhostY, s_dGhostZ;

/* src: FUN_00419f70/FUN_0041a0a0 — expanding additive ground-plane quad
 * at the hit point.  Four vertices starting at +-0.01 world units sample
 * the "rzvl" glow region (.75390625..99609375, .62890625..87109375) of
 * atlas slot 3; the quad grows by dt*.0002 and, once its half-size passes
 * .025, its vertex W fades by dt*.004 until it is removed.  Blend state is
 * D3D7 ONE+ONE (FUN_00405730(1)) and its own gains are the R/G/B colour. */
static int   s_ringOn;
static float s_ringX, s_ringY, s_ringZ, s_ringScale, s_ringAlpha;
static int   s_ringR, s_ringG, s_ringB;
static int   s_deathHitFx;      /* src: DAT_00579e94 (orange death flash) */

typedef struct {
    u32 vcount;
    float v[4][6];
    u32 rec[6];
} RingQuad;
static RingQuad s_ringQuad;

static void Shockwave_Start(float x, float y, float z, int r, int g, int b) {
    s_ringOn = 1;
    s_ringX = x; s_ringY = y; s_ringZ = z;
    s_ringScale = 0.01f;
    s_ringAlpha = 1.0f;
    s_ringR = r; s_ringG = g; s_ringB = b;
}

static void Shockwave_Update(float dt) {
    if (!s_ringOn) return;
    if (s_ringScale > 0.025f) s_ringAlpha -= dt * 0.004f;
    if (s_ringAlpha < 0.0f) { s_ringOn = 0; return; }
    s_ringScale += dt * 0.0002f;
}

/* Called at the end of the entity pass, after orb/emitter and before the
 * ball terrain decals, exactly like FUN_0041a0a0's placement in the frame. */
static void Shockwave_Draw3D(void) {
    float s, w;
    if (!s_ringOn) return;
    s = s_ringScale;
    w = s_ringAlpha;
    s_ringQuad.vcount = 4u;
    s_ringQuad.v[0][0] = -s;  s_ringQuad.v[0][1] = 0.0f; s_ringQuad.v[0][2] =  s;
    s_ringQuad.v[0][3] = 0.75390625f; s_ringQuad.v[0][4] = 0.62890625f; s_ringQuad.v[0][5] = w;
    s_ringQuad.v[1][0] =  s;  s_ringQuad.v[1][1] = 0.0f; s_ringQuad.v[1][2] =  s;
    s_ringQuad.v[1][3] = 0.99609375f; s_ringQuad.v[1][4] = 0.62890625f; s_ringQuad.v[1][5] = w;
    s_ringQuad.v[2][0] =  s;  s_ringQuad.v[2][1] = 0.0f; s_ringQuad.v[2][2] = -s;
    s_ringQuad.v[2][3] = 0.99609375f; s_ringQuad.v[2][4] = 0.87109375f; s_ringQuad.v[2][5] = w;
    s_ringQuad.v[3][0] = -s;  s_ringQuad.v[3][1] = 0.0f; s_ringQuad.v[3][2] = -s;
    s_ringQuad.v[3][3] = 0.75390625f; s_ringQuad.v[3][4] = 0.87109375f; s_ringQuad.v[3][5] = w;
    s_ringQuad.rec[0] = 4u; s_ringQuad.rec[1] = 0x00u;
    s_ringQuad.rec[2] = 0x2cu; s_ringQuad.rec[3] = 0x58u;
    s_ringQuad.rec[4] = 0x84u; s_ringQuad.rec[5] = 0u;
    R3D_SetTexture(3);
    R3D_SetBlendAdd(1);
    R3D_Gains((float)s_ringR, (float)s_ringG, (float)s_ringB);
    R3D_Draw((const float *)&s_ringQuad, s_ringX, s_ringY, s_ringZ);
    R3D_SetBlendAdd(0);
    /* FUN_0040bcc0/FUN_0040bcf0 save and restore the frame gains. */
    if (s_sceneWashOn) R3D_Gains(s_sceneWashR, s_sceneWashG, s_sceneWashB);
    else R3D_Gains(255.0f, s_deathGain, s_deathGain);
}

/* src: FUN_0040dbf0 particle quad — project the particle centre and blit a
 * flat screen-space quad of size (Win_W * .00053125)/depth sampling the
 * 16x16 cell at (240,32) of atlas slot 3.  Depth-cull passes the projection
 * gate at .001; the original clips against the four screen edge planes. */
static void DrawParticleQuadScaled(float x, float y, float z, int r, int g, int b,
                                   float sizeFactor) {
    float sx, sy, dep, size;
    int px, py, sz;
    if (!R3D_ProjectPoint(x, y, z, &sx, &sy, &dep)) return;
    size = (640.0f * Win_UIScale() * sizeFactor) / dep;
    px = (int)sx; py = (int)sy; sz = (int)size;
    if (px < -sz || py < -sz ||
        px > (int)Win_W() || py > (int)Win_H()) return;
    Win_DrawAtlasRectTint(3, 240, 32, 16, 16, px, py, sz, sz,
                          1.0f, r, g, b);
}

static void DrawParticleQuad(float x, float y, float z, int r, int g, int b) {
    DrawParticleQuadScaled(x, y, z, r, g, b, 0.00053125f);
}

/* src: FUN_00415960 particle impact burst (0x200 particles, color 0xff8f8f)
 * and FUN_00415a40 integration/draw.  Shared state: DAT_00579e88 count,
 * DAT_00579e8c life, DAT_00548328 particle arrays, DAT_00544b3c color. */
#define IMPACT_PARTS 512
static float s_impact[IMPACT_PARTS][6];
static int s_impactCount;
static int s_impactTimer;
static int s_impactRGB[3] = { 255, 143, 143 }; /* src: DAT_00544b3c */

static void ImpactBurst(float x, float y, float z) {
    s_impactRGB[0] = 255; s_impactRGB[1] = 143; s_impactRGB[2] = 143;
    int i;
    for (i = 0; i < IMPACT_PARTS; i++) {
        float *p = s_impact[i];
        float mag = (float)((int)(Sound_Rand() & 0xff) - 0x80) * 9e-07f;
        u32 ur = Sound_Rand();
        float ang = (float)((ur & 0xff) << 1) * 3.1415927f * 0.003921569f;
        u32 uv = Sound_Rand();
        p[0] = x; p[1] = y; p[2] = z;
        p[3] = cosf(ang) * mag;
        p[4] = (float)(uv & 0x7f) * 2e-07f + 0.00015f;
        p[5] = sinf(ang) * mag;
    }
    s_impactCount = IMPACT_PARTS;
    s_impactTimer = 0x9c4;
    SfxPlay(5);
}

static void ImpactUpdateDraw(float dt) {
    int i, n;
    if (s_impactCount <= 0) return;
    s_impactTimer -= (int)dt;
    if (s_impactTimer < 1) { s_impactTimer = 0; return; }
    n = s_impactCount;
    if (n > IMPACT_PARTS) n = IMPACT_PARTS;
    for (i = 0; i < n; i++) {
        float *p = s_impact[i];
        p[0] += p[3] * dt;
        p[2] += p[5] * dt;
        p[1] += p[4] * dt;
        p[4] -= dt * 3.5e-07f;
        DrawParticleQuadScaled(p[0], p[1], p[2],
                               s_impactRGB[0], s_impactRGB[1], s_impactRGB[2],
                               0.000625f);
    }
}

/* src: FUN_004155f0 — death-entry trail burst.  Unlike the hit-segment
 * variant below, this sprays every trail segment (no hit filter), leaves
 * the sound to the caller and only runs when the impact pool timer is below
 * 1000 at the moment of death. */
static void TrailDeathBurst(void) {
    int perHit, total = 0, i, j;
    if (g_trailCount == 0) return;
    perHit = 300 / g_trailCount;
    if (perHit > 40) perHit = 40;
    else if (perHit < 6) perHit = 6;
    for (i = 0; i < g_trailCount; i++) {
        for (j = 0; j < perHit; j++) {
            if (total < IMPACT_PARTS) {
                float *p = s_impact[total];
                u32 u;
                p[0] = (float)g_trail[i].x * 0.003125f + 0.40156f;
                p[1] = 0.001f;
                p[2] = (float)g_trail[i].y * 0.003125f + 0.40156f;
                u = Sound_Rand();
                p[3] = (float)((int)(u & 0xff) - 0x80) * 3e-07f;
                u = Sound_Rand();
                p[4] = (float)(u & 0x7f) * 1e-06f + 8e-05f;
                u = Sound_Rand();
                p[5] = (float)((int)(u & 0xff) - 0x80) * 3e-07f;
            }
            total++;
        }
    }
    s_impactTimer = 0x9c4;
    s_impactCount = (total > IMPACT_PARTS) ? IMPACT_PARTS : total;
    s_impactRGB[0] = 223; s_impactRGB[1] = 223; s_impactRGB[2] = 143;
}

/* src: FUN_004157a0 — trail-close impact burst.  Emits a spray at every
 * marked trail segment (colour 0xdfdf8f) into the shared impact pool.  The
 * original picks a particle count from the detail flag DAT_0043c07c (0 here:
 * low-detail 300/count clamped 6..40); positions use the trail cells. */
static void TrailCloseBurst(void) {
    int perHit, total = 0, i, j;
    if (g_trailCount == 0) return;
    perHit = 300 / g_trailCount;
    if (perHit > 40) perHit = 40;
    else if (perHit < 6) perHit = 6;
    for (i = 0; i < g_trailCount; i++) {
        if (!g_trail[i].hit) continue;
        for (j = 0; j < perHit; j++) {
            if (total < IMPACT_PARTS) {
                float *p = s_impact[total];
                u32 u;
                p[0] = (float)g_trail[i].x * 0.003125f + 0.40156f;
                p[1] = 0.001f;
                p[2] = (float)g_trail[i].y * 0.003125f + 0.40156f;
                u = Sound_Rand();
                p[3] = (float)((int)(u & 0xff) - 0x80) * 3e-07f;
                u = Sound_Rand();
                p[4] = (float)(u & 0x7f) * 1e-06f + 8e-05f;
                u = Sound_Rand();
                p[5] = (float)((int)(u & 0xff) - 0x80) * 3e-07f;
            }
            total++;
        }
    }
    if (total != 0) {
        s_impactCount = (total > IMPACT_PARTS) ? IMPACT_PARTS : total;
        s_impactTimer = 0x9c4;
        SfxPlay(5);
        s_impactRGB[0] = 223; s_impactRGB[1] = 223; s_impactRGB[2] = 143;
    }
}

/* src: FUN_00415b80 — sparkle burst fired per erased trail neighbour. */
static void SparkleBurst(int cx, int cy) {
    float fx = (float)cx * 0.003125f + 0.4f;
    float fz = (float)cy * 0.003125f + 0.4f;
    DWORD now = GetTickCount();
    int i, seeded = 0;
    if (now - s_sparkSfxTick > 0x14) {
        s_sparkSfxCycle = (s_sparkSfxCycle + 1) & 3;
        SfxPlayAt(0x1b + s_sparkSfxCycle, fx, 0.008f, fz, 0.5f);
        s_sparkSfxTick = now;
    }
    for (i = 0; i < 96 && seeded < 16; i++) {
        float *p = s_spark[i];
        u32 u4, u5, u6;
        if (p[1] >= 0.005f) continue;
        p[0] = fx;
        p[1] = 0.006f;
        p[2] = fz;
        u4 = Sound_Rand();
        u5 = Sound_Rand();
        u6 = Sound_Rand();
        p[3] = (float)((int)(u4 & 0xff) - 0x80) * 2e-07f;
        p[4] = (float)(u6 & 0x7f) * 5e-07f + 7e-05f;
        p[5] = (float)((int)(u5 & 0xff) - 0x80) * 2e-07f;
        seeded++;
    }
}

/* src: FUN_00415cd0 — sparkle integration and draw (gold 0xcfaf4f). */
static void SparklesUpdateDraw(float dt) {
    int i;
    for (i = 0; i < 96; i++) {
        float *p = s_spark[i];
        if (p[1] < 0.0f) {
            p[1] = -0.5f;
            continue;
        }
        p[0] += p[3] * dt;
        p[2] += p[5] * dt;
        p[1] += p[4] * dt;
        p[4] -= dt * 4e-07f;
        DrawParticleQuad(p[0], p[1], p[2], 207, 175, 79);
    }
}

/* src: FUN_00416420 — powerup break: reset its firework and seed 128
 * particles at the powerup position. */
static void FireworkBurst(int g) {
    float wx = g_pw[g].wx, hy = g_pw[g].height, wy = g_pw[g].wy;
    int i;
    g_pwBreak[g] = 0;
    for (i = 0; i < 128; i++) {
        float *p = s_fw[g][i];
        u32 u1, u2, u3;
        p[0] = wx; p[1] = hy; p[2] = wy;
        u1 = Sound_Rand();
        u2 = Sound_Rand();
        u3 = Sound_Rand();
        p[3] = (float)((int)(u1 & 0xff) - 0x80) * 4e-07f;
        p[4] = (float)(u2 & 0x7f) * 1e-06f;
        p[5] = (float)((int)(u3 & 0xff) - 0x80) * 4e-07f;
    }
    SfxPlayAt(0x0e, wx, hy, wy, 1.0f);
}

/* src: FUN_004164f0 — advance live fireworks (timer < 1000) and draw. */
static void FireworksUpdateDraw(float dt) {
    static const int col[6][3] = {
        { 255, 255, 143 }, { 143, 143, 255 }, { 255,  95,  95 },
        { 255, 255, 255 }, { 143, 255, 143 }, { 255, 143, 255 }
    };
    int g, i;
    for (g = 0; g < 6; g++) {
        if ((u32)g_pwBreak[g] >= 1000u) continue;
        g_pwBreak[g] += (int)dt;
        for (i = 0; i < 128; i++) {
            float *p = s_fw[g][i];
            p[0] += p[3] * dt;
            p[2] += p[5] * dt;
            p[1] += p[4] * dt;
            p[4] -= dt * 1e-07f;
            DrawParticleQuad(p[0], p[1], p[2],
                             col[g][0], col[g][1], col[g][2]);
        }
    }
}

static float BitsFloat(u32 b) { float f; memcpy(&f, &b, sizeof(f)); return f; }

static void BuildDeathMeshes(void) {
    static const u32 bits[6][10] = {
        {0xbbf5c28f,0,0xbb449ba6,0x3c75c28f,0x3bc49ba6,0x3a83126f,0x3b000000,0x3e7e0000,0x3e810000,0x3eaf0000},
        {0xbbf5c28f,0,0xbb449ba6,0x3c75c28f,0x3bc49ba6,0x3a83126f,0x3e810000,0x3eff0000,0x3e810000,0x3eaf0000},
        {0xbbf5c28f,0,0xbb449ba6,0x3c75c28f,0x3bc49ba6,0x3a83126f,0x3f008000,0x3f3f8000,0x3e810000,0x3eaf0000},
        {0xbbf5c28f,0,0xbb449ba6,0x3c75c28f,0x3bc49ba6,0x3a83126f,0x3f408000,0x3f7f8000,0x3e810000,0x3eaf0000},
        {0xbbf5c28f,0,0xbb449ba6,0x3c75c28f,0x3bc49ba6,0x3a83126f,0x3b000000,0x3e7e0000,0x3ee10000,0x3f078000},
        {0xbca3d70a,0,0xbb83126f,0x3d23d70a,0x3c03126f,0x3b000000,0x3eff0000,0x3eff0000,0x3eb10000,0x3edf0000}
    };
    int i,j;
    for (i=0;i<6;i++) {
        float p[10];
        for (j=0;j<10;j++) p[j]=BitsFloat(bits[i][j]);
        Mesh_Reset(); Mesh_EffectBox(p); s_deathMesh[i]=Mesh_Finalize(1);
        Mesh_TransformLight(s_deathMesh[i]);
        s_deathClock[i]=0.5f; s_deathActive[i]=0; s_deathX[i]=s_deathZ[i]=0;
    }
}

/* src: FUN_0041f700 — the six animated pickup meshes.  The small lathe
 * helpers are built once and appended into the per-type scratch exactly as
 * the decompile does; child meshes are raw (not light-baked) because the
 * parent gets its single light pass after finalize. */
static void BuildPowerupMeshes(void) {
    static const float coneHand[4] = { 0.0003125f, 0.004f, 0.00125f, 0.0f };
    static const float coneBody[4] = { 0.0008333333f, 0.0075f, 0.0008333333f, 0.0f };
    static const float sweepPts[10] = {
        0.003f, 0.0005f, 0.0045f, 0.0005f, 0.0045f, -0.0005f,
        0.003f, -0.0005f, 0.003f, 0.0005f
    };
    static const float smallPts[6] = {
        0.0000625f, 0.0021f, 0.000625f, 0.002f, 0.0016666667f, 0.0f
    };
    static const float heartPts[24] = {
         0.0f,  3.0f,  2.0f,  5.0f,  4.0f,  5.0f,  5.0f,  3.0f,
         4.0f,  0.0f,  0.1f, -5.0f, -0.1f, -5.0f, -4.0f,  0.0f,
        -5.0f,  3.0f, -4.0f,  5.0f, -2.0f,  5.0f,  0.0f,  3.0f
    };
    static const float clockRing[10] = {
        0.0045f, 0.00075f, 0.0055f, 0.00075f, 0.0055f, -0.00075f,
        0.0045f, -0.00075f, 0.0045f, 0.00075f
    };
    static const float slowRing[10] = {
        0.0045f, 0.0005f, 0.0055f, 0.0005f, 0.0055f, -0.0005f,
        0.0045f, -0.0005f, 0.0045f, 0.0005f
    };
    static const float coinProf[4] = { 0.005f, 0.000625f, 0.005f, -0.000625f };
    Mat10 mt;
    Mesh *hand, *body, *sweep, *small;

    Mesh_Reset();
    Mesh_Lathe(coneHand, 2, 0.0f, 0.0f, 4,
               0.19921875f, 0.19921875f, 0.05859375f, 0.05859375f, 1.0f);
    hand = Mesh_Finalize(1);

    Mesh_Reset();
    Mesh_Lathe(coneBody, 2, 0.0f, 0.0f, 6,
               0.22265625f, 0.22265625f, 0.05859375f, 0.05859375f, 1.0f);
    body = Mesh_Finalize(1);

    Mesh_Reset();
    Mesh_Sweep(sweepPts, 5, -2.5132742f, 1.5707964f, 8,
               2.3561945f, 2.3561945f,
               0.234375f, 0.234375f, 0.05859375f, 0.05859375f, 1.0f);
    sweep = Mesh_Finalize(1);

    Mesh_Reset();
    Mesh_Lathe(smallPts, 3, 0.0f, 0.0f, 8,
               0.234375f, 0.234375f, 0.05859375f, 0.05859375f, 1.0f);
    small = Mesh_Finalize(1);

    /* 0: score coin — the $ face from ynom, built by FUN_0041f700's
     * iVar3==0 branch.  (The old build used the clock's white hand cone
     * here, which is why type 0 looked like a tiny invisible speck.) */
    Mesh_Reset();
    Mesh_Lathe(coinProf, 2, 0.0f, 0.0f, 14,
               0.126953125f, 0.126953125f, 0.126953125f, 0.126953125f, 1.0f);
    Mesh_Disc(14, 0.0f, 0.000625f, 0.0f, 0.005f,
              0.1875f, 0.1875f, 0.060546875f, 0);
    Mesh_Disc(14, 0.0f, -0.000625f, 0.0f, 0.005f,
              0.1875f, 0.1875f, 0.060546875f, 1);
    s_pwMesh[0] = Mesh_Finalize(1);

    /* 1: clock — two white hands plus the cyan ring. */
    Mesh_Reset();
    Mat_Identity(mt); Mat_RotateX(mt, -0x200);
    Mesh_Append(hand, mt, 0.0f, 0.0f, 0.0f);
    Mat_Identity(mt); Mat_RotateZ(mt, 0x200);
    Mesh_Append(hand, mt, 0.0f, 0.0f, 0.0f);
    Mesh_Lathe(clockRing, 5, 2.3561945f, 2.3561945f, 12,
               0.189453125f, 0.236328125f, 0.03515625f, 0.03515625f, 1.0f);
    s_pwMesh[1] = Mesh_Finalize(1);

    /* 2: red heart, extruded twelve-point outline. */
    Mesh_Reset();
    Mesh_Extrude(heartPts, 12, 2.3561945f, 0.7853982f, -1.0f, 1.0f,
                 0.2421875f, 0.0546875f, 0.0011f);
    s_pwMesh[2] = Mesh_Finalize(1);

    /* 3: slow/bad coin — the red exclamation disc from eeps, using the
     * FUN_0041f700 iVar3==3 UV window (profile U/V .001953/.126953,
     * face centre .0625/.1875).  This was previously another $ coin. */
    Mesh_Reset();
    Mesh_Lathe(coinProf, 2, 0.0f, 0.0f, 14,
               0.001953125f, 0.001953125f, 0.126953125f, 0.126953125f, 1.0f);
    Mesh_Disc(14, 0.0f, 0.000625f, 0.0f, 0.005f,
              0.0625f, 0.1875f, 0.060546875f, 0);
    Mesh_Disc(14, 0.0f, -0.000625f, 0.0f, 0.005f,
              0.0625f, 0.1875f, 0.060546875f, 1);
    s_pwMesh[3] = Mesh_Finalize(1);

    /* 4: snail/slow — three rotated cylinder segments plus its rim. */
    Mesh_Reset();
    Mat_Identity(mt); Mat_RotatePairs(mt, -0x200); Mat_RotateY(mt, 0x34c);
    Mesh_Append(body, mt, -0.0002f, 0.0f, -0.004f);
    Mat_RotateY(mt, 0x168);
    Mesh_Append(body, mt, 0.0002f, 0.0f, -0.004f);
    Mat_Identity(mt); Mat_RotateZ(mt, -0x200); Mat_Scale9(mt, 0.7f);
    Mesh_Append(body, mt, -0.00235f, 0.0f, 0.0005f);
    Mesh_Lathe(slowRing, 5, 2.3561945f, 2.3561945f, 12,
               0.22265625f, 0.22265625f, 0.046875f, 0.046875f, 1.0f);
    s_pwMesh[4] = Mesh_Finalize(1);

    /* 5: question mark — two small heads and the magenta sweep. */
    Mesh_Reset();
    Mat_Identity(mt); Mat_RotatePairs(mt, -0x200); Mat_Scale9(mt, 0.8f);
    Mesh_Append(small, mt, 0.0f, 0.0f, 0.00145f);
    Mat_Identity(mt); Mat_RotatePairs(mt, -0x200);
    Mesh_Append(small, mt, 0.0f, 0.0f, 0.006f);
    Mat_Identity(mt); Mat_RotatePairs(mt, 0);
    Mesh_Append(sweep, mt, 0.0f, 0.0f, -0.0035f);
    s_pwMesh[5] = Mesh_Finalize(1);

    for (int i = 0; i < 6; i++) Mesh_TransformLight(s_pwMesh[i]);
    free(hand); free(body); free(sweep); free(small);
}

static void BuildBallMesh(void) {
    static const float prof[18] = {
        0.000000f, -1.000000f,
        0.382683f, -0.923880f,
        0.707107f, -0.707107f,
        0.923880f, -0.382683f,
        1.000000f,  0.000000f,
        0.923880f,  0.382683f,
        0.707107f,  0.707107f,
        0.382683f,  0.923880f,
        0.000000f,  1.000000f
    };
    /* src: FUN_0041e730 — the player is ONE composite body.  The sphere
     * shell is appended twice at baked heights (0.0075 unrotated, 0.00505
     * rotated PI about X), followed by the collar lathe at 0.0125..0.015
     * and the two belt lathes at 0.005..0.0075.  Drawing the bare sphere at
     * the player origin (the old port) left the belt and bow floating far
     * above it, producing the "plus sign" bug. */
    {
        static const float collarProf[6] = { 0.01f, 3.0f, 0.2f, 2.9f, 0.2f, 2.5f };
        static const float ringA[4] = { 0.7f, 1.5f, 0.7f, 1.0f };
        static const float ringB[4] = { 0.7f, 1.0f, 1.02f, 1.0f };
        Mat10 ident, flip;
        Mesh *shell;

        Mesh_Reset();
        Mesh_HemiSphere(12, 0.005f,
                        0.126953f, 0.154297f, 0.001953f, 0.029297f);
        shell = Mesh_Finalize(1);

        Mat_Identity(ident);
        Mat_Identity(flip);
        Mat_RotatePairs(flip, 0x400);        /* src FUN_004011d0(pi): y/z */

        Mesh_Reset();
        Mesh_Lathe(collarProf, 3, 0.7853982f, 0.0f, 6,
                   0.126953f, 0.154297f, 0.033203125f, 0.060546875f, 0.005f);
        Mesh_Append(shell, ident, 0.0f, 0.0075f, 0.0f);   /* src 0x3bf5c28f */
        Mesh_Append(shell, flip,  0.0f, 0.00505f, 0.0f);  /* src 0x3ba57a78 */
        /* src: FUN_00402a00 ringA.  This is the low red belt visible on the
         * original player.  FUN_0041e730 also creates a second flat lathe
         * (profile 0.7,1.0,1.02,1.0 at 90/90 degrees); its thin annulus
         * protrudes just past the sphere and renders as a detached red hoop
         * around the ball, which the real player does not have.  RingA alone
         * reproduces the authentic belt, so the flat lathe is omitted. */
        Mesh_Lathe(ringA, 2, 0.0f, 0.0f, 12,
                   0.158203f, 0.185547f, 0.001953f, 0.029297f, 0.005f);
        Mesh_Lathe(ringB, 2, 1.5707964f, 1.5707964f, 12,
                   0.158203f, 0.185547f, 0.001953f, 0.029297f, 0.005f);
        s_playerMesh = Mesh_Finalize(1);
        Mesh_TransformLight(s_playerMesh);
    }
    /* src: FUN_0041e730 — two FUN_00402d80 sweeps make the white bow-tie
     * above the player: 0..30 degrees and 180..210 degrees, flat ribbon at
     * y=0.014 after the .005 scale, UV .126953-.154297/.033203-.060547. */
    {
        static const float bandProf[4] = { 0.2f, 2.8f, 1.6f, 2.8f };
        Mesh_Reset();
        Mesh_Sweep(bandProf, 2, 0.0f, 0.5235988f, 2, 1.5707964f, 1.5707964f,
                   0.126953f, 0.154297f, 0.033203125f, 0.060546875f, 0.005f);
        Mesh_Sweep(bandProf, 2, 3.1415927f, 3.6651914f, 2,
                   1.5707964f, 1.5707964f,
                   0.126953f, 0.154297f, 0.033203125f, 0.060546875f, 0.005f);
        s_bandMesh = Mesh_Finalize(1);
        Mesh_TransformLight(s_bandMesh);
        s_bandVerts = (int)Mesh_VCount(s_bandMesh);
        if (s_bandVerts > 32) s_bandVerts = 32;
        memcpy(s_bandBase, Mesh_OutVerts(s_bandMesh) + 1,
               (size_t)s_bandVerts * 6 * sizeof(float));
        s_bandAngle = 0.0f;
    }
    /* src: FUN_0041e730 — FUN_00401750(8, .0018, ...): the four tiny orbit
     * pearls drawn by FUN_0041eaa0 at +/-cos/sin(angle)*radius, y+0.006.
     * They sample a single atlas texel (.2421875,.03515625). */
    {
        Mesh_Reset();
        Mesh_Lathe(prof, 9, -1.5707964f, 1.5707964f, 8,
                   0.2421875f, 0.2421875f, 0.03515625f, 0.03515625f, 0.0018f);
        s_pearlMesh = Mesh_Finalize(1);
        Mesh_TransformLight(s_pearlMesh);
    }
    /* Enemy balls (src: FUN_0041f510): four distinct UV spheres, radius
     * .0048.  The original builds an 8-point profile that stops just short
     * of the poles (angle 1.5707964 - i*0.4430847 - 0.02), then revolves it
     * with 14 segments and endpoints +pi/2 / -pi/2.  A pole-to-pole profile
     * leaves a large open ring at the bottom when the degenerate pole quads
     * are culled, which showed as dark "holes" on the balls. */
    {
        float ballProf[16];
        static const float u0[4] = { 0.001953f, 0.001953f, 0.064453f, 0.064453f };
        static const float u1[4] = { 0.060547f, 0.060547f, 0.123047f, 0.123047f };
        static const float v0[4] = { 0.001953f, 0.064453f, 0.001953f, 0.064453f };
        static const float v1[4] = { 0.060547f, 0.123047f, 0.060547f, 0.123047f };
        int s, bi;

        for (bi = 0; bi < 8; bi++) {
            float a = 1.5707964f - (float)bi * 0.4430847f - 0.02f;
            ballProf[bi * 2]     = cosf(a);
            ballProf[bi * 2 + 1] = sinf(a);
        }
        for (s = 0; s < 4; s++) {
            Mesh_Reset();
            Mesh_Lathe(ballProf, 8, 1.5707964f, -1.5707964f, 16,
                       u0[s], u1[s], v0[s], v1[s], 0.0048f);
            s_enemyMesh[s] = Mesh_Finalize(1);
            Mesh_TransformLight(s_enemyMesh[s]);
        }
    }

    /* Trail beads (src: FUN_0041f390): two small lathes, one for a normal
     * trail segment and one for a hit segment.  They are separate from the
     * mine model; the original draws them from DAT_0057e2a0 / DAT_0057e0ac. */
    {
        static const float trailProf[6] = { 0.01f, 1.0f, 0.2f, 0.7f, 0.2f, 0.0f };
        static const float hitProf[6] = { 0.01f, 1.5f, 0.2f, 0.7f, 0.2f, 0.0f };
        Mesh_Reset();
        Mesh_Lathe(trailProf, 3, 0.7853982f, 0.0f, 4,
                   0.158203125f, 0.16015625f, 0.033203125f, 0.060546875f,
                   0.0055f);
        s_trailMesh = Mesh_Finalize(1);
        Mesh_TransformLight(s_trailMesh);

        Mesh_Reset();
        Mesh_Lathe(hitProf, 3, 0.7853982f, 0.0f, 4,
                   0.181640625f, 0.185546875f, 0.033203125f, 0.060546875f,
                   0.006f);
        s_trailHitMesh = Mesh_Finalize(1);
        Mesh_TransformLight(s_trailHitMesh);
    }

    /* src: FUN_0041ec00 — the real mine is a small UV sphere with one top
     * spike and three rings of appended spikes (4 upper, 8 equatorial,
     * 4 lower).  The old port used the FUN_0041f390 trail bead and magenta
     * gains, which read as tiny pink pins on the terrain. */
    {
        static const float mineProf[4] = { 0.01f, 1.2f, 0.3f, 0.0f };
        static const float sphereProf[18] = {
            0.0f, 1.0f,
            0.3826834f, 0.9238795f,
            0.7071068f, 0.7071068f,
            0.9238795f, 0.3826834f,
            1.0f, 0.0f,
            0.9238795f, -0.3826834f,
            0.7071068f, -0.7071068f,
            0.3826834f, -0.9238795f,
            0.0f, -1.0f
        };
        Mesh *spike;
        Mat10 mt;
        int k;

        Mesh_Reset();
        Mesh_Lathe(mineProf, 2, 0.5235988f, 0.5235988f, 4,
                   0.2265625f, 0.2265625f, 0.001953125f, 0.029296875f,
                   0.002f);
        spike = Mesh_Finalize(1);

        Mesh_Reset();
        Mesh_Lathe(sphereProf, 9, 1.5707964f, -1.5707964f, 8,
                   0.189453125f, 0.2177734375f, 0.001953125f, 0.029296875f,
                   0.0033f);

        /* top spike */
        Mat_Identity(mt);
        Mesh_Append(spike, mt, 0.0f, 0.003f, 0.0f);

        /* four spikes tilted 45 degrees up */
        for (k = 0; k < 4; k++) {
            float a = (float)k * 1.5707964f;
            Mat_Identity(mt);
            Mat_RotateZ(mt, 0xffffff00);      /* -45 deg */
            Mat_RotateY(mt, k * 0x200);
            Mesh_Append(spike, mt,
                        cosf(a) * 0.0021213203f,
                        0.0021213203f,
                        sinf(a) * 0.0021213203f);
        }

        /* eight spikes around the equator */
        for (k = 0; k < 8; k++) {
            float a = (float)k * 0.7853982f;
            Mat_Identity(mt);
            Mat_RotateZ(mt, 0xfffffe00);      /* -90 deg */
            Mat_RotateY(mt, k * 0x100);
            Mesh_Append(spike, mt,
                        cosf(a) * 0.003f, 0.0f, sinf(a) * 0.003f);
        }

        /* four spikes tilted 45 degrees down */
        for (k = 0; k < 4; k++) {
            float a = (float)k * 1.5707964f;
            Mat_Identity(mt);
            Mat_RotateZ(mt, 0xfffffd00);      /* -135 deg */
            Mat_RotateY(mt, k * 0x200);
            Mesh_Append(spike, mt,
                        cosf(a) * 0.0021213203f,
                        -0.0021213203f,
                        sinf(a) * 0.0021213203f);
        }

        s_mineMesh = Mesh_Finalize(1);
        Mesh_TransformLight(s_mineMesh);
        free(spike);
    }

    /* Powerups: FUN_0041f700's six distinct animated meshes. */
    BuildPowerupMeshes();
    /* Homing orb (src: FUN_0041ef30): a 7-point outer shell lathe plus
     * eight copies of the 30-degree cone appended at 45-degree steps
     * (each cone first rotated -90 degrees about Z, then by i*45 about Y,
     * and translated to ring radius .0056).  The compound is spun per
     * frame by G_544c14 (FUN_00401160) before its light pass, so no light
     * bake here.  The tip is FUN_004020d0's tiny solid-texel sphere. */
    {
        static const float orbProf[4] = { 0.01f, 1.0f, 0.3f, 0.0f };
        static const float orbTipProf[10] = {
            0.0f, 1.0f, 0.7071f, 0.7071f, 1.0f, 0.0f,
            0.7071f, -0.7071f, 0.0f, -1.0f
        };
        float shell[14];
        Mesh *cone;
        int i;
        for (i = 0; i < 7; i++) {
            float th = 1.5707964f - (float)i * 0.3926991f;
            shell[2 * i]     = 2.0f * (float)cos(th - 0.012271847f);
            shell[2 * i + 1] = (float)sin(th - 0.049087387f);
        }
        Mesh_Reset();
        Mesh_Lathe(orbProf, 2, 0.5235988f, 0.5235988f, 4,
                   0.2265625f, 0.2265625f, 0.001953f, 0.029297f, 0.003f);
        cone = Mesh_Finalize(1);

        Mesh_Reset();
        Mesh_Lathe(shell, 7, 1.5707964f, -1.5707964f, 10,
                   0.189453f, 0.217773f, 0.064453f, 0.091797f, 0.003f);
        for (i = 0; i < 8; i++) {
            Mat10 mt;
            float a = (float)i * 0.7853982f;
            Mat_Identity(mt);
            Mat_RotateZ(mt, 0x600);        /* -0x200 = -90 degrees */
            Mat_RotateY(mt, i * 0x100);    /* i*45 degrees */
            Mesh_Append(cone, mt,
                        (float)cos(a) * 0.0056f, 0.0f,
                        (float)sin(a) * 0.0056f);
        }
        s_orbMesh = Mesh_Finalize(1);

        Mesh_Reset();
        Mesh_Lathe(orbTipProf, 5, -1.5707964f, 1.5707964f, 12,
                   0.12890625f, 0.12890625f, 0.06640625f, 0.06640625f,
                   0.002f);
        s_orbTipMesh = Mesh_Finalize(1);
        Mesh_TransformLight(s_orbTipMesh);
    }
    /* Drifting trail emitter (src: FUN_0041f180): the static saucer
     * DAT_005b0430 (9-pt lathe) and the self-spinning tip cone
     * DAT_0057e298 (2-pt cone, 4 segments) that pulses and bobs.  The 8
     * radial fin quads decorating the tip are omitted (sub-pixel at this
     * scale). */
    {
        static const float emProf[18] = {
            0.01f, 1.5f, 1.0f, 1.0f, 1.0f, 0.99f, 1.0f, 0.5f, 0.99f, 0.49f,
            0.2f, 0.0f, 1.0f, -0.49f, 1.0f, -0.5f, 0.7f, -1.0f
        };
        static const float tipProf[4] = { 0.01f, 2.0f, 0.3f, 0.0f };
        Mesh_Reset();
        Mesh_Lathe(emProf, 9, 1.5707964f, -0.7853982f, 10,
                   0.18945f, 0.21777f, 0.11133f, 0.12305f, 0.004f);
        s_emitterMesh = Mesh_Finalize(1);
        Mesh_TransformLight(s_emitterMesh);

        Mesh_Reset();
        Mesh_Lathe(tipProf, 2, 0.5235988f, 0.5235988f, 4,
                   0.24609375f, 0.24609375f, 0.001953f, 0.029297f, 0.003f);
        s_emitterTipMesh = Mesh_Finalize(1);
        Mesh_TransformLight(s_emitterTipMesh);
        s_tipVerts = (int)Mesh_VCount(s_emitterTipMesh);
        if (s_tipVerts > 64) s_tipVerts = 64;
        memcpy(s_tipBase, Mesh_OutVerts(s_emitterTipMesh) + 1,
               (size_t)s_tipVerts * 6 * sizeof(float));
        G_544bf0 = 0;
    }
    s_ballCenterY = 0.00505f - 0.00768f;
    BuildDeathMeshes();
}

/* src: FUN_00417060 — the per-game constants (difficulty, level count) */
void Game_Init(float diffScale, int levelCount) {
    int i;
    ViewRecordsReset();
    g_diffScale = diffScale;
    g_levelCount = levelCount;
    g_levelNo = 0;
    G_78374 = 0;
    g_lives = 3;
    g_score = 0;
    G_78348 = 0x3c;
    G_78390 = 0.03f;
    G_783a8 = 0.5f;
    G_783ac = 0.1030000f;
    G_783b0 = 0.35f;
    G_783b8 = 0;
    G_783bc = (int)0xfffffed2u;  /* -302 (decompile default) */
    G_78400 = G_78404 = G_78408 = G_7840c = 0;
    G_78410 = G_78414 = 0;
    G_7834c = 1.0f;
    G_783d4 = 0.0f; G_783e0 = G_783e4 = G_783e8 = G_783ec = 0.0f;
    G_7842c = G_78430 = 0.0f; G_78434 = 0.03f;
    G_78438 = 0; G_7843c = 0.0f; G_78440 = 0;
    G_78d20 = 0.0f; G_536118 = 1.0f;
    G_544b70 = 0;
    for (i = 0; i < 6; i++) { g_pw[i].loopCh = 0; g_pwBreak[i] = 0; }
    for (i = 0; i < 96; i++) s_spark[i][1] = -0.5f;
    s_sparkSfxCycle = 0;
    s_sparkSfxTick = 0;
    s_clearCycle = 0;
    g_trailLoop = 0; g_warnLoop = 0;
    g_ballCount = 0; g_mineCount = 0; g_trailCount = 0;
    Sound_ListenerInit(3.1415927f, 1.5f, 0.1f);   /* src: FUN_0040a090(pi,1.5,.1) */
    Sound_ListenerOrient(0, 0xfffffed2u, 0);      /* src: FUN_0040a110(0,-302,0)  */
    R3D_SetFade(1.0f);
    R3D_Light(0.7853981f, -0.7853981f, 0.8f, 0.2f);
    Atlas_BindList(s_hudAtlas);
    BuildBallMesh();
    G_hudTime = 0;
    G_hudScore = 0;
    G_hudPulse = 0;
}

/* src: FUN_00413a80 — homing-orb constants from level param 5 */
static void BallSpeedInit(int p5) {
    G_544c00 = 0.5f;
    G_544c04 = 0.25f;
    G_544c08 = 0.5f;
    G_544c10 = 1.0f;
    G_544c0c = (float)p5 * 2e-06f;
    G_544c24 = 0.0f;
}

/* src: FUN_00413460 — drifting trail emitter setup from level param 6 */
static void TrailEmitterInit(int p6) {
    int r;
    G_544bec = (float)(Sound_Rand() & 0x1f) * 0.0008f + 0.04f;
    G_544be0 = (float)p6 * 2e-06f;
    G_544bd8 = (float)(Sound_Rand() & 0x1f) * 0.0032258064f + 0.45f;
    G_544bdc = (float)(Sound_Rand() & 0x1f) * 0.0032258064f + 0.45f;
    G_544be4 = 0.0f; G_544be8 = 0.0f;
    r = Sound_Rand() & 3;
    if (r == 0)      { G_544be4 =  G_544be0; }   /* src: FUN_00413460 mirror table */
    else if (r == 1) { G_544be4 = -G_544be0; }
    else if (r == 2) { G_544be8 =  G_544be0; }
    else             { G_544be8 = -G_544be0; }
    G_544bf4 = 0.0f;
    G_544bfc = 0;
    memset(s_emitterParts, 0, sizeof(s_emitterParts));
}

/* ------------------------------------------------------------------ entities */

/* src: FUN_00414100 — visual matrix/spin update.  The original keeps a
 * direction-dependent tilt matrix beside each ball.  The collision fields
 * remain [0..3]; this matrix is consumed only by the 3D draw pass. */
static void BallCalc(int idx) {
    EnemyBall *b;
    int a;
    if (idx < 0 || idx >= MAX_BALLS) return;
    b = &g_ball[idx];
    a = (int)(atan2f(b->vy, b->vx) * (2048.0f / 6.28318530718f));
    b->angle = a;
    Mat_Identity(g_ballMatrix[idx]);
    /* FUN_00414100 composes RotateY(-angle), RotateZ(spin), RotateY(angle).
     * The level balls have no persistent spin at rest, so retain the two
     * direction rotations; this produces the same lean into a wall turn and
     * avoids the old camera-facing, motionless sphere. */
    Mat_RotateY(g_ballMatrix[idx], -a);
    Mat_RotateZ(g_ballMatrix[idx], b->spin);
    Mat_RotateY(g_ballMatrix[idx], a);
    g_ballMatrixValid[idx] = 1;
}

/* src: FUN_004141d0 — enemy ball init */
static void BallInit(int groupA, int groupB, float radius) {
    int group, n, i;
    radius *= 2.0f;
    g_ballCount = 0;
    memset(g_ballMatrixValid, 0, sizeof(g_ballMatrixValid));
    for (group = 0; group < 2; group++) {
        n = group == 0 ? groupA : groupB;
        for (i = 0; i < n && g_ballCount < MAX_BALLS; i++) {
            EnemyBall *b = &g_ball[g_ballCount];
            u32 u1 = Sound_Rand();
            u32 u2 = Sound_Rand();
            float a = (float)(u2 & 3) * 1.5707964f
                    + ((float)(u1 & 0x1f) * 0.024543693f + 0.3926991f);
            int x = 0, y = 0, k, ok;
            /* src: angle first, then one cell-selection retry loop that
             * restarts on border margin, nearby obstacle or nearby ball. */
            do {
                int gx, gy, blocked;
                ok = 1;
                x = (int)(Sound_Rand() & 0x3f);
                y = (int)(Sound_Rand() & 0x3f);
                if (x < 4 || x > 59 || y < 4 || y > 59) { ok = 0; continue; }
                blocked = 0;
                for (gy = 1; gy < 0x3f && !blocked; gy++) {
                    for (gx = 1; gx < 0x3f; gx++) {
                        if (g_cell[gy * 64 + gx] != 0 &&
                            (gx - x) * (gx - x) + (gy - y) * (gy - y) < 16) {
                            blocked = 1;
                            break;
                        }
                    }
                }
                if (blocked) { ok = 0; continue; }
                for (k = 0; k < g_ballCount; k++) {
                    float dx = g_ball[k].cellX - (float)x;
                    float dy = g_ball[k].cellY - (float)y;
                    if (dx * dx + dy * dy < 25.0f) { ok = 0; break; }
                }
            } while (!ok);
            b->cellX = (float)x;
            b->cellY = (float)y;
            b->vx = cosf(a) * radius;
            b->vy = sinf(a) * radius;
            /* src consumes two speed RNG calls; the second store wins. */
            (void)Sound_Rand();
            b->speed = group == 0 ? (int)(Sound_Rand() & 1)
                                  : 2 + (int)(Sound_Rand() & 1);
            b->angle = 0; b->spin = 1; b->spinF = 1.0f;
            b->worldX = b->cellX * 0.2f / 64.0f + 0.4f;
            b->worldY = b->cellY * 0.2f / 64.0f + 0.4f;
            BallCalc(g_ballCount);
            g_ballCount++;
        }
    }
}

/* src: FUN_00414e00 — mine init */
static void MineInit(int count, float speed) {
    int i, sign = 1;
    if (count > MAX_MINES) count = MAX_MINES;
    g_mineCount = count;
    for (i = 0; i < count; i++) {
        Mine *m = &g_mine[i];
        float a = 0.7853982f + (float)((int)(Sound_Rand() & 0x1f) - 15) * 0.02f;
        sign = -sign;
        m->x = 32.0f; m->y = 65.0f;
        m->timer = (float)i * 0.2f + 0.5f;
        m->vx = cosf(a) * (2.0f * speed) * (float)sign;
        m->vy = sinf(a) * (2.0f * speed);
        m->wx = 1.0f; m->wy = 0.0f;
    }
}

/* src: FUN_00414ec0 — reset mines to the launcher row */
static void MineReset(void) {
    int i;
    for (i = 0; i < g_mineCount; i++) {
        g_mine[i].x = 32.0f;
        g_mine[i].y = 65.0f;
        g_mine[i].timer = (float)i * 0.2f + 0.1f;
    }
}

/* src: FUN_00414f10 — mine cell probe */
static int MineBlocked(float x, float y) {
    if (x < -4.0f || x > 67.0f || y < -4.0f || y > 67.0f) return 1;
    if (x > 0.0f && x < 63.0f && y > 0.0f && y < 63.0f) {
        int cx = RoundI(x), cy = RoundI(y);
        if (GridAt(cx, cy) != 0x20) return 1;
    }
    return 0;
}

static DWORD s_mineSfxTick;   /* src: _DAT_00579e44 */

/* src: FUN_00414f80 — mine update */
static void MinesUpdate(float dt) {
    int i, j;
    for (i = 0; i < g_mineCount; i++) {
        Mine *m = &g_mine[i];
        int lastOldX, lastOldY;
        if (m->timer > 0.0f) {
            m->timer -= dt * 0.0001f;
            m->wx = m->x * 0.2f / 64.0f + 0.4f;
            m->wy = m->y * 0.2f / 64.0f + 0.4f;
            continue;
        }
        m->timer = 0.0f;
        for (j = i + 1; j < g_mineCount; j++) {
            Mine *o = &g_mine[j];
            float dx, dy;
            if (o->timer != 0.0f) continue;
            dx = o->x - m->x; dy = o->y - m->y;
            if (dx * dx + dy * dy < 6.0f) {
                if (o->x <= m->x) {
                    float d = o->vx - m->vx;
                    if (d > 0.0f) { o->vx -= d; m->vx += d; }
                } else {
                    float d = o->vx - m->vx;
                    if (d < 0.0f) { o->vx -= d; m->vx += d; }
                }
                if (o->y <= m->y) {
                    float d = o->vy - m->vy;
                    if (d > 0.0f) { o->vy -= d; m->vy += d; }
                } else {
                    float d = o->vy - m->vy;
                    if (d < 0.0f) { o->vy -= d; m->vy += d; }
                }
                { DWORD now = GetTickCount();
                  if ((int)(now - s_mineSfxTick) > 0x32)
                      SfxPlayAt(1, m->wx, 0.009f, m->wy, 1.0f);
                }
            }
        }
        lastOldX = RoundI(m->x);
        lastOldY = RoundI(m->y);
        {
            float t;
            for (t = 0.0f; t < dt; t += 2.0f) {
                int oldX = RoundI(m->x), oldY = RoundI(m->y);
                int newX = RoundI(m->x + m->vx * G_7834c);
                int newY = RoundI(m->y + m->vy * G_7834c);
                lastOldX = oldX;
                lastOldY = oldY;
                if ((newX != oldX || newY != oldY) && MineBlocked((float)newX, (float)newY)) {
                    if (newX != oldX && newY == oldY) {
                        m->vx = -m->vx;
                    } else if (newX == oldX && newY != oldY) {
                        m->vy = -m->vy;
                    } else if (!MineBlocked((float)oldX, (float)newY)) {
                        m->vx = -m->vx;
                    } else if (!MineBlocked((float)newX, (float)oldY)) {
                        m->vy = -m->vy;
                    } else {
                        m->vx = -m->vx; m->vy = -m->vy;
                    }
                    {
                        DWORD now = GetTickCount();
                        if ((int)(now - s_mineSfxTick) > 0x32)
                            SfxPlayAt(0, m->wx, 0.009f, m->wy, 0.5f);
                        s_mineSfxTick = now;
                    }
                }
                m->x += m->vx * G_7834c;
                m->y += m->vy * G_7834c;
            }
        }
        /* src rechecks the last substep's old cell, not the final float pos. */
        if (MineBlocked((float)lastOldX, (float)lastOldY)) {
            m->x = 32.0f; m->y = 65.0f;
            m->timer = (float)i * 0.2f + 0.1f;
            ImpactBurst(m->wx, 0.01f, m->wy);
        }
        /* FUN_00414f80 decrements the height only while it is above 0;
         * once landed it stays clamped at 0. */
        m->wx = m->x * 0.2f / 64.0f + 0.4f;
        m->wy = m->y * 0.2f / 64.0f + 0.4f;
    }
    G_783e0 += dt * 0.005f * G_7834c;
    while (G_783e0 > 6.2831853f) G_783e0 -= 6.2831853f;
}

/* src: FUN_00414540 — OR the eight neighbouring cells */
static int GridProbe(int x, int y) {
    int k, b = 0;
    for (k = 0; k < 8; k++) {
        static const int dx[8] = { -1, 0, 1, -1, 1, -1, 0, 1 };
        static const int dy[8] = { -1, -1, -1, 0, 0, 1, 1, 1 };
        b |= GridAt(x + dx[k], y + dy[k]);
    }
    if (b != 0) {
        if (b & 0x40) { G_78414 = 1; G_78418 = x; G_7841c = y; }
        SfxPlay(2);
        return 1;
    }
    return 0;
}

/* src: FUN_004145d0 — zero the eight neighbours and spawn sparkles.
 * The original probes x+1,x-1,y+1,y-1,+1+1,+1-1,-1+1,-1-1 in that order. */
static void GridClearNeighbours(int x, int y) {
    int k;
    static const int dx[8] = { 1, -1, 0, 0, 1, 1, -1, -1 };
    static const int dy[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };
    if (x < 2) x = 2;
    if (x > 61) x = 61;
    if (y < 2) y = 2;
    if (y > 61) y = 61;
    for (k = 0; k < 8; k++) {
        int nx = x + dx[k], ny = y + dy[k];
        if (GridAt(nx, ny) != 0) {
            GridSet(nx, ny, 0);
            SparkleBurst(nx, ny);
        }
    }
}

/* src: FUN_00414740 — enemy-ball update */
static void BallsUpdate(float dt) {
    int i, j, k;
    if (G_544be0 != 0.0f) {
        for (i = 0; i < g_ballCount; i++) {
            EnemyBall *b = &g_ball[i];
            float dx = b->worldX - G_544bd8;
            float dy = b->worldY - G_544bdc;
            if (dx * dx + dy * dy < 1e-4f) {
                float len = sqrtf(dx * dx + dy * dy);
                if (len <= 0.0f) len = 1e-6f;
                b->vx = dx / len;
                b->vy = dy / len;
                G_544bfc = 1;
                BallCalc(i);
            }
        }
    }
    for (i = 0; i < g_ballCount; i++) {
        for (j = i + 1; j < g_ballCount; j++) {
            EnemyBall *a = &g_ball[i], *b = &g_ball[j];
            float dx = b->cellX - a->cellX, dy = b->cellY - a->cellY;
            if (dx * dx + dy * dy < 9.0f) {
                if (b->cellX <= a->cellX) {
                    float d = b->vx - a->vx;
                    if (d > 0.0f) { b->vx -= d; a->vx += d; }
                } else {
                    float d = b->vx - a->vx;
                    if (d < 0.0f) { b->vx -= d; a->vx += d; }
                }
                if (b->cellY <= a->cellY) {
                    float d = b->vy - a->vy;
                    if (d > 0.0f) { b->vy -= d; a->vy += d; }
                } else {
                    float d = b->vy - a->vy;
                    if (d < 0.0f) { b->vy -= d; a->vy += d; }
                }
                SfxPlayAt(3, a->worldX, 0.004f, a->worldY, 1.0f);
                BallCalc(i); BallCalc(j);
            }
        }
    }
    for (i = 0; i < g_ballCount; i++) {
        EnemyBall *b = &g_ball[i];
        float t;
        for (t = 0.0f; t < dt; t += 2.0f) {
            int oldX = RoundI(b->cellX), oldY = RoundI(b->cellY);
            float nx = b->vx * G_7834c + b->cellX;
            float ny = b->vy * G_7834c + b->cellY;
            int newX = RoundI(nx), newY = RoundI(ny);
            if (newX != oldX || newY != oldY) {
                int block = 0;
                static const int dx[8] = { -1, 0, 1, -1, 1, -1, 0, 1 };
                static const int dy[8] = { -1, -1, -1, 0, 0, 1, 1, 1 };
                for (k = 0; k < 8; k++) block |= GridAt(newX + dx[k], newY + dy[k]);
                if (block != 0) {
                    if (block & 0x40) { G_78414 = 1; G_78418 = newX; G_7841c = newY; }
                    SfxPlayAt(2, b->worldX, 0.004f, b->worldY, 1.0f);
                    if (newX != oldX && newY == oldY) {
                        b->vx = -b->vx;
                    } else if (newX == oldX && newY != oldY) {
                        b->vy = -b->vy;
                    } else if (!GridProbe(oldX, newY)) {
                        b->vx = -b->vx;
                    } else if (!GridProbe(newX, oldY)) {
                        b->vy = -b->vy;
                    } else {
                        b->vx = -b->vx; b->vy = -b->vy;
                    }
                    BallCalc(i);
                    if (b->speed < 2) GridClearNeighbours(oldX, oldY);
                    else              GridClearNeighbours(newX, newY);
                }
            }
            b->cellX += b->vx * G_7834c;
            b->cellY += b->vy * G_7834c;
            /* src FUN_00414100/FUN_00414740: the original composes the roll
             * matrix from the ball's [5]/[6] components and recomputes the
             * orientation with atan/ftol; that exact x87 expression is not
             * reproducible from the decompile, so the constant 1 unit/ms
             * spin accumulator below remains a documented approximation. */
            b->spinF -= 2.0f * G_7834c;
            b->spin = (int)b->spinF;
        }
        b->worldX = b->cellX * 0.2f / 64.0f + 0.4f;
        b->worldY = b->cellY * 0.2f / 64.0f + 0.4f;
        BallCalc(i);
    }
}

/* src: FUN_00415d90 — respawn one powerup */
static void PowerupSpawn(int slot) {
    Powerup *p = &g_pw[slot];
    int x, y, i, ok;
    if (p->loopCh > 0) { Sfx_StopChannel(p->loopCh); p->loopCh = 0; }
    do {
        ok = 1;
        /* FUN_00415d90 picks any cell in 0..63 and only avoids overlapping
         * another bonus; the terrain is not part of the spawn test. */
        x = (int)(Sound_Rand() & 0x3f);
        y = (int)(Sound_Rand() & 0x3f);
        for (i = 0; i < 6; i++) {
            if (i == slot) continue;
            if ((x - g_pw[i].cellX) * (x - g_pw[i].cellX) +
                (y - g_pw[i].cellY) * (y - g_pw[i].cellY) < 25) ok = 0;
        }
    } while (!ok);
    p->cellX = x; p->cellY = y;
    p->wx = (float)x * 0.003125f + 0.40153846f;
    p->wy = (float)y * 0.003125f + 0.40153846f;
    p->height = 0.105f;
    switch (slot) {
        case 0: p->timer = 16000 + (int)(Sound_Rand() & 7) * 0x4b0; break;
        case 1:
            p->timer = 12000 + (int)(Sound_Rand() & 7) * 0x44c;
            if (G_78364 < p->timer) p->timer = G_78364 / 2;
            break;
        case 2: p->timer = 1000000; G_544b70 = 1000000; break;
        case 3: p->timer = 10000 + (int)(Sound_Rand() & 7) * 800; break;
        case 4: p->timer = ((int)(Sound_Rand() & 7) + 10) * 1000; break;
        default: p->timer = 9000 + (int)(Sound_Rand() & 7) * 0x4b0; break;
    }
}

/* src: FUN_00413d00 — powerup effect */
static void ApplyEffect(int type, float x, float y, float z) {
    int high = 0, skipNormal = 0;
    if (type == 6) {
        int r = (int)((Sound_Rand() >> 2) & 7);
        if (r == 2) {
            type = 8;
            high = 1;
        } else if (r == 3) {
            if ((Sound_Rand() & 0x1f) < 10 && g_lives < 5) {
                g_lives++;
                type = 2;
            } else {
                G_7834c = 0.3f;
            }
            skipNormal = 1;         /* both branches jump straight to STORE */
        } else if (r >= 5) {
            type = r;
            high = 1;
        } else {
            type = r;
        }
    }
    if (high) {
        SfxPlayAt(0x30, x, y, z, 1.0f);
        G_536118 = 0.6f;
        R3D_SetFade(0.6f);
        G_78d20 = BitsFloat(0x393cbe62U);
        if (type == 5) { G_78434 = 0.012f; return; }
        if (type == 6) { G_78430 = 1e-4f; return; }
        if (type == 7) { G_536118 = 0.0f; R3D_SetFade(0.0f); return; }
        if (type == 8) { G_78438 = 120; G_7843c = 0.0f; return; }
        return;
    }
    if (!skipNormal) {
        switch (type) {
            case 0: g_score += 1000; break;
            case 1: G_78364 += 15000; break;
            case 2: g_lives++; break;
            case 3: G_7834c = 0.3f; break;
            case 4: G_78434 = BitsFloat(0x3d3020c5U); break;
            default: break;
        }
    }
    if (type >= 0 && type < 6) {
        s_deathX[type] = x;
        s_deathClock[type] = y + 0.01f;
        s_deathZ[type] = z;
        s_deathActive[type] = 1;
    }
    if (type < 4) SfxPlayAt(type + 10, x, y, z, 1.0f);
    if (type == 4) SfxPlayAt(0x31, x, y, z, 1.0f);
}

/* src: FUN_00416420 — powerup break */
static void PowerupBreak(int slot) {
    FireworkBurst(slot);
}

/* src: FUN_00415f50 — powerup update */
static void PowerupsUpdate(float dt) {
    int i, j;
    for (i = 0; i < 6; i++) {
        Powerup *p = &g_pw[i];
        if (p->timer < 1) {
            float target;
            int b = 0, k;
            static const int dx[8] = { -1, 0, 1, -1, 1, -1, 0, 1 };
            static const int dy[8] = { -1, -1, -1, 0, 0, 1, 1, 1 };
            if (p->cellX < 2 || p->cellX > 62 || p->cellY < 2 || p->cellY > 62) {
                target = 0.008f;
            } else {
                for (k = 0; k < 8; k++) b |= GridAt(p->cellX + dx[k], p->cellY + dy[k]);
                if (b == 0) target = 0.0f;
                else if (b < 0x20) target = g_fillH[b];
                else target = 0.008f;
            }
            if (p->height <= target) {
                if (p->height < target) p->height = target;
                if (p->loopCh > 0) {
                    Sfx_StopChannel(p->loopCh);
                    p->loopCh = 0;
                    SfxPlayAt(0x10, p->wx, p->height, p->wy, 1.0f);
                }
            } else {
                p->height -= dt * 0.0001f;
                if (p->loopCh <= 0) p->loopCh = Sfx_StartLoop(0x0f, p->wx, p->height, p->wy, 1.0f);
                else Sfx_MoveChannel(p->loopCh, p->wx, p->height, p->wy);
            }
            if (p->height < 0.012f) {
                float dxb = p->wx - G_78398, dyb = p->wy - G_783a0;
                if (dxb * dxb + dyb * dyb < 4.9e-5f && G_7839c < 0.03f) {
                    int eff = (i == 5) ? 6 : i;
                    ApplyEffect(eff, p->wx, p->height, p->wy);
                    PowerupSpawn(i);
                }
                if (p->height < 0.01f) {
                    for (j = 0; j < g_mineCount; j++) {
                        float dxm = p->wx - g_mine[j].wx, dym = p->wy - g_mine[j].wy;
                        if (dxm * dxm + dym * dym < 2.5e-5f) {
                            PowerupBreak(i); PowerupSpawn(i);
                        }
                    }
                }
                if (p->height < 0.004f) {
                    for (j = 0; j < g_ballCount; j++) {
                        float dxb2 = p->wx - g_ball[j].worldX, dyb2 = p->wy - g_ball[j].worldY;
                        if (dxb2 * dxb2 + dyb2 * dyb2 < 2.5e-5f) {
                            PowerupBreak(i); PowerupSpawn(i);
                        }
                    }
                    if (G_544be0 != 0.0f) {
                        float dxp = p->wx - G_544bd8, dyp = p->wy - G_544bdc;
                        if (dxp * dxp + dyp * dyp < 2.5e-5f) {
                            PowerupBreak(i); PowerupSpawn(i);
                        }
                    }
                }
            }
        } else {
            p->timer -= (int)dt;
        }
    }
    G_783ec += dt * 2.0f;
    if (G_7834c < 1.0f) {
        G_7834c += dt * 0.0001f;
        if (G_7834c > 1.0f) G_7834c = 1.0f;
    }
}

/* src: FUN_00413ad0 — homing orb follows the player */
static void HomingOrbUpdate(float dt) {
    float f2;
    if (G_544c0c == 0.0f) return;
    G_544c14 += dt * 0.003f;
    if (G_544c14 > 6.2831855f) G_544c14 -= 6.2831855f;
    f2 = dt * G_544c10 * G_544c0c;
    {
        /* src: raw dword add on the float's bits (asm 0x413b0e), then the
         * bit-pattern gate and 0x13ff / 0xc00 (asm 0x413b16). */
        u32 bits;
        memcpy(&bits, &G_544c24, 4);
        bits += (u32)dt;
        memcpy(&G_544c24, &bits, 4);
        if ((bits & 0x13ffu) < 0xc00u) {
            float dx = G_78398 - G_544c00;
            float dz = G_783a0 - G_544c08;
            float len = sqrtf(dx * dx + dz * dz);
            if (len <= 0.0f) len = 1e-6f;
            G_544c1c = dx / len * G_7834c;
            G_544c20 = dz / len * G_7834c;
        }
    }
    /* position moves (also between gates, at the stale direction) */
    G_544c00 += G_544c1c * f2;
    G_544c08 += G_544c20 * f2;
    if (G_544c04 > 0.022f) G_544c04 -= dt * 4e-5f;
    s_orbBob += dt * 0.009f;             /* DAT_00544c18 tip bob */
    if (s_orbBob > 6.2831855f) {
        SfxPlayAt(0x22, G_544c00, G_544c04, G_544c08, 0.1f);
        s_orbBob -= 6.2831855f;
    }
}

/* src: FUN_0040dbf0 emitter particle pass — all 128 pool quads are drawn
 * with the cfaf archive cell, colour 0xcfaf4f and size W*0.00046875002. */
static void EmitterParticlesDraw(void) {
    int i;
    for (i = 0; i < 128; i++) {
        float *p = s_emitterParts[i];
        DrawParticleQuadScaled(p[0], p[1], p[2], 207, 175, 79, 0.00046875002f);
    }
}

/* src: FUN_00413570 — drifting trail emitter */
static void TrailEmitterUpdate(float dt) {
    float p8, pz;
    int cellX, cellY, k, b = 0;
    static const int off[16] = {
        -0x41, -0x40, -0x3f, -0x3e, -1, 0, 1, 2,
         0x3f,  0x40,  0x41,  0x42, 0x7f, 0x80, 0x81, 0x82
    };
    if (G_544be0 == 0.0f) return;
    p8 = dt * G_544be4 * G_7834c + G_544bd8;
    pz = dt * G_544be8 * G_7834c + G_544bdc;
    G_544bec -= dt * G_7834c * G_544be0;
    while (G_544bec < 0.0f || G_544bfc ||
           p8 < 0.41f || p8 > 0.59f || pz < 0.41f || pz > 0.59f) {
        int r;
        G_544bfc = 0;
        G_544bec = (float)(Sound_Rand() & 0x1f) * 0.0008f + 0.04f;
        r = (int)(Sound_Rand() & 3);
        G_544be4 = 0.0f; G_544be8 = 0.0f;
        if (r == 0)      G_544be4 =  G_544be0;
        else if (r == 1) G_544be4 = -G_544be0;
        else if (r == 2) G_544be8 =  G_544be0;
        else             G_544be8 = -G_544be0;
        p8 = dt * G_544be4 + G_544bd8;
        pz = dt * G_544be8 + G_544bdc;
    }
    G_544bd8 = p8; G_544bdc = pz;
    cellX = RoundI(G_544bd8); cellY = RoundI(G_544bdc);
    for (k = 0; k < 16; k++) {
        int idx = cellY * 64 + cellX + off[k];
        if (idx >= 0 && idx < 4096) { b |= g_cell[idx]; g_cell[idx] = 0; }
    }
    if (b & 0x40) { G_78414 = 1; G_78418 = cellX; G_7841c = cellY; }
    if (b != 0) {
        /* src: on any cell erase, advance the 128-entry spray cursor by 16
         * and seed 16 fresh particles at the emitter (RNG order vy, vx, vz). */
        int j;
        G_544bf8 = (G_544bf8 + 0x10) & 0x7f;
        SfxPlayAt(0x23, G_544bd8, 0.01f, G_544bdc, 1.0f);
        for (j = 0; j < 16; j++) {
            float *p = s_emitterParts[(G_544bf8 + j) & 0x7f];
            u32 u;
            p[0] = G_544bd8; p[1] = 0.0080034f; p[2] = G_544bdc;
            u = Sound_Rand();
            p[4] = (float)((int)(u & 0x3f) - 0x20) * 2e-06f + 0.0002f;
            u = Sound_Rand();
            p[3] = (float)((int)(u & 0x3f) - 0x20) * 2e-07f;
            u = Sound_Rand();
            p[5] = (float)((int)(u & 0x3f) - 0x20) * 2e-07f;
        }
    }
    /* src: every frame integrates all 128 pool entries; a negative vertical
     * velocity has its low byte zeroed (parked as a tiny denormal). */
    for (k = 0; k < 128; k++) {
        float *p = s_emitterParts[k];
        p[0] += p[3] * dt;
        p[1] += p[4] * dt;
        p[2] += p[5] * dt;
        p[4] -= dt * 3.5e-07f;
        if (p[4] < 0.0f) {
            u32 bits;
            memcpy(&bits, &p[4], 4);
            bits &= 0xffffff00u;
            memcpy(&p[4], &bits, 4);
        }
    }
    G_544bf4 += dt * 0.018f;
    while (G_544bf4 > 6.2831853f) G_544bf4 -= 6.2831853f;
    G_544bf0 = ((int)G_544bf0 + (int)(dt * 2.0f)) & 0x7fb;
}

/* src: FUN_00416790 — flood-fill reachable uncaptured cells */
static void Flood(int x, int y, int marker) {
    /* Mark-on-push flood: every reachable cell is pushed at most once, so
     * the worst case (whole 64x64 field) fits exactly in this stack.  The
     * old pop-then-mark version pushed each unvisited neighbour again for
     * every adjacent cell and peaked near 10k entries, smashing the 4096
     * int stack when a wall completed and FillRegions() ran. */
    static int stack[4096];
    int sp = 0, seed;
    if (x < 0 || x >= 64 || y < 0 || y >= 64) return;
    seed = y * 64 + x;
    if (g_cell[seed] != (u8)marker) return;
    g_cell[seed] = 0;
    stack[sp++] = seed;
    while (sp > 0) {
        int p = stack[--sp];
        int px = p & 63, py = p >> 6;
        if (px < 63 && g_cell[p + 1] == (u8)marker) {
            g_cell[p + 1] = 0; stack[sp++] = p + 1;
        }
        if (px > 0 && g_cell[p - 1] == (u8)marker) {
            g_cell[p - 1] = 0; stack[sp++] = p - 1;
        }
        if (py < 63 && g_cell[p + 64] == (u8)marker) {
            g_cell[p + 64] = 0; stack[sp++] = p + 64;
        }
        if (py > 0 && g_cell[p - 64] == (u8)marker) {
            g_cell[p - 64] = 0; stack[sp++] = p - 64;
        }
    }
}

/* src: FUN_00416800 — start a capture-region fill */
static void FillRegions(void) {
    int i, k, marker = 0, found = 0, count = 0;
    for (i = 1; i < 16; i++) if (g_fillH[i] == 0.0f) { marker = i; found = 1; break; }
    if (!found) return;
    g_fillH[marker] = 1e-4f;
    for (k = 0; k < 4096; k++) if (g_cell[k] == 0) g_cell[k] = (u8)marker;
    for (i = 0; i < g_ballCount; i++)
        Flood(RoundI(g_ball[i].cellX), RoundI(g_ball[i].cellY), marker);
    if (G_544be0 != 0.0f)
        Flood(RoundI(G_544bd8), RoundI(G_544bdc), marker);
    for (k = 0; k < 4096; k++) if (g_cell[k] == (u8)marker) count++;
    if (count > 0) SfxPlay(6);
    /* src: the marker's height is never cleared here — an empty region keeps
     * its 1e-4 marker value (FUN_00416800). */
}

/* src: FUN_00416940 — fill animation, wobble, speed cap, fade, shake */
static void FillUpdate(float dt) {
    int i, k;
    for (i = 1; i < 16; i++) {
        if (g_fillH[i] != 0.0f) {
            g_fillH[i] += dt * 2e-5f;
            if (g_fillH[i] > 0.008f) {
                g_fillH[i] = 0.0f;
                for (k = 0; k < 4096; k++) if (g_cell[k] == (u8)i) g_cell[k] = 0x20;
            }
        }
    }
    if (G_78430 != 0.0f) {
        G_7842c += dt * G_78430;
        if (G_7842c > 0.042f) G_78430 = -2e-6f;
        else if (G_7842c < 0.0f) { G_7842c = 0.0f; G_78430 = 0.0f; }
    }
    if (G_78434 < 0.03f) {
        G_78434 += dt * 1.8e-6f;
        if (G_78434 > 0.03f) G_78434 = 0.03f;
    } else if (G_78434 > 0.03f) {
        G_78434 -= dt * 1.6e-6f;
        if (G_78434 < 0.03f) G_78434 = 0.03f;
    }
    if (G_536118 < 1.0f) {
        G_536118 += dt * G_78d20;
        if (G_536118 > 1.0f) G_536118 = 1.0f;
    }
    R3D_SetFade(G_536118);
    if (G_78438 > 0.0f) {
        G_78438 -= dt * 0.01f;
        if (G_78438 < 0.0f) G_78438 = 0.0f;
        G_7843c += dt * 0.002f;
        if (G_7843c > 6.2831853f) G_7843c -= 6.2831853f;
        /* src asm: fsin; fmul DAT_00578438; _ftol -> integer table units. */
        G_78440 = (int)(sinf(G_7843c) * G_78438);
    } else {
        G_78440 = 0;
    }
}

/* ------------------------------------------------------------------- loader */

/* src: FUN_00417130 — load one 28-byte level record into the field state */
void Game_LoadLevel(const u8 *rec) {
    int i, k, xx, yy;
    s8 p[7];
    float f;

    /* src: FUN_00417130 head — snapshot the previous level's carried score and
     * lives for the pause save slot / quick resume before incrementing. */
    s_savedLivesStart = g_lives;
    s_savedScoreStart = g_score;
    g_levelNo++;
    G_7842c = 0; G_78430 = 0; G_783e0 = 0;
    for (i = 0; i < 7; i++) { g_lvlParam[i] = rec[i]; p[i] = (s8)rec[i]; }

    memset(g_cell, 0, sizeof(g_cell));
    for (i = 0; i < 16; i++) ((u32 *)(void *)(g_cell + 0xfc0))[i] = 0x20202020u;

    f = (((float)(int)p[5] + (float)(int)p[6]) * 3.0f
       + (float)((int)p[4] * (int)p[0]) * 1.5f
       + (float)((int)p[1] * (int)p[3]) * 0.7f
       + (float)((int)p[1] * (int)p[0]) + 10.0f) * g_diffScale;

    for (i = 0; i < 16; i++) ((u32 *)(void *)g_cell)[i] = 0x20202020u;
    g_lev40 = f * g_diffScale * 0.05f;
    for (i = 0; i < 64; i++) { g_cell[i * 64] = 0x20; g_cell[i * 64 + 63] = 0x20; }

    for (k = 0; k < 5; k++) {
        int type = (s8)rec[8 + k];
        int ox = (s8)rec[13 + k];
        int oy = (s8)rec[18 + k];
        int orr = (s8)rec[23 + k];
        if (type == 1) {
            u32 lo = (u32)(oy - orr), hi = (u32)(oy + orr);
            if (lo < hi) {
                u32 row = lo;
                u8 *prow = g_cell + row * 64;
                do {
                    u32 xlo = (u32)(ox - orr), xhi = (u32)(ox + orr);
                    if (xlo < xhi) {
                        u32 cx = xlo;
                        do { prow[cx] = 0x20; cx++; } while (cx < xhi);
                    }
                    row++; prow += 64;
                } while (row < hi);
            }
        } else if (type == 2) {
            int off = 0x40;
            yy = 1;
            do {
                xx = 1;
                do {
                    if ((oy - yy) * (oy - yy) + (ox - xx) * (ox - xx) < orr * orr) {
                        g_cell[off + xx] = 0x20;
                    }
                    xx++;
                } while (xx < 0x3f);
                off += 0x40; yy++;
            } while (off < 0xfc0);
        }
    }

    BallInit((int)p[1], (int)p[2], (float)(int)p[0] * 0.001f);
    MineInit((int)p[4], (float)(int)p[3] * 0.001f);
    g_cellEmpty = 0;
    for (i = 0; i < 0x1000; i++) if (g_cell[i] != 0) g_cellEmpty++;

    g_targetScore = (u32)((int)p[1] * -100 + (int)p[2] * -120
                          - (int)g_cellEmpty + 0x1000);
    if (p[6] != 0) {
        g_targetScore = (u32)((int)p[1] * -100 + (int)p[2] * -120
                              - (int)g_cellEmpty + 0xf9c);
    }

    g_timeLimit = (u32)(G_78348 << 10);
    G_78364 = (int)g_timeLimit;
    G_7836c = 0;
    for (i = 0; i < 64; i++) {
        G_cellVal[i][0] = -1.0f; G_cellVal[i][1] = -1.0f;
        G_cellVal[i][2] = -1.0f; G_cellVal[i][3] = -1.0f;
        G_cellVal[i][4] = -1.0f; G_cellVal[i][5] = -1.0f;
    }
    G_78358 = (int)g_cellEmpty;
    G_7837c = 32.0f; G_78380 = -2.0f;
    G_78384 = 32.0f; G_78388 = -2.0f;
    G_7838c = 0.0f;
    G_783c4 = 0; G_783c0 = 0;
    G_783f0 = G_783f4 = G_783f8 = G_783fc = 0;
    G_783d4 = 0.0f; G_783e4 = 0.0f; G_783ec = 0.0f;
    G_783e8 = 0.0037f;
    G_7839c = 0.008f;
    G_783d0 = 0;
    G_78400 = 0; G_78404 = 0; G_78408 = 0; G_7840c = 0;
    G_78410 = 0; G_78414 = 0;
    G_78418 = 0; G_7841c = 0;
    g_trailCount = 0;
    s_trailHitTimer = 0.0f;
    G_7834c = 1.0f;
    G_78374 = 0;
    G_544b70 = 0;
    for (i = 0; i < 16; i++) g_fillH[i] = 0.0f;
    for (i = 0; i < 4096; i++) { g_trail[i].x = 0; g_trail[i].age = 0;
        g_trail[i].y = 0; g_trail[i].hit = 0; }
    for (i = 0; i < 6; i++) {
        g_pw[i].cellX = 0; g_pw[i].cellY = 0;
        g_pw[i].wx = 0.0f; g_pw[i].wy = 0.0f; g_pw[i].height = 0.0f;
        g_pw[i].timer = 0; g_pw[i].loopCh = 0;
        g_pwBreak[i] = 0;
        PowerupSpawn(i);
        g_pwBreak[i] = 5000;
    }

    /* src: save-integrity check on DAT_00544c2c (level-pack object) skipped:
     * that object is not part of the port; the shipped data passes it. */

    BallSpeedInit((int)p[5]);
    TrailEmitterInit((int)p[6]);
    G_78434 = 0.03f;
    G_536118 = 1.0f;
    G_78d20 = 0.0f;
    R3D_SetFade(1.0f);
    G_78438 = 0; G_7843c = 0.0f; G_78440 = 0;
    G_78390 = 0.03f;
    g_trailLoop = 0; g_warnLoop = 0;
}

/* ------------------------------------------------------------ score / input */

/* src: FUN_004179e0 — captured-cell count, percent and score */
static void ScoreUpdate(void) {
    int count = 0, delta;
    int k;
    for (k = 0; k < 4096; k++) if ((g_cell[k] & 0x3f) != 0) count++;
    delta = count - G_78358;
    G_78374 += delta;
    if (G_78374 < 0) G_78374 = 0;
    if (count >= (int)g_cellEmpty && g_targetScore != 0)
        G_7836c = (count - (int)g_cellEmpty) * 100 / (int)g_targetScore;
    else
        G_7836c = 0;
    g_score = RoundI((float)delta * g_lev40 + (float)g_score);
    if (g_score < 0) g_score = 0;
    if (g_lives * 400 < G_78374) {
        G_78374 = 0;
        if (G_544b70 > 1000) G_544b70 = 1000;
    }
    Music_SetBalance(0.8f + 3.0f * (G_78398 - 0.5f),
                     0.8f - 3.0f * (G_78398 - 0.5f));
    G_78358 = count;
}

/* src: FUN_004177a0 — per-frame keyboard input */
static void InputUpdate(int ev) {
    int up = 0, down = 0, left = 0, right = 0;
    if (ev == 0x1b) { s_resumeFlag = 0; G_78400 = 1; }
    else if (ev == 'q' || ev == 'Q') { G_78404 = 1; G_78408 = 1; }
    else if (ev == 'r' || ev == 'R') { G_78404 = 1; G_7840c = 1; }
    else if (ev == 'P' || ev == 0x13) { G_78404 = 1; }
    else if (ev == 8) {
        /* src: FUN_00417590 quick save+resume (Backspace). */
        if (g_resumeQuota != 0) {
            g_resumeScore = s_savedScoreStart;
            g_resumeRequest = 1;
            s_resumeFlag = 1;
            G_78400 = 1;
            g_pauseResumeMode = 1;
            g_resumeLives = s_savedLivesStart;
            g_resumeLevel = g_levelNo - 1;
        }
    }

    if ((GetAsyncKeyState(VK_SHIFT) & 0x8000) && (ev == 'm' || ev == 'M')) {
        Music_Fade(0.001f);
        Music_SetTrack(Music_RotationNext(), 0.0005f);
    }
    /* deviation (user request): the original panic-quits on found Ctrl or Alt
     * state (DAT_0044b405/406), which makes stray Ctrl/Alt presses kill the
     * game instantly. Quit now requires an explicit key (ESC/Q). */

    if (!G_783c4) {
        up    = (g_keys[VK_UP]    & 0x80) || (g_cfgUp    && (g_keys[g_cfgUp    & 0xff] & 0x80));
        down  = (g_keys[VK_DOWN]  & 0x80) || (g_cfgDown  && (g_keys[g_cfgDown  & 0xff] & 0x80));
        left  = (g_keys[VK_LEFT]  & 0x80) || (g_cfgLeft  && (g_keys[g_cfgLeft  & 0xff] & 0x80));
        right = (g_keys[VK_RIGHT] & 0x80) || (g_cfgRight && (g_keys[g_cfgRight & 0xff] & 0x80));
        G_783f0 = up; G_783f4 = down; G_783f8 = left; G_783fc = right;
    } else {
        /* src: FUN_004177a0 carve branch — a direction key EVENT latches the
         * direction and it stays latched until another direction event; the
         * key does not have to stay held (and no event means "keep going"). */
        if (ev == VK_UP || (g_cfgUp && ev == (int)g_cfgUp)) {
            G_783f0 = 1; G_783f4 = 0; G_783f8 = 0; G_783fc = 0;
        }
        if (ev == VK_DOWN || (g_cfgDown && ev == (int)g_cfgDown)) {
            G_783f4 = 1; G_783f0 = 0; G_783f8 = 0; G_783fc = 0;
        }
        if (ev == VK_LEFT || (g_cfgLeft && ev == (int)g_cfgLeft)) {
            G_783f8 = 1; G_783f0 = 0; G_783f4 = 0; G_783fc = 0;
        }
        if (ev == VK_RIGHT || (g_cfgRight && ev == (int)g_cfgRight)) {
            G_783fc = 1; G_783f0 = 0; G_783f4 = 0; G_783f8 = 0;
        }
    }
}

/* --------------------------------------------------------------- rendering */

static void DrawField(void) {
    u16 *fb = Win_FB();
    u32 w = Win_W(), h = Win_H();
    int gx = 64, gy = 40, cw = 8, ch = 6;
    int y, x, py, px;
    if (!fb) return;
    for (y = 0; y < 64; y++) {
        for (x = 0; x < 64; x++) {
            int v = g_cell[y * 64 + x];
            u16 col;
            if (v == 0x20) col = (u16)0x05E0;
            else if (v == 0x40) col = (u16)0xFFE0;
            else if (v >= 1 && v <= 15) col = (u16)(0x0200 + v * 0x0020);
            else col = (u16)0x0010;
            {
                int x0 = gx + x * cw, y0 = gy + y * ch;
                for (py = 0; py < ch; py++) {
                    int yy = y0 + py;
                    if (yy < 0 || yy >= (int)h) continue;
                    for (px = 0; px < cw; px++) {
                        int xx = x0 + px;
                        if (xx < 0 || xx >= (int)w) continue;
                        fb[(u32)yy * w + (u32)xx] = col;
                    }
                }
            }
        }
    }
    /* entity markers */
    {
        int i;
        for (i = 0; i < g_ballCount; i++) {
            int cx = RoundI(g_ball[i].cellX), cy = RoundI(g_ball[i].cellY);
            int x0 = gx + cx * cw + cw / 2, y0 = gy + cy * ch + ch / 2;
            for (py = -3; py <= 3; py++) for (px = -3; px <= 3; px++) {
                int xx = x0 + px, yy = y0 + py;
                if (xx >= 0 && xx < (int)w && yy >= 0 && yy < (int)h)
                    fb[(u32)yy * w + (u32)xx] = (u16)0xF800;
            }
        }
        for (i = 0; i < g_mineCount; i++) {
            int x0 = gx + (int)(g_mine[i].x * (float)cw) + cw / 2;
            int y0 = gy + (int)(g_mine[i].y * (float)ch) + ch / 2;
            int yy, xx;
            for (yy = -2; yy <= 2; yy++) for (xx = -2; xx <= 2; xx++) {
                int px2 = x0 + xx, py2 = y0 + yy;
                if (px2 >= 0 && px2 < (int)w && py2 >= 0 && py2 < (int)h)
                    fb[(u32)py2 * w + (u32)px2] = (u16)0xF81F;
            }
        }
        for (i = 0; i < 6; i++) {
            if (g_pw[i].timer < 1 && g_pw[i].height > 0.004f) {
                int x0 = gx + g_pw[i].cellX * cw + cw / 2;
                int y0 = gy + g_pw[i].cellY * ch + ch / 2;
                int yy, xx;
                for (yy = -2; yy <= 2; yy++) for (xx = -2; xx <= 2; xx++) {
                    int px2 = x0 + xx, py2 = y0 + yy;
                    if (px2 >= 0 && px2 < (int)w && py2 >= 0 && py2 < (int)h)
                        fb[(u32)py2 * w + (u32)px2] = (u16)0xFFFF;
                }
            }
        }
        /* player ball */
        {
            float bx = (G_78384 - G_7837c) * (1.0f - G_7838c) + G_7837c;
            float by = (G_78388 - G_78380) * (1.0f - G_7838c) + G_78380;
            int x0 = gx + (int)(bx * (float)cw) + cw / 2;
            int y0 = gy + (int)(by * (float)ch) + ch / 2;
            int yy, xx;
            for (yy = -3; yy <= 3; yy++) for (xx = -3; xx <= 3; xx++) {
                int px2 = x0 + xx, py2 = y0 + yy;
                if (px2 >= 0 && px2 < (int)w && py2 >= 0 && py2 < (int)h)
                    fb[(u32)py2 * w + (u32)px2] = (u16)0x07FF;
            }
        }
    }
}

/* ---- 3D playfield (src: FUN_0041e3b0 and the grid/wall builders) ---------
 * The original batches 96 quads into the D3D vertex buffer; the same limit is
 * used here so the port keeps the source's draw granularity. */
#define QB_MAX 96
typedef struct {
    u32 count;
    float v[QB_MAX * 4][6];   /* x y z u v w (w = diffuse) */
    u32 rec[QB_MAX * 5 + 1];
} QuadBatch;

static QuadBatch s_qb;
static int s_qn;

static void QB_Flush(void) {
    int n = s_qn;
    if (n <= 0) return;
    s_qb.count = (u32)(n * 4);
    s_qb.rec[n * 5] = 0u;
    memmove(&s_qb.v[n * 4][0], s_qb.rec, (size_t)(n * 5 + 1) * sizeof(u32));
    R3D_Draw((const float *)&s_qb, 0.0f, 0.0f, 0.0f);
    s_qn = 0;
}

/* Exact world renderer geometry (src: FUN_0041cf60, FUN_0041d060,
 * FUN_0041d260, FUN_0041d440, FUN_0041d630, FUN_0041d830, FUN_0041d9c0,
 * FUN_0041db50, FUN_0041dd00, FUN_0041df90, FUN_0041e3b0).
 *
 * Every helper in the original fills 6-float input vertices {x,y,z,u,v,W}
 * and submits groups of four through FUN_0040ccb0, which triangulates the
 * quad along the v0-v2 diagonal: triangles (v0,v1,v2) + (v2,v0,v3).
 * EmitQV preserves those exact vertex fields, including the per-vertex W
 * diffuse modulation (water .8, terrain .9, lips .5/.4/.6, slanted strips
 * .35, banner skirt .7) and quad record order.  The original batches 96
 * vertices per call; the same QB_MAX granularity is kept here. */
typedef struct { float x, y, z, u, v, w; } QV;

static void EmitQV(QV a, QV b, QV c, QV d) {
    float *p;
    int base;
    if (s_qn >= QB_MAX) QB_Flush();
    base = s_qn * 4;
    p = &s_qb.v[base][0];
    p[0] = a.x; p[1] = a.y; p[2] = a.z; p[3] = a.u; p[4] = a.v; p[5] = a.w;
    p[6] = b.x; p[7] = b.y; p[8] = b.z; p[9] = b.u; p[10] = b.v; p[11] = b.w;
    p[12] = c.x; p[13] = c.y; p[14] = c.z; p[15] = c.u; p[16] = c.v; p[17] = c.w;
    p[18] = d.x; p[19] = d.y; p[20] = d.z; p[21] = d.u; p[22] = d.v; p[23] = d.w;
    s_qb.rec[s_qn * 5 + 0] = 4u;
    s_qb.rec[s_qn * 5 + 1] = (u32)(base * 0x2c);
    s_qb.rec[s_qn * 5 + 2] = (u32)((base + 1) * 0x2c);
    s_qb.rec[s_qn * 5 + 3] = (u32)((base + 2) * 0x2c);
    s_qb.rec[s_qn * 5 + 4] = (u32)((base + 3) * 0x2c);
    s_qn++;
}

static float GridCoord(int i) { return 0.4f + (float)i * 0.003125f; }
static float GridUV(int i)    { return (float)i * 0.0625f; }

/* Per-frame y=0 projection tables (FUN_0041e3b0).  The original stores
 * these at DAT_0057eed0/efd4/f0d8/f1dc and FUN_0041d440 consumes them. */
static float s_projX[65], s_projU[65], s_projZ[65], s_projV[65];

static void WorldProjectUpdate(float camX, float camY, float camZ) {
    float p = camY / (camY - 0.008f);
    float startX = (0.4f - camX) * p + camX;
    float endX = (0.6f - camX) * p + camX;
    float startZ = (0.4f - camZ) * p + camZ;
    float endZ = (0.6f - camZ) * p + camZ;
    float startU = (startX - 0.4f) * 20.0f;
    float endU = (endX - 0.4f) * 20.0f;
    float startV = (startZ - 0.4f) * 20.0f;
    float endV = (endZ - 0.4f) * 20.0f;
    float x = startX, z = startZ, u = startU, v = startV;
    float dX = (endX - startX) * 0.015625f;
    float dZ = (endZ - startZ) * 0.015625f;
    float dU = (endU - startU) * 0.015625f;
    float dV = (endV - startV) * 0.015625f;
    int i;
    for (i = 0; i < 65; i++) {
        s_projX[i] = x; x += dX;
        s_projZ[i] = z; z += dZ;
        s_projU[i] = u; u += dU;
        s_projV[i] = v; v += dV;
    }
}

/* Static base mesh DAT_0057e2a8 (FUN_0041df90): 76 vertices in four
 * 19-vertex strips, 38 quads in the original record order.  Drawn first
 * with texture 2 at the origin. */
static void DrawWorldBaseMesh(void) {
    static const float sx[4] = {
        0.3874000012874603f, 0.4000999927520752f,
        0.5990000367164612f, 0.6126000285148621f
    };
    static const float su[4] = { 0.75f, 1.0f, 5.0f, 5.25f };
    QV v[76];
    int s, i, k;

    for (s = 0; s < 4; s++) {
        float z = 0.38750002f;   /* DAT_0057df80 FVar2 literal */
        float vv = 0.75f;
        for (i = 0; i < 19; i++) {
            QV *q = &v[s * 19 + i];
            q->x = sx[s]; q->y = 0.008f; q->z = z;
            q->u = su[s]; q->v = vv; q->w = 0.8f;
            z += 0.0125f;
            vv += 0.25f;
        }
    }

    R3D_SetTexture(2);
    for (k = 0; k < 18; k++) EmitQV(v[k], v[k + 1], v[k + 20], v[k + 19]);
    for (k = 0; k < 18; k++) EmitQV(v[k + 38], v[k + 39], v[k + 58], v[k + 57]);
    EmitQV(v[19], v[20], v[39], v[38]);
    EmitQV(v[36], v[37], v[56], v[55]);
    QB_Flush();
}

/* FUN_0041d260: merged water runs (rows 0..63, cols 0..63, cell == ' '). */
static void DrawWaterRuns(void) {
    int r, c;

    R3D_SetTexture(2);
    for (r = 0; r < 64; r++) {
        c = 0;
        while (c < 64) {
            int s, e;
            float x0, x1, z0, z1, u0, u1, v0, v1;
            if (g_cell[r * 64 + c] != 0x20) { c++; continue; }
            s = c;
            while (c + 1 < 64 && g_cell[r * 64 + (c + 1)] == 0x20) c++;
            e = c;
            x0 = GridCoord(s); x1 = GridCoord(e + 1);
            z0 = GridCoord(r); z1 = GridCoord(r + 1);
            u0 = GridUV(s); u1 = GridUV(e + 1);
            v0 = GridUV(r); v1 = GridUV(r + 1);
            EmitQV((QV){ x0, 0.008f, z0, u0, v0, 0.8f },
                   (QV){ x0, 0.008f, z1, u0, v1, 0.8f },
                   (QV){ x1, 0.008f, z1, u1, v1, 0.8f },
                   (QV){ x1, 0.008f, z0, u1, v0, 0.8f });
            c++;
        }
    }
    QB_Flush();
}

/* FUN_0041d440: merged terrain runs (interior rows/cols 1..62,
 * cell != ' ') using the per-frame projected coordinate tables. */
static void DrawTerrainRuns(void) {
    int r, c;

    R3D_SetTexture(0);
    for (r = 1; r <= 62; r++) {
        c = 1;
        while (c <= 62) {
            int s, e;
            if (g_cell[r * 64 + c] == 0x20) { c++; continue; }
            s = c;
            while (c + 1 <= 62 && g_cell[r * 64 + (c + 1)] != 0x20) c++;
            e = c;
            /* W = DAT_005b0470 = (DAT_00538250 - _DAT_00538244)*0.9 computed
             * at startup from light (pi/4,-pi/4,.8,.2); exact float bits
             * 0x3f3069f7. */
            EmitQV((QV){ s_projX[s], 0.0f, s_projZ[r], s_projU[s], s_projV[r], 0.6891169f },
                   (QV){ s_projX[s], 0.0f, s_projZ[r + 1], s_projU[s], s_projV[r + 1], 0.6891169f },
                   (QV){ s_projX[e + 1], 0.0f, s_projZ[r + 1], s_projU[e + 1], s_projV[r + 1], 0.6891169f },
                   (QV){ s_projX[e + 1], 0.0f, s_projZ[r], s_projU[e + 1], s_projV[r], 0.6891169f });
            c++;
        }
    }
    QB_Flush();
}

/* Dynamic sky out-block DAT_0057df68 (8 vertices, 4 quads): outer quad
 * fixed, inner quad projected every frame from the camera and scroll phase.
 * Records: [0,1,5,4], [5,1,2,6], [7,6,2,3], [0,4,7,3]. */
static void DrawSkyPlane(float camX, float camY, float camZ) {
    QV sv[8];
    float phase = s_bgPhase;
    float f1, f2, f3, x4, z4, z5, x6;

    memset(sv, 0, sizeof(sv));
    sv[0] = (QV){ 0.0f, -0.04f, 0.0f, 0.0f, phase, 1.0f };
    sv[1] = (QV){ 0.0f, -0.04f, 1.2f, 0.0f, phase + 9.6f, 0.0f };
    sv[2] = (QV){ 1.0f, -0.04f, 1.2f, 8.0f, phase + 9.6f, 0.0f };
    sv[3] = (QV){ 1.0f, -0.04f, 0.0f, 8.0f, phase, 1.0f };

    f1 = (camY + 0.04f) / (camY - 0.008f);
    f2 = (sv[1].v - sv[0].v) * 0.8333333f;
    f3 = (sv[1].w - sv[0].w) * 0.8333333f;

    x4 = (0.38750002f - camX) * f1 + camX;
    z4 = (0.38750002f - camZ) * f1 + camZ;
    sv[4].x = x4; sv[4].y = -0.04f; sv[4].z = z4;
    sv[4].u = x4 * (sv[2].u - sv[0].u) + sv[0].u;
    sv[4].v = z4 * f2 + sv[0].v;
    sv[4].w = z4 * f3 + sv[0].w;

    z5 = (0.6125f - camZ) * f1 + camZ;
    sv[5].x = x4; sv[5].y = -0.04f; sv[5].z = z5;
    sv[5].u = sv[4].u;
    sv[5].v = z5 * f2 + sv[0].v;
    sv[5].w = z5 * f3 + sv[0].w;

    x6 = (0.6125f - camX) * f1 + camX;
    sv[6].x = x6; sv[6].y = -0.04f; sv[6].z = z5;
    sv[6].u = x6 * (sv[3].u - sv[0].u) + sv[0].u;
    sv[6].v = sv[5].v;
    sv[6].w = sv[5].w;

    sv[7].x = x6; sv[7].y = -0.04f; sv[7].z = z4;
    sv[7].u = sv[6].u;
    sv[7].v = sv[4].v;
    sv[7].w = sv[4].w;

    R3D_SetTexture(1);
    EmitQV(sv[0], sv[1], sv[5], sv[4]);
    EmitQV(sv[5], sv[1], sv[2], sv[6]);
    EmitQV(sv[7], sv[6], sv[2], sv[3]);
    EmitQV(sv[0], sv[4], sv[7], sv[3]);
    QB_Flush();
}

/* FUN_0041db50: the first set of slanted flat waterline strips.  These are
 * deliberately sheared parallelograms at y=.0005, W=.35, not vertical walls
 * (raw field decode confirmed, including UV matching grid indices). */
static void DrawSlantedStripsDB50(void) {
    int r, c;
    const float y = 0.0005f, w = 0.35f;

    R3D_SetTexture(0);
    for (r = 1; r <= 62; r++) {
        for (c = 0; c <= 61; c++) {
            if (!(g_cell[r * 64 + c] == 0x20 && g_cell[r * 64 + (c + 1)] != 0x20))
                continue;
            EmitQV((QV){ GridCoord(c + 2), y, GridCoord(r + 1), GridUV(c + 2), GridUV(r + 1), w },
                   (QV){ GridCoord(c + 1), y, GridCoord(r),     GridUV(c + 1), GridUV(r),     w },
                   (QV){ GridCoord(c + 1), y, GridCoord(r + 1), GridUV(c + 1), GridUV(r + 1), w },
                   (QV){ GridCoord(c + 2), y, GridCoord(r + 2), GridUV(c + 2), GridUV(r + 2), w });
        }
    }
    QB_Flush();
}

/* FUN_0041dd00: second slanted strip pass, run-merged over runs where the
 * cell above is water and the current cell is land. */
static void DrawSlantedStripsDD00(void) {
    int r, c;
    const float y = 0.0005f, w = 0.35f;

    R3D_SetTexture(0);
    for (r = 1; r <= 63; r++) {
        c = 0;
        while (c < 64) {
            int s, e;
            if (!(g_cell[(r - 1) * 64 + c] == 0x20 && g_cell[r * 64 + c] != 0x20)) {
                c++; continue;
            }
            s = c;
            while (c + 1 < 64 &&
                   g_cell[(r - 1) * 64 + (c + 1)] == 0x20 &&
                   g_cell[r * 64 + (c + 1)] != 0x20) c++;
            e = c;
            EmitQV((QV){ GridCoord(s),     y, GridCoord(r),     GridUV(s),     GridUV(r),     w },
                   (QV){ GridCoord(s + 1), y, GridCoord(r + 1), GridUV(s + 1), GridUV(r + 1), w },
                   (QV){ GridCoord(e + 2), y, GridCoord(r + 1), GridUV(e + 2), GridUV(r + 1), w },
                   (QV){ GridCoord(e + 1), y, GridCoord(r),     GridUV(e + 1), GridUV(r),     w });
            c++;
        }
    }
    QB_Flush();
}

/* FUN_0041d630, FUN_0041d830, FUN_0041d9c0: shoreline lip faces.
 * d630 top edges (run-merged, rows 1..63 cols 1..62, W=.5),
 * d830 right edges (cols 0..47 only, one quad/cell, W=.4),
 * d9c0 left edges  (cols 15..62 only, one quad/cell, W=.6).
 * Note the original 48-column spans: these helpers do not cover all 64
 * columns; the remaining columns are handled by the other passes/db50. */
static void DrawBoundaryLips(void) {
    int r, c;

    R3D_SetTexture(2);

    /* FUN_0041d630: top-edge lip, current water / above non-water. */
    for (r = 1; r <= 63; r++) {
        c = 1;
        while (c <= 62) {
            int s, e;
            if (!(g_cell[r * 64 + c] == 0x20 && g_cell[(r - 1) * 64 + c] != 0x20)) {
                c++; continue;
            }
            s = c;
            while (c + 1 <= 62 &&
                   g_cell[r * 64 + (c + 1)] == 0x20 &&
                   g_cell[(r - 1) * 64 + (c + 1)] != 0x20) c++;
            e = c;
            EmitQV((QV){ GridCoord(s),     0.0f,   GridCoord(r), GridUV(s),     0.0f,  0.5f },
                   (QV){ GridCoord(s),     0.008f, GridCoord(r), GridUV(s),     0.25f, 0.5f },
                   (QV){ GridCoord(e + 1), 0.008f, GridCoord(r), GridUV(e + 1), 0.25f, 0.5f },
                   (QV){ GridCoord(e + 1), 0.0f,   GridCoord(r), GridUV(e + 1), 0.0f,  0.5f });
            c++;
        }
    }

    /* FUN_0041d830: right-edge lip, cols 0..47. */
    for (r = 1; r <= 62; r++) {
        for (c = 0; c <= 47; c++) {
            if (!(g_cell[r * 64 + c] == 0x20 && g_cell[r * 64 + (c + 1)] != 0x20))
                continue;
            EmitQV((QV){ GridCoord(c + 1), 0.0f,   GridCoord(r),     GridUV(r),     0.0f,  0.4f },
                   (QV){ GridCoord(c + 1), 0.008f, GridCoord(r),     GridUV(r),     0.25f, 0.4f },
                   (QV){ GridCoord(c + 1), 0.008f, GridCoord(r + 1), GridUV(r + 1), 0.25f, 0.4f },
                   (QV){ GridCoord(c + 1), 0.0f,   GridCoord(r + 1), GridUV(r + 1), 0.0f,  0.4f });
        }
    }

    /* FUN_0041d9c0: left-edge lip, cols 15..62.  Original inner count
     * 0x30 (48) starting at row1 col15; pointer row advance +0x11 lands on
     * the next row col15. */
    for (r = 1; r <= 62; r++) {
        for (c = 15; c <= 62; c++) {
            if (!(g_cell[r * 64 + c] != 0x20 && g_cell[r * 64 + (c + 1)] == 0x20))
                continue;
            EmitQV((QV){ GridCoord(c + 1), 0.008f, GridCoord(r),     GridUV(r),     0.25f, 0.6f },
                   (QV){ GridCoord(c + 1), 0.0f,   GridCoord(r),     GridUV(r),     0.0f,  0.6f },
                   (QV){ GridCoord(c + 1), 0.0f,   GridCoord(r + 1), GridUV(r + 1), 0.0f,  0.6f },
                   (QV){ GridCoord(c + 1), 0.008f, GridCoord(r + 1), GridUV(r + 1), 0.25f, 0.6f });
        }
    }

    QB_Flush();
}

/* FUN_0041d060 via the FUN_0041e3b0 marker loop: flat fill quads at the
 * current fill height g_fillH[marker] for each special fill region 1..15
 * (same height formula as FUN_0040d060/DAT_0057f30c, W=.8). */
static void DrawSpecialFills(void) {
    int marker, r, c;

    R3D_SetTexture(2);
    for (marker = 1; marker <= 15; marker++) {
        float y = g_fillH[marker];
        if (y == 0.0f) continue;
        for (r = 1; r <= 62; r++) {
            c = 1;
            while (c <= 62) {
                int s, e;
                if (g_cell[r * 64 + c] != (u8)marker) { c++; continue; }
                s = c;
                while (c + 1 <= 62 && g_cell[r * 64 + (c + 1)] == (u8)marker) c++;
                e = c;
                EmitQV((QV){ GridCoord(s),     y, GridCoord(r),     GridUV(s),     GridUV(r),     0.8f },
                       (QV){ GridCoord(s),     y, GridCoord(r + 1), GridUV(s),     GridUV(r + 1), 0.8f },
                       (QV){ GridCoord(e + 1), y, GridCoord(r + 1), GridUV(e + 1), GridUV(r + 1), 0.8f },
                       (QV){ GridCoord(e + 1), y, GridCoord(r),     GridUV(e + 1), GridUV(r),     0.8f });
                c++;
            }
        }
    }
    QB_Flush();
}

/* Static overlay quad &DAT_0043e448: the front banner skirt drawn last
 * with atlas texture 3.  The four W fields are raw zero in the file and
 * overwritten at startup by FUN_0041df90 with 0x3f333333 (.7f). */
static void DrawStaticOverlay(void) {
    R3D_SetTexture(3);
    EmitQV((QV){ 0.38750002f, -0.004f, 0.384f,        0.0f, 0.99000001f, 0.7f },
           (QV){ 0.38750002f,  0.008f, 0.38750002f,    0.0f, 0.87625003f, 0.7f },
           (QV){ 0.61250001f,  0.008f, 0.38750002f,    1.0f, 0.87625003f, 0.7f },
           (QV){ 0.61250001f, -0.004f, 0.384f,        1.0f, 0.99000001f, 0.7f });
    QB_Flush();
}

/* Flattened silhouette ground shadow (src: FUN_0041ce90).  Per vertex:
 * X = x + (y + drawY)*.5 + ox; Y = .0009; Z = z + (y + drawY)*.5 + oz;
 * U = X*20; V = Z*20; W = w (pass 1: .5, pass 2: .35); records copied
 * verbatim; final draw base Y = DAT_005803c0 (.0080034, net Y .0089).
 * No field clamps, no Z shear sign flip, no UV zeroing.  The slot-255
 * raster branch doubles the packed alpha so authentic W=.5 yields the
 * intended ~50% darkening (k = 256 - (sa>>1)).  Casters and order are
 * driven separately by DrawEntityShadows (FUN_00416b90) and
 * DrawEntityShadows2 (FUN_00416de0). */
#define SHADOW_MAX_VERTS 4096
#define SHADOW_MAX_REC_WORDS 8192
#define SHADOW_BUF_WORDS (1 + SHADOW_MAX_VERTS * 6 + SHADOW_MAX_REC_WORDS)
static u32 s_shadowBuf[SHADOW_BUF_WORDS];

static void DrawShadowMesh(Mesh *m, float ox, float drawY, float oz,
                           float w, float drawBase) {
    const float *src = Mesh_OutVerts(m);
    u32 vcount = Mesh_VCount(m);
    const u32 *rec = Mesh_Records(m);
    float *buf = (float*)s_shadowBuf;
    u32 *rb;
    u32 i;
    if (vcount == 0 || vcount > SHADOW_MAX_VERTS) return;
    for (i = 0; i < vcount; i++) {
        const float *v = src + 1 + i * 6;
        float *b = buf + 1 + i * 6;
        /* src: FUN_0041ce90.  DAT_0043e3dc/e0 = .5f shear both X and Z,
         * DAT_0043e3e4 = 20.0f UV scale, DAT_0043e3d8 = .0009f output Y;
         * DAT_005b0474 supplies W (.5f first pass, DAT_0057f308=.35f
         * second pass) and DAT_005803c0 the draw base (.0080034f first
         * pass, 0 second pass). */
        float sx = v[0] + (v[1] + drawY) * 0.5f + ox;
        float sz = v[2] + (v[1] + drawY) * 0.5f + oz;
        b[0] = sx;
        b[1] = 0.0009f;
        b[2] = sz;
        b[3] = sx * 20.0f;
        b[4] = sz * 20.0f;
        b[5] = w;
    }
    *(u32*)&buf[0] = vcount;
    rb = s_shadowBuf + 1 + vcount * 6;
    while (*rec) {
        u32 n = *rec++;
        u32 k;
        if ((u32)(rb - s_shadowBuf) + n + 1 > SHADOW_BUF_WORDS) return;
        *rb++ = n;
        for (k = 0; k < n; k++) *rb++ = *rec++;
    }
    *rb = 0;
    R3D_SetTexture(-1);          /* unbind so EmitTriP tags the shadow slot */
    R3D_SetShadow(255);
    R3D_Gains(255.0f, 255.0f, 255.0f);
    R3D_Draw(buf, 0.0f, drawBase, 0.0f);
    R3D_SetTexture(3);
    R3D_Gains(255.0f, 255.0f, 255.0f);
}

/* Rebuild the player's bow-tie band from its pristine bake, spun by the
 * current per-frame angle (src: FUN_00401160).  Shared by the shadow
 * pre-pass and the normal draw so both use the same pose. */
static void RebuildBand(void) {
    float *out = Mesh_OutVerts(s_bandMesh);
    float bc = (float)cos(s_bandAngle);
    float bs = (float)sin(s_bandAngle);
    int bi;
    for (bi = 0; bi < s_bandVerts; bi++) {
        const float *bv = &s_bandBase[bi * 6];
        float *ov = &out[1 + bi * 6];
        ov[0] = bv[0] * bc - bv[2] * bs;
        ov[1] = bv[1];
        ov[2] = bv[2] * bc + bv[0] * bs;
        ov[3] = bv[3];
        ov[4] = bv[4];
        ov[5] = bv[5];
    }
}

/* src: FUN_00416b90 — the field shadow pre-pass.  Casters in order:
 * mines (wx, timer+.005, wy), arming powerups (wx, height, wy), the active
 * homing orb, player body then band at (x, y-.008, z), and the four pearls
 * only while G_783c4==0.  No enemy balls, no position clamps/gates and no
 * mesh transforms happen in this pass. */
static void DrawEntityShadows(void) {
    int i;

    R3D_SetTexture(3);
    R3D_Gains(255.0f, 255.0f, 255.0f);

    for (i = 0; i < g_mineCount; i++) {
        DrawShadowMesh(s_mineMesh, g_mine[i].wx,
                       g_mine[i].timer + 0.005f, g_mine[i].wy,
                       0.5f, 0.0080034f);
    }

    for (i = 0; i < 6; i++) {
        if (g_pw[i].timer >= 1) continue;
        DrawShadowMesh(s_pwMesh[i], g_pw[i].wx, g_pw[i].height, g_pw[i].wy,
                       0.5f, 0.0080034f);
    }

    if (G_544c0c != 0.0f)
        DrawShadowMesh(s_orbMesh, G_544c00, G_544c04, G_544c08,
                       0.5f, 0.0080034f);

    RebuildBand();
    DrawShadowMesh(s_playerMesh, G_78398, G_7839c - 0.008f, G_783a0,
                   0.5f, 0.0080034f);
    DrawShadowMesh(s_bandMesh, G_78398, G_7839c - 0.008f, G_783a0,
                   0.5f, 0.0080034f);
    if (G_783c4 == 0) {
        float f1 = (float)cos(G_783e4) * G_783e8;
        float f2 = (float)sin(G_783e4) * G_783e8;
        float gy = (G_7839c - 0.008f) + 0.006f;
        DrawShadowMesh(s_pearlMesh, G_78398 + f1, gy, G_783a0 + f2,
                       0.5f, 0.0080034f);
        DrawShadowMesh(s_pearlMesh, G_78398 + f2, gy, G_783a0 - f1,
                       0.5f, 0.0080034f);
        DrawShadowMesh(s_pearlMesh, G_78398 - f2, gy, G_783a0 + f1,
                       0.5f, 0.0080034f);
        DrawShadowMesh(s_pearlMesh, G_78398 - f1, gy, G_783a0 - f2,
                       0.5f, 0.0080034f);
    }
}

/* src: FUN_00416de0 — second shadow pass, run after the terrain fill with
 * DAT_005b0474 = DAT_0057f308 = 0.35f and DAT_005803c0 = 0.  These are the
 * straight-down contact shadows visible on solid terrain only.  Casters:
 * mines (timer+.013), arming powerups (height+.008), active orb (y+.008),
 * the trail emitter saucer and tip at y=.005, player body then band at raw
 * (x,y,z), and pearls at y+.006 only while G_783c4==0. */
static void DrawEntityShadows2(void) {
    int i;

    R3D_SetTexture(3);
    R3D_Gains(255.0f, 255.0f, 255.0f);

    for (i = 0; i < g_mineCount; i++) {
        DrawShadowMesh(s_mineMesh, g_mine[i].wx,
                       g_mine[i].timer + 0.013f, g_mine[i].wy,
                       0.35f, 0.0f);
    }

    for (i = 0; i < 6; i++) {
        if (g_pw[i].timer >= 1) continue;
        DrawShadowMesh(s_pwMesh[i], g_pw[i].wx, g_pw[i].height + 0.008f,
                       g_pw[i].wy, 0.35f, 0.0f);
    }

    if (G_544c0c != 0.0f) {
        DrawShadowMesh(s_orbMesh, G_544c00, G_544c04 + 0.008f, G_544c08,
                       0.35f, 0.0f);
    }

    if (G_544be0 != 0.0f) {
        DrawShadowMesh(s_emitterMesh, G_544bd8, 0.005f, G_544bdc,
                       0.35f, 0.0f);
        DrawShadowMesh(s_emitterTipMesh, G_544bd8, 0.005f, G_544bdc,
                       0.35f, 0.0f);
    }

    RebuildBand();
    DrawShadowMesh(s_playerMesh, G_78398, G_7839c, G_783a0, 0.35f, 0.0f);
    DrawShadowMesh(s_bandMesh, G_78398, G_7839c, G_783a0, 0.35f, 0.0f);
    if (G_783c4 == 0) {
        float f1 = (float)cos(G_783e4) * G_783e8;
        float f2 = (float)sin(G_783e4) * G_783e8;
        float gy = G_7839c + 0.006f;
        DrawShadowMesh(s_pearlMesh, G_78398 + f1, gy, G_783a0 + f2,
                       0.35f, 0.0f);
        DrawShadowMesh(s_pearlMesh, G_78398 + f2, gy, G_783a0 - f1,
                       0.35f, 0.0f);
        DrawShadowMesh(s_pearlMesh, G_78398 - f2, gy, G_783a0 + f1,
                       0.35f, 0.0f);
        DrawShadowMesh(s_pearlMesh, G_78398 - f1, gy, G_783a0 - f2,
                       0.35f, 0.0f);
    }
}

/* src: FUN_00405020/FUN_00405060/FUN_00405270/FUN_00405290 — additive
 * camera-facing glow fan drawn around enemy balls (radius .0055) and mines
 * (radius .003).  The seven base directions are built once from the startup
 * azimuth/elevation constants; the out-block has 8 vertices (vertex 0 unused,
 * 1..6 ring W=0, 7 centre W=1) all sampling the centre pixel of the "vrzv"
 * orb (.96875,.15625) in atlas slot 3.  Six triangle records form a fan. */
typedef struct {
    u32 vcount;
    float v[8][6];
    u32 rec[25];
} GlowMesh;
static GlowMesh s_glowMesh;
static float s_glowBase[7][3];
static int s_glowReady;
static float s_glowCamX, s_glowCamY, s_glowCamZ;

static void GlowBaseDir(int i, float az, float elev) {
    float ce = cosf(elev);
    s_glowBase[i][0] = ce * cosf(az);
    s_glowBase[i][1] = sinf(elev);
    s_glowBase[i][2] = ce * sinf(az);
}

static void GlowMeshInit(void) {
    static const u32 tri[6][4] = {
        { 0x134u, 0x02cu, 0x108u, 0u },
        { 0x134u, 0x058u, 0x02cu, 0u },
        { 0x134u, 0x084u, 0x058u, 0u },
        { 0x134u, 0x0b0u, 0x084u, 0u },
        { 0x134u, 0x0dcu, 0x0b0u, 0u },
        { 0x134u, 0x108u, 0x0dcu, 0u }
    };
    float p1 = BitsFloat(0x407b53d2u);   /* 3.92699099 */
    float p2 = BitsFloat(0x3f490fdbu);   /* .78539819  */
    int i, k;
    if (s_glowReady) return;
    GlowBaseDir(0, p1 + 0.5235988f, p2);
    GlowBaseDir(1, (p1 + 0.5235988f) - 0.17453294f, p2 + 0.34906587f);
    GlowBaseDir(2, (p1 - 0.5235988f) + 0.17453294f, p2 + 0.34906587f);
    GlowBaseDir(3, p1 - 0.5235988f, p2);
    GlowBaseDir(4, p1 - 0.17453294f, p2 - 0.34906587f);
    GlowBaseDir(5, p1 + 0.17453294f, p2 - 0.34906587f);
    GlowBaseDir(6, p1, p2);
    memset(&s_glowMesh, 0, sizeof(s_glowMesh));
    s_glowMesh.vcount = 8u;
    for (i = 1; i < 8; i++) {
        s_glowMesh.v[i][3] = 0.96875f;
        s_glowMesh.v[i][4] = 0.15625f;
        s_glowMesh.v[i][5] = (i == 7) ? 1.0f : 0.0f;
    }
    /* Records: six 3-vertex triangle records ({off7, offA, offB}) then the
     * zero terminator at rec[24]; each triangle record is four u32 words. */
    for (k = 0; k < 6; k++) {
        s_glowMesh.rec[k * 4 + 0] = 3u;
        s_glowMesh.rec[k * 4 + 1] = tri[k][0];
        s_glowMesh.rec[k * 4 + 2] = tri[k][1];
        s_glowMesh.rec[k * 4 + 3] = tri[k][2];
    }
    s_glowMesh.rec[24] = 0u;
    s_glowReady = 1;
}

static void GlowDraw(float x, float y, float z, float radius) {
    float dx, dy, dz, inv;
    int i;
    dx = s_glowCamX - x;
    dy = s_glowCamY - y;
    dz = s_glowCamZ - z;
    inv = 1.0f / sqrtf(dz * dz + dy * dy + dx * dx);
    for (i = 0; i < 7; i++) {
        float tx = s_glowBase[i][0] + inv * dx;
        float ty = s_glowBase[i][1] + dy * inv;
        float tz = s_glowBase[i][2] + dz * inv;
        float sc = radius / sqrtf(tz * tz + ty * ty + tx * tx);
        s_glowMesh.v[i + 1][0] = tx * sc;
        s_glowMesh.v[i + 1][1] = ty * sc;
        s_glowMesh.v[i + 1][2] = tz * sc;
    }
    R3D_Draw((const float *)&s_glowMesh, x, y, z);
}

/* src: FUN_00420b20/FUN_00420be0 — 14-vertex terrain-textured disc drawn
 * under every enemy ball.  Vertices lie on cos/sin(k*0.44879895)*.005 at
 * y=DAT_0043e3d8 (.0009) with W=DAT_005b0474 initialised to .5*terrain W
 * (.34455845).  Six quads connect consecutive rim vertices to their
 * mirrored partners [k+1,k,13-k,12-k].  Per call the planar UVs are
 * (worldX-.4)*20, (worldZ-.4)*20 and the disc is placed at (a,0,b) where
 * a,b already include the light-direction offset (.4*.005 each). */
typedef struct {
    u32 vcount;
    float v[14][6];
    u32 rec[31];
} DecalMesh;
static DecalMesh s_decalMesh;
static int s_decalReady;

static void DecalInit(void) {
    int k;
    if (s_decalReady) return;
    memset(&s_decalMesh, 0, sizeof(s_decalMesh));
    s_decalMesh.vcount = 14u;
    for (k = 0; k < 14; k++) {
        float a = (float)k * 0.44879895f;
        s_decalMesh.v[k][0] = cosf(a) * 0.005f;
        s_decalMesh.v[k][1] = 0.0009f;
        s_decalMesh.v[k][2] = sinf(a) * 0.005f;
        s_decalMesh.v[k][5] = 0.34455845f;
    }
    for (k = 0; k < 6; k++) {
        u32 *r = &s_decalMesh.rec[k * 5];
        int i6 = k * 0x2c;
        r[0] = 4u;
        r[1] = (u32)(i6 + 0x2c);
        r[2] = (u32)i6;
        r[3] = (u32)(0x23c - i6);
        r[4] = (u32)(0x210 - i6);
    }
    s_decalMesh.rec[30] = 0u;
    s_decalReady = 1;
}

static void DrawBallDecals(void) {
    static const float lightXZ = 0.4f;    /* _DAT_00538240/_48 at startup */
    int i, k;
    DecalInit();
    R3D_SetTexture(0);
    for (i = 0; i < g_ballCount; i++) {
        float a = lightXZ * 0.005f + g_ball[i].worldX;
        float b = lightXZ * 0.005f + g_ball[i].worldY;
        for (k = 0; k < 14; k++) {
            s_decalMesh.v[k][3] = (s_decalMesh.v[k][0] + (a - 0.4f)) * 20.0f;
            s_decalMesh.v[k][4] = (s_decalMesh.v[k][2] + (b - 0.4f)) * 20.0f;
        }
        R3D_Draw((const float *)&s_decalMesh, a, 0.0f, b);
    }
}

static void DrawTrailAndEntities(void) {
    int i;
    int gameplay = (s_sceneMode == SCENE_GAMEPLAY);
    int prelude = (s_sceneMode == SCENE_INTRO_PRELUDE);

    /* Original gameplay/death frame order: world (already queued) → player
     * (FUN_0041eaa0) → FUN_00413ec0 pickup meshes → powerups → mines →
     * enemy balls → additive glow fans → burst + ghost band → trail → orb →
     * emitter → shockwave → ball terrain decals.  Intro/prelude drop the
     * gameplay-only pieces and prelude also skips the orb/emitter. */

    /* Player ball: band first, then body, then the four orbiting pearls. */
    {
        R3D_SetTexture(3);
        RebuildBand();
        R3D_Draw(Mesh_OutVerts(s_bandMesh), G_78398, G_7839c, G_783a0);
    }
    R3D_SetTexture(3);
    R3D_Draw(Mesh_OutVerts(s_playerMesh), G_78398, G_7839c, G_783a0);
    {
        float f1 = (float)cos(G_783e4) * G_783e8;
        float f2 = (float)sin(G_783e4) * G_783e8;
        float gy = G_7839c + 0.006f;
        R3D_SetTexture(3);
        R3D_Draw(Mesh_OutVerts(s_pearlMesh), G_78398 + f1, gy, G_783a0 + f2);
        R3D_Draw(Mesh_OutVerts(s_pearlMesh), G_78398 + f2, gy, G_783a0 - f1);
        R3D_Draw(Mesh_OutVerts(s_pearlMesh), G_78398 - f2, gy, G_783a0 + f1);
        R3D_Draw(Mesh_OutVerts(s_pearlMesh), G_78398 - f1, gy, G_783a0 - f2);
    }

    /* src: FUN_00413ec0 — six authored pickup-popup meshes (FUN_0041ff80).
     * Each active entry (clock < .11) advances its clock, billboards about X
     * toward the camera with angle -(pi/2 + atan((camY-clock)/(camZ-z))),
     * is re-lit from the rotated normals and drawn at (x, clock, z).  The
     * first five fire their completion cue once past clock .03. */
    if (gameplay) {
        static const int   cue[5]  = { 0x21, 0x24, 0x20, 0x25, 0x26 };
        static const float gain[5] = { 1.2f, 1.1f, 1.4f, 1.0f, 1.0f };
        int j;
        for (j = 0; j < 6; j++) {
            float clk, angv;
            if (!(s_deathClock[j] < 0.11f)) continue;
            if (s_deathActive[j] != 0 && s_deathClock[j] > 0.03f && g_optToggle) {
                if (j < 5)
                    SfxPlayAt(cue[j], s_deathX[j], s_deathClock[j],
                              s_deathZ[j], gain[j]);
                s_deathActive[j] = 0;
            }
            s_deathClock[j] += s_sceneDt * (j < 5 ? 0.00005f : 0.000025f);
            clk = s_deathClock[j];
            angv = -1.5707964f -
                   atanf((G_783ac - clk) / (G_783b0 - s_deathZ[j]));
            Mesh_SpinX(s_deathMesh[j], angv);
            Mesh_TransformLight(s_deathMesh[j]);
            R3D_SetTexture(3);
            R3D_Draw(Mesh_OutVerts(s_deathMesh[j]), s_deathX[j], clk,
                     s_deathZ[j]);
        }
        /* src: FUN_00417ae0 resets fade to 1.0 and white gains after the
         * pickup-popup pass so powerups/mines/balls draw full bright.  The
         * death frame (g_deathFx) keeps its fade and red wash instead. */
        if (!g_deathFx && !s_sceneWashOn) {
            R3D_SetFade(1.0f);
            R3D_Gains(255.0f, 255.0f, 255.0f);
        }
    }

    /* Powerups: six FUN_0041f700 meshes already transformed by the update
     * pass; gameplay draws all six, the death frame skips entries whose
     * height is exactly 0.105 (launched/armed). */
    R3D_SetTexture(3);
    if (gameplay) for (i = 0; i < 6; i++) {
        float x, z, y;
        Mat10 mt;
        if (g_deathFx && g_pw[i].height == 0.105f) continue;
        x = g_pw[i].wx; z = g_pw[i].wy;
        y = g_pw[i].height + 0.007f;
        Mat_Identity(mt);
        if (i == 2) {
            float s, c;
            int gi = ((int)(G_783ec * 3.0f) >> 2) & 0x3ff;
            R3D_TblSinCos(gi * 2, &s, &c);
            Mat_RotateY(mt, (int)(G_783ec * 0.5f));
            Mat_Scale9(mt, s * 0.5f + 0.7f);
        } else {
            Mat_RotatePairs(mt, 0x200);
            Mat_RotateY(mt, (int)G_783ec);
        }
        Mesh_Transform(s_pwMesh[i], mt);
        R3D_Draw(Mesh_OutVerts(s_pwMesh[i]), x, y, z);
    }

    /* Mines (src: DAT_005803bc mesh spun by MinesUpdate, drawn at
     * timer+0.013; prelude and regular intro do not draw them). */
    R3D_SetTexture(3);
    if (gameplay) for (i = 0; i < g_mineCount; i++) {
        Mat10 mt;
        float x = g_mine[i].wx, z = g_mine[i].wy;
        Mat_Identity(mt);
        Mat_RotateY(mt, (int)(G_783e0 * 325.94931f));
        Mesh_Transform(s_mineMesh, mt);
        R3D_Draw(Mesh_OutVerts(s_mineMesh), x, g_mine[i].timer + 0.013f, z);
    }

    /* Enemy balls: four per-style spheres.  The transform sequence matches
     * the draw loop: base matrix, RotateY(-angle), RotateZ(spin), RotateY
     * (angle); drawn at y=.005 in the prelude, intro, gameplay and death. */
    R3D_SetTexture(3);
    for (i = 0; i < g_ballCount; i++) {
        int style = g_ball[i].speed;
        float x = g_ball[i].worldX, z = g_ball[i].worldY;
        if (style < 0 || style > 3) style = 0;
        if (g_ballMatrixValid[i])
            Mesh_Transform(s_enemyMesh[style], g_ballMatrix[i]);
        R3D_Draw(Mesh_OutVerts(s_enemyMesh[style]), x, 0.005f, z);
    }

    /* src: FUN_00405270/FUN_00405290 additive glow billboards — every ball
     * (radius .0055) and, in gameplay/death, every mine (radius .003). */
    GlowMeshInit();
    s_glowCamX = G_783a8;
    s_glowCamY = G_783ac;
    s_glowCamZ = G_783b0;
    R3D_SetTexture(3);
    R3D_SetBlendAdd(1);
    for (i = 0; i < g_ballCount; i++)
        GlowDraw(g_ball[i].worldX, 0.005f, g_ball[i].worldY, 0.0055f);
    if (gameplay) for (i = 0; i < g_mineCount; i++)
        GlowDraw(g_mine[i].wx, g_mine[i].timer + 0.013f, g_mine[i].wy, 0.003f);
    R3D_SetBlendAdd(0);

    /* src: FUN_00416660 — death burst via FUN_0040dbf0 textured particle
     * quads: 3 batches of 160 in green/red/white (gameplay/death only). */
    if (s_deathPartOn && gameplay) {
        int batch, pi;
        static const int pc[3][3] = {
            {  95, 223,  95 },     /* 0x5fdf5f */
            { 255, 127, 127 },     /* 0xff7f7f */
            { 223, 223, 223 }      /* 0xdfdfdf */
        };
        for (batch = 0; batch < 3; batch++)
            for (pi = batch * 160; pi < (batch + 1) * 160; pi++) {
                float *p = s_deathPart[pi];
                DrawParticleQuad(p[0], p[1], p[2],
                                 pc[batch][0], pc[batch][1], pc[batch][2]);
            }
    }

    /* src: FUN_0041a1f0 bVar4 ghost — the standalone band mesh DAT_0057f338
     * is drawn a second time at the spiralling burst ghost position. */
    if (s_dGhostOn && gameplay) {
        R3D_SetTexture(3);
        R3D_Draw(Mesh_OutVerts(s_bandMesh), s_dGhostX, s_dGhostY, s_dGhostZ);
    }

    /* src: FUN_00417ae2 gameplay trail draw — each segment is one of the
     * two FUN_0041f390 lathes at x/y cells, descending from .008 (normal) or
     * .01 (hit) by age*8e-05. */
    if (gameplay) {
        R3D_SetTexture(3);
        for (i = 0; i < g_trailCount; i++) {
            float x = 0.4015625f + (float)g_trail[i].x * 0.003125f;
            float z = 0.4015625f + (float)g_trail[i].y * 0.003125f;
            float y = (g_trail[i].hit ? 0.01f : 0.008f)
                    - (float)g_trail[i].age * 8e-05f;
            R3D_Draw(Mesh_OutVerts(g_trail[i].hit ? s_trailHitMesh : s_trailMesh),
                     x, y, z);
        }
    }

    /* Homing orb (src: FUN_00413ad0) and drifting trail emitter
     * (src: FUN_00413570); the prelude does not update or draw either. */
    if (G_544c0c != 0.0f && !prelude) {
        Mesh_SpinY(s_orbMesh, G_544c14);
        Mesh_TransformLight(s_orbMesh);
        R3D_SetTexture(3);
        R3D_Draw(Mesh_OutVerts(s_orbMesh), G_544c00, G_544c04, G_544c08);
        R3D_Draw(Mesh_OutVerts(s_orbTipMesh), G_544c00,
                 cosf(s_orbBob) * 0.001f + G_544c04 + 0.0017f, G_544c08);
    }
    if (G_544be0 != 0.0f && !prelude) {
        float ang = (float)G_544bf0 * 0.0030679616f; /* 2*pi/2048 */
        float ca = (float)cos(ang), sa = (float)sin(ang);
        float sc = (float)cos(G_544bf4) * 0.4f + 1.0f;
        float yBob = (float)sin(G_544bf4) * 0.002f + 0.005f;
        float *out = Mesh_OutVerts(s_emitterTipMesh);
        int ti;
        R3D_SetTexture(3);
        R3D_Draw(Mesh_OutVerts(s_emitterMesh), G_544bd8, 0.005f, G_544bdc);
        for (ti = 0; ti < s_tipVerts; ti++) {
            const float *bv = &s_tipBase[ti * 6];
            float *ov = &out[1 + ti * 6];
            float x = bv[0] * sc, y = bv[1] * sc, z = bv[2] * sc;
            ov[0] = x * ca - z * sa;
            ov[1] = y;
            ov[2] = z * ca + x * sa;
            ov[3] = bv[3];
            ov[4] = bv[4];
            ov[5] = bv[5];
        }
        R3D_Draw(out, G_544bd8, yBob, G_544bdc);
    }

    /* src: FUN_0041a0a0 additive ground shockwave, then the effect-sprite
     * pass's terrain decals under each ball (FUN_00420be0). */
    Shockwave_Draw3D();
    if (gameplay && !g_deathFx && !s_sceneWashOn) {
        /* Restore the frame's fade before the decal pass, matching the
         * local_1c restore at the end of FUN_00417ae0. */
        R3D_SetFade(G_536118);
        R3D_Gains(255.0f, 255.0f, 255.0f);
    }
    DrawBallDecals();
}

/* HUD is authored in the original 640x480 space.  It is scaled uniformly by
 * the 4:3 height-fit scale and anchored to the real client corners, so on
 * 16:9/16:10 fullscreen or maximized windows icons stay crisp at the screen
 * corners instead of stretching or sitting inside the 4:3 safe area. */
static int HudS(float v) { return (int)(v * Win_UIScale() + 0.5f); }

static void DrawHudNumber(u32 value, int digits, int sx, int sy,
                          int tr, int tg, int tb) {
    u32 div = 1;
    int i;
    int step = HudS(16.0f);
    int cw = step, ch = HudS(20.0f);
    for (i = 1; i < digits; i++) div *= 10u;
    for (i = 0; i < digits; i++) {
        int d = (int)((value / div) % 10u);
        Win_DrawAtlasRectTint(3, 80 + d * 16, 1, 16, 20,
                              sx + i * step, sy, cw, ch, 1.0f,
                              tr, tg, tb);
        if (div) div /= 10u;
    }
}

static void DrawHud(float dt) {
    int step = (int)dt;
    u32 target;
    if (step < 0) step = 0;
    if (step > 100) step = 100;
    /* The 3D pass leaves the last entity tint active; the HUD atlas must be
     * drawn with neutral gains or the score/lives inherit mine red etc. */
    R3D_Gains(255.0f, 255.0f, 255.0f);

    /* src: FUN_004224e0 smoothing */
    target = (G_78364 > 0) ? (u32)G_78364 : 0u;
    if (G_hudTime < target) {
        G_hudTime += (u32)step * 32u;
        if (G_hudTime > target) G_hudTime = target;
    } else if (G_hudTime > target) {
        u32 d = (u32)step * 32u;
        G_hudTime = (G_hudTime > d) ? (G_hudTime - d) : 0u;
        if (G_hudTime < target) G_hudTime = target;
    }
    target = (g_score > 0) ? (u32)g_score : 0u;
    if (G_hudScore > target) G_hudScore = target;
    else if (G_hudScore < target) {
        G_hudScore += (u32)step;
        if (G_hudScore > target) G_hudScore = target;
    }
    G_hudPulse = ((u32)step / 2u + G_hudPulse) & 0x7fu;

    /* Icons: raeh (64,32), kclc (96,32), lvel (128,32), crep (216,32). */
    {
        int W = (int)Win_W(), H = (int)Win_H();
        int step = HudS(16.0f);
        int clockX = W - HudS(32.0f);
        int bottomY = H - HudS(20.0f);
        int topDigitY = HudS(4.0f);
        Win_DrawAtlasRect(3, 64, 32, 32, 32,
                          0, 0, HudS(32), HudS(32), 1.0f);
        Win_DrawAtlasRect(3, 96, 32, 32, 32,
                          clockX, 0, HudS(32), HudS(32), 1.0f);
        Win_DrawAtlasRect(3, 128, 32, 64, 24,
                          0, bottomY, HudS(64), HudS(20), 1.0f);
        Win_DrawAtlasRect(3, 216, 32, 24, 24,
                          HudS(96), bottomY, HudS(26), HudS(20), 1.0f);

        /* src: FUN_004224e0 pulse tint — the time digits pulse amber when
         * the clock is below 0x2801, and the lives digits pulse amber at <2
         * lives.  Color is (pulse+0x80) in R and G, 0 in B. */
        {
            int pulse = (int)G_hudPulse + 0x80;
            int timeR = 255, timeG = 255, timeB = 255;
            int livesR = 255, livesG = 255, livesB = 255;
            if (G_hudTime < 0x2801u) { timeR = pulse; timeG = pulse; timeB = 0; }
            if (g_lives < 2) { livesR = pulse; livesG = pulse; livesB = 0; }

            DrawHudNumber((u32)(g_lives > 0 ? g_lives : 0),
                          g_lives < 10 ? 1 : 2, HudS(32), topDigitY,
                          livesR, livesG, livesB);
            DrawHudNumber((u32)(g_levelNo > 0 ? g_levelNo : 0), 2,
                          HudS(64), bottomY, 255, 255, 255);
            DrawHudNumber(G_hudTime >> 10, 2, clockX - 2 * step,
                          topDigitY, timeR, timeG, timeB);
            DrawHudNumber((u32)(G_7836c > 0 ? G_7836c : 0),
                          G_7836c >= 100 ? 3 : 2, HudS(121), bottomY,
                          255, 255, 255);
            DrawHudNumber(G_hudScore, 6, W - 6 * step, bottomY,
                          255, 255, 255);
        }
    }
}

static void Draw3DScene(float dt) {
    float camX, camY, camZ;

    s_sceneDt = dt;
    R3D_ClearZ();
    camX = G_783a8;
    camY = G_783ac - G_7842c * 1.1f;
    camZ = G_7842c + G_783b0;
    R3D_Camera(camX, camY, camZ,
               G_783b8, G_783bc, (int)(G_78440 + G_783c0));
    Sound_ListenerPos(camX, camY, camZ);   /* src: FUN_0040a280 per frame */
    /* src: FUN_0041a1f0 FUN_0040bc90(255,fVar14,fVar14).  During the
     * terminal countdown fVar14 ramps 255 -> 174, producing the red/pink
     * wash seen on the Game Over reference.  Pause/quit-confirm overlays
     * supply their own FUN_0040bc90 wash for the same field pass. */
    if (s_sceneWashOn)
        R3D_Gains(s_sceneWashR, s_sceneWashG, s_sceneWashB);
    else
        R3D_Gains(255.0f, s_deathGain, s_deathGain);

    /* src: FUN_0041e3b0 exact world sequence:
     *   texture2: static base mesh -> FUN_0041d260 water runs
     *   FUN_00416b90 shader/mesh shadow pass (W=.5)
     *   texture0: FUN_0041d440 terrain runs -> FUN_00416de0 pass2 (W=.35)
     *   texture1: dynamic projected sky out-block
     *   (FUN_00405b10 2px border; port keeps border after Flush for the
     *    same visible frame result because R3D_Border writes the FB direct)
     *   texture0: FUN_0041db50 + FUN_0041dd00 slanted waterline strips
     *   texture2: FUN_0041d630 + FUN_0041d830 + FUN_0041d9c0 shore lips
     *             + FUN_0041d060 fill-region quads for markers 1..15
     *   texture3: static overlay quad &DAT_0043e448 (banner skirt, W=.7)
     *   then the outer-frame entity pass and HUD. */
    WorldProjectUpdate(camX, camY, camZ);
    DrawWorldBaseMesh();
    DrawWaterRuns();
    DrawEntityShadows();
    DrawTerrainRuns();
    DrawEntityShadows2();
    DrawSkyPlane(camX, camY, camZ);
    DrawSlantedStripsDB50();
    DrawSlantedStripsDD00();
    DrawBoundaryLips();
    DrawSpecialFills();
    DrawStaticOverlay();

    if (s_plaqueOverlay) {
        /* src: FUN_0041a1f0 terminal plaque pass — save gains, switch to
         * the top-down camera (a5=0xfffffe02), spin/light DAT_00579f00 and
         * draw it at (0, local_98, .003), then restore camera and gains
         * before the entity pass.  No depth clear, matching FUN_0041a1f0. */
        R3D_Flush();
        if (!s_deathPlaque) s_deathPlaque = Mesh_Plaque();
        R3D_Gains(255.0f, 255.0f, 255.0f);
        R3D_Camera(0.0f, 0.0f, 0.0f, 0, 0xfffffe02, 0);
        Mesh_SpinZ(s_deathPlaque, s_plaqueSpin);
        Mesh_TransformLight(s_deathPlaque);
        R3D_SetTexture(3);
        R3D_Draw(Mesh_OutVerts(s_deathPlaque), 0.0f, s_plaqueCreep, 0.003f);
        R3D_Flush();
        R3D_Camera(G_783a8, G_783ac - G_7842c * 1.1f, G_7842c + G_783b0,
                   G_783b8, G_783bc, (int)(G_78440 + G_783c0));
        if (s_sceneWashOn)
            R3D_Gains(s_sceneWashR, s_sceneWashG, s_sceneWashB);
        else
            R3D_Gains(255.0f, s_deathGain, s_deathGain);
    }
    DrawTrailAndEntities();

    /* One worker-pool pass for the whole scene: every R3D_Draw above queued
     * its triangles and recorded the bound atlas slot. */
    R3D_Flush();
    R3D_Border();                       /* src: FUN_00405b10 2px frame */

    /* HUD uses the same dt as the original FUN_004224e0 call. */
    (void)dt;
}

static void DrawScene(float dt) {
    const char *twoD = getenv("AIRX_2D");
    if (twoD && *twoD) {
        DrawField();
        return;
    }
    Draw3DScene(dt);
    DrawHud(dt);
}

/* src: FUN_00420120's COMPLETE (index 0) and GAME (index 5) flat slab
 * meshes, built once on demand from FUN_00403e50 and light-baked. */
static void EnsureSlabs(void) {
    if (!s_clearSlab)
        s_clearSlab = Mesh_FlatSlab(-0.015f, -0.003f, 0.03f, 0.006f,
                                    0.501953125f, 0.998046875f,
                                    0.345703125f, 0.435546875f);
    if (!s_gameSlab)
        s_gameSlab = Mesh_FlatSlab(-0.007f, -0.003f, 0.014f, 0.006f,
                                   0.001953125f, 0.248046875f,
                                   0.720703125f, 0.810546875f);
}

/* Top-down slab pass shared by FUN_00418dd0 / FUN_00419570: set a fixed
 * straight-down camera, draw the sliding banner plate(s) at height y, then
 * restore the gameplay camera before the remaining screen-space effects. */
static void SequenceSlabPass(float y, int withGame) {
    EnsureSlabs();
    R3D_Gains(255.0f, 255.0f, 255.0f);
    R3D_ClearZ();
    R3D_Camera(0.0f, 0.0f, 0.0f, 0, 0xfffffe00, 0);
    R3D_SetTexture(3);
    if (withGame)
        R3D_Draw(Mesh_OutVerts(s_gameSlab), 0.0f, y, 0.0f);
    R3D_Draw(Mesh_OutVerts(s_clearSlab), 0.0f, y, withGame ? -0.008f : 0.0f);
    R3D_Flush();
    R3D_Camera(G_783a8, G_783ac - G_7842c * 1.1f,
               G_7842c + G_783b0, G_783b8, G_783bc, (int)(G_78440 + G_783c0));
}

/* src: FUN_004165d0 — seed the 480-particle burst at the impact point.
 * Three 160-particle batches follow at DAT_00544c38/5b38/6a38; each
 * particle is {x,y,z,vx,vy,vz} with the original random ranges. */
static void DeathBurst(float x, float y, float z) {
    int i;
    for (i = 0; i < DEATH_PARTS; i++) {
        float *p = s_deathPart[i];
        p[0] = x; p[1] = y; p[2] = z;
        p[3] = (float)((int)(Sound_Rand() & 0xff) - 0x80) * 5e-07f;
        p[4] = (float)(Sound_Rand() & 0x7f) * 1.5e-06f;
        p[5] = (float)((int)(Sound_Rand() & 0xff) - 0x80) * 5e-07f;
    }
    s_deathPartOn = 1;
}

/* src: FUN_0041a1f0 — per-life death + respawn cinematic.  This is one
 * continuous dt-driven loop, not a set of hand-authored phases:
 *
 *   0.00-1.03s  bounce up from the impact point on a parabola, drifting
 *               with the collision impulse (G_78420/G_78424)
 *   1.03s       burst: 480 particles, six authored effect meshes, player
 *               height pinned to .5; a ghost copy of the player spirals up
 *   3.00s       terminal (lives 0): red wash + Game Over plaque, waits for
 *               a key (60s cap).  otherwise: grid respawn at cell (32,0),
 *               y=.1, loop sound 7, drop to .008
 *   4.00s       cleanup (FUN_00414ec0 mines), flags cleared, normal play.
 *
 * The old port's linear 3-second glide back to the death point had no
 * counterpart in the original and is why the sequence looked wrong. */
static void DeathSequence(void) {
    int dti;
    int timer = 4000;              /* local_9c */
    int phase = 0;                 /* bVar4: burst/ghost phase */
    int ticked = 0;                /* bVar3 */
    int ack = 0;                   /* bVar6 */
    int terminalDone = 0;          /* bVar5 */
    int terminal = (g_lives <= 0);
    int loopCh;
    float velY = 0.00018f;         /* local_6c */
    float orbit = 0.0f;            /* local_80 */
    float rise = 0.0f;             /* local_74 */
    float creep = -0.3f;           /* local_98 (watermark slide) */
    float spin = 0.0f;             /* local_90 */
    float twirl = 0.0f;            /* local_84 camera wobble input */
    float twirlAmp = 0.0f;         /* local_94 camera wobble amplitude */
    int   shake = 0;               /* local_78 */
    float redGain = 255.0f;        /* fVar14 */
    float burstX = 0.0f, burstZ = 0.0f;
    float driftX = 0.0f, driftZ = 0.0f;
    DWORD prev, now;
    int i;

    if (g_trailLoop > 0) { Sfx_StopChannel(g_trailLoop); g_trailLoop = 0; }
    if (g_warnLoop > 0) { Sfx_StopChannel(g_warnLoop); g_warnLoop = 0; }

    R3D_SetFade(0.8f);
    G_536118 = 0.8f;
    G_78d20 = 0.00028f;
    G_544c10 = -1.0f;
    SfxPlayAt(5, G_78398, G_7839c, G_783a0, 1.0f);
    loopCh = Sfx_StartLoop(0x11, G_78398, G_7839c, G_783a0, 1.0f);
    /* src: FUN_0041a1f0 entry — if the impact pool is still active
     * (DAT_00579e8c < 1000), spill it over every trail segment before the
     * trail is detached. */
    if (s_impactTimer < 1000) TrailDeathBurst();

    /* Clear the carved trail and detach it, exactly like the entry of
     * FUN_0041a1f0.  The grid cells become water again. */
    for (i = 0; i < 4096; i++) if (g_cell[i] == 0x40) g_cell[i] = 0;
    g_trailCount = 0;
    G_783c4 = 0;
    G_78410 = 0;

    /* Authored effect channels: timer expiry already armed channel 5 at the
     * player position via FUN_00413d00.  Mine/orb deaths arm no channel, so
     * nothing extra is forced here. */
    g_deathFx = 1;
    s_deathGain = 255.0f;
    s_deathPartOn = 0;
    s_dGhostOn = 0;
    s_ringOn = 0;
    if (s_deathHitFx) {
        /* src: entry FUN_00419f70(x,0.025,z,255,50,0) when DAT_00579e94. */
        Shockwave_Start(G_78398, 0.025f, G_783a0, 255, 50, 0);
        s_deathHitFx = 0;
    }

    prev = GetTickCount();
    for (;;) {
        now = GetTickCount();
        dti = (int)(now - prev);
        prev = now;
        if (dti < 0) dti = 0;
        if (dti > 100) dti = 100;

        Music_Stepper((float)dti);
        R3D_FadeRamp((float)dti);
        if (timer > 0) (void)KeyEventGet();
        timer -= dti;

        /* src: one of four pre-burst cues cycles globally across deaths;
         * the cycle advances only when the toggle/sound option is enabled. */
        if (!ticked && timer < 0xf0a) {
            if (g_optToggle) {
                static const int cue[4] = { 0x27, 0x2b, 0x2c, 0x34 };
                s_deathCueCycle = (s_deathCueCycle + 1) & 3;
                SfxPlayAt(cue[s_deathCueCycle], G_78398, G_7839c, G_783a0, 1.5f);
            }
            ticked = 1;
        }

        G_783ac = 0.103f;

        if (!phase) {
            G_7839c += (float)dti * velY;
            G_78398 += (float)dti * G_kickX;
            G_783a0 += (float)dti * G_kickZ;
            if (G_78398 < 0.39f) G_78398 = 0.39f;
            if (G_78398 > 0.61f) G_78398 = 0.61f;
            if (G_783a0 < 0.39f) G_783a0 = 0.39f;
            if (G_783a0 > 0.61f) G_783a0 = 0.61f;
            G_783ac = (G_7839c - 0.008f) * 0.5f + 0.103f;
            velY -= (float)dti * 3.5e-07f;
            if (G_7839c < 0.008f) {
                /* src: burst.  FUN_00419f70's cyan flash, loop 0x11 stops,
                 * sound 4, particle spray, then the player is parked at .5
                 * and the ghost copy starts at the impact point. */
                if (loopCh > 0) { Sfx_StopChannel(loopCh); loopCh = 0; }
                SfxPlayAt(4, G_78398, G_7839c, G_783a0, 1.3f);
                DeathBurst(G_78398, G_7839c, G_783a0);
                Shockwave_Start(G_78398, 0.025f, G_783a0, 0, 255, 255);
                phase = 1;
                twirlAmp = 13.0f;
                twirl = 0.0f;
                G_7839c = 0.5f;
                G_536118 = 0.55f;
                R3D_SetFade(0.55f);
                burstX = G_78398;
                burstZ = G_783a0;
                rise = 0.015f;
                driftX = (0.5015625f - G_78398) * 0.0007f;
                driftZ = (0.4015625f - G_783a0) * 0.0007f;
                s_dGhostOn = 1;
            }
        }

        G_783e8 = 0.0057f;          /* DAT_005783e8 before respawn */

        /* src: FUN_0041a1f0 camera wobble — amplitude starts at 13 at the
         * burst and decays at dt*.01; phase advances at dt*.01. */
        twirlAmp -= (float)dti * 0.01f;
        if (twirlAmp < 0.0f) twirlAmp = 0.0f;
        twirl += (float)dti * 0.01f;
        G_783c0 = (int)(sinf(twirl) * twirlAmp);
        if (g_lives <= 0) {
            shake += dti;
            if (shake > 0x800) shake = 0x800;
            G_783c0 += shake;
        }

        if (timer < 1000) {
            if (terminal) {
                if (!terminalDone) {
                    Music_Fade(0.0003f);
                    SfxPlay(0x18);
                    terminalDone = 1;
                }
                spin += (float)dti * 0.003f;
                if (spin > 6.2831855f) spin -= 6.2831855f;
                creep += (float)dti * 0.0003f;
                if (creep > -0.03f) creep = -0.03f;
                redGain = 165.0f - creep * 300.0f;
                if (redGain > 255.0f) redGain = 255.0f;
                if (redGain < 0.0f) redGain = 0.0f;
                s_deathGain = redGain;
                if (timer < 0) {
                    if (!ack) {
                        ack = 1;
                        if (g_optToggle) SfxPlay(0x1f);
                    }
                    if (KeyEventGet() != 0) {
                        SfxPlay(0x16);
                        break;
                    }
                }
                if (timer < -60000) break;
            } else {
                /* Respawn: the original resets the grid cell to the top
                 * centre every frame and drops the new ball in. */
                G_78380 = 0.0f;
                G_7837c = 32.0f;
                G_78384 = 32.0f;
                G_78388 = 0.0f;
                if (G_7839c == 0.5f) {
                    G_7839c = 0.1f;
                    loopCh = Sfx_StartLoop(7, G_78398, 0.1f, G_783a0, 1.0f);
                }
                if (G_7839c > 0.008f) {
                    G_7839c -= (float)dti * 9e-05f;
                    if (G_7839c < 0.008f) G_7839c = 0.008f;
                    if (loopCh > 0)
                        Sfx_MoveChannel(loopCh, G_78398, G_7839c, G_783a0);
                }
                G_783e8 = 0.0037f;
                if (timer < 0) {
                    SfxPlayAt(9, G_78398, G_7839c, G_783a0, 1.0f);
                    if (loopCh > 0) { Sfx_StopChannel(loopCh); loopCh = 0; }
                    MineReset();     /* src: FUN_00414ec0 */
                    G_78410 = 0;
                    G_544c10 = 1.0f;
                    G_kickX = 0.0f;
                    G_kickZ = 0.0f;
                    G_7839c = 0.008f;
                    G_78398 = 0.5015625f;
                    G_783a0 = 0.4015625f;
                    G_7838c = 1.0f;
                    g_deathFx = 0;
                    s_deathPartOn = 0;
                    s_dGhostOn = 0;
                    s_ringOn = 0;
                    s_deathGain = 255.0f;
                    R3D_SetFade(1.0f);
                    return;
                }
            }
        } else if (phase) {
            G_78398 += (float)dti * driftX;
            G_783a0 += (float)dti * driftZ;
            if ((0.5015625f - G_78398) * driftX < 0.0f)
                G_78398 = 0.5015625f;
            if ((0.4015625f - G_783a0) * driftZ < 0.0f)
                G_783a0 = 0.4015625f;
            rise += (float)dti * 5e-05f;
            burstZ -= (float)dti * 3e-05f;
            orbit += (float)dti * 0.007f;
        }

        G_783a8 = (G_78398 - 0.4f) * 0.5f + 0.45f;
        G_783b0 = (G_783a0 - 0.4f) * 0.5f + 0.35f;

        /* src: FUN_00416940 / FUN_00414740 / FUN_00414f80 / FUN_00415f50 */
        FillUpdate((float)dti);
        BallsUpdate((float)dti);
        /* src: during the burst/ghost phase mines are frozen except for
         * their launch timer advancing at dt*.00015; otherwise normal update. */
        if (phase) {
            for (i = 0; i < g_mineCount; i++)
                g_mine[i].timer += (float)dti * 0.00015f;
        } else {
            MinesUpdate((float)dti);
        }
        PowerupsUpdate((float)dti);
        BackdropPhaseUpdate((float)dti);
        if (phase) {
            /* src: FUN_00416660 — particle integration and gravity. */
            for (i = 0; i < DEATH_PARTS; i++) {
                float *p = s_deathPart[i];
                p[0] += p[3] * (float)dti;
                p[1] += p[4] * (float)dti;
                p[2] += p[5] * (float)dti;
                p[4] -= (float)dti * 1.5e-07f;
            }
            s_dGhostX = burstX + sinf(orbit) * 0.01f;
            s_dGhostY = rise;
            s_dGhostZ = burstZ + (cosf(orbit) - 1.0f) * 0.01f;
        }

        /* src: FUN_0041eba0 / DAT_005783e4 update in the death loop. */
        {
            float tilt = (float)dti * 0.04f;
            if (tilt > 1.5707964f) tilt = 1.5707964f;
            G_783d4 = tilt;
            s_bandAngle -= G_783d4;
            if (s_bandAngle < 0.0f) s_bandAngle += 6.2831855f;
            G_783e4 += 0.007f * (float)dti;
            while (G_783e4 > 6.2831853f) G_783e4 -= 6.2831853f;
        }

        HomingOrbUpdate((float)dti);
        TrailEmitterUpdate((float)dti);
        if (g_lives > 0) ScoreUpdate();

        /* src: FUN_0041a0a0 advances the additive ground shockwave quad
         * before the frame draw (the quad itself is queued in the entity
         * pass after the orb and emitter). */
        Shockwave_Update((float)dti);

        if (!Win_Frame()) break;
        /* Fallback backdrop for the rolled terminal camera: the world sky
         * plane cannot cover rays that tilt above the horizon, and black
         * corners are not part of the original presentation. */
        Win_Clear(terminal ? 0xCEB9 : 0);
        s_plaqueOverlay = (terminal && timer < 1000 && creep > -0.3f);
        s_plaqueCreep = creep;
        s_plaqueSpin = spin;
        DrawScene((float)dti);
        s_plaqueOverlay = 0;
        ImpactUpdateDraw((float)dti);
        EmitterParticlesDraw();
        SparklesUpdateDraw((float)dti);
        FireworksUpdateDraw((float)dti);
        Win_EndScene();
        Win_PaceFrame();
    }

    if (loopCh > 0) { Sfx_StopChannel(loopCh); loopCh = 0; }
    g_deathFx = 0;
    s_deathPartOn = 0;
    s_dGhostOn = 0;
    s_ringOn = 0;
    s_deathGain = 255.0f;
    R3D_SetFade(1.0f);
}

/* src: FUN_00418dd0 — level clear cinematic.  A 4s fly-over: the COMPLETE
 * banner slab slides up under a top-down camera, the scene dims to black
 * over the last 2.55s, and sparkles/fireworks carry over from gameplay. */
static int LevelClearSequence(void) {
    DWORD prev, now;
    int timer = 4000;
    int latch = 1;
    int loopCh;
    int i;
    float bannerY = -0.1f;
    float origMaster;

    if (g_warnLoop > 0) { Sfx_StopChannel(g_warnLoop); g_warnLoop = 0; }
    if (g_trailLoop > 0) { Sfx_StopChannel(g_trailLoop); g_trailLoop = 0; }
    origMaster = Sfx_GetMasterVolume();
    G_544c10 = -1.0f;
    g_score += (G_78364 * 50) / 1000;
    G_783c4 = 0;
    G_78410 = 0;
    R3D_SetSceneGain(1.0f);
    SfxPlay(0x19);
    Music_Fade(0.001f);
    loopCh = Sfx_StartLoop(7, G_78398, G_7839c, G_783a0, 1.0f);
    prev = GetTickCount();

    for (;;) {
        int dt;
        now = GetTickCount();
        dt = (int)(now - prev);
        prev = now;
        if (dt < 0) dt = 0;
        if (dt > 100) dt = 100;
        Music_Stepper((float)dt);
        timer -= dt;
        if (timer < 0) break;

        if (latch && timer < 3000) {
            int idx;
            latch = 0;
            s_clearCycle = (s_clearCycle + 1) & 3;
            if (g_optToggle) {
                idx = s_clearCycle == 1 ? 0x2d :
                      s_clearCycle == 2 ? 0x2e :
                      s_clearCycle == 3 ? 0x2f : 0x33;
                SfxPlayAt(idx, G_78398, G_7839c, G_783a0, 1.5f);
            }
        }
        if (timer < 2550) {
            float light = (float)timer * 0.1f;
            Sfx_SetMasterVolume((float)timer * origMaster * 0.00039215686f);
            R3D_SetSceneGain(light / 255.0f);
        }
        bannerY += (float)dt * 8e-05f;
        if (bannerY > -0.038f) bannerY = -0.038f;
        G_7839c += (float)dt * 2.2e-05f;
        G_783e8 = 0.0037f;
        G_783a8 = (G_78398 - 0.4f) * 0.5f + 0.45f;
        G_783b0 = (G_783a0 - 0.4f) * 0.5f + 0.35f;
        G_783ac = (G_7839c - 0.013f) * 0.5f + 0.103f;
        if (loopCh > 0)
            Sfx_MoveChannel(loopCh, G_78398, G_7839c, G_783a0);

        FillUpdate((float)dt);
        BallsUpdate((float)dt);
        MinesUpdate((float)dt);
        PowerupsUpdate((float)dt);
        {
            float tilt = (float)dt * 0.04f;
            if (tilt > 1.5707964f) tilt = 1.5707964f;
            G_783d4 = tilt;
            s_bandAngle -= G_783d4;
            if (s_bandAngle < 0.0f) s_bandAngle += 6.2831855f;
            G_783e4 += (float)dt * 0.013f;
            if (G_783e4 > 6.2831855f) G_783e4 -= 6.2831855f;
        }
        R3D_Camera(G_783a8, G_783ac - G_7842c * 1.1f,
                   G_7842c + G_783b0, G_783b8, G_783bc,
                   (int)(G_78440 + G_783c0));
        if (!Win_Frame()) break;
        Win_Clear(0);
        DrawScene((float)dt);
        SequenceSlabPass(bannerY, 0);
        if (timer > 2000) SparklesUpdateDraw((float)dt);
        FireworksUpdateDraw((float)dt);
        HomingOrbUpdate((float)dt);
        TrailEmitterUpdate((float)dt);
        EmitterParticlesDraw();
        Win_EndScene();
        Win_PaceFrame();
    }

    MineReset();
    G_78410 = 0;
    G_783ac = 0.103f;
    if (loopCh > 0) Sfx_StopChannel(loopCh);
    for (i = 0; i < 6; i++) {
        if (g_pw[i].loopCh > 0) {
            Sfx_StopChannel(g_pw[i].loopCh);
            g_pw[i].loopCh = 0;
        }
    }
    Sfx_SetMasterVolume(origMaster);
    R3D_SetSceneGain(1.0f);
    R3D_SetFade(1.0f);
    R3D_Gains(255.0f, 255.0f, 255.0f);
    return 1;
}

/* src: FUN_00419570 — final level / game won cinematic.  GAME+COMPLETE
 * banners slide up, the camera orbits the field, fireworks launch while the
 * light is high, then any key (or 90s timeout) starts the fade-out and the
 * GAME banner descends. */
static int WinSequence(void) {
    DWORD prev, now;
    int local50 = 0;             /* win dwell timer (ms) */
    int latch = 0;
    int loopCh;
    int i;
    float origMaster;
    float light = 255.0f;
    float bannerY = -0.12f;
    float local48 = 0.0f;        /* fade-in rate once triggered */
    float local54 = 2e-05f;      /* banner rise rate */
    float local68;
    float local70 = 0.0f;        /* smoothed camera yaw */
    float radius, orbit;

    if (g_warnLoop > 0) { Sfx_StopChannel(g_warnLoop); g_warnLoop = 0; }
    if (g_trailLoop > 0) { Sfx_StopChannel(g_trailLoop); g_trailLoop = 0; }
    Atlas_BindList(s_hudAtlas);
    origMaster = Sfx_GetMasterVolume();
    G_544c10 = -1.0f;
    g_score += (G_78364 * 50) / 1000;
    G_783c4 = 0;
    G_78410 = 0;
    local68 = G_7839c;
    bannerY = -0.12f;
    local54 = 2e-05f;
    local70 = 0.0f;
    radius = sqrtf((G_78398 - 0.5f) * (G_78398 - 0.5f) +
                   (G_783a0 - 0.5f) * (G_783a0 - 0.5f));
    if (radius < 0.0001f) radius = 0.0001f;
    {
        float c = (G_78398 - 0.5f) / radius;
        if (c < -1.0f) c = -1.0f;
        if (c > 1.0f) c = 1.0f;
        orbit = acosf(c);
    }
    if (G_783a0 < 0.5f) orbit = -orbit;
    R3D_SetSceneGain(1.0f);
    SfxPlay(0x17);
    Music_Fade(0.001f);
    Music_SetTrack(7, 0.0005f);
    loopCh = Sfx_StartLoop(7, G_78398, G_7839c, G_783a0, 1.0f);
    prev = GetTickCount();

    for (;;) {
        int dt;
        float fdt;
        now = GetTickCount();
        dt = (int)(now - prev);
        prev = now;
        if (dt < 0) dt = 0;
        if (dt > 100) dt = 100;
        fdt = (float)dt;
        Music_Stepper(fdt);

        bannerY += fdt * local54;
        if (bannerY > -0.033f) bannerY = -0.033f;
        local68 += fdt * 2e-05f;
        if (local68 <= 0.1f) {
            FillUpdate(fdt);
        } else {
            local68 = 0.1f;
            local50 += dt;
            if (local50 > 7000) {
                if (!latch) {
                    if (loopCh > 0) {
                        Sfx_StopChannel(loopCh);
                        loopCh = 0;
                    }
                    SysKeyHandler();
                    latch = 1;
                }
                if (KeyEventGet() != 0) {
                    local48 = 0.1f;
                    local54 = -3e-05f;
                }
            }
            if (local50 > 90000) {
                local48 = 0.1f;
                local54 = -3e-05f;
            }
            for (i = 0; i < 6; i++) {
                if (g_pw[i].timer > 1000)
                    g_pw[i].timer = (int)(Sound_Rand() & 0x3f) * 8 + 400;
                if (g_pw[i].height < 0.01f) {
                    if (light > 100.0f) FireworkBurst(i);
                    PowerupSpawn(i);
                }
            }
        }
        if (light > 200.0f) light -= fdt * 0.05f;
        light -= fdt * local48;
        if (light < 0.0f) break;
        G_7839c = local68;
        Sfx_SetMasterVolume(light * origMaster * 0.003921569f);
        if (local68 > 0.04f) G_7839c = 0.04f;
        orbit -= fdt * 0.0004f;
        if (orbit < 0.0f) orbit += 6.2831855f;
        {
            float target = (G_78398 - 0.5f) * 150.0f;
            if (target <= local70) {
                if (target < local70) {
                    local70 -= fdt * 0.01f;
                    if (local70 < target) local70 = target;
                }
            } else {
                local70 += fdt * 0.01f;
                if (local70 > target) local70 = target;
            }
            G_783c0 = (int)local70;
        }
        G_783e8 = 0.0037f;
        G_78398 = cosf(orbit) * radius + 0.5f;
        G_783a0 = sinf(orbit) * radius + 0.5f;
        G_783a8 = (G_78398 - 0.4f) * 0.5f + 0.45f;
        G_783b0 = ((G_783a0 - 0.4f) * 0.5f + 0.35f) - (local68 - 0.008f);
        G_783ac = (local68 - 0.013f) * 0.5f + 0.103f;
        if (loopCh > 0)
            Sfx_MoveChannel(loopCh, G_78398, G_7839c, G_783a0);
        Music_SetBalance(0.8f + (G_78398 - 0.5f) * 3.0f,
                         0.8f - (G_78398 - 0.5f) * 3.0f);

        BallsUpdate(fdt);
        MinesUpdate(fdt);
        PowerupsUpdate(fdt);
        HomingOrbUpdate(fdt);
        {
            float tilt = fdt * 0.04f;
            if (tilt > 1.5707964f) tilt = 1.5707964f;
            G_783d4 = tilt;
            s_bandAngle -= G_783d4;
            if (s_bandAngle < 0.0f) s_bandAngle += 6.2831855f;
            G_783e4 += fdt * 0.013f;
            if (G_783e4 > 6.2831855f) G_783e4 -= 6.2831855f;
        }
        R3D_Camera(G_783a8, G_783ac - G_7842c * 1.1f,
                   G_7842c + G_783b0, G_783b8, G_783bc,
                   (int)(G_78440 + G_783c0));
        R3D_SetSceneGain(light / 255.0f);
        if (!Win_Frame()) break;
        Win_Clear(0);
        DrawScene(fdt * 2.0f);
        SequenceSlabPass(bannerY, 1);
        if (local50 > 2000) SparklesUpdateDraw(fdt);
        FireworksUpdateDraw(fdt);
        HomingOrbUpdate(fdt);
        TrailEmitterUpdate(fdt);
        EmitterParticlesDraw();
        Win_EndScene();
        Win_PaceFrame();
    }

    MineReset();
    G_78410 = 0;
    G_783ac = 0.103f;
    if (loopCh > 0) Sfx_StopChannel(loopCh);
    for (i = 0; i < 6; i++) {
        if (g_pw[i].loopCh > 0) {
            Sfx_StopChannel(g_pw[i].loopCh);
            g_pw[i].loopCh = 0;
        }
    }
    Sfx_SetMasterVolume(origMaster);
    R3D_SetSceneGain(1.0f);
    R3D_SetFade(1.0f);
    R3D_Gains(255.0f, 255.0f, 255.0f);
    return g_score;
}

/* Stop the active loop channels.  FUN_0041bdf0/FUN_0041c4c0/FUN_004175e0/
 * FUN_004176a0 stop only the powerup loops and the warning loop — the trail
 * carving loop (DAT_00579e40) keeps running under the master-volume fade and
 * resumes if the overlay is cancelled.  The quit-confirm return path and
 * death/level transitions stop the trail loop through StopGameLoops. */
static void StopUiLoops(void) {
    int i;
    if (g_warnLoop > 0)  { Sfx_StopChannel(g_warnLoop);  g_warnLoop = 0; }
    for (i = 0; i < 6; i++) {
        if (g_pw[i].loopCh > 0) {
            Sfx_StopChannel(g_pw[i].loopCh);
            g_pw[i].loopCh = 0;
        }
    }
}

/* Stop every gameplay looping SFX channel (death/quit/level transitions). */
static void StopGameLoops(void) {
    if (g_trailLoop > 0) { Sfx_StopChannel(g_trailLoop); g_trailLoop = 0; }
    StopUiLoops();
}

/* src: FUN_004175e0 — pause 'q' save screen.  Music mutes, loops stop, the
 * sub-screen atlas binds, SaveGameScreen edits slot p1..p5 then the game
 * light and HUD bindings are restored. */
static void SavePauseFlow(void) {
    float origMusic = Music_GetMasterVolume();
    Music_SetMasterVolume(0.0f);
    StopUiLoops();
    SfxPlay(0x15);
    Atlas_BindList(Screen_Atlas_List());
    SaveGameScreen((u32)g_campaignPack, (u32)g_levelNo,
                   (u32)s_savedScoreStart, (u32)s_savedLivesStart,
                   (u32)g_resumeQuota);
    R3D_Light(0.7853981f, -0.7853981f, 0.8f, 0.2f);
    Atlas_BindList(s_hudAtlas);
    SysKeyHandler();
    Music_SetMasterVolume(origMusic);
}

/* src: FUN_004176a0 — pause 'r' load screen.  On a chosen slot the port arms
 * the campaign resume block exactly as the original globals do and requests
 * the overlay-quit path so Game_Run returns -1 to Campaign_Start. */
static void LoadPauseFlow(void) {
    float origMusic = Music_GetMasterVolume();
    int slot;
    Music_SetMasterVolume(0.0f);
    StopUiLoops();
    SfxPlay(0x15);
    Atlas_BindList(Screen_Atlas_List());
    slot = LoadGameScreen();
    R3D_Light(0.7853981f, -0.7853981f, 0.8f, 0.2f);
    Atlas_BindList(s_hudAtlas);
    if (slot != -1) {
        GameInfSlot *sl = GameInf_Slot(slot);
        g_resumeRequest = 1;
        s_resumeFlag = 1;
        G_78400 = 1;
        g_pauseResumeMode = 1;
        g_resumeScore = (int)sl->v2;
        g_resumeLevel = (int)sl->level - 1;
        g_resumeQuota = (int)sl->v4;
        g_resumeLives = (int)sl->v3;
        g_campaignPack = (int)sl->pack;
    }
    SysKeyHandler();
    Music_SetMasterVolume(origMusic);
}

/* src: FUN_00420120 mesh indices 4/6/7/8 — quit-confirm option slabs
 * (10mg Napusti igru / 20mg Sačuvaj igru / 40mg Učitaj igru / 30mg Povratak).
 * All use FUN_00403e50 with x=-0.01, z=-0.002, w=0.02, h=0.004, bevel=.0005. */
static void EnsureOptionSlabs(void) {
    if (!s_optSlabA)
        s_optSlabA = Mesh_FlatSlabBevel(-0.01f, -0.002f, 0.02f, 0.004f, 0.0005f,
                                        0.001953125f, 0.498046875f,
                                        0.533203125f, 0.623046875f);
    if (!s_optSlabB)
        s_optSlabB = Mesh_FlatSlabBevel(-0.01f, -0.002f, 0.02f, 0.004f, 0.0005f,
                                        0.501953125f, 0.998046875f,
                                        0.533203125f, 0.623046875f);
    if (!s_optSlabC)
        s_optSlabC = Mesh_FlatSlabBevel(-0.01f, -0.002f, 0.02f, 0.004f, 0.0005f,
                                        0.001953125f, 0.498046875f,
                                        0.626953125f, 0.716796875f);
    if (!s_optSlabD)
        s_optSlabD = Mesh_FlatSlabBevel(-0.01f, -0.002f, 0.02f, 0.004f, 0.0005f,
                                        0.251953125f, 0.748046875f,
                                        0.720703125f, 0.810546875f);
}

static void OptSlabDraw(Mesh *m, float y, float z, int white) {
    R3D_Gains(white ? 255.0f : 150.0f, white ? 255.0f : 150.0f,
              white ? 255.0f : 150.0f);
    R3D_Draw(Mesh_OutVerts(m), 0.0f, y, z);
}

/* src: FUN_0041c4c0 — ESC exit-confirm menu.  The field is washed white ->
 * (174,174,255) under a fixed-camera column of four option slabs; Up/Down
 * selects, Enter activates (sel0 exits with 1, sel1 queues save, sel2 queues
 * load, sel3 returns), ESC selects row 2 and fades out with 0. */
static int QuitConfirm(void) {
    DWORD prev;
    float origSfx = Sfx_GetMasterVolume();
    float origMusic = Music_GetMasterVolume();
    float y = -0.25f;
    int fading = 0, result = 0, sel = 0;
    int ev;

    StopUiLoops();
    SysKeyHandler();
    SfxPlay(0x16);
    if (s_resumeFlag) return 1;
    EnsureOptionSlabs();
    prev = GetTickCount();

    for (;;) {
        DWORD now = GetTickCount();
        int dt = (int)(now - prev);
        float fdt, R, G;
        prev = now;
        if (dt < 0) dt = 0;
        if (dt > 100) dt = 100;
        fdt = (float)dt;
        Music_Stepper(fdt);

        if (fading) {
            y -= fdt * 0.001f;
            if (y < -0.25f) break;
        } else {
            y += fdt * 0.0008f;
            if (y > -0.03f) y = -0.03f;
        }
        Sfx_SetMasterVolume(1.0f);
        if (!fading && y > -0.035f) {
            ev = (int)KeyEventGet();
            if (ev == 0x0d || (g_cfgRight && ev == (int)g_cfgRight)) {
                fading = 1;
                SfxPlay(0x16);
                result = 0;
                if (sel == 0) result = 1;
                else if (sel == 1) {
                    G_78404 = 1; G_78408 = 1;
                    goto cleanup;
                } else if (sel == 2) {
                    G_78404 = 1; G_7840c = 1;
                    goto cleanup;
                }
            } else if (ev == 0x1b || (g_cfgLeft && ev == (int)g_cfgLeft)) {
                fading = 1;
                SfxPlay(0x16);
                sel = 2;
                result = 0;
            } else if (ev == 0x26 || (g_cfgUp && ev == (int)g_cfgUp)) {
                sel--;
                SfxPlay(0x15);
            } else if (ev == 0x28 || (g_cfgDown && ev == (int)g_cfgDown)) {
                sel++;
                SfxPlay(0x15);
            }
            if (sel == 4) sel = 0;
            else if (sel == -1) sel = 3;
        }

        if (result == 0) {
            R = 165.0f - y * 300.0f; G = 255.0f;
        } else {
            R = y * 566.6666f + 156.0f;
            G = y * 849.99994f + 255.0f;
        }
        R3D_Gains(R, G, R);
        s_sceneWashOn = 1;
        s_sceneWashR = R; s_sceneWashG = G; s_sceneWashB = R;
        {
            float k = (y + 0.03f) * -3.7037036f;
            Sfx_SetMasterVolume(k * origSfx);
            Music_SetMasterVolume(k * origMusic);
        }
        R3D_Camera(G_783a8, G_783ac - G_7842c * 1.1f,
                   G_7842c + G_783b0, G_783b8, G_783bc,
                   (int)(G_78440 + G_783c0));
        if (!Win_Frame()) { result = 0; goto cleanup; }
        Win_Clear(0);
        DrawScene(fdt);

        /* Fixed top-down plaque pass (FUN_0040bcc0/0040be20/0040bcf0). */
        R3D_ClearZ();
        R3D_Camera(0.0f, 0.0f, 0.0f, 0, 0xfffffe0c, 0);
        R3D_SetTexture(3);
        if (sel == 0) {
            OptSlabDraw(s_optSlabA, y + 0.005f, 0.0038f, 1);
            goto qc_c840;
        }
        OptSlabDraw(s_optSlabA, y, 0.0045f, 0);
        if (sel == 1) {
            OptSlabDraw(s_optSlabB, y + 0.005f, 0.0f, 1);
            goto qc_c916;
        }
    qc_c840:
        OptSlabDraw(s_optSlabB, y, 0.0f, 0);
        if (sel == 2)
            OptSlabDraw(s_optSlabD, y + 0.005f, -0.0038f, 1);
    qc_c916:
        OptSlabDraw(s_optSlabD, y, -0.0045f, 0);
        if (sel == 3)
            OptSlabDraw(s_optSlabD, y + 0.005f, -0.0076f, 1);
        OptSlabDraw(s_optSlabC, y, -0.009f, 0);
        R3D_Flush();
        R3D_Gains(R, G, R);
        R3D_Camera(G_783a8, G_783ac - G_7842c * 1.1f,
                   G_7842c + G_783b0, G_783b8, G_783bc,
                   (int)(G_78440 + G_783c0));
        Win_EndScene();
        Win_PaceFrame();
    }

cleanup:
    s_sceneWashOn = 0;
    SysKeyHandler();
    R3D_Gains(255.0f, 255.0f, 255.0f);
    Sfx_SetMasterVolume(origSfx);
    Music_SetMasterVolume(origMusic);
    return result;
}

/* src: FUN_0041bdf0 — authentic pause overlay.  Raises the octagonal `paus`
 * plaque in front of a fixed top-down camera, spinning it about Z while the
 * scene wash shifts from white toward (174,174,255) and the audio fades out;
 * any key at rest beeps and fades the plaque back out while restoring
 * audio and white gain.  Pauses all active loops without advancing game
 * simulation. */
static int PauseOverlay(void) {
    DWORD prev;
    float origSfx = Sfx_GetMasterVolume();
    float origMusic = Music_GetMasterVolume();
    float y = -0.3f, spin = 0.0f;
    int fading = 0, arrived = 0;

    StopUiLoops();
    if (!s_pausePlaque) s_pausePlaque = Mesh_PausePlaque();
    SysKeyHandler();
    SfxPlay(0x16);
    prev = GetTickCount();

    for (;;) {
        DWORD now = GetTickCount();
        int dt = (int)(now - prev);
        float fdt, g, k;
        prev = now;
        if (dt < 0) dt = 0;
        if (dt > 100) dt = 100;
        fdt = (float)dt;
        Music_Stepper(fdt);

        spin += fdt * 0.005f;
        if (spin > 6.2831855f) spin -= 6.2831855f;

        if (fading) {
            y -= fdt * 0.0004f;
            if (y < -0.25f) break;
        } else {
            y += fdt * 0.0005f;
            if (y > -0.03f) y = -0.03f;
            if (!arrived && y >= -0.03f) {
                SysKeyHandler();
                arrived = 1;
            }
            if (arrived && KeyEventGet() != 0) {
                SfxPlay(0x16);
                fading = 1;
            }
        }

        g = 165.0f - y * 300.0f;
        R3D_Gains(g, g, 255.0f);
        s_sceneWashOn = 1;
        s_sceneWashR = g; s_sceneWashG = g; s_sceneWashB = 255.0f;
        k = (y + 0.03f) * -3.7037036f;
        Sfx_SetMasterVolume(k * origSfx);
        Music_SetMasterVolume(k * origMusic);

        R3D_Camera(G_783a8, G_783ac - G_7842c * 1.1f,
                   G_7842c + G_783b0, G_783b8, G_783bc,
                   (int)(G_78440 + G_783c0));
        if (!Win_Frame()) {
            s_sceneWashOn = 0;
            R3D_Gains(255.0f, 255.0f, 255.0f);
            Sfx_SetMasterVolume(origSfx);
            Music_SetMasterVolume(origMusic);
            return -1;
        }
        Win_Clear(0);
        DrawScene(fdt);

        /* Fixed top-down pass (FUN_0040bd20 0,0,0,0,0xfffffe0c,0): the plaque
         * is spun and lit, drawn at y with z=0.009, then the gameplay camera
         * is restored for the next frame.  The plaque keeps the pause wash
         * gains (DrawHud resets the pipeline to white). */
        R3D_ClearZ();
        R3D_Camera(0.0f, 0.0f, 0.0f, 0, 0xfffffe0c, 0);
        R3D_Gains(g, g, 255.0f);
        Mesh_SpinZ(s_pausePlaque, spin);
        Mesh_TransformLight(s_pausePlaque);
        R3D_SetTexture(3);
        R3D_Draw(Mesh_OutVerts(s_pausePlaque), 0.0f, y, 0.009f);
        R3D_Flush();
        R3D_Camera(G_783a8, G_783ac - G_7842c * 1.1f,
                   G_7842c + G_783b0, G_783b8, G_783bc,
                   (int)(G_78440 + G_783c0));
        Win_EndScene();
        Win_PaceFrame();
    }

    s_sceneWashOn = 0;
    SysKeyHandler();
    R3D_Gains(255.0f, 255.0f, 255.0f);
    Sfx_SetMasterVolume(origSfx);
    Music_SetMasterVolume(origMusic);
    return 0;
}

/* src: FUN_0041df20 — backdrop scroll phase advanced by every 3D scene loop. */
static void BackdropPhaseUpdate(float dt) {
    s_bgPhase += dt * 0.0001f;
    if (s_bgPhase > 1.0f) s_bgPhase -= 1.0f;
    s_bgPhaseC4 = s_bgPhase;
    s_bgPhase94 = s_bgPhase + 9.6f;
    s_bgPhaseAC = s_bgPhase + 9.6f;
}

/* src: FUN_0040e510 — build the level-number digit overlay directly into an
 * outVerts block (24 vertices, six quads, records at word 145).  The first
 * ndigits quads receive the atlas UVs of the level number, most significant
 * digit first; W=param5 gives the glyph alpha. */
static void BuildDigitMesh(int value, int ndigits, float spacing,
                           float depth, float w) {
    u32 *buf = s_digitBuf;
    float *f = (float*)&buf[1];
    float pos = 0.0f;
    int i, d, div = 1;
    if (ndigits < 1) ndigits = 1;
    if (ndigits > 6) ndigits = 6;
    if (value < 0) value = 0;
    buf[0] = 24;
    for (i = 0; i < 6; i++) {
        float *v = f + i * 4 * 6;
        v[0] = pos; v[1] = 0.0f; v[2] = 0.0f;
        v[3] = 0.0f; v[4] = 0.0f; v[5] = 0.0f;
        v[6] = pos; v[7] = 0.0f; v[8] = depth;
        v[9] = 0.0f; v[10] = 0.0f; v[11] = 0.0f;
        pos += spacing;
        v[12] = pos; v[13] = 0.0f; v[14] = depth;
        v[15] = 0.0f; v[16] = 0.0f; v[17] = 0.0f;
        v[18] = pos; v[19] = 0.0f; v[20] = 0.0f;
        v[21] = 0.0f; v[22] = 0.0f; v[23] = 0.0f;
    }
    for (i = 1; i < ndigits; i++) div *= 10;
    for (d = 0; d < ndigits; d++) {
        int dig = (value / div) % 10;
        float u0 = 0.3125f + (float)dig * 0.0625f;
        float u1 = u0 + 0.0625f;
        float vH = 0.08203125f;
        float vL = 0.00390625f;
        float *v = f + d * 4 * 6;
        v[3] = u0;  v[4] = vH;  v[5] = w;
        v[9] = u0;  v[10] = vL; v[11] = w;
        v[15] = u1; v[16] = vL; v[17] = w;
        v[21] = u1; v[22] = vH; v[23] = w;
        if (div) div /= 10;
    }
    {
        u32 *rec = &buf[145];
        for (i = 0; i < ndigits; i++) {
            rec[0] = 4u;
            rec[1] = (u32)(i * 0xb0);
            rec[2] = (u32)(i * 0xb0 + 0x2c);
            rec[3] = (u32)(i * 0xb0 + 0x58);
            rec[4] = (u32)(i * 0xb0 + 0x84);
            rec += 5;
        }
        *rec = 0;
    }
}

/* src: FUN_0041b560 — mandatory top-down level-number prelude (the original
 * calls this before FUN_0041af90 whenever DAT_0044ac64 is set, which is the
 * alpha-blend-capable path always taken here).  The camera pulls back over
 * the field while the level slab and digits fade in, then flips and returns
 * to black; the regular intro then fades up into the gameplay camera. */
static void LevelIntroPrelude(void) {
    DWORD prev = GetTickCount();
    float fade = 0.0f, rate = 0.135f, spin = 0.0f, orbit = 0.0f, meshY = -0.1f;
    int timer = 3000;
    int bVar2 = 1, bVar3 = 1;

    G_544c10 = 1.0f;
    G_7842c = 0.0f;
    G_78430 = 0.0f;
    G_7837c = 32.0f; G_78380 = -3.0f;
    G_78384 = 32.0f; G_78388 = -3.0f;
    G_7839c = 0.32f;
    G_78398 = 0.50156254f;
    G_783a0 = 0.3921875f;
    G_783ac = 0.42299998f;
    G_783a8 = 0.5f;
    G_783b0 = 0.4f;
    G_783bc = -450;
    Sound_ListenerPos(0.5f, 0.42299998f, 0.4f);
    g_trailLoop = Sfx_StartLoop(7, G_78398, G_7839c, G_783a0, 0.1f);
    SysKeyHandler();
    if (!s_introSlab) s_introSlab = Mesh_IntroSlab();
    BuildDigitMesh(g_levelNo, g_levelNo < 10 ? 1 : 2, 0.003f, 0.004f, 0.8f);
    s_sceneMode = SCENE_INTRO_PRELUDE;

    for (;;) {
        DWORD now = GetTickCount();
        int dt = (int)(now - prev);
        float gain = fade;
        prev = now;
        if (dt < 0) dt = 0;
        if (dt > 100) dt = 100;
        Music_Stepper((float)dt);
        if (!Win_Frame()) return;
        /* src: FUN_0040bc90(fade,fade,fade) before the fade increment; a
         * bounce past 255 holds gains at white for that frame. */
        fade += (float)dt * rate;
        if (fade <= 255.0f) {
            if (fade < 0.0f) {
                R3D_SetFade(1.0f);
                R3D_Gains(255.0f, 255.0f, 255.0f);
                G_783bc = -302;
                G_783ac = 0.103f;
                if (g_trailLoop > 0) { Sfx_StopChannel(g_trailLoop); g_trailLoop = 0; }
                s_sceneMode = SCENE_INTRO;
                return;
            }
        } else {
            fade = 255.0f;
            gain = 255.0f;
            rate = -rate;
        }
        R3D_SetFade(gain / 255.0f);

        timer -= dt;
        G_7839c -= (float)dt * 0.00006f;
        G_783ac = G_7839c + 0.103f;
        if (bVar2 && timer < 2500) { SfxPlay(0x14); bVar2 = 0; }
        if (timer < 1001) {
            if (bVar3) { SfxPlay(5); bVar3 = 0; }
            spin += (float)dt * 0.01f;
            while (spin > 6.2831853f) spin -= 6.2831853f;
            Mesh_SpinZ(s_introSlab, spin);
            Mesh_TransformLight(s_introSlab);
            meshY -= (float)dt * 0.00006f;
            orbit += (float)dt * 0.00002f;
        } else {
            meshY += (float)dt * 0.0001f;
            if (meshY > -0.025f) meshY = -0.025f;
            Mesh_SpinZ(s_introSlab, 0.0f);
            Mesh_TransformLight(s_introSlab);
        }

        BallsUpdate((float)dt);
        PowerupsUpdate((float)dt);
        BackdropPhaseUpdate((float)dt);
        G_783d4 = (float)dt * 0.04f;
        if (G_783d4 > 1.5707964f) G_783d4 = 1.5707964f;
        s_bandAngle -= G_783d4;
        if (s_bandAngle < 0.0f) s_bandAngle += 6.2831855f;
        G_783e4 += (float)dt * 0.005f;
        while (G_783e4 > 6.2831853f) G_783e4 -= 6.2831853f;
        G_783e8 = (G_783c4 == 0) ? 0.0045f : 0.0037f;
        ScoreUpdate();

        Win_Clear(0);
        DrawScene((float)dt);
        ImpactUpdateDraw((float)dt);

        /* Top-down overlay: the world pass leaves the depth buffer populated,
         * so clear depth before switching to the 0/0/0 look-at origin camera
         * and drawing the slab and digit mesh with the alpha-blend texture. */
        R3D_ClearZ();
        R3D_Camera(0.0f, 0.0f, 0.0f, 0, 0xfffffe00, 0);
        R3D_Gains(255.0f, 255.0f, 255.0f);
        R3D_SetTexture(3);
        R3D_SetBlendAdd(1);             /* src: FUN_00405730(1) around overlay */
        R3D_Draw(Mesh_OutVerts(s_introSlab), -0.003f, meshY, 0.0f);
        {
            float dx, dy;
            if (timer < 1001) { dx = orbit + 0.005f; dy = -0.025f; }
            else { dx = 0.005f; dy = meshY; }
            R3D_Draw((const float*)s_digitBuf, dx, dy, -0.0021f);
        }
        R3D_Flush();
        R3D_SetBlendAdd(0);             /* src: FUN_00405730(0) */
        Win_EndScene();
        Win_PaceFrame();
    }
}

/* src: FUN_0041af90 — level intro (fade-up, ball drop-in, music pick) */
static void LevelIntro(void) {
    DWORD prev = GetTickCount();
    float fade = 0.0f, rate = 0.0002f;
    static int s_introToggle;              /* src: DAT_00579ea4 */
    G_544c10 = 1.0f;
    LevelIntroPrelude();
    G_7842c = 0.0f;
    G_78430 = 0.0f;
    Music_SetTrack(Music_RotationNext(), 0.0003f);
    G_78384 = 32.0f; G_78388 = -3.0f;
    G_7837c = 32.0f; G_78380 = -3.0f;
    G_7839c = 0.19f;
    G_78398 = 0.50156254f;
    G_783a0 = 0.3921875f;
    G_783ac = 0.2304f;
    G_783a8 = 0.50078124f;
    G_783b0 = 0.34609374f;
    Sound_ListenerPos(0.50078124f, 0.2304f, 0.34609374f); /* FUN_0040a280 @ intro entry */
    g_trailLoop = Sfx_StartLoop(7, G_78398, G_7839c, G_783a0, 1.0f);
    s_introToggle = (s_introToggle - 1) & 1;
    if (g_optToggle)
        SfxPlayAt(0x29 + s_introToggle, G_78398, G_7839c, G_783a0, 0.7f);
    SysKeyHandler();
    s_sceneMode = SCENE_INTRO;
    while (fade != 255.0f) {
        DWORD now = GetTickCount();
        int dt = (int)(now - prev);
        float gain = fade;
        prev = now;
        if (dt < 0) dt = 0;
        if (dt > 100) dt = 100;
        Music_Stepper((float)dt);
        if (!Win_Frame()) break;
        fade += (float)dt * 0.17241378f;
        if (fade > 255.0f) { fade = 255.0f; gain = 255.0f; }
        R3D_SetFade(gain / 255.0f);
        /* src: FUN_0041af90 @ 41b146 — flare-in camera tilt.  The x87
         * expression Ghidra lost is -302 - (255-fade)*(1/6), i.e. the
         * intro starts steeper (~-344.5) and settles on the gameplay
         * pitch (-302) as the fade completes. */
        G_783bc = (int)(-302.0f - (255.0f - fade) * 0.16666667f);
        if (G_7839c > 0.008f) {
            G_7839c -= (float)dt * rate;
            rate -= (float)dt * 1.05e-7f;
            if (G_7839c < 0.008f) G_7839c = 0.008f;
        }
        G_783a8 = (G_78398 - 0.4f) * 0.5f + 0.45f;
        G_783b0 = (G_783a0 - 0.4f) * 0.5f + 0.35f;
        G_783ac = (G_7839c - 0.008f) * 0.7f + 0.103f;
        if (g_trailLoop > 0)
            Sfx_MoveChannel(g_trailLoop, G_78398, G_7839c, G_783a0);
        BallsUpdate((float)dt);
        PowerupsUpdate((float)dt);
        BackdropPhaseUpdate((float)dt);
        G_783d4 = (float)dt * 0.04f;
        if (G_783d4 > 1.5707964f) G_783d4 = 1.5707964f;
        s_bandAngle -= G_783d4;
        if (s_bandAngle < 0.0f) s_bandAngle += 6.2831855f;
        G_783e4 += (float)dt * 0.005f;
        while (G_783e4 > 6.2831853f) G_783e4 -= 6.2831853f;
        G_783e8 = (G_783c4 == 0) ? 0.0045f : 0.0037f;
        HomingOrbUpdate((float)dt);
        TrailEmitterUpdate((float)dt);
        ScoreUpdate();
        Win_Clear(0);
        DrawScene((float)dt);
        ImpactUpdateDraw((float)dt);
        EmitterParticlesDraw();
        Win_EndScene();
        Win_PaceFrame();
    }
    s_sceneMode = SCENE_GAMEPLAY;
    R3D_SetFade(1.0f);
    R3D_Gains(255.0f, 255.0f, 255.0f);
    G_783bc = -302;
    G_783ac = 0.103f;
    if (g_trailLoop > 0) { Sfx_StopChannel(g_trailLoop); g_trailLoop = 0; }
    SfxPlayAt(9, G_78398, G_7839c, G_783a0, 1.0f);
}

/* ------------------------------------------------------------------ the loop */

/* src: FUN_00417ae0 — game loop.  Returns 1 on level clear, the score when
 * the last level is won or all lives are lost, -1 when the player quits. */
int Game_Run(void) {
    DWORD prev;
    float scoreAccum = 0.0f;

    LevelIntro();
    prev = GetTickCount();
    for (;;) {
        DWORD now = GetTickCount();
        float dt = (float)(int)(now - prev);
        int ev;
        prev = now;
        if (dt < 0.0f) dt = 0.0f;
        if (dt > 100.0f) dt = 100.0f;
        Music_Stepper(dt);

        if (G_78410) {
            g_lives--;
            if (G_78364 < (G_78348 << 9)) G_78364 = G_78348 << 9;
            DeathSequence();
            if (g_lives <= 0) {
                /* src: FUN_00417ae0 stops the six powerup loops before
                 * returning the final score (Game Over -> High Scores). */
                StopUiLoops();
                return g_score;
            }
            if (G_544b70 > 1000) { PowerupSpawn(2); }
            prev = GetTickCount();
            continue;
        }

        if (G_7836c > 99 && G_783c4 == 0) {
            if (g_levelNo == g_levelCount) return WinSequence();
            return LevelClearSequence();
        }

        G_78364 -= (int)dt;
        if (G_78364 < 11000) {
            /* src: FUN_0040abb0(0x12,0,0,0,1.0) once, then FUN_0040ac30
             * every frame to the camera-relative warning position. */
            if (g_warnLoop <= 0)
                g_warnLoop = Sfx_StartLoop(0x12, 0.0f, 0.0f, 0.0f, 1.0f);
            Sfx_MoveChannel(g_warnLoop, G_783a8, G_783ac,
                            G_783b0 + 0.01f + (float)G_78364 * 2e-5f);
            if (G_78364 < 0) {
                ApplyEffect(5, G_78398, G_7839c, G_783a0);
                G_78364 = 0;
                G_kickX = 0.0f;
                G_kickZ = 0.0f;
                G_78410 = 1;
            }
        } else if (g_warnLoop > 0) {
            Sfx_StopChannel(g_warnLoop);
            g_warnLoop = 0;
        }

        scoreAccum += dt;
        while (scoreAccum > 1000.0f) {
            scoreAccum -= 1000.0f;
            g_score -= 50;
            if (g_score < 0) g_score = 0;
        }

        ev = (int)KeyEventGet();
        InputUpdate(ev);
        if (G_78404) {
            G_78404 = 0;
            if (G_78408 != 0) {
                SavePauseFlow();
                G_78408 = 0;
            } else if (G_7840c != 0) {
                LoadPauseFlow();
                G_7840c = 0;
            } else {
                if (PauseOverlay() < 0) { StopGameLoops(); return -1; }
            }
            if (!G_78400) { prev = GetTickCount(); continue; }
        }
        if (G_78400) {
            G_78400 = 0;
            if (g_pauseResumeMode != 0) g_resumeQuota--;
            if (QuitConfirm() != 0) {
                StopGameLoops();
                return -1;
            }
            prev = GetTickCount();
            continue;
        }

        /* --- movement: cell substeps (disassembly 0x417d53) --- */
        {
            float step = truncf(G_7838c / G_78390);
            float remaining = dt;
            if (step < remaining) {
                for (;;) {
                    float oldX, oldY, nx, ny;
                    int cell;
                    remaining -= step;
                    G_7838c = 1.0f;
                    G_kickX = 0.0f;
                    G_kickZ = 0.0f;
                    oldX = G_78384; oldY = G_78388;
                    G_7837c = oldX; G_78380 = oldY;
                    nx = oldX; ny = oldY;
                    if (G_783c4 == 0) {
                        int cx, cy;
                        g_playerDir = 0;
                        g_trailCount = 0;
                        if (G_783f0) {
                            ny = oldY + 1.0f; if (ny > 67.0f) ny = 67.0f;
                            G_783f8 = G_783fc = 0;
                            G_78390 += dt * 0.0015f;
                        }
                        if (G_783f4) {
                            ny = ny - 1.0f; if (ny < -4.0f) ny = -4.0f;
                            G_783f8 = G_783fc = 0;
                            G_78390 += dt * 0.0015f;
                        } else {
                            if (G_783f8) {
                                nx = oldX - 1.0f; if (nx < -4.0f) nx = -4.0f;
                                G_78390 += dt * 0.0015f;
                            }
                            if (G_783fc) {
                                nx = nx + 1.0f; if (nx > 67.0f) nx = 67.0f;
                                G_78390 += dt * 0.0015f;
                            }
                        }
                        G_78390 -= dt * 0.0002f;
                        if (G_78390 < 0.001f) G_78390 = 0.0001f;
                        if (G_78390 > G_78434) G_78390 = G_78434;
                        G_78384 = nx; G_78388 = ny;
                        cx = RoundI(nx); cy = RoundI(ny);
                        /* src checks collision and starts the trail only for
                         * cells strictly inside the 1..62 playfield. */
                        if (cx > 0 && cx < 63 && cy > 0 && cy < 63) {
                            if ((GridAt(cx, cy) & 0x0f) != 0) {
                                nx = oldX; ny = oldY;
                                G_78384 = nx; G_78388 = ny;
                            }
                            if (GridAt(RoundI(nx), RoundI(ny)) == 0) {
                                G_7838c = 0.0f;
                                s_trailHitTimer = 0.0f;
                                G_783c4 = 1;
                                g_trailLoop = Sfx_StartLoop(7, G_78398, G_7839c, G_783a0, 1.0f);
                                SfxPlayAt(8, G_78398, G_7839c, G_783a0, 0.5f);
                            }
                        }
                        if (G_7837c == G_78384 && G_78380 == G_78388) {
                            G_7838c = 0.0f;
                            goto movement_done;
                        }
                    } else {
                        G_78390 = G_78434;
                        if (G_783f0) {
                            if (g_playerDir == 2) ny = oldY - 1.0f;
                            else { ny = oldY + 1.0f; G_kickZ = 3e-5f; g_playerDir = 1; }
                        }
                        if (G_783f4) {
                            if (g_playerDir == 1) ny = ny + 1.0f;
                            else { ny = ny - 1.0f; G_kickZ = -3e-5f; g_playerDir = 2; }
                        }
                        if (G_783f8) {
                            if (g_playerDir == 4) nx = oldX + 1.0f;
                            else { nx = oldX - 1.0f; G_kickX = -3e-5f; g_playerDir = 3; }
                        }
                        if (G_783fc) {
                            if (g_playerDir == 3) nx = nx - 1.0f;
                            else { nx = nx + 1.0f; G_kickX = 3e-5f; g_playerDir = 4; }
                        }
                        G_78384 = nx; G_78388 = ny;
                        cell = GridAt(RoundI(nx), RoundI(ny));
                        if (cell == 0x40) G_78410 = 1;
                        if (oldX == nx && oldY == ny) {
                            G_7838c = 0.0f;
                            goto movement_done;
                        }
                        if (cell == 0x20) {
                            int i;
                            SfxPlayAt(9, G_78398, G_7839c, G_783a0, 0.35f);
                            if (g_trailLoop > 0) { Sfx_StopChannel(g_trailLoop); g_trailLoop = 0; }
                            for (i = 0; i < g_trailCount; i++) {
                                GridSet(g_trail[i].x, g_trail[i].y,
                                        g_trail[i].hit ? 0 : 0x20);
                            }
                            GridSet(RoundI(oldX), RoundI(oldY), 0x20);
                            TrailCloseBurst();
                            FillRegions();
                            G_783c4 = 0;
                            g_trailCount = 0;
                        } else {
                            if (g_trailCount < MAX_TRAIL) {
                                g_trail[g_trailCount].x = (u8)RoundI(oldX);
                                g_trail[g_trailCount].age = 0;
                                g_trail[g_trailCount].y = (u8)RoundI(oldY);
                                g_trail[g_trailCount].hit = 0;
                                g_trailCount++;
                            }
                            GridSet(RoundI(oldX), RoundI(oldY), 0x40);
                        }
                    }
                    step = truncf(G_7838c / G_78390);
                    if (!(step < remaining)) break;
                }
            }
            G_7838c -= remaining * G_78390;
        }
movement_done:
        (void)G_kickX; (void)G_kickZ;

        /* world coordinates */
        {
            float fx = (G_78384 - G_7837c) * (1.0f - G_7838c) + G_7837c;
            float fy = (G_78388 - G_78380) * (1.0f - G_7838c) + G_78380;
            G_78398 = fx * 0.003125f + 0.4015625f;
            G_783a0 = fy * 0.003125f + 0.4015625f;
            G_783a8 = (G_78398 - 0.4f) * 0.5f + 0.45f;
            G_783b0 = (G_783a0 - 0.4f) * 0.5f + 0.35f;
            G_783ac = (G_7839c - 0.013f) * 0.5f + 0.103f;
        }
        /* player collisions (src uses _DAT_00578420/24 for the knockback only) */
        {
            /* player vs mines */
            int i;
            for (i = 0; i < g_mineCount; i++) {
                float dx = G_78398 - g_mine[i].wx;
                float dy = G_783a0 - g_mine[i].wy;
                if (dx * dx + dy * dy < 4.225e-5f && g_mine[i].timer < 0.015f) {
                    float dist;
                    ImpactBurst(g_mine[i].wx, 0.008f, g_mine[i].wy);
                    G_78410 = 1;
                    s_deathHitFx = 1;      /* src: DAT_00579e94 orange flash */
                    dist = sqrtf(dx * dx + dy * dy);
                    if (dist > 0.0f) {
                        G_kickX = (dx / dist) * 7e-05f;
                        G_kickZ = (dy / dist) * 7e-05f;
                    }
                    g_mine[i].x = 32.0f; g_mine[i].y = 65.0f;
                    g_mine[i].timer = 1.7f;
                }
            }
            if (G_544c0c != 0.0f) {
                float dx = G_78398 - G_544c00;
                float dy = G_783a0 - G_544c08;
                if (dx * dx + dy * dy < 1e-4f && G_544c04 < 0.025f) {
                    float dist;
                    ImpactBurst(G_544c00, G_544c04, G_544c08);
                    G_78410 = 1;
                    s_deathHitFx = 1;      /* src: DAT_00579e94 orange flash */
                    dist = sqrtf(dx * dx + dy * dy);
                    if (dist > 0.0f) {
                        G_kickX = (dx / dist) * 1e-04f;
                        G_kickZ = (dy / dist) * 1e-04f;
                    }
                    G_544c00 = 0.5f; G_544c04 = 0.25f; G_544c08 = 0.6f;
                }
            }
        }

        FillUpdate(dt);
        BallsUpdate(dt);
        MinesUpdate(dt);
        PowerupsUpdate(dt);
        BackdropPhaseUpdate(dt);
        HomingOrbUpdate(dt);
        TrailEmitterUpdate(dt);

        /* ball height, camera tilt, spin/pulse */
        {
            float target = G_783c4 ? 0.014f : 0.008f;
            if (G_7839c < target) {
                G_7839c += dt * 2e-5f;
                if (G_7839c > target) G_7839c = target;
            } else if (G_7839c > target) {
                G_7839c -= dt * 7e-6f;
                if (G_7839c < target) G_7839c = target;
            }
            {
                float tiltTarget = G_783c4 ? dt * 0.04f : dt * 0.004f;
                if (tiltTarget < G_783d4) G_783d4 -= dt * 0.0006f;
                else G_783d4 = tiltTarget;
                if (G_783d4 < 0.0f) G_783d4 = 0.0f;
                if (G_783d4 > 1.5707964f) G_783d4 = 1.5707964f;
                s_bandAngle -= G_783d4;
                if (s_bandAngle < 0.0f) s_bandAngle += 6.2831855f;
            }
            G_783e4 += ((G_783c4 ? 0.006f : 0.0f) + 0.007f) * dt;
            while (G_783e4 > 6.2831853f) G_783e4 -= 6.2831853f;
            G_783e8 = G_783c4 ? 0.0037f : 0.0047f;
        }

        ScoreUpdate();

        /* trail hit propagation */
        if (G_78414) {
            int i;
            G_78414 = 0;
            SfxPlayAt(0x13, (float)G_78418 * 0.003125f + 0.40156f, 0.008f,
                      (float)G_7841c * 0.003125f + 0.40156f, 1.0f);
            for (i = 0; i < g_trailCount; i++) {
                if (abs((int)g_trail[i].x - G_78418) < 2 &&
                    abs((int)g_trail[i].y - G_7841c) < 2)
                    g_trail[i].hit = 1;
            }
        }
        if (g_trailCount > 0) {
            int i;
            s_trailHitTimer += dt;
            while (s_trailHitTimer > 16.0f) {
                s_trailHitTimer -= 17.0f;
                if (g_trailCount > 1) {
                    int last = g_trailCount - 1;
                    /* src: one segment per 17ms, first toward the tail... */
                    for (i = 0; i < last; i++)
                        g_trail[i].hit |= g_trail[i + 1].hit;
                    /* ...and death only once the red reaches the player end. */
                    if (g_trail[last - 1].hit || g_trail[last].hit)
                        G_78410 = 1;
                    /* ...then one segment back toward the head/player. */
                    for (i = last; i > 0; i--)
                        g_trail[i].hit |= g_trail[i - 1].hit;
                }
            }
            for (i = 0; i < g_trailCount; i++) {
                if (g_trail[i].age < 100) {
                    int a = (int)((float)g_trail[i].age + dt);
                    g_trail[i].age = (u8)(a > 100 ? 100 : a);
                }
            }
        }

        if (!Win_Frame()) return -1;
        Win_Clear(0);
        DrawScene(dt);
        ImpactUpdateDraw(dt);
        EmitterParticlesDraw();
        SparklesUpdateDraw(dt);
        FireworksUpdateDraw(dt);
        Win_EndScene();
        Win_PaceFrame();
    }
}
