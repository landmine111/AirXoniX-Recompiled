/* render3d.c — the wheel's software transform + raster pipeline (C.4c).
 *
 * State mirrors the program.exe R3D globals:
 *   fade DAT_00536118 (.118) + gains .74/.78/.7c (DAT_00536174/78/7c),
 *   viewport .194 cx / .198 cy / .168 focal (focal = halfW, verified),
 *   plane terms .124 A / .120 -A / .12c B / .128 -B,
 *   camera pos .154/.158/.15c + rows .130..150, light DAT_00538240..250.
 *
 * Draw (src: FUN_0040be20): translate -> camera space -> per-vert
 * outcodes -> per-record Sutherland-Hodgman clip on the 4 frustum planes
 * -> pack pass (project + TLVERTEX + ordinal bits) -> job mill
 * (emit-if-negative-area tri1 + unconditional fan tris).  The terminal
 * D3D2 DrawIndexedPrimitive becomes our own Z-buffered, colorkeyed
 * affine rasterizer with the same TLVERTEX semantics.
 */
#include "render3d.h"
#include "mesh.h"
#include "atlas.h"
#include "window.h"
#include "globals.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define PI_D 3.14159265358979323846

#define R3D_SV_MAX     16384
#define R3D_IDX_MAX    49152
#define R3D_CLIP_MAX   256
#define R3D_JOB_MAX    1024
#define R3D_JOBPTR_MAX 256

static void RasterFlush(void);   /* fwd decl: engine call site is R3D_Flush */

/* ---- fade / gains (src: DAT_00536118 ramp site, FUN_0040bc90) ----------- */
static const u32 g_fadeRateBits = 0x393cbe62U;   /* src: DAT_00578d20 */
static float g_fade;            /* src: DAT_00536118 (.118) */
static float g_sceneGain = 1.0f; /* whole-scene gain multiplier (ported cinematic fade) */
static float g_gainR;           /* src: DAT_00536174 (.74)  */
static float g_gainG;           /* src: DAT_00536178 (.78)  */
static float g_gainB;           /* src: DAT_0053617c (.7c)  */

/* ---- viewport (src: FUN_0040bc10) --------------------------------------- */
static int   g_viewW;
static int   g_viewH;
static float g_halfW;            /* viewport centre x */
static float g_halfH;            /* viewport centre y */
static float g_focal;            /* projection focal: 4:3 column inside wide windows */
static float g_px;               /* src: .124 A                 */
static float g_nx;               /* src: .120 -A                */
static float g_py;               /* src: .12c B                 */
static float g_ny;               /* src: .128 -B                */
static float *g_zbuf;

/* ---- camera (src: FUN_0040bd20; K = DAT_0043d108 = +1.0 verified) ------- */
static float g_camX; static float g_camY; static float g_camZ;
static float RowXX; static float RowXY; static float RowXZ;   /* .130/4/8 */
static float RowYX; static float RowYY; static float RowYZ;   /* .13c/0/4 */
static float RowZX; static float RowZY; static float RowZZ;   /* .148/c/0 */

/* ---- light (src: FUN_0040de50 -> DAT_00538240..250) --------------------- */
static float g_lX; static float g_lY; static float g_lZ; static float g_amb;

/* ---- sin/cos table (src: FUN_0040bb70, 0x800 {sin,cos}) ----------------- */
static float g_tbl[0x800 * 2];

/* ---- bound slot (src: FUN_004056c0 analog) ------------------------------ */
static const u16 *g_texData;
static u32 g_texW;
static u32 g_texH;

/* D3D7 state (src: FUN_00405780) sets MIN/MAG/MIPFILTER all LINEAR, and the
 * texture-creation wrapper FUN_00405570 builds a full mip chain per slot.
 * Each slot keeps RGBA8 (0xAABBGGRR) mip levels: the base level is converted
 * from RGB565 and stores black texels as alpha 0 (a color-key mask); lower
 * levels are box-filtered.  Sampling is trilinear with per-pixel LOD.  Only
 * draws that enable R3D_SetColorKey() use the mask to discard black texels. */
#define R3D_MIP_MAXLEV 9
#define R3D_MIP_TEXELS 87384   /* 256^2 + 128^2 + ... + 1 */
typedef struct {
    u32 lw[R3D_MIP_MAXLEV];
    u32 lh[R3D_MIP_MAXLEV];
    u32 off[R3D_MIP_MAXLEV];
    int levels;
    u32 baseW;
    u32 baseH;
    const u16 *src;
    u32 ver;
    int ready;
} R3DMip;
static u32 g_mipPx[ATLAS_SLOTS][R3D_MIP_TEXELS];
static R3DMip g_mip[ATLAS_SLOTS];
static int g_texSlot = -1;
/* Black color-key transparency is opt-in per draw (the mid-2000s corner
 * logo bitmap uses a black matte).  The original game's 3D mesh textures
 * (title tube, labels, HUD, walls) are opaque RGB565; their black texels
 * are drop shadows / dark marble, not holes — the labels' black text shadow
 * must not be keyed out. */
static int g_colorkey;
/* D3D7 FUN_00405730(1): ALPHABLENDENABLE with SRCBLEND=ONE, DESTBLEND=ONE
 * (additive; black texture texels add nothing).  Captured per triangle so the
 * deferred flush rasterizes each pass with the state active at emit time. */
static int g_blendAdd;

/* ---- be20 scratch + output streams (src: pool at 0x20000) --------------- */
static float g_sv[R3D_SV_MAX][11];     /* 44B vert scratch (pool +0x300) */
static int   g_svUsed;
static float g_tlv[R3D_SV_MAX * 8];    /* TLVERTEX {sx,sy,sz,rhw,color,0,u,v} */
static int   g_tlvCount;
static u16   g_idx[R3D_IDX_MAX];
static int   g_idxUsed;
static u8    g_triSlot[R3D_IDX_MAX / 3];  /* atlas slot per emitted tri */
static u8    g_triKey[R3D_IDX_MAX / 3];   /* opt-in black color-key per emitted tri */
static u8    g_triBlend[R3D_IDX_MAX / 3]; /* additive blend per emitted tri */
static float *g_clipA[R3D_CLIP_MAX];   /* clip list A (pool +0x280) */
static float *g_clipB[R3D_CLIP_MAX];   /* clip list B (pool +0x2c0) */
static struct { int count; float *p[R3D_JOBPTR_MAX]; } g_jobs[R3D_JOB_MAX];
static int g_jobUsed;
static const float *g_outVerts;

/* helpers ----------------------------------------------------------------- */
static float OrdFloat(int ord)   /* src: sv[2]/[10] hold RAW dword bits     */
{                                /* (ordinals / outcodes inside float slots) */
    u32 b = (u32)ord;
    float f;
    memcpy(&f, &b, 4);
    return f;
}



/* src: __ftol-ROUND = fistp under the CRT's nearest-even control word;
 * C99 rintf resolves the same ties. */
static int DiffuseByte(float x) { return (int)rintf(x); }

static int AreaNegative(const float *pa, const float *pb, const float *pc)
{
    float area = (pb[1] - pc[1]) * (pa[0] - pb[0]) - (pb[0] - pc[0]) * (pa[1] - pb[1]);
    return signbit(area) != 0;
}

/* Flat-shadow sentinel slots: 255..252 select untextured black blend levels.
 * Slot 255 reads its alpha from the interpolated vertex diffuse.  The mesh
 * flattener (src: FUN_0041ce90) feeds the authentic W=0.5 (pass 1) or W=0.35
 * (pass 2), so slot 255 doubles the W-derived alpha before computing the
 * darken factor: W=0.5 -> 127*2 = 254 -> ~50% floor darkening.  Slots
 * 254..252 keep fixed 37.5%, 25%, 16% steps as fallback. */
#define R3D_SHADOW_MIN 252
static int   g_shadowSlot;              /* flat-shadow override, 0 = off    */
static const u8 g_shadowAlpha[4] = { 128, 96, 64, 40 };  /* unused, 254..252 */

static void EmitTriP(const float *p1, const float *p2, const float *p3)
{
    if (g_idxUsed + 3 > R3D_IDX_MAX) return;   /* hard bound: never spill into
                                                * the clip/job pools below */
    g_idx[g_idxUsed++] = (*(const u32*)&p1[2]) & 0xffff;
    g_idx[g_idxUsed++] = (*(const u32*)&p2[2]) & 0xffff;
    g_idx[g_idxUsed++] = (*(const u32*)&p3[2]) & 0xffff;
    g_triSlot[(g_idxUsed / 3) - 1] =
        (u8)(g_texSlot < 0 ? (g_shadowSlot ? g_shadowSlot : 255) : g_texSlot);
    g_triKey[(g_idxUsed / 3) - 1] = (u8)g_colorkey;
    g_triBlend[(g_idxUsed / 3) - 1] = (u8)g_blendAdd;
}

static const u32 *RecordList(void)
{
    /* out[0] holds the count as an INT DWORD (src: *(int*)ptr) — bit-cast,
     * NOT a float->int conversion (float bits 0x14 as a float value is
     * 1.9e-44 and casts to u32 0, which sent the record walk into the
     * vertex data and segfaulted). */
    return (const u32*)(g_outVerts + 1 + 6 * (*(const u32*)&g_outVerts[0]));
}

/* ------------------------------------------------------------- accessors - */
void R3D_LightGet(float *lx, float *ly, float *lz, float *amb)
{
    *lx = g_lX; *ly = g_lY; *lz = g_lZ; *amb = g_amb;
}

void R3D_TblSinCos(int idx, float *s, float *c)   /* src: DAT_00538254/58 */
{
    idx &= 0x7ff;
    *s = g_tbl[idx * 2 + 0];
    *c = g_tbl[idx * 2 + 1];
}

/* ---------------------------------------------------------------- R3D_Init
 * src: FUN_0040bb70 — theta = i*pi/0x400; entry = {sin@+0, cos@+4}; table
 * shared by FUN_004012f0 pair rotations and FUN_0040bd20 camera rows.
 */
void R3D_Init(void)
{
    int i;
    for (i = 0; i < 0x800; i++) {
        float th = (float)((double)i * PI_D / 1024.0);
        g_tbl[i * 2 + 0] = sinf(th);
        g_tbl[i * 2 + 1] = cosf(th);
    }
    g_fade = 0.0f;              /* src: DAT_00536118 BSS init (set to 1 in GameAllInit) */
    g_sceneGain = 1.0f;
}

/* Aspect-aware viewport.  At the original 4:3 sizes this is byte-for-byte
 * FUN_0040bc10 (focal = halfW).  For wider clients (16:9/16:10 fullscreen or
 * maximized windows) the focal shrinks so the original 4:3 vertical framing
 * is preserved instead of cropping logo/menu rows; the extra width reveals
 * more of the 3D world around the centred composition.  Narrow/tall clients
 * fit width instead.  cx/cy stay at the client centre. */
void R3D_Viewport(int w, int h)   /* src: FUN_0040bc10 + aspect-fit extension */
{
    float hw = (float)(w >> 1);
    float hh = (float)(h >> 1);
    float focal;

    g_viewW = w;
    g_viewH = h;
    g_halfW = hw;
    g_halfH = hh;
    focal = hh * (4.0f / 3.0f);
    if (focal > hw) focal = hw;
    g_focal = focal;             /* 4:3: equals halfW (source focal)     */
    g_px = (hw - 1.0f) / g_focal;
    g_nx = -g_px;
    g_py = (hh - 1.0f) / g_focal;
    g_ny = -g_py;
    if (g_zbuf) free(g_zbuf);
    g_zbuf = (float*)malloc((size_t)w * (size_t)h * sizeof(float));
}

float R3D_Focal(void) { return g_focal; }

void R3D_SetTexture(int slot)   /* src: FUN_004056c0 analog */
{
    u32 ver;
    R3DMip *m;

    g_shadowSlot = 0;
    g_texData = Atlas_Get(slot, &g_texW, &g_texH);
    g_texSlot = -1;
    if (!g_texData || slot < 0 || slot >= ATLAS_SLOTS) return;
    if (g_texW == 0 || g_texH == 0 || g_texW > 256 || g_texH > 256) return;

    ver = Atlas_Version();
    m = &g_mip[slot];
    if (!m->ready || m->src != g_texData || m->baseW != g_texW ||
        m->baseH != g_texH || m->ver != ver) {
        u32 *base = g_mipPx[slot];
        const u16 *src = g_texData;
        u32 i, n = g_texW * g_texH;
        int L;
        for (i = 0; i < n; i++) {
            u16 t = src[i];
            u32 r5 = (u32)(t >> 11);
            u32 g6 = (u32)((t >> 5) & 63);
            u32 b5 = (u32)(t & 31);
            u32 r = (r5 << 3) | (r5 >> 2);
            u32 g = (g6 << 2) | (g6 >> 4);
            u32 b = (b5 << 3) | (b5 >> 2);
            base[i] = (r | g | b) ? (r | (g << 8) | (b << 16) | 0xff000000u) : 0u;
        }
        m->lw[0] = g_texW; m->lh[0] = g_texH; m->off[0] = 0;
        m->levels = 1;
        for (L = 1; L < R3D_MIP_MAXLEV; L++) {
            u32 pw = m->lw[L - 1], ph = m->lh[L - 1];
            u32 cw, ch, off, x, y;
            const u32 *ps;
            u32 *pd;
            if (pw == 1 && ph == 1) break;
            cw = pw >> 1; ch = ph >> 1;
            if (cw < 1) cw = 1;
            if (ch < 1) ch = 1;
            off = m->off[L - 1] + pw * ph;
            ps = base + m->off[L - 1];
            pd = base + off;
            for (y = 0; y < ch; y++) {
                u32 y0 = (y * 2 < ph) ? y * 2 : ph - 1;
                u32 y1 = (y * 2 + 1 < ph) ? y * 2 + 1 : ph - 1;
                for (x = 0; x < cw; x++) {
                    u32 x0 = (x * 2 < pw) ? x * 2 : pw - 1;
                    u32 x1 = (x * 2 + 1 < pw) ? x * 2 + 1 : pw - 1;
                    u32 t00 = ps[y0 * pw + x0], t10 = ps[y0 * pw + x1];
                    u32 t01 = ps[y1 * pw + x0], t11 = ps[y1 * pw + x1];
                    u32 r = (t00 & 255) + (t10 & 255) + (t01 & 255) + (t11 & 255);
                    u32 g = ((t00 >> 8) & 255) + ((t10 >> 8) & 255) +
                            ((t01 >> 8) & 255) + ((t11 >> 8) & 255);
                    u32 b = ((t00 >> 16) & 255) + ((t10 >> 16) & 255) +
                            ((t01 >> 16) & 255) + ((t11 >> 16) & 255);
                    u32 a = (t00 >> 24) + (t10 >> 24) + (t01 >> 24) + (t11 >> 24);
                    pd[y * cw + x] = ((r + 2) >> 2) | (((g + 2) >> 2) << 8) |
                                     (((b + 2) >> 2) << 16) | (((a + 2) >> 2) << 24);
                }
            }
            m->lw[L] = cw; m->lh[L] = ch; m->off[L] = off;
            m->levels = L + 1;
            if (cw == 1 && ch == 1) break;
        }
        m->baseW = g_texW; m->baseH = g_texH;
        m->src = g_texData; m->ver = ver; m->ready = 1;
    }
    g_texSlot = slot;
}

void R3D_SetShadow(int slot)
{
    g_shadowSlot = (slot >= R3D_SHADOW_MIN && slot <= 255) ? slot : 0;
}

void R3D_SetColorKey(int on)
{
    g_colorkey = on ? 1 : 0;
}

void R3D_SetBlendAdd(int on)
{
    g_blendAdd = on ? 1 : 0;
}

void R3D_SetSceneGain(float v)
{
    if (v < 0.0f) v = 0.0f;
    g_sceneGain = v;
}

void R3D_Gains(float r, float g, float b)   /* src: FUN_0040bc90 */
{
    float f = g_fade * g_sceneGain;
    g_gainR = r * f;        /* .74 = p1*.118 */
    g_gainB = f * b;        /* .7c = .118*p3 */
    g_gainG = g * f;        /* .78 = p2*.118 */
}

void R3D_Camera(float x, float y, float z, int a4, int a5, int a6)  /* FUN_0040bd20 */
{
    float s4; float c4; float s5; float c5; float s6; float c6;

    g_camX = x; g_camY = y; g_camZ = z;
    R3D_TblSinCos(a4, &s4, &c4);
    R3D_TblSinCos(a5, &s5, &c5);
    R3D_TblSinCos(a6, &s6, &c6);

    RowZZ = c5 * c4;                          /* .150 */
    RowZX = c5 * s4;                          /* .148 */
    RowXY = -s6 * c5;                         /* .134 */
    RowZY = s5;                               /* .14c */
    RowYY = -(c6 * c5);                       /* .140 */
    RowYZ = c6 * c4 * s5 + s6 * s4;           /* .144 (src double negation) */
    RowYX = -(s6 * c4 - c6 * s4 * s5);        /* .13c */
    RowXX = s6 * s4 * s5 + c6 * c4;           /* .130 */
    RowXZ = s6 * c4 * s5 - c6 * s4;           /* .138 */
}

void R3D_Light(float a1, float a2, float len, float amb)   /* src: FUN_0040de50 */
{
    g_lX  = cosf(a1) * cosf(a2) * len;
    g_lY  = sinf(a2) * len;
    g_lZ  = sinf(a1) * cosf(a2) * len;
    g_amb = amb;
}

void R3D_ClearZ(void)
{
    /* New scene boundary: drop any geometry left queued by a scene that was
     * cut short (e.g. a quit path between draws). */
    g_svUsed = 0;
    g_jobUsed = 0;
    g_idxUsed = 0;
    g_tlvCount = 0;
    /* 0x7f7f7f7f is a finite float ~3.4e38, safely above every depth we
     * produce; memset is far cheaper than a per-pixel float loop. */
    if (g_zbuf == NULL) return;
    memset(g_zbuf, 0x7f, (size_t)g_viewW * g_viewH * sizeof(float));
}

void R3D_SetFade(float v)     /* src: the DAT_00536118 = 1.0f write sites */
{
    g_fade = v;
}

void R3D_FadeRamp(float dt)   /* src: the .118 ramp site (lines 14902-4) */
{
    float rate;
    memcpy(&rate, &g_fadeRateBits, 4);
    if (g_fade < 1.0f) {
        g_fade += dt * rate;
        if (g_fade > 1.0f) g_fade = 1.0f;
    }
}

/* ------------------------------------------------------- pack / emit pass - */
static void PackPass(void)
{
    int i; int ord = 0; int base = g_tlvCount;
    for (i = 0; i < g_svUsed; i++) {
        float *sv = g_sv[i];
        float dep; float rh; float sx; float sy; u32 col; float *d;
        int Rd; int Gd; int Bd;
        if (sv[10] != 0.0f) continue;
        dep = sv[2];
        rh  = 1.0f / dep;                            /* src: .19c/dep; .19c=1.0f */
        /* src pack (raw int arith, NO channel masks — the rewind's negative
         * zoom wraps exactly like the original: R*0x10000 + G*0x100 + B) */
        Rd  = DiffuseByte(g_gainR * sv[5]);
        Gd  = DiffuseByte(g_gainG * sv[5]);
        Bd  = DiffuseByte(g_gainB * sv[5]);
        col = (u32)(Rd * 0x10000 + Gd * 0x100 + Bd);
        sx = sv[0] * g_focal * rh + g_halfW;   /* camx*focal*rhw + cx */
        sy = sv[1] * g_focal * rh + g_halfH;   /* camy*focal*rhw + cy */
        d  = &g_tlv[(base + ord) * 8];
        d[0] = sx;    /* src pack order: sx, sy, sz = dep raw, rhw,     */
        d[1] = sy;    /* color (raw int pack), specular 0, tu, tv       */
        d[2] = dep;
        d[3] = rh;
        d[4] = OrdFloat((int)col);
        d[5] = 0.0f;
        d[6] = sv[3];
        d[7] = sv[4];
        sv[0] = sx;
        sv[1] = sy;
        sv[2] = OrdFloat(base + ord);
        ord++;
    }
    g_tlvCount = base + ord;
}

static void EmitAllRecords(void)   /* PATH A: in-plane, pack-first walk */
{
    const u32 *rec = RecordList();
    while ((u32)*rec != 0) {
        float *pa = g_sv[rec[1] / 0x2c];
        float *pb = g_sv[rec[2] / 0x2c];
        float *pc = g_sv[rec[3] / 0x2c];
        /* src emit rule (8269-8281): AREA = (sy_C-sy_B)*(sx_A-sx_B)
         * - (sx_C-sx_B)*(sy_A-sy_B) with A=rec1,B=rec2,C=rec3; that AREA is
         * the NEGATION of AreaNegative's cross, so a record passes when
         * AreaNegative is FALSE (AREA bit 0x80000000 set) */
        if (!AreaNegative(pa, pb, pc)) {
            EmitTriP(pa, pb, pc);
            if ((u32)*rec == 4) EmitTriP(pa, g_sv[rec[4] / 0x2c], pc);  /* src: {o0,o3,o2} */
        }
        rec += *rec + 1;
    }
}

static void PushJob(int count, float **list)
{
    int k;
    if (g_jobUsed >= R3D_JOB_MAX || count > R3D_JOBPTR_MAX) return;
    g_jobs[g_jobUsed].count = count;
    for (k = 0; k < count; k++) g_jobs[g_jobUsed].p[k] = list[k];
    g_jobUsed++;
}

static void MillJobs(void)   /* src: job-index mill — tri1 area-tested,   */
{                            /* fan tris k = 2..count-2 emitted as-is     */
    int jj; int k;
    for (jj = 0; jj < g_jobUsed; jj++) {
        float *v0 = g_jobs[jj].p[0];
        float *v1 = g_jobs[jj].p[1];
        float *v2 = g_jobs[jj].p[2];
        if (!AreaNegative(v0, v1, v2)) EmitTriP(v0, v1, v2);   /* same emit rule */
        for (k = 2; k + 1 < g_jobs[jj].count; k++)
            EmitTriP(v0, g_jobs[jj].p[k], g_jobs[jj].p[k + 1]);
    }
}

/* clipped-vert append (src: pool cursor append; [0..5] lerped keep->drop, */
/* [6..9] plane terms recomputed, [10] = 0 (inside-all) for the pack pass) */
static float *AppendClip(float *keep, float *drop, int plane)
{
    float t; float *sv; int i;
    t = keep[plane] / (keep[plane] - drop[plane]);
    if (g_svUsed >= R3D_SV_MAX) return keep;   /* hard bound */
    sv = g_sv[g_svUsed++];
    for (i = 0; i < 6; i++) sv[i] = keep[i] + (drop[i] - keep[i]) * t;
    sv[6] = sv[0] - sv[2] * g_nx;
    sv[7] = sv[2] * g_px - sv[0];
    sv[8] = sv[1] - sv[2] * g_ny;
    sv[9] = sv[2] * g_py - sv[1];
    sv[10] = 0.0f;
    return sv;
}

static void WalkAndClip(void)   /* PATH B: partial outside */
{
    const u32 *rec = RecordList();
    static const int planeOrder[4] = { 6, 7, 8, 9 };
    while ((u32)*rec != 0) {
        int cnt = *rec;
        int k; int j; int pass;
        u32 recAll = 0xffffffffU; u32 recAny = 0;
        float **srcList; int n;

        for (k = 0; k < cnt; k++) {
            float *p = g_sv[rec[1 + k] / 0x2c];
            /* src: the outcode lives in slot +10 as RAW BITS (OrdFloat
             * storage, p[10] = OrdFloat((int)code)).  The read must be a
             * bitcast: a float->int value conversion turns codes 1..15
             * (positive denormals ~1e-44) into 0, so recAny stays 0 and
             * EVERY record classifies "fully inside" — PATH B then pushes
             * unclipped fans whose dep~0 verts project to +-inf (the
             * row-5 left-half wedge).  Same trap class as the RecordList
             * out[0] fix above. */
            u32 oc = *(const u32 *)&p[10];
            g_clipA[k] = p;
            recAll &= oc;
            recAny |= oc;
        }
        if (recAll != 0) { rec += cnt + 1; continue; }  /* shared outside plane */
        if (recAny == 0) {
            PushJob(cnt, g_clipA);                      /* intact -> one fan job */
            rec += cnt + 1;
            continue;
        }
        n = cnt;
        srcList = g_clipA;
        for (pass = 0; pass < 4; pass++) {
            int plane = planeOrder[pass];
            float **dstList = (pass & 1) ? g_clipA : g_clipB;  /* ping-pong */
            int d = 0;
            for (j = 0; j < n; j++) {
                float *a = srcList[j];
                float *b = srcList[(j + 1) % n];
                u32 ba = *(u32*)&a[plane];
                u32 bbits = *(u32*)&b[plane];
                /* keep = inside = plane NON-NEGATIVE — src walk test is the
                 * raw form `0x80000000 < (uint)f` drop / `bits < 0x80000001`
                 * keep (decompile 8343-8345), i.e. inside = value >= 0; all
                 * four plane forms read positive inside (camx+dep*A,
                 * dep*A-camx, camy+dep*B, dep*B-camy) */
                int ka = (a[plane] >= 0.0f);
                int kb = (b[plane] >= 0.0f);
                (void)ba; (void)bbits;
                if (ka) dstList[d++] = a;
                if (ka != kb) dstList[d++] = AppendClip(ka ? a : b, ka ? b : a, plane);
            }
            srcList = dstList;
            n = d;
        }
        PushJob(n, srcList);
        rec += cnt + 1;
    }
}

/* ---------------------------------------------------------------- R3D_Draw
 * src: FUN_0040be20 — arg = the mesh+0xc out array: {vcount} then verts
 * stride 6 {x,y,z,u,v,W}, records after.
 */
int R3D_ProjectPoint(float x, float y, float z,
                     float *sx, float *sy, float *depth)
{
    float dx = x - g_camX;
    float dy = y - g_camY;
    float dz = z - g_camZ;
    float dep = dx * RowZX + dy * RowZY + dz * RowZZ;
    float camx, camy, inv;
    if (dep <= 0.001f) return 0;        /* src particle near-cull */
    camx = dz * RowXZ + dx * RowXX + dy * RowXY;
    camy = dz * RowYZ + dy * RowYY + dx * RowYX;
    inv = g_focal / dep;
    *sx = camx * inv + g_halfW;
    *sy = camy * inv + g_halfH;
    *depth = dep;
    return 1;
}

void R3D_Draw(const float *outVerts, float tx, float ty, float tz)
{
    u32 vcount; u32 any = 0; u32 all = 0xffffffffU;
    int i;

    g_outVerts = outVerts;
    vcount = *(const u32*)&outVerts[0];
    /* hard bounds: a corrupt/oversized mesh must never spill the scratch
     * pools that follow g_sv/g_idx (this was an intermittent real crash in
     * the death ghost clip path before the pools were widened). */
    if (vcount > R3D_SV_MAX) return;
    if (vcount == 0) return;
    /* Keep the queued batch inside the shared vertex/index pools.  Flushing
     * mid-scene is safe: everything queued is 3D and order is preserved. */
    if (g_tlvCount + (int)vcount > R3D_SV_MAX ||
        g_idxUsed + (int)vcount * 3 > R3D_IDX_MAX) {
        R3D_Flush();
    }

    g_svUsed = 0;
    g_jobUsed = 0;

    for (i = 0; i < (int)vcount; i++) {
        const float *v = outVerts + 1 + i * 6;
        float *sv = g_sv[i];
        float dx; float dy; float dz; float camx; float camy; float dep;
        u32 code;

        dx = v[0] + tx - g_camX;
        dy = v[1] + ty - g_camY;
        dz = v[2] + tz - g_camZ;
        camx = dz * RowXZ + dx * RowXX + dy * RowXY;
        camy = dz * RowYZ + dy * RowYY + dx * RowYX;
        dep  = dz * RowZZ + dy * RowZY + dx * RowZX;
        sv[0] = camx;
        sv[1] = camy;
        sv[2] = dep;
        sv[3] = v[3];
        sv[4] = v[4];
        sv[5] = v[5];
        sv[6] = camx - dep * g_nx;    /* camx + dep*A */
        sv[7] = dep * g_px - camx;    /* dep*A - camx */
        sv[8] = camy - dep * g_ny;    /* camy + dep*B */
        sv[9] = dep * g_py - camy;    /* dep*B - camy */
        code = 0;
        /* src bits (lines 8191-8194): `0x80000000 < (uint)f` per plane term —
         * true exactly when the float is NEGATIVE (sign-bit unsigned test),
         * so bit set = vertex OUTSIDE that plane; inside = non-negative.
         * Wheel at rest (a5 = 0xfffffe00 -> idx 1536, dep = +0.018): plate
         * plane values all POSITIVE -> code 0 -> union 0 -> PATH A fast pack,
         * exactly as the original renders. The old `> 0.0f` reading was
         * inverted (it made the stale a5=+512 build draw via an accidental
         * double-negation mirror). */
        if (sv[6] < 0.0f) code |= 8;
        if (sv[7] < 0.0f) code |= 4;
        if (sv[8] < 0.0f) code |= 2;
        if (sv[9] < 0.0f) code |= 1;
        sv[10] = OrdFloat((int)code);
        any |= code;
        all &= code;
        g_svUsed++;
    }

    if (all != 0)
        return;                        /* PATH C: whole mesh outside */
    if (any == 0) {
        PackPass();                    /* PATH A: pack first, direct emit */
        EmitAllRecords();
    } else {
        WalkAndClip();                 /* PATH B: clip records, pack, mill */
        PackPass();
        MillJobs();
    }
    /* Geometry stays queued: one R3D_Flush() per scene presents the whole
     * batch, instead of waking the worker pool once per mesh. */
}

/* ============================================================ rasterizer =
 * The D3D2 DrawIndexedPrimitive replacement: TLVERTEX {sx, sy, sz, rhw,
 * color, 0, tu, tv} + u16 tri stream -> Win_FB.  Pixel centers at +0.5;
 * barycentric fill; nearest texel with wrap; texel == 0 skips (colorkey);
 * MODULATE texel * diffuse per channel; depth = the TLVERTEX sz component
 * (the pack puts dep there) compared LESS-EQUAL, i.e. D3D's z-buffer test
 * for transformed vertices (smaller dep = nearer wins).  The old rhw key
 * belonged to the stale +512-pitch build: dep was negative there and the
 * rhw ordering happened to agree; with the decoded pitch 0xfffffe00 dep is
 * positive and rhw ordering is inverted (it would let the far sky plane
 * occlude every band).  zbuf init +inf each frame.  No extra cull in the
 * rasterizer: the u16 stream is the product of the decoded area tests
 * (clipped fans inherit their winding exactly as emitted).
 */
/* Conservative scanline span: intersect the three edge half-planes with the
 * row.  The exact per-pixel edge tests are still applied inside the span, so
 * a wider bound only costs time; the +-1 px margin absorbs the float/double
 * rounding difference at silhouette edges. */
static void RastSpanConstrain(double m, double q, double sgn,
                              double *lo, double *hi)
{
    double b;
    if (m > 0.0) {
        b = -q / m;
        if (sgn > 0.0) { if (b > *lo) *lo = b; }
        else           { if (b < *hi) *hi = b; }
    } else if (m < 0.0) {
        b = -q / m;
        if (sgn > 0.0) { if (b < *hi) *hi = b; }
        else           { if (b > *lo) *lo = b; }
    } else if (q * sgn < 0.0) {
        *lo = 1.0; *hi = 0.0;   /* horizontal edge excludes the whole row */
    }
}

/* Fast log2 for positive x (bit-exponent + cubic mantissa series). */
static inline float R3D_FastLog2(float x)
{
    u32 b;
    int e;
    float m, t;
    memcpy(&b, &x, 4);
    e = (int)((b >> 23) & 0xff) - 127;
    b = (b & 0x7fffffu) | 0x3f800000u;
    memcpy(&m, &b, 4);
    t = m - 1.0f;
    return (float)e + t * (1.44269504f + t * (-0.72134752f + t * 0.48089835f));
}

/* Bilinear RGBA8 sample (wrap addressing) at mip level L.  Alpha carries the
 * black-texel key mask; RGB and coverage are filtered independently. */
static inline u32 R3D_TexBilin(const u32 *base, const R3DMip *m, int L,
                               float u, float v)
{
    const u32 *p = base + m->off[L];
    u32 tw = m->lw[L], th = m->lh[L];
    u32 xm = tw - 1, ym = th - 1;
    float fu = u * (float)tw - 0.5f;
    float fv = v * (float)th - 0.5f;
    int ix = (int)fu; if (fu < 0.0f) ix--;
    int iy = (int)fv; if (fv < 0.0f) iy--;
    float fx = fu - (float)ix;
    float fy = fv - (float)iy;
    u32 x0 = (u32)ix & xm, x1 = ((u32)ix + 1u) & xm;
    u32 y0 = (u32)iy & ym, y1 = ((u32)iy + 1u) & ym;
    u32 t00 = p[y0 * tw + x0], t10 = p[y0 * tw + x1];
    u32 t01 = p[y1 * tw + x0], t11 = p[y1 * tw + x1];
    int wx, wy;
    u32 cr, cg, cb, ca;
    if (t00 == t10 && t00 == t01 && t00 == t11) return t00;
    wx = (int)(fx * 256.0f);
    wy = (int)(fy * 256.0f);
#define R3D_MIP_BLEND(sh, dst) do { \
        int b00 = (int)((t00 >> (sh)) & 255), b10 = (int)((t10 >> (sh)) & 255); \
        int b01 = (int)((t01 >> (sh)) & 255), b11 = (int)((t11 >> (sh)) & 255); \
        int b0 = b00 + (((b10 - b00) * wx) >> 8); \
        int b1 = b01 + (((b11 - b01) * wx) >> 8); \
        (dst) = (u32)(b0 + (((b1 - b0) * wy) >> 8)); \
    } while (0)
    R3D_MIP_BLEND(0, cr);
    R3D_MIP_BLEND(8, cg);
    R3D_MIP_BLEND(16, cb);
    R3D_MIP_BLEND(24, ca);
#undef R3D_MIP_BLEND
    return cr | (cg << 8) | (cb << 16) | (ca << 24);
}

/* Trilinear sample.  With ckey=0 every texel is opaque (RGB returned as
 * stored); with ckey=1 black-keyed areas (alpha<128) are discarded. */
static inline int R3D_TexTrilin(const u32 *base, const R3DMip *m,
                                float u, float v, float lod, int ckey,
                                int *pr, int *pg, int *pb)
{
    u32 c;
    int a, r, g, b;
    if (lod <= 0.0f) {
        c = R3D_TexBilin(base, m, 0, u, v);
    } else {
        int maxL = m->levels - 1;
        int L = (int)lod;
        if (L >= maxL) {
            c = R3D_TexBilin(base, m, maxL, u, v);
        } else {
            u32 c0 = R3D_TexBilin(base, m, L, u, v);
            u32 c1 = R3D_TexBilin(base, m, L + 1, u, v);
            if (c0 == c1) {
                c = c0;
            } else {
                int w8 = (int)((lod - (float)L) * 256.0f);
                int r0 = (int)(c0 & 255), r1 = (int)(c1 & 255);
                int g0 = (int)((c0 >> 8) & 255), g1 = (int)((c1 >> 8) & 255);
                int b0 = (int)((c0 >> 16) & 255), b1 = (int)((c1 >> 16) & 255);
                int a0 = (int)(c0 >> 24), a1 = (int)(c1 >> 24);
                r = r0 + (((r1 - r0) * w8) >> 8);
                g = g0 + (((g1 - g0) * w8) >> 8);
                b = b0 + (((b1 - b0) * w8) >> 8);
                a = a0 + (((a1 - a0) * w8) >> 8);
                c = (u32)r | ((u32)g << 8) | ((u32)b << 16) | ((u32)a << 24);
            }
        }
    }
    a = (int)(c >> 24);
    r = (int)(c & 255);
    g = (int)((c >> 8) & 255);
    b = (int)((c >> 16) & 255);
    if (ckey) {
        if (a < 128) return 0;
        if (a < 255) {
            r = (r * 255 + (a >> 1)) / a; if (r > 255) r = 255;
            g = (g * 255 + (a >> 1)) / a; if (g > 255) g = 255;
            b = (b * 255 + (a >> 1)) / a; if (b > 255) b = 255;
        }
    }
    *pr = r; *pg = g; *pb = b;
    return 1;
}

static void RasterTri(const float *A, const float *B, const float *C, long w, long h,
                      long bandY0, long bandY1, int slot, int ckey, int blend)
{
    u16 *fb = Win_FB();
    float *zbuf = g_zbuf;
    const R3DMip *tx = NULL;
    const u32 *tbase = NULL;
    u32 tw = 0;
    u32 th = 0;
    float rA; float rB; float rC;
    float uwA; float uwB; float uwC;
    float vwA; float vwB; float vwC;
    float wrA; float wrB; float wrC;
    float wgA; float wgB; float wgC;
    float wbA; float wbB; float wbC;
    float dw0n_dy; float dw1n_dy;
    float ax = A[0]; float ay = A[1];
    float bx = B[0]; float by = B[1];
    float cx = C[0]; float cy = C[1];
    float area2 = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
    int ar; int ag; int ab; int br; int bg; int bb; int cr; int cg; int cb;
    int cdr; int cdg; int cdb; int constDiff;
    float inv;
    float sgn;
    double sgnd;
    float minx; float maxx; float miny; float maxy;
    long px; long py; long px0; long px1; long py0; long py1;

    if (area2 == 0.0f) return;   /* src culls at RECORD level via the AREA
                                  * test, so the rasterizer takes BOTH
                                  * windings (the quad's second tri
                                  * {o0,o3,o2} inverts vs the first!) */
    if (slot >= R3D_SHADOW_MIN && slot <= 255) {
        /* unused texture pointers; shadow blend path below */
    } else {
        if (slot < 0 || slot >= ATLAS_SLOTS || !g_mip[slot].ready) return;
        tx = &g_mip[slot];
        tbase = g_mipPx[slot];
        tw = tx->baseW;
        th = tx->baseH;
    }

    inv = 1.0f / area2;
    sgn = (area2 > 0.0f) ? 1.0f : -1.0f;
    sgnd = (double)sgn;

    ar = (*(u32*)&A[4] >> 16) & 0xff;
    ag = (*(u32*)&A[4] >>  8) & 0xff;
    ab = (*(u32*)&A[4])       & 0xff;
    br = (*(u32*)&B[4] >> 16) & 0xff;
    bg = (*(u32*)&B[4] >>  8) & 0xff;
    bb = (*(u32*)&B[4])       & 0xff;
    cr = (*(u32*)&C[4] >> 16) & 0xff;
    cg = (*(u32*)&C[4] >>  8) & 0xff;
    cb = (*(u32*)&C[4])       & 0xff;

    /* Flat diffuse is by far the common case (theme textures, walls, sky and
     * most entity materials); then the per-pixel lerp collapses to a
     * constant and the result is bit-identical. */
    constDiff = (ar == br && br == cr && ag == bg && bg == cg &&
                 ab == bb && bb == cb);
    cdr = ar; cdg = ag; cdb = ab;

    /* D3D7 TLVERTEX interpolation: 1/w, u/w, v/w, colour/w are linear in
     * screen space; the per-pixel divide by interpolated 1/w restores
     * perspective-correct UVs and Gouraud colours (SHADEMODE=GOURAUD). */
    rA = A[3]; rB = B[3]; rC = C[3];
    uwA = A[6] * rA; uwB = B[6] * rB; uwC = C[6] * rC;
    vwA = A[7] * rA; vwB = B[7] * rB; vwC = C[7] * rC;
    wrA = (float)ar * rA; wrB = (float)br * rB; wrC = (float)cr * rC;
    wgA = (float)ag * rA; wgB = (float)bg * rB; wgC = (float)cg * rC;
    wbA = (float)ab * rA; wbB = (float)bb * rB; wbC = (float)cb * rC;
    dw0n_dy = (cx - bx) * inv;
    dw1n_dy = (ax - cx) * inv;

    minx = ax; maxx = ax; miny = ay; maxy = ay;
    if (bx < minx) minx = bx;
    if (bx > maxx) maxx = bx;
    if (by < miny) miny = by;
    if (by > maxy) maxy = by;
    if (cx < minx) minx = cx;
    if (cx > maxx) maxx = cx;
    if (cy < miny) miny = cy;
    if (cy > maxy) maxy = cy;

    px0 = (long)floorf(minx - 0.5f);
    px1 = (long)floorf(maxx + 0.5f);
    py0 = (long)floorf(miny - 0.5f);
    py1 = (long)floorf(maxy + 0.5f);
    if (px0 < 0) px0 = 0;
    if (py0 < 0) py0 = 0;
    if (px1 > w - 1) px1 = w - 1;
    if (py1 > h - 1) py1 = h - 1;
    if (py0 < bandY0) py0 = bandY0;
    if (py1 > bandY1) py1 = bandY1;
    if (py0 > py1) return;

    for (py = py0; py <= py1; py++) {
        float pyc = (float)py + 0.5f;
        double lo = -1.0e9;
        double hi = 1.0e9;
        long sx0 = px0;
        long sx1 = px1;

        /* Edge 0: (cx-bx)*(pyc-by) - (cy-by)*(pxc-bx) */
        RastSpanConstrain(-(double)(cy - by),
                          (double)(cx - bx) * (double)(pyc - by) +
                              (double)(cy - by) * (double)bx,
                          sgnd, &lo, &hi);
        /* Edge 1: (ax-cx)*(pyc-cy) - (ay-cy)*(pxc-cx) */
        RastSpanConstrain(-(double)(ay - cy),
                          (double)(ax - cx) * (double)(pyc - cy) +
                              (double)(ay - cy) * (double)cx,
                          sgnd, &lo, &hi);
        /* Edge 2: (bx-ax)*(pyc-ay) - (by-ay)*(pxc-ax) */
        RastSpanConstrain(-(double)(by - ay),
                          (double)(bx - ax) * (double)(pyc - ay) +
                              (double)(by - ay) * (double)ax,
                          sgnd, &lo, &hi);
        if (lo > hi) continue;
        if (lo > (double)px0 + 0.5) {
            long s = (long)ceil(lo - 0.5) - 1;
            if (s > sx0) sx0 = s;
        }
        if (hi < (double)px1 + 0.5) {
            long s = (long)floor(hi - 0.5) + 1;
            if (s < sx1) sx1 = s;
        }
        if (sx0 > sx1) continue;

        /* Row-start barycentrics for attribute interpolation.  Coverage is
         * still decided by the exact float edge tests at the row ends, so a
         * rounding step can never open a gap; key and the perspective
         * numerators are interpolated linearly along the row, and the UV /
         * Gouraud attributes are divided by interpolated 1/w per pixel.
         * The interior span (at least one pixel inside both double-precision
         * edge crossings) skips those tests entirely. */
        {
            float pxc0 = (float)sx0 + 0.5f;
            float w0n = ((cx - bx) * (pyc - by) - (cy - by) * (pxc0 - bx)) * inv;
            float w1n = ((ax - cx) * (pyc - cy) - (ay - cy) * (pxc0 - cx)) * inv;
            float w2n = 1.0f - w0n - w1n;
            float dw0n = -(cy - by) * inv;
            float dw1n = -(ay - cy) * inv;
            float dw2n = -(dw0n + dw1n);
            float key = w0n * A[2] + w1n * B[2] + w2n * C[2];
            float dkey = dw0n * (A[2] - C[2]) + dw1n * (B[2] - C[2]);
            float iw = w0n * rA + w1n * rB + w2n * rC;
            float uiw = w0n * uwA + w1n * uwB + w2n * uwC;
            float viw = w0n * vwA + w1n * vwB + w2n * vwC;
            float diw_x = dw0n * rA + dw1n * rB + dw2n * rC;
            float diw_y = dw0n_dy * rA + dw1n_dy * rB - (dw0n_dy + dw1n_dy) * rC;
            float duiw_x = dw0n * uwA + dw1n * uwB + dw2n * uwC;
            float dviw_x = dw0n * vwA + dw1n * vwB + dw2n * vwC;
            float duiw_y = dw0n_dy * uwA + dw1n_dy * uwB - (dw0n_dy + dw1n_dy) * uwC;
            float dviw_y = dw0n_dy * vwA + dw1n_dy * vwB - (dw0n_dy + dw1n_dy) * vwC;
            float cwr = 0.0f, cwg = 0.0f, cwb = 0.0f;
            float dcwr = 0.0f, dcwg = 0.0f, dcwb = 0.0f;
            if (!constDiff) {
                cwr = w0n * wrA + w1n * wrB + w2n * wrC;
                cwg = w0n * wgA + w1n * wgB + w2n * wgC;
                cwb = w0n * wbA + w1n * wbB + w2n * wbC;
                dcwr = dw0n * wrA + dw1n * wrB + dw2n * wrC;
                dcwg = dw0n * wgA + dw1n * wgB + dw2n * wgC;
                dcwb = dw0n * wbA + dw1n * wbB + dw2n * wbC;
            }
            long ix0 = 1, ix1 = 0;
            long ia = (long)ceil(lo - 0.5);
            long ib = (long)floor(hi - 0.5);
            if (ia <= ib) { ix0 = ia + 1; ix1 = ib - 1; }
            if (ix0 < sx0) ix0 = sx0;
            if (ix1 > sx1) ix1 = sx1;

            for (px = sx0; px <= sx1; px++) {
                float w0; float w1; float w2;
                float *zrow = &zbuf[py * w];
                float inv_iw;
                int dr; int dg; int db;
                int s_r; int s_g; int s_b;
                u16 r8; u16 g8; u16 b8;
                u16 o5; u16 o6; u16 o7;

                if (px < ix0 || px > ix1) {
                    float pxc = (float)px + 0.5f;
                    w0 = (cx - bx) * (pyc - by) - (cy - by) * (pxc - bx);
                    if (w0 * sgn < 0.0f) goto advance;
                    w1 = (ax - cx) * (pyc - cy) - (ay - cy) * (pxc - cx);
                    if (w1 * sgn < 0.0f) goto advance;
                    w2 = (bx - ax) * (pyc - ay) - (by - ay) * (pxc - ax);
                    if (w2 * sgn < 0.0f) goto advance;
                }

                /* D3D z-test for transformed vertices: compare sz (dep), not
                 * rhw; LESS-EQUAL -> smaller dep (nearer) wins. */
                if (key >= zrow[px]) goto advance;

                if (slot >= R3D_SHADOW_MIN && slot <= 255) {
                    /* Untextured ground shadow.  Slot 255 takes its alpha
                     * from the interpolated vertex diffuse; the silhouette
                     * flattener writes the original W (DAT_005b0474 = .5 for
                     * a 50% floor modulation), so diffuse byte 127 maps to
                     * the full 50% darkening (k=128).  Slots 254..252 keep
                     * fixed fallback steps. */
                    u16 d = fb[py * w + px];
                    u16 sr = (u16)((d >> 11) & 31);
                    u16 sg = (u16)((d >> 5) & 63);
                    u16 sb = (u16)(d & 31);
                    int sa;
                    if (slot == 255) {
                        if (constDiff) {
                            sa = cdr;
                        } else {
                            float w2n = 1.0f - w0n - w1n;
                            sa = (int)(w0n * (float)ar + w1n * (float)br +
                                       w2n * (float)cr + 0.5f);
                        }
                        sa += sa;
                        if (sa > 255) sa = 255;
                    } else {
                        sa = g_shadowAlpha[255 - slot];
                    }
                    {
                        u16 k = (u16)(256 - (sa >> 1));
                        sr = (u16)((sr * k) >> 8);
                        sg = (u16)((sg * k) >> 8);
                        sb = (u16)((sb * k) >> 8);
                    }
                    fb[py * w + px] = (u16)((sr << 11) | (sg << 5) | sb);
                    /* Shadow pass is painter-order only: never occlude the
                     * caster or the rim/sky drawn before/after it. */
                    goto advance;
                }
            {
                float u; float vv; float lod = 0.0f;
                inv_iw = 1.0f / iw;
                u = uiw * inv_iw;
                vv = viw * inv_iw;
                if (tx->levels > 1) {
                    float dux = (duiw_x - u * diw_x) * inv_iw;
                    float dvx = (dviw_x - vv * diw_x) * inv_iw;
                    float duy = (duiw_y - u * diw_y) * inv_iw;
                    float dvy = (dviw_y - vv * diw_y) * inv_iw;
                    float gx = dux * (float)tw, gy = dvx * (float)th;
                    float hx = duy * (float)tw, hy = dvy * (float)th;
                    float rx2 = gx * gx + gy * gy;
                    float ry2 = hx * hx + hy * hy;
                    float rho2 = rx2 > ry2 ? rx2 : ry2;
                    if (rho2 > 1.0f) lod = 0.5f * R3D_FastLog2(rho2);
                }
                if (!R3D_TexTrilin(tbase, tx, u, vv, lod, ckey, &s_r, &s_g, &s_b))
                    goto advance;
                r8 = (u16)s_r; g8 = (u16)s_g; b8 = (u16)s_b;
            }

            if (constDiff) {
                dr = cdr; dg = cdg; db = cdb;
            } else {
                /* perspective-correct Gouraud diffuse (colour/w / (1/w)) */
                dr = (int)(cwr * inv_iw + 0.5f);
                dg = (int)(cwg * inv_iw + 0.5f);
                db = (int)(cwb * inv_iw + 0.5f);
            }
            o5 = (u16)((r8 * dr) >> 8);
            o6 = (u16)((g8 * dg) >> 8);
            o7 = (u16)((b8 * db) >> 8);

            u16 out16;
            if (blend) {
                /* src: FUN_00405730(1) — D3D7 additive blend ONE+ONE. */
                u16 d = fb[py * w + px];
                int rr = (int)((d >> 11) & 31) + (int)(o5 >> 3);
                int gg = (int)((d >> 5) & 63) + (int)(o6 >> 2);
                int bb = (int)(d & 31) + (int)(o7 >> 3);
                if (rr > 31) rr = 31;
                if (gg > 63) gg = 63;
                if (bb > 31) bb = 31;
                out16 = (u16)((rr << 11) | (gg << 5) | bb);
            } else {
                out16 = (u16)(((o5 >> 3) << 11) | ((o6 >> 2) << 5) | (o7 >> 3));
            }
            fb[py * w + px] = out16;
            zrow[px] = key;
advance:
            key += dkey;
            iw += diw_x;
            uiw += duiw_x;
            viw += dviw_x;
            cwr += dcwr;
            cwg += dcwg;
            cwb += dcwb;
            }
        }
    }
}

/* ---- band-parallel rasterizer ------------------------------------------
 * The scanline rasterizer is the fill-rate bottleneck at native 1920x1200.
 * Split the framebuffer into disjoint horizontal bands; every band runs the
 * same read-only triangle list and writes only its own rows in fb/z.  The
 * pool is created lazily and only used above 640x480, where the thread wake
 * cost is negligible. */
#define R3D_MAX_THREADS 12
typedef struct {
    HANDLE start;
    int index;
    long y0, y1;
} R3DWorker;

static R3DWorker s_r3dWorkers[R3D_MAX_THREADS];
static HANDLE s_r3dAllDone;
static volatile LONG s_r3dPending;
static int s_r3dWorkerCount;
static long s_r3dW, s_r3dH;

static DWORD WINAPI R3D_WorkerProc(LPVOID param) {
    R3DWorker *wk = (R3DWorker *)param;
    for (;;) {
        int ti;
        WaitForSingleObject(wk->start, INFINITE);
        for (ti = 0; ti + 2 < g_idxUsed; ti += 3) {
            int i0 = g_idx[ti + 0], i1 = g_idx[ti + 1], i2 = g_idx[ti + 2];
            int slot = g_triSlot[ti / 3];
            int ckey = g_triKey[ti / 3];
            int blend = g_triBlend[ti / 3];
            if (slot >= ATLAS_SLOTS && slot < R3D_SHADOW_MIN) continue;
            if (i0 >= g_tlvCount || i1 >= g_tlvCount || i2 >= g_tlvCount) continue;
            RasterTri(&g_tlv[i0 * 8], &g_tlv[i1 * 8], &g_tlv[i2 * 8],
                      s_r3dW, s_r3dH, wk->y0, wk->y1, slot, ckey, blend);
        }
        if (InterlockedDecrement(&s_r3dPending) == 0)
            SetEvent(s_r3dAllDone);
    }
    return 0;
}

static void R3D_InitWorkers(void) {
    SYSTEM_INFO si;
    int i, n;
    if (s_r3dWorkerCount > 0 || s_r3dAllDone != NULL) return;
    GetSystemInfo(&si);
    n = (int)si.dwNumberOfProcessors;
    if (n > R3D_MAX_THREADS) n = R3D_MAX_THREADS;
    if (n < 2) return;
    s_r3dAllDone = CreateEventA(NULL, TRUE, FALSE, NULL);
    if (s_r3dAllDone == NULL) return;
    for (i = 0; i < n; i++) {
        s_r3dWorkers[i].index = i;
        s_r3dWorkers[i].y0 = 0;
        s_r3dWorkers[i].y1 = 0;
        s_r3dWorkers[i].start = CreateEventA(NULL, FALSE, FALSE, NULL);
        if (s_r3dWorkers[i].start == NULL) break;
        if (CreateThread(NULL, 0, R3D_WorkerProc, &s_r3dWorkers[i], 0, NULL) == NULL)
            break;
    }
    s_r3dWorkerCount = i;
}

/* ---- temporary profiling removed: batching means one timed flush anywhere */

static void RasterFlush(void)   /* src: the vtable+0x80 call analog */
{
    long w = (long)Win_W();
    long h = (long)Win_H();
    int ti;
    if (g_zbuf == NULL) return;
    if (g_tlvCount == 0 || g_idxUsed == 0) return;

    if (w * h >= 800 * 600) R3D_InitWorkers();
    if (s_r3dWorkerCount >= 2) {
        int i, n = s_r3dWorkerCount;
        s_r3dW = w;
        s_r3dH = h;
        InterlockedExchange(&s_r3dPending, (LONG)n);
        ResetEvent(s_r3dAllDone);
        for (i = 0; i < n; i++) {
            s_r3dWorkers[i].y0 = h * i / n;
            s_r3dWorkers[i].y1 = h * (i + 1) / n - 1;
            SetEvent(s_r3dWorkers[i].start);
        }
        WaitForSingleObject(s_r3dAllDone, INFINITE);
        return;
    }

    for (ti = 0; ti + 2 < g_idxUsed; ti += 3) {
        int i0 = g_idx[ti + 0], i1 = g_idx[ti + 1], i2 = g_idx[ti + 2];
        int slot = g_triSlot[ti / 3];
        int ckey = g_triKey[ti / 3];
        int blend = g_triBlend[ti / 3];
        if (slot >= ATLAS_SLOTS && slot < R3D_SHADOW_MIN) continue;
        if (i0 >= g_tlvCount || i1 >= g_tlvCount || i2 >= g_tlvCount) continue;
        RasterTri(&g_tlv[i0 * 8],
                  &g_tlv[i1 * 8],
                  &g_tlv[i2 * 8], w, h, 0, h - 1, slot, ckey, blend);
    }
}

/* Present the queued 3D batch.  Must be called before any 2D pass that draws
 * into the same framebuffer, and at the end of every 3D scene. */
void R3D_Border(void)
{
    /* src: FUN_00405b10 / v1.45 FUN_00405e40 — the 2-pixel black screen
     * frame.  Original: 8 TLVERTEX at the client corners/inset-by-2 with
     * diffuse 0 drawn as 8 triangles into the shared VB with ZFUNC ALWAYS.
     * Here: paint the same frame directly into the RGB565 framebuffer. */
    u16 *fb = Win_FB();
    int w = (int)Win_W(), h = (int)Win_H();
    int x, y;
    if (!fb || w <= 0 || h <= 0) return;
    for (y = 0; y < h; y++) {
        if (y < 2 || y >= h - 2) {
            for (x = 0; x < w; x++) fb[y * w + x] = 0;
        } else {
            for (x = 0; x < 2 && x < w; x++) fb[y * w + x] = 0;
            for (x = w - 2 > 0 ? w - 2 : 0; x < w; x++) fb[y * w + x] = 0;
        }
    }
}

void R3D_Flush(void)
{
    if (g_idxUsed > 0 && g_tlvCount > 0) RasterFlush();
    g_idxUsed = 0;
    g_tlvCount = 0;
    g_svUsed = 0;
    g_jobUsed = 0;
}
