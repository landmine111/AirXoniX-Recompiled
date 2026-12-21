/* mesh.c — scratch emit + finalize + the two one-time transforms.
 *
 * Scratch layout (src): raw verts at DAT_00442698, 8 floats per vert
 * (x y z nx ny nz u v), count DAT_00440690; records at DAT_00440698, 4
 * dwords per record ({off0, off1, off2, off3 --- OR the tri marker 3}),
 * count DAT_0044068c.  Record offsets are VERTEX-BASE*0x2c byte units
 * (44 bytes = one raw vert slot); the consumer (FUN_0040be20) divides by
 * 0x2c to recover the vertex index.
 *
 * Finalized block (src: FUN_00401010): malloc(rc*0x14 + 0x40 + vc*0x58);
 * int dwords [0]=vcount, [1]=(int)copy1, [2]=(int)copy2, [3]=(int)out,
 * [4]=(int)recs.  copy1/copy2 = two copies of the raw verts (32B/vert);
 * out = {vcount} + vc*{x,y,z,u,v,W} floats (6/vert, 24vc+4 bytes);
 * recs = {count, off...|tri3} word records + trailing 0 terminator.
 * Header dwords must stay 5 (copy1 starts at byte 32).  Portability
 * deviation: hdr[1..4] store BYTE OFFSETS from the block base (the src
 * stores absolute pointers into 64-bit-addressed memory).
 */
#include "mesh.h"
#include "render3d.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define MESH_VERT_MAX 512      /* band 20, lathe 15 rings x 8 = 120  */
#define MESH_REC_MAX  4096/4   /* lathe = 14 rings x 7 quads = 98    */

struct Mesh { u32 hdr[5]; };   /* src: mesh dword layout [0..4];
                                * hdr[1..4] = byte offsets from block base */

static float g_vScratch[MESH_VERT_MAX * 8];   /* src: DAT_00442698 */
static u32   g_rScratch[MESH_REC_MAX * 4];    /* src: DAT_00440698 */
static int   g_vCount;                        /* src: DAT_00440690 */
static int   g_rCount;                        /* src: DAT_0044068c */

void Mesh_Reset(void)   /* src: FUN_00401000 */
{
    g_vCount = 0;
    g_rCount = 0;
}

/* raw vert slot writer (src: the counter-pass +/- dance around each emit) */
static void VertPut(int i, float x, float y, float z,
                    float nx, float ny, float nz, float u, float v)
{
    float *p = &g_vScratch[i * 8];
    p[0] = x; p[1] = y; p[2] = z; p[3] = nx;
    p[4] = ny; p[5] = nz; p[6] = u; p[7] = v;
}

/* record slot writer (src: the DAT_00440698 dword puts) */
static void RecPut(int i, u32 o0, u32 o1, u32 o2, u32 o3)
{
    u32 *p = &g_rScratch[i * 4];
    p[0] = o0; p[1] = o1; p[2] = o2; p[3] = o3;
}

/* ------------------------------------------------------------------ band
 * src: FUN_00403510 — beveled band strand, 20 verts / 5 quads.  Only the
 * top face (k0..k3) carries the real u/v window; the four bevel faces pin
 * the constant (uL, vT) texel.  Order + groupings replicate the decompile
 * (xfVar1 = p1-p4, fVar3 = p3+p6, param_1 = p1+p4, fVar5 = p3-p6,
 *  fVar2 = fVar1-p5, fVar6 = p2-p5, param_6 = p3+p5+p6, fVar4 = p1+p4+p5,
 *  param_5 = fVar5-p5; normals const +-0.70710677 / +-0x3f350481).
 */
void Mesh_Band(float x, float y, float z, float hw, float bev, float hh,
               float uL, float uR, float vT, float vB)
{
    float hl; float zT; float hr; float zB; float hlB; float yrB;
    float zTb; float hrB; float zBb;
    int b = g_vCount;   /* record offsets anchor before the emits */
    int i;

    hl  = x - hw;           /* fVar1   */
    zT  = z + hh;           /* fVar3   */
    hr  = x + hw;           /* param_1 */
    zB  = z - hh;           /* fVar5   */
    hlB = hl - bev;         /* fVar2   */
    yrB = y - bev;          /* fVar6   */
    zTb = z + hh + bev;     /* param_6 */
    hrB = hr + bev;         /* fVar4   */
    zBb = zB - bev;         /* param_5 */

    /* top face — the only true u/v window */
    VertPut(b +  0, hl,  y, zT,        0, 1, 0, uL, vT);
    VertPut(b +  1, hr,  y, zT,        0, 1, 0, uR, vT);
    VertPut(b +  2, hr,  y, zB,        0, 1, 0, uR, vB);
    VertPut(b +  3, hl,  y, zB,        0, 1, 0, uL, vB);
    /* front bevel (Z+) */
    VertPut(b +  4, hlB, yrB, zTb,     0, +0.70710677f, +0.70710677f, uL, vT);
    VertPut(b +  5, hrB, yrB, zTb,     0, +0.70710677f, +0.70710677f, uL, vT);
    VertPut(b +  6, hr,  y,   zT,      0, +0.70710677f, +0.70710677f, uL, vT);
    VertPut(b +  7, hl,  y,   zT,      0, +0.70710677f, +0.70710677f, uL, vT);
    /* back bevel (Z-) */
    VertPut(b +  8, hlB, yrB, zBb,     0, +0.70710677f, -0.70710677f, uL, vT);
    VertPut(b +  9, hl,  y,   zB,      0, +0.70710677f, -0.70710677f, uL, vT);
    VertPut(b + 10, hr,  y,   zB,      0, +0.70710677f, -0.70710677f, uL, vT);
    VertPut(b + 11, hrB, yrB, zBb,     0, +0.70710677f, -0.70710677f, uL, vT);
    /* left bevel (X-) */
    VertPut(b + 12, hlB, yrB, zTb, -0.70710677f, +0.70710677f, 0, uL, vT);
    VertPut(b + 13, hl,  y,   zT,  -0.70710677f, +0.70710677f, 0, uL, vT);
    VertPut(b + 14, hl,  y,   zB,  -0.70710677f, +0.70710677f, 0, uL, vT);
    VertPut(b + 15, hlB, yrB, zBb, -0.70710677f, +0.70710677f, 0, uL, vT);
    /* right bevel (X+) */
    VertPut(b + 16, hr,  y,   zT,  +0.70710677f, +0.70710677f, 0, uL, vT);
    VertPut(b + 17, hrB, yrB, zTb, +0.70710677f, +0.70710677f, 0, uL, vT);
    VertPut(b + 18, hrB, yrB, zBb, +0.70710677f, +0.70710677f, 0, uL, vT);
    VertPut(b + 19, hr,  y,   zB,  +0.70710677f, +0.70710677f, 0, uL, vT);

    g_vCount += 0x14;
    for (i = 0; i < 5; i++) {
        RecPut(i + g_rCount,
               0x2c * (u32)(b + i * 4 + 0), 0x2c * (u32)(b + i * 4 + 1),
               0x2c * (u32)(b + i * 4 + 2), 0x2c * (u32)(b + i * 4 + 3));
    }
    g_rCount += 5;
}

/* ---------------------------------------------------------------- effect box
 * FUN_00403e50 is the builder used by FUN_0041ff80 for the six death pieces.
 * It is a shallow, faceted octagonal box: 8 vertices for the upper cap, 8
 * for the lower cap, and 16 vertices for the signed-normal side faces.  The
 * original uses the supplied p[7..9] values as the atlas rectangle and p[10]
 * as its second V endpoint; p[0..6] describe the local outline. */
void Mesh_EffectBox(const float p[10])
{
    /* Direct port of FUN_00403e50.  The odd-looking 8/16/8 split is the
     * original mesh's two caps followed by its separately-normaled side
     * strips; keeping those vertices separate is important to the light pass. */
    float a=p[0], yy=p[1], c=p[2], d=p[3], e=p[4], q=p[5];
    float u0=p[6], u1=p[7], v0=p[8], v1=p[9];
    float f1=c+e, f2=a+d, du=u1-u0, dv=v0-v1;
    float x[32], z[32], nx[32], ny[32], nz[32], uu[32], vv[32];
    int i, b=g_vCount;
#define EV(i_,x_,y_,z_,nx_,ny_,nz_,u_,v_) do { \
        x[i_]=(x_); z[i_]=(z_); nx[i_]=(nx_); ny[i_]=(ny_); nz[i_]=(nz_); \
        uu[i_]=(u_); vv[i_]=(v_); } while (0)
#define EU(xx) (u0 + ((xx)-a)*du/d)
#define EL(xx) (u1 - ((xx)-a)*du/d)
#define EVV(zz) (((zz)-c)*dv/e + v1)
    EV(0,a,yy,c+q,0,1,0,EU(a),EVV(c+q)); EV(1,a,yy,f1-q,0,1,0,EU(a),EVV(f1-q));
    EV(2,a+q,yy,f1,0,1,0,EU(a+q),EVV(f1)); EV(3,f2-q,yy,f1,0,1,0,EU(f2-q),EVV(f1));
    EV(4,f2,yy,f1-q,0,1,0,EU(f2),EVV(f1-q)); EV(5,f2,yy,c+q,0,1,0,EU(f2),EVV(c+q));
    EV(6,f2-q,yy,c,0,1,0,EU(f2-q),EVV(c)); EV(7,a+q,yy,c,0,1,0,EU(a+q),EVV(c));
    EV(8,a,f8,f1,0,-1,0,EL(a),EVV(f1)); EV(9,a,f8,f1-q,0,-1,0,EL(a),EVV(f1-q));
    EV(10,a+q,f8,f1,0,-1,0,EL(a+q),EVV(f1)); EV(11,f2-q,f8,f1,0,-1,0,EL(f2-q),EVV(f1));
    EV(12,f2,f8,f1-q,0,-1,0,EL(f2),EVV(f1-q)); EV(13,f2,f8,c+q,0,-1,0,EL(f2),EVV(c+q));
    EV(14,f2-q,f8,c,0,-1,0,EL(f2-q),EVV(c)); EV(15,a+q,f8,c,0,-1,0,EL(a+q),EVV(c));
    /* side vertices 16..31, copied from the decompile's signed normals and
     * its constant p[6]/p[8] UV strip. */
    EV(16,a,y,f1,-1,0,0,u0,v0); EV(17,a,y,f1-q,-1,0,0,u0,v1);
    EV(18,a,y,f1,-1,0,0,u0,v0); EV(19,a,y,c+q,-1,0,0,u0,v1);
    EV(20,a+q,y,f1,0,0,1,u0,v0); EV(21,f2-q,y,f1,0,0,1,u1,v0);
    EV(22,f2-q,y,f1,0,0,1,u0,v1); EV(23,f2,y,f1-q,0,0,1,u1,v1);
    EV(24,f2,y,f1-q,1,0,0,u0,v0); EV(25,f2,y,c+q,1,0,0,u0,v1);
    EV(26,f2-q,y,c,0,0,-1,u0,v0); EV(27,a+q,y,c,0,0,-1,u1,v0);
    EV(28,f2-q,y,f1,0,0,1,u0,v0); EV(29,f2,y,f1,0,0,1,u1,v0);
    EV(30,f2,y,c,1,0,0,u0,v1); EV(31,a+q,y,c,0,0,-1,u1,v1);
    for (i=0;i<32;i++) VertPut(b+i,x[i],(i<8?yy:(i<16?-yy:yy)),z[i],nx[i],ny[i],nz[i],uu[i],vv[i]);
    /* records translated from the decompile's byte offsets (44-byte stride). */
    { static const int r[14][4]={{7,0,1,2},{7,2,3,6},{6,3,4,5},{10,9,8,15},
      {14,11,10,15},{13,12,11,14},{17,16,12,13},{18,17,13,14},{19,18,14,15},
      {20,19,15,16},{21,20,16,17},{22,21,17,18},{23,22,18,19},{16,23,31,24}};
      for(i=0;i<14;i++) RecPut(g_rCount++,0x2c*(u32)(b+r[i][0]),0x2c*(u32)(b+r[i][1]),0x2c*(u32)(b+r[i][2]),0x2c*(u32)(b+r[i][3])); }
    g_vCount += 32;
#undef EVV
#undef EL
#undef EU
#undef EV
}

/* src: FUN_004042d0 — beveled horizontal slab.  Emits 32 raw vertices
 * (8 top +yHalf, 8 bottom -yHalf, and two 8-vertex side rings at +yHalf
 * and -yHalf) and 14 quad records, expressed exactly as the original. */
Mesh *Mesh_SlabEx(float x0, float yHalf, float z0, float w, float h,
                  float bevel, float u0, float u1, float v0, float v1)
{
    float zf = z0 + bevel;
    float zh = z0 + h;
    float zhb = zh - bevel;
    float xb = x0 + bevel;
    float xwb = x0 + w - bevel;
    float xr = x0 + w;
    float xs[8] = { x0, x0, xb, xwb, xr, xr, xwb, xb };
    float zs[8] = { zf, zhb, zh, zh, zhb, zf, z0, z0 };
    float nx[8] = { -1, -1, 0, 0, 1, 1, 0, 0 };
    float nz[8] = { 0, 0, 1, 1, 0, 0, -1, -1 };
    static const int r[14][4] = {
        { 7, 0, 1, 2 }, { 7, 2, 3, 6 }, { 6, 3, 4, 5 },
        { 10, 9, 8, 15 }, { 14, 11, 10, 15 }, { 13, 12, 11, 14 },
        { 17, 16, 24, 25 }, { 18, 17, 25, 26 }, { 19, 18, 26, 27 },
        { 20, 19, 27, 28 }, { 21, 20, 28, 29 }, { 22, 21, 29, 30 },
        { 23, 22, 30, 31 }, { 16, 23, 31, 24 }
    };
    int i, b;

    Mesh_Reset();
    b = g_vCount;
    for (i = 0; i < 8; i++) {
        float u = u0 + (xs[i] - x0) * (u1 - u0) / w;
        float v = v1 + (zs[i] - z0) * (v0 - v1) / h;
        VertPut(b + i, xs[i], yHalf, zs[i], 0, 1, 0, u, v);
    }
    for (i = 0; i < 8; i++) {
        float u = u1 - (xs[i] - x0) * (u1 - u0) / w;
        float v = v1 + (zs[i] - z0) * (v0 - v1) / h;
        VertPut(b + 8 + i, xs[i], -yHalf, zs[i], 0, -1, 0, u, v);
    }
    for (i = 0; i < 8; i++) {
        VertPut(b + 16 + i, xs[i], yHalf, zs[i],
                nx[i], 0, nz[i], u0, v0);
        VertPut(b + 24 + i, xs[i], -yHalf, zs[i],
                nx[i], 0, nz[i], u0, v0);
    }
    for (i = 0; i < 14; i++)
        RecPut(g_rCount++,
               0x2c * (u32)(b + r[i][0]), 0x2c * (u32)(b + r[i][1]),
               0x2c * (u32)(b + r[i][2]), 0x2c * (u32)(b + r[i][3]));
    g_vCount += 32;
    return Mesh_Finalize(1);
}

/* src: FUN_00420120 index 3 ("Game Over" plaque). */
Mesh *Mesh_Plaque(void)
{
    return Mesh_SlabEx(-0.015f, 0.001f, -0.003f, 0.03f, 0.006f, 0.001f,
                       0.513671875f, 0.986328125f,
                       0.439453125f, 0.521484375f);
}

/* src: FUN_00420120 index 2 (pause plaque, "paus" UV region) */
Mesh *Mesh_PausePlaque(void)
{
    return Mesh_SlabEx(-0.008f, 0.001f, -0.003f, 0.016f, 0.006f, 0.001f,
                       0.251953125f, 0.498046875f,
                       0.439453125f, 0.529296875f);
}

/* src: FUN_00420120 index 1 (level-intro rotating slab). */
Mesh *Mesh_IntroSlab(void)
{
    return Mesh_SlabEx(-0.007f, 0.0f, -0.003f, 0.014f, 0.006f, 0.0001f,
                       0.501953125f, 0.748046875f,
                       0.126953125f, 0.216796875f);
}

/* src: FUN_00403e50's flat 8-vert plate as used by FUN_00420120 for the
 * COMPLETE/GAME level-end banners (params y=0, bevel=.001).  Three quads
 * {7,0,1,2}, {7,2,3,6}, {6,3,4,5}; light bake happens once at creation. */
Mesh *Mesh_FlatSlabBevel(float x0, float z0, float w, float h,
                         float bevel, float u0, float u1, float v0, float v1)
{
    const float yy = 0.0f, r = bevel;
    float xs[8], zs[8];
    int b, i;
    Mesh *m;

    Mesh_Reset();
    b = g_vCount;
    xs[0] = x0;       zs[0] = z0 + r;
    xs[1] = x0;       zs[1] = z0 + h - r;
    xs[2] = x0 + r;   zs[2] = z0 + h;
    xs[3] = x0 + w - r; zs[3] = z0 + h;
    xs[4] = x0 + w;   zs[4] = z0 + h - r;
    xs[5] = x0 + w;   zs[5] = z0 + r;
    xs[6] = x0 + w - r; zs[6] = z0;
    xs[7] = x0 + r;   zs[7] = z0;
    for (i = 0; i < 8; i++) {
        float u = ((xs[i] - x0) * (u1 - u0)) / w + u0;
        float v = ((zs[i] - z0) * (v0 - v1)) / h + v1;
        VertPut(b + i, xs[i], yy, zs[i], 0.0f, 1.0f, 0.0f, u, v);
    }
    g_vCount += 8;
    RecPut(g_rCount++, 0x2c * (u32)(b + 7), 0x2c * (u32)(b + 0),
                       0x2c * (u32)(b + 1), 0x2c * (u32)(b + 2));
    RecPut(g_rCount++, 0x2c * (u32)(b + 7), 0x2c * (u32)(b + 2),
                       0x2c * (u32)(b + 3), 0x2c * (u32)(b + 6));
    RecPut(g_rCount++, 0x2c * (u32)(b + 6), 0x2c * (u32)(b + 3),
                       0x2c * (u32)(b + 4), 0x2c * (u32)(b + 5));
    m = Mesh_Finalize(1);
    Mesh_TransformLight(m);
    return m;
}

/* COMPLETE/GAME banner plates: original bevel .001. */
Mesh *Mesh_FlatSlab(float x0, float z0, float w, float h,
                    float u0, float u1, float v0, float v1)
{
    return Mesh_FlatSlabBevel(x0, z0, w, h, 0.001f, u0, u1, v0, v1);
}

/* ----------------------------------------------------------------- lathe
 * src: FUN_00402a00 — profile revolve.  Profile table T[5*npts]:
 * {x, y, nx, ny, cum}; endpoints hold (fcos/fsin ang0/ang1), interior
 * normals come from the side-slope sums (forward term first for fVar4,
 * backward term first for fVar1); rings r = 0..nseg inclusive; u scales
 * by ring index, v by cumulative arc length over the total.
 */
void Mesh_Lathe(const float *pts, int npts, float ang0, float ang1, int nseg,
                float u0, float u1, float v0, float v1, float scale)
{
    float cum; float fuVar10; float fVar1; float fVar2;
    float fVar4; float c; float s; float th;
    float T[64];
    int b; int i; int j; int k; int l; int r;
    float *p;

    cum = 0.0f;
    T[0] = scale * pts[0];
    T[1] = scale * pts[1];
    T[2] = cosf(ang0);
    T[3] = sinf(ang0);
    T[4] = 0.0f;
    if (2 < npts) {           /* src guard: interior sweep skipped below 3 */
        for (i = 1; i < npts - 1; i++) {
            T[5*i]     = scale * pts[2*i];
            T[5*i + 1] = scale * pts[2*i + 1];
            cum += sqrtf((T[5*i + 1] - T[5*i - 4]) * (T[5*i + 1] - T[5*i - 4]) +
                         (T[5*i]     - T[5*i - 5]) * (T[5*i]     - T[5*i - 5]));
            T[5*i + 4] = cum;
        }
    }
    l = npts - 1;
    T[5*l]     = scale * pts[2*l];
    T[5*l + 1] = scale * pts[2*l + 1];
    T[5*l + 2] = cosf(ang1);
    T[5*l + 3] = sinf(ang1);
    cum += sqrtf((T[5*l + 1] - T[5*l - 4]) * (T[5*l + 1] - T[5*l - 4]) +
                 (T[5*l]     - T[5*l - 5]) * (T[5*l]     - T[5*l - 5]));
    T[5*l + 4] = cum;
    fuVar10 = cum;                       /* src: total length for v interp */

    for (j = 0; j < npts - 2; j++) {     /* src guard: 1 < npts - 1 */
        fVar4 = (T[5*(j + 2) + 1] - T[5*(j + 1) + 1]) / (T[5*(j + 2) + 4] - T[5*(j + 1) + 4]) +
                (T[5*(j + 1) + 1] - T[5*j + 1])       / (T[5*(j + 1) + 4] - T[5*j + 4]);
        fVar1 = (T[5*(j + 1)]     - T[5*j])           / (T[5*(j + 1) + 4] - T[5*j + 4]) +
                (T[5*(j + 2)]         - T[5*(j + 1)]) / (T[5*(j + 2) + 4] - T[5*(j + 1) + 4]);
        fVar2 = sqrtf(fVar4 * fVar4 + fVar1 * fVar1);
        T[5*(j + 1) + 2] = -fVar4 / fVar2;
        T[5*(j + 1) + 3] =  fVar1 / fVar2;
    }

    b = g_vCount;
    if ((u32)nseg != 0xffffffffU) {      /* src: rings skipped for 0xffffffff */
        for (r = 0; ; r++) {
            th = 6.2831855f * (float)r / (float)nseg;
            c = cosf(th);
            s = sinf(th);
            for (k = 0; k < npts; k++) {
                p = &g_vScratch[(b + r * npts + k) * 8];
                p[0] = c * T[5*k];     p[1] = T[5*k + 1];  p[2] = s * T[5*k];
                p[3] = c * T[5*k + 2]; p[4] = T[5*k + 3];  p[5] = s * T[5*k + 2];
                p[6] = ((u1 - u0) * (float)r) / (float)nseg + u0;
                p[7] = ((v1 - v0) * T[5*k + 4]) / fuVar10 + v0;
            }
            g_vCount += npts;
            if (r + 1 == nseg + 1) break;   /* src do-while(r < nseg+1) */
        }
    }
    if (nseg != 0) {                     /* src: records skipped for nseg == 0 */
        for (r = 0; r < nseg; r++) {
            for (j = 0; j < npts - 1; j++) {
                RecPut(g_rCount, 0x2c * (u32)(b + r * npts + j),
                                0x2c * (u32)(b + (r + 1) * npts + j),
                                0x2c * (u32)(b + (r + 1) * npts + j + 1),
                                0x2c * (u32)(b + r * npts + j + 1));
                g_rCount++;
            }
        }
    }
}

/* --------------------------------------------------------- extruded polygon
 * src: FUN_00402510 — the 12-point heart.  A profile outline is given in
 * (x,y), scaled, then swept from zFront to zBack.  The side wall gets the
 * averaged edge normals; the two caps are fans anchored at their first
 * vertex.  The record order is the decompile's (front {0,1,2,3},
 * {0,3,4,5}, ...; back {3,2,1,0}, {5,4,3,2}, ...).
 */
void Mesh_Extrude(const float *pts, int npts,
                  float ang0, float ang1, float zFront, float zBack,
                  float u, float v, float scale)
{
    float T[64];
    float cum;
    float fVar4, fVar5, fVar2;
    int b, i, j;
    int F, B;

    if (npts < 3 || npts > 12) return;

    cum = 0.0f;
    T[0] = scale * pts[0];
    T[1] = scale * pts[1];
    T[2] = cosf(ang0);
    T[3] = sinf(ang0);
    T[4] = 0.0f;
    for (i = 1; i < npts - 1; i++) {
        T[5*i]     = scale * pts[2*i];
        T[5*i + 1] = scale * pts[2*i + 1];
        cum += sqrtf((T[5*i + 1] - T[5*i - 4]) * (T[5*i + 1] - T[5*i - 4]) +
                     (T[5*i]     - T[5*i - 5]) * (T[5*i]     - T[5*i - 5]));
        T[5*i + 4] = cum;
    }
    T[5*(npts-1)]     = scale * pts[2*(npts-1)];
    T[5*(npts-1) + 1] = scale * pts[2*(npts-1) + 1];
    T[5*(npts-1) + 2] = cosf(ang1);
    T[5*(npts-1) + 3] = sinf(ang1);
    cum += sqrtf((T[5*(npts-1) + 1] - T[5*(npts-2) + 1]) *
                 (T[5*(npts-1) + 1] - T[5*(npts-2) + 1]) +
                 (T[5*(npts-1)]     - T[5*(npts-2)]) *
                 (T[5*(npts-1)]     - T[5*(npts-2)]));
    T[5*(npts-1) + 4] = cum;

    for (j = 0; j < npts - 2; j++) {
        fVar5 = (T[5*(j+2) + 1] - T[5*(j+1) + 1]) /
                (T[5*(j+2) + 4] - T[5*(j+1) + 4]) +
                (T[5*(j+1) + 1] - T[5*j + 1]) /
                (T[5*(j+1) + 4] - T[5*j + 4]);
        fVar4 = (T[5*(j+1)] - T[5*j]) /
                (T[5*(j+1) + 4] - T[5*j + 4]) +
                (T[5*(j+2)] - T[5*(j+1)]) /
                (T[5*(j+2) + 4] - T[5*(j+1) + 4]);
        fVar2 = sqrtf(fVar5 * fVar5 + fVar4 * fVar4);
        T[5*(j+1) + 2] = -fVar5 / fVar2;
        T[5*(j+1) + 3] =  fVar4 / fVar2;
    }

    b = g_vCount;
    for (i = 0; i < npts; i++) {
        float x = T[5*i], y = T[5*i + 1];
        float nx = T[5*i + 2], ny = T[5*i + 3];
        VertPut(b + 2*i,     x, y, zFront * scale, nx, ny, 0.0f, u, v);
        VertPut(b + 2*i + 1, x, y, zBack  * scale, nx, ny, 0.0f, u, v);
    }
    F = b + 2 * npts;
    B = F + npts;
    for (i = 0; i < npts; i++) {
        VertPut(F + i, T[5*i], T[5*i + 1], zFront * scale,
                0.0f, 0.0f, -1.0f, u, v);
        VertPut(B + i, T[5*i], T[5*i + 1], zBack * scale,
                0.0f, 0.0f, 1.0f, u, v);
    }
    g_vCount += 4 * npts;

    for (i = 0; i < npts - 1; i++) {
        RecPut(g_rCount++, 0x2c * (u32)(b + 2*i),
                            0x2c * (u32)(b + 2*i + 1),
                            0x2c * (u32)(b + 2*i + 3),
                            0x2c * (u32)(b + 2*i + 2));
    }
    for (i = 0; i < (npts >> 1) - 1; i++) {
        RecPut(g_rCount++, 0x2c * (u32)F,
                            0x2c * (u32)(F + 2*i + 1),
                            0x2c * (u32)(F + 2*i + 2),
                            0x2c * (u32)(F + 2*i + 3));
        /* Close the back face too; the decompile's back records only
         * cover the rim, which left a see-through hole when the heart
         * spun edge-on. */
        RecPut(g_rCount++, 0x2c * (u32)B,
                            0x2c * (u32)(B + 2*i + 3),
                            0x2c * (u32)(B + 2*i + 2),
                            0x2c * (u32)(B + 2*i + 1));
    }
}

/* ------------------------------------------------------------- coin faces
 * src: FUN_00403250 / FUN_004033b0.  Both build one n-sided ring face.
 * FUN_00403250 walks clockwise, faces +Y and mirrors U; FUN_004033b0 walks
 * counter-clockwise, faces -Y and mirrors U the other way.  The five
 * records per 12-gon are fans anchored at vertex zero.
 */
void Mesh_Disc(int n, float cx, float cy, float cz, float radius,
               float uCenter, float vCenter, float uvRadius, int back)
{
    int b, i;
    float step = 6.2831855f / (float)n;
    float ny = back ? -1.0f : 1.0f;

    if (n < 4) return;
    b = g_vCount;
    for (i = 0; i < n; i++) {
        float ang = (back ? 1.0f : -1.0f) * step * (float)i;
        float c = cosf(ang);
        float s = sinf(ang);
        float u = back ? (uCenter + c * uvRadius)
                       : (uCenter - c * uvRadius);
        float v = s * uvRadius + vCenter;
        VertPut(b + i, cx + c * radius, cy, cz + s * radius,
                0.0f, ny, 0.0f, u, v);
    }
    g_vCount += n;
    for (i = 0; i < (n >> 1) - 1; i++) {
        RecPut(g_rCount++, 0x2c * (u32)b,
                            0x2c * (u32)(b + 2*i + 1),
                            0x2c * (u32)(b + 2*i + 2),
                            0x2c * (u32)(b + 2*i + 3));
    }
}

/* ------------------------------------------------------------------ quad
 * src: FUN_00403cb0 — one horizontal quad with normal +Y (the 3D Milka
 * wrapper face, menu mesh 6).  The runtime cull keeps only one winding, so
 * both quad windings are emitted like Mesh_Plaque.
 */
void Mesh_QuadXZ(float x, float y, float z, float dx, float dz,
                 float uL, float uR, float vFar, float vNear)
{
    int b = g_vCount;
    VertPut(b + 0, x,      y, z,      0.0f, 1.0f, 0.0f, uL, vNear);
    VertPut(b + 1, x,      y, z + dz, 0.0f, 1.0f, 0.0f, uL, vFar);
    VertPut(b + 2, x + dx, y, z + dz, 0.0f, 1.0f, 0.0f, uR, vFar);
    VertPut(b + 3, x + dx, y, z,      0.0f, 1.0f, 0.0f, uR, vNear);
    g_vCount += 4;
    RecPut(g_rCount++, 0x2c * (u32)b, 0x2c * (u32)(b + 1),
                        0x2c * (u32)(b + 2), 0x2c * (u32)(b + 3));
    RecPut(g_rCount++, 0x2c * (u32)b, 0x2c * (u32)(b + 3),
                        0x2c * (u32)(b + 2), 0x2c * (u32)(b + 1));
}

/* -------------------------------------------------------- hemisphere shell
 * src: FUN_004020d0 — the player body is not a full sphere.  This builds the
 * top hemisphere with the equator at y=0 and the pole at +y.  UVs follow the
 * original: U runs u0..u1 around each latitude ring, V is v1 at the equator
 * and falls linearly with latitude to v0 at the pole.  FUN_0041e730 appends
 * this upright at y=.0075 and then flipped (pi about X) at y=.00505; the two
 * open equators face each other across the gap that holds the red belt.
 * Topology is a regular ring mesh (the original's quadrant-reduced rings are
 * geometrically equivalent at this size), with the final strip collapsed to
 * triangles at the pole. */
void Mesh_HemiSphere(int nseg, float radius,
                     float u0, float u1, float v0, float v1)
{
    int rows;          /* src: local_44 = nseg >> 2 */
    int r, k;
    int b;
    const float halfPi = 1.5707964f;

    if (nseg < 4) return;
    rows = nseg >> 2;   /* 4 for 16 segments, 3 for 12 */
    b = g_vCount;

    for (r = 0; r <= rows; r++) {
        float lat = halfPi * (float)r / (float)rows;
        float clat = cosf(lat);
        float slat = sinf(lat);
        float vv = (r == 0) ? v1
                           : (halfPi - lat) * (v1 - v0) * 0.63661975f + v0;
        for (k = 0; k <= nseg; k++) {
            float az = 6.2831855f * (float)k / (float)nseg;
            float ca = cosf(az);
            float sa = sinf(az);
            float nx = clat * ca;
            float ny = slat;
            float nz = clat * sa;
            VertPut(b + r * (nseg + 1) + k,
                    nx * radius, ny * radius, nz * radius,
                    nx, ny, nz,
                    u0 + (u1 - u0) * (float)k / (float)nseg, vv);
        }
    }
    g_vCount += (rows + 1) * (nseg + 1);

    for (r = 0; r < rows; r++) {
        int base0 = b + r * (nseg + 1);
        int base1 = b + (r + 1) * (nseg + 1);
        if (r + 1 == rows) {
            /* pole strip: pole vertex is base1 + 0 (all longitudes equal) */
            for (k = 0; k < nseg; k++) {
                RecPut(g_rCount,
                       0x2c * (u32)(base0 + k),
                       0x2c * (u32)(base1 + 0),
                       0x2c * (u32)(base0 + k + 1), 3);
                g_rCount++;
            }
        } else {
            for (k = 0; k < nseg; k++) {
                RecPut(g_rCount,
                       0x2c * (u32)(base0 + k),
                       0x2c * (u32)(base1 + k),
                       0x2c * (u32)(base1 + k + 1),
                       0x2c * (u32)(base0 + k + 1));
                g_rCount++;
            }
        }
    }
}


/* src: FUN_00401750 — full sphere (north + south hemispheres) for the tiny
 * objects-page orbiting balls.  The original also emits top/bottom pole
 * triangles the same way; UVs here are degenerate constants in the caller. */
void Mesh_Sphere(int nseg, float radius,
                 float u0, float u1, float v0, float v1)
{
    int rows, total, r, k;
    int b;
    const float pi = 3.1415927f;
    const float halfPi = 1.5707964f;

    if (nseg < 4) return;
    rows = nseg >> 2;
    if (rows < 1) rows = 1;
    total = rows * 2;
    b = g_vCount;

    for (r = 0; r <= total; r++) {
        float lat = -halfPi + pi * (float)r / (float)total;
        float clat = cosf(lat);
        float slat = sinf(lat);
        float vv = v0 + (v1 - v0) * (float)r / (float)total;
        for (k = 0; k <= nseg; k++) {
            float az = 6.2831855f * (float)k / (float)nseg;
            float ca = cosf(az);
            float sa = sinf(az);
            float nx = clat * ca;
            float ny = slat;
            float nz = clat * sa;
            VertPut(b + r * (nseg + 1) + k,
                    nx * radius, ny * radius, nz * radius,
                    nx, ny, nz,
                    u0 + (u1 - u0) * (float)k / (float)nseg, vv);
        }
    }
    g_vCount += (total + 1) * (nseg + 1);

    for (r = 0; r < total; r++) {
        int base0 = b + r * (nseg + 1);
        int base1 = b + (r + 1) * (nseg + 1);
        if (r == 0) {
            /* south pole fan (pole is base0 + 0) */
            for (k = 0; k < nseg; k++) {
                RecPut(g_rCount,
                       0x2c * (u32)(base0 + 0),
                       0x2c * (u32)(base1 + k),
                       0x2c * (u32)(base1 + k + 1), 3);
                g_rCount++;
            }
        } else if (r + 1 == total) {
            /* north pole fan (pole is base1 + 0) */
            for (k = 0; k < nseg; k++) {
                RecPut(g_rCount,
                       0x2c * (u32)(base0 + k),
                       0x2c * (u32)(base1 + 0),
                       0x2c * (u32)(base0 + k + 1), 3);
                g_rCount++;
            }
        } else {
            for (k = 0; k < nseg; k++) {
                RecPut(g_rCount,
                       0x2c * (u32)(base0 + k),
                       0x2c * (u32)(base1 + k),
                       0x2c * (u32)(base1 + k + 1),
                       0x2c * (u32)(base0 + k + 1));
                g_rCount++;
            }
        }
    }
}

/* ----------------------------------------------------------------- sweep
 * src: FUN_00402d80 — partial-revolve ribbon.  Same profile/UV/normal math
 * as the lathe, but the rings span ang0..ang1 instead of a full turn and
 * the two endpoint rows take their normals from n0ang/n1ang (the player
 * bow-tie passes PI/2 for both, giving vertical normals on a flat ribbon).
 */
void Mesh_Sweep(const float *pts, int npts,
                float ang0, float ang1, int nseg,
                float n0ang, float n1ang,
                float u0, float u1, float v0, float v1, float scale)
{
    float cum; float fuVar10; float fVar1; float fVar2;
    float fVar4; float c; float s; float th;
    float T[64];
    int b; int i; int j; int k; int l; int r;
    float *p;

    cum = 0.0f;
    T[0] = scale * pts[0];
    T[1] = scale * pts[1];
    T[2] = cosf(n0ang);
    T[3] = sinf(n0ang);
    T[4] = 0.0f;
    if (2 < npts) {
        for (i = 1; i < npts - 1; i++) {
            T[5*i]     = scale * pts[2*i];
            T[5*i + 1] = scale * pts[2*i + 1];
            cum += sqrtf((T[5*i + 1] - T[5*i - 4]) * (T[5*i + 1] - T[5*i - 4]) +
                         (T[5*i]     - T[5*i - 5]) * (T[5*i]     - T[5*i - 5]));
            T[5*i + 4] = cum;
        }
    }
    l = npts - 1;
    T[5*l]     = scale * pts[2*l];
    T[5*l + 1] = scale * pts[2*l + 1];
    T[5*l + 2] = cosf(n1ang);
    T[5*l + 3] = sinf(n1ang);
    cum += sqrtf((T[5*l + 1] - T[5*l - 4]) * (T[5*l + 1] - T[5*l - 4]) +
                 (T[5*l]     - T[5*l - 5]) * (T[5*l]     - T[5*l - 5]));
    T[5*l + 4] = cum;
    fuVar10 = cum;

    for (j = 0; j < npts - 2; j++) {
        fVar4 = (T[5*(j + 2) + 1] - T[5*(j + 1) + 1]) / (T[5*(j + 2) + 4] - T[5*(j + 1) + 4]) +
                (T[5*(j + 1) + 1] - T[5*j + 1])       / (T[5*(j + 1) + 4] - T[5*j + 4]);
        fVar1 = (T[5*(j + 1)]     - T[5*j])           / (T[5*(j + 1) + 4] - T[5*j + 4]) +
                (T[5*(j + 2)]         - T[5*(j + 1)]) / (T[5*(j + 2) + 4] - T[5*(j + 1) + 4]);
        fVar2 = sqrtf(fVar4 * fVar4 + fVar1 * fVar1);
        T[5*(j + 1) + 2] = -fVar4 / fVar2;
        T[5*(j + 1) + 3] =  fVar1 / fVar2;
    }

    b = g_vCount;
    if ((u32)nseg != 0xffffffffU) {
        for (r = 0; ; r++) {
            th = ang0 + (ang1 - ang0) * (float)r / (float)nseg;
            c = cosf(th);
            s = sinf(th);
            for (k = 0; k < npts; k++) {
                p = &g_vScratch[(b + r * npts + k) * 8];
                p[0] = c * T[5*k];     p[1] = T[5*k + 1];  p[2] = s * T[5*k];
                p[3] = c * T[5*k + 2]; p[4] = T[5*k + 3];  p[5] = s * T[5*k + 2];
                p[6] = ((u1 - u0) * (float)r) / (float)nseg + u0;
                p[7] = ((v1 - v0) * T[5*k + 4]) / fuVar10 + v0;
            }
            g_vCount += npts;
            if (r + 1 == nseg + 1) break;
        }
    }
    if (nseg != 0) {
        for (r = 0; r < nseg; r++) {
            for (j = 0; j < npts - 1; j++) {
                RecPut(g_rCount, 0x2c * (u32)(b + r * npts + j),
                                0x2c * (u32)(b + (r + 1) * npts + j),
                                0x2c * (u32)(b + (r + 1) * npts + j + 1),
                                0x2c * (u32)(b + r * npts + j + 1));
                g_rCount++;
            }
        }
    }
}


/* -------------------------------------------------------------- finalize
 * src: FUN_00401010 — arg-ignored (both branches identical);
 * allocations match 0x14 per record + 0x40 header room + 0x58 per vert.
 */
Mesh *Mesh_Finalize(int arg)
{
    u32 vcount = (u32)g_vCount;
    u32 rcount = (u32)g_rCount;
    u8  *block;
    u32 *copy1;
    u32 *copy2;
    float *out;
    u32  *w;
    u32  *w0;                                  /* records start (src: mesh[4]) */
    u32  *r;
    u32   i;
    u32   bytes;
    (void)arg;

    bytes = rcount * 0x14 + 0x40 + vcount * 0x58;
    block = (u8*)malloc(bytes);
    copy1 = (u32*)(block + 8 * 4);                        /* src: +8  dwords */
    copy2 = (u32*)(block + (vcount + 1) * 8 * 4);         /* src: +8*(vc+1)  */
    out   = (float*)(block + (vcount * 0x10 + 8) * 4);    /* src: +16*vc+8   */
    w = w0 = (u32*)(block + (vcount * 0x16 + 9) * 4);     /* src: +22*vc+9   */

    ((u32*)block)[0] = (u32)g_vCount;                     /* count dword     */
    memcpy(copy1, g_vScratch, vcount * 8 * 4);            /* vert copy 1     */
    memcpy(copy2, g_vScratch, vcount * 8 * 4);            /* vert copy 2     */

    ((u32*)out)[0] = (u32)vcount;                         /* src: out[0]     */
    for (i = 0; i < vcount; i++) {
        float *sv = &g_vScratch[i * 8];
        out[1 + i * 6 + 0] = sv[0];
        out[1 + i * 6 + 1] = sv[1];
        out[1 + i * 6 + 2] = sv[2];
        out[1 + i * 6 + 3] = sv[6];    /* u */
        out[1 + i * 6 + 4] = sv[7];    /* v */
        out[1 + i * 6 + 5] = sv[5];    /* W placeholder until transform pass */
    }

    for (i = 0; i < rcount; i++) {                        /* src record walk */
        r = &g_rScratch[i * 4];
        if (r[3] == 3) {          /* tri-shape record: {3, r0, r1, r2}      */
            *w++ = 3; *w++ = r[0]; *w++ = r[1]; *w++ = r[2];
        } else {                  /* quad: {4, r0..r3}                      */
            *w++ = 4; *w++ = r[0]; *w++ = r[1]; *w++ = r[2]; *w++ = r[3];
        }
    }
    *w++ = 0;                                             /* terminator  */

    ((u32*)block)[1] = (u32)((u8*)copy1 - block); /* src: mesh[1] (offset) */
    ((u32*)block)[2] = (u32)((u8*)copy2 - block); /* src: mesh[2] (offset) */
    ((u32*)block)[3] = (u32)((u8*)out - block);   /* src: mesh[3] (+0xc)   */
    ((u32*)block)[4] = (u32)((u8*)w0 - block);    /* src: mesh[4] (START)  */
    return (Mesh*)block;
}

/* ---------------------------------------------------- one-time light bake
 * src: FUN_00401570 — copy2 -> out; W = dot(n, -L) clamped at 0 then
 * + ambient; writes x,y first, W midway, z/u/v/W+amb after.
 */
void Mesh_TransformLight(Mesh *m)
{
    float Lx; float Ly; float Lz; float amb;
    float fVar6; float fVar7; float fVar8; float fVar10;
    float *src; float *dst;
    u32   i; u32   vcount = m->hdr[0];

    R3D_LightGet(&Lx, &Ly, &Lz, &amb);
    fVar6 = -Lx; fVar7 = -Ly; fVar8 = -Lz;   /* src: negated light components */
    src = (float*)((u8*)m + m->hdr[2]);
    dst = (float*)((u8*)m + m->hdr[3]);

    ((u32*)dst)[0] = vcount;                 /* src: out[0] = int dword */
    for (i = 0; i < vcount; i++) {
        float *v = &src[i * 8];
        float *d = &dst[1 + i * 6];
        fVar10 = v[3] * fVar6 + v[4] * fVar7 + v[5] * fVar8;
        if (signbit(fVar10)) fVar10 = 0.0f;
        d[0] = v[0];   /* x        */
        d[1] = v[1];   /* y        */
        d[2] = v[2];   /* z        */
        d[3] = v[6];   /* u        */
        d[4] = v[7];   /* v        */
        d[5] = fVar10 + amb;
    }
}

/* ------------------------------------------------- per-frame matrix apply
 * src: FUN_00401610 — copy1 -> out; positions/normals through the matrix
 * with the decompile's exact group order; W = dot(n', -L) clamped + amb.
 */
void Mesh_Transform(Mesh *m, const Mat10 mt)
{
    float amb; float Lx; float Ly; float Lz;
    float fVar1; float fVar2; float fVar6;
    float *src; float *dst;
    u32  i; u32  vcount = m->hdr[0];

    R3D_LightGet(&Lx, &Ly, &Lz, &amb);
    src = (float*)((u8*)m + m->hdr[1]);   /* src: pfVar20 = param_1[1] */
    dst = (float*)((u8*)m + m->hdr[3]);

    ((u32*)dst)[0] = vcount;
    for (i = 0; i < vcount; i++) {
        float *v = &src[i * 8];
        float *d = &dst[1 + i * 6];
        /* exact decompile eval order (z-term first in each row group) */
        fVar1 = (v[2] * mt[6] + v[0] * mt[0] + v[1] * mt[3]) * mt[9]; /* x' */
        fVar2 = (v[2] * mt[8] + v[1] * mt[5] + v[0] * mt[2]) * mt[9]; /* z' */
        fVar6 = (v[1] * mt[4] + v[0] * mt[1] + v[2] * mt[7]) * mt[9]; /* y' */
        d[0] = fVar1;
        d[1] = fVar6;
        d[2] = fVar2;
        d[3] = v[6];   /* u raw-copy */
        d[4] = v[7];   /* v raw-copy */
        /* W with same rotation (Z,X,Y row-pair term order) */
        {
            float tz = (v[5] * mt[8] + v[4] * mt[5] + v[3] * mt[2]);
            float tx = (v[5] * mt[6] + v[3] * mt[0] + v[4] * mt[3]);
            float ty = (v[4] * mt[4] + v[3] * mt[1] + v[5] * mt[7]);
            float w;
            w = tz * (-Lz) + tx * (-Lx) + ty * (-Ly);
            if (signbit(w)) w = 0.0f;
            d[5] = w + amb;
        }
    }
}

/* -------------------------------------------------- compound append + spin
 * Mesh_Append: src FUN_00401490 (copy1 -> copy2 through the 10-float
 * matrix) followed by FUN_00403110 (append copy2 + translated positions,
 * records rebased by the current vertex count * 0x2c).  Mesh_SpinY: src
 * FUN_00401160 (copy1 -> copy2, positions AND normals about Y), used by
 * the homing orb before its per-frame FUN_00401570 light pass.
 */
void Mesh_Append(Mesh *m, const Mat10 mt, float tx, float ty, float tz)
{
    u32 vc = m->hdr[0];
    u32 base = (u32)g_vCount;
    float *src = (float*)((u8*)m + m->hdr[1]);   /* copy1 */
    float *dst = (float*)((u8*)m + m->hdr[2]);   /* copy2 */
    u32 *r;
    u32  i;
    u32  off = base * 0x2c;

    for (i = 0; i < vc; i++) {
        float *v = &src[i * 8];
        float *d = &dst[i * 8];
        d[0] = (v[2] * mt[6] + v[0] * mt[0] + v[1] * mt[3]) * mt[9];
        d[1] = (v[1] * mt[4] + v[0] * mt[1] + v[2] * mt[7]) * mt[9];
        d[2] = (v[2] * mt[8] + v[1] * mt[5] + v[0] * mt[2]) * mt[9];
        d[3] = v[5] * mt[6] + v[3] * mt[0] + v[4] * mt[3];
        d[4] = v[4] * mt[4] + v[3] * mt[1] + v[5] * mt[7];
        d[5] = v[5] * mt[8] + v[4] * mt[5] + v[3] * mt[2];
        d[6] = v[6];
        d[7] = v[7];
    }
    memcpy(&g_vScratch[base * 8], dst, vc * 8 * 4);
    for (i = 0; i < vc; i++) {
        float *p = &g_vScratch[(base + i) * 8];
        p[0] += tx; p[1] += ty; p[2] += tz;
    }
    g_vCount += (int)vc;

    r = (u32*)((u8*)m + m->hdr[4]);
    for (;;) {
        u32 shape = *r;
        if (shape == 0) break;
        if (shape == 4) {
            RecPut(g_rCount, r[1] + off, r[2] + off, r[3] + off, r[4] + off);
            r += 5;
        } else {
            RecPut(g_rCount, r[1] + off, r[2] + off, r[3] + off, 3);
            r += 4;
        }
        g_rCount++;
    }
}

/* src: FUN_00403110 — append current copy2 verbatim with translation. */
void Mesh_AppendCopy2(Mesh *m, float tx, float ty, float tz)
{
    u32 vc = m->hdr[0];
    u32 base = (u32)g_vCount;
    float *src = (float*)((u8*)m + m->hdr[2]);   /* copy2 */
    u32 *r;
    u32  i;
    u32  off = base * 0x2c;

    memcpy(&g_vScratch[base * 8], src, vc * 8 * 4);
    for (i = 0; i < vc; i++) {
        float *p = &g_vScratch[(base + i) * 8];
        p[0] += tx; p[1] += ty; p[2] += tz;
    }
    g_vCount += (int)vc;

    r = (u32*)((u8*)m + m->hdr[4]);
    for (;;) {
        u32 shape = *r;
        if (shape == 0) break;
        if (shape == 4) {
            RecPut(g_rCount, r[1] + off, r[2] + off, r[3] + off, r[4] + off);
            r += 5;
        } else {
            RecPut(g_rCount, r[1] + off, r[2] + off, r[3] + off, 3);
            r += 4;
        }
        g_rCount++;
    }
}

/* src: FUN_004011d0 — copy1 -> copy2, positions AND normals about X
 * (y/z rotate, x unchanged). */
void Mesh_SpinX(Mesh *m, float angle)
{
    float c = cosf(angle);
    float s = sinf(angle);
    float *src = (float*)((u8*)m + m->hdr[1]);   /* copy1 */
    float *dst = (float*)((u8*)m + m->hdr[2]);   /* copy2 */
    u32   i; u32 vc = m->hdr[0];

    for (i = 0; i < vc; i++) {
        float *v = &src[i * 8];
        float *d = &dst[i * 8];
        d[1] = v[1] * c - v[2] * s;
        d[2] = v[2] * c + v[1] * s;
        d[0] = v[0];
        d[4] = v[4] * c - v[5] * s;
        d[5] = v[5] * c + v[4] * s;
        d[3] = v[3];
        d[6] = v[6];
        d[7] = v[7];
    }
}

void Mesh_SpinY(Mesh *m, float angle)
{
    float c = cosf(angle);
    float s = sinf(angle);
    float *src = (float*)((u8*)m + m->hdr[1]);   /* copy1 */
    float *dst = (float*)((u8*)m + m->hdr[2]);   /* copy2 */
    u32   i; u32 vc = m->hdr[0];

    for (i = 0; i < vc; i++) {
        float *v = &src[i * 8];
        float *d = &dst[i * 8];
        d[0] = v[0] * c - v[2] * s;
        d[2] = v[2] * c + v[0] * s;
        d[1] = v[1];
        d[3] = v[3] * c - v[5] * s;
        d[5] = v[5] * c + v[3] * s;
        d[4] = v[4];
        d[6] = v[6];
        d[7] = v[7];
    }
}

/* src: FUN_00401240 — copy1 -> copy2, positions AND normals about Z
 * (x/y rotate, z unchanged). Used by the terminal Game Over plaque. */
void Mesh_SpinZ(Mesh *m, float angle)
{
    float c = cosf(angle);
    float s = sinf(angle);
    float *src = (float*)((u8*)m + m->hdr[1]);   /* copy1 */
    float *dst = (float*)((u8*)m + m->hdr[2]);   /* copy2 */
    u32   i; u32 vc = m->hdr[0];

    for (i = 0; i < vc; i++) {
        float *v = &src[i * 8];
        float *d = &dst[i * 8];
        d[0] = v[0] * c - v[1] * s;
        d[1] = v[1] * c + v[0] * s;
        d[2] = v[2];
        d[3] = v[3] * c - v[4] * s;
        d[4] = v[4] * c + v[3] * s;
        d[5] = v[5];
        d[6] = v[6];
        d[7] = v[7];
    }
}

/* ------------------------------------------------------------- matrix trio
 * src: FUN_004012b0 identity 3x3 + m9 = 1.0;
 *      FUN_004012f0 pair-column rotation via the sin/cos table (idx&0x7ff);
 *      FUN_00401480 m9 = x.
 */
void Mat_Identity(Mat10 m)   /* src: FUN_004012b0 */
{
    m[0] = 1.0f; m[1] = 0; m[2] = 0;
    m[3] = 0;    m[4] = 1.0f; m[5] = 0;
    m[6] = 0;    m[7] = 0;    m[8] = 1.0f;
    m[9] = 1.0f;
}

void Mat_RotatePairs(Mat10 m, int idx)   /* src: FUN_004012f0 */
{
    float s; float c; float d; float f;
    R3D_TblSinCos(idx & 0x7ff, &s, &c);  /* src: table DAT_00538254 {sin@+0, cos@+4} */
    /* pair columns rotated: (m1,m2), (m4,m5), (m7,m8); m1' = m1*c - m2*s */
    d = m[1] * c - m[2] * s; f = m[1] * s + m[2] * c;
    m[1] = d; m[2] = f;
    d = m[4] * c - m[5] * s; f = m[4] * s + m[5] * c;
    m[4] = d; m[5] = f;
    d = m[7] * c - m[8] * s; f = m[7] * s + m[8] * c;
    m[7] = d; m[8] = f;
}

void Mat_RotateX(Mat10 m, int idx)   /* src: FUN_004011d0 (y/z pairs) */
{
    float s; float c; float d; float f;
    R3D_TblSinCos(idx & 0x7ff, &s, &c);
    d = m[3] * c - m[6] * s; f = m[3] * s + m[6] * c;
    m[3] = d; m[6] = f;
    d = m[4] * c - m[7] * s; f = m[4] * s + m[7] * c;
    m[4] = d; m[7] = f;
    d = m[5] * c - m[8] * s; f = m[5] * s + m[8] * c;
    m[5] = d; m[8] = f;
}

void Mat_RotateY(Mat10 m, int idx)   /* src: FUN_00401380 (x/z pairs) */
{
    float s; float c; float d; float f;
    R3D_TblSinCos(idx & 0x7ff, &s, &c);
    d = m[0] * c - m[2] * s; f = m[0] * s + m[2] * c;
    m[0] = d; m[2] = f;
    d = m[3] * c - m[5] * s; f = m[3] * s + m[5] * c;
    m[3] = d; m[5] = f;
    d = m[6] * c - m[8] * s; f = m[6] * s + m[8] * c;
    m[6] = d; m[8] = f;
}

void Mat_RotateZ(Mat10 m, int idx)   /* src: FUN_00401400 (x/y pairs) */
{
    float s; float c; float d; float f;
    R3D_TblSinCos(idx & 0x7ff, &s, &c);
    d = m[0] * c - m[1] * s; f = m[0] * s + m[1] * c;
    m[0] = d; m[1] = f;
    d = m[3] * c - m[4] * s; f = m[3] * s + m[4] * c;
    m[3] = d; m[4] = f;
    d = m[6] * c - m[7] * s; f = m[6] * s + m[7] * c;
    m[6] = d; m[7] = f;
}

void Mat_Scale9(Mat10 m, float v)   /* src: FUN_00401480 */
{
    m[9] = v;
}

/* runtime accessors ------------------------------------------------- */
u32    Mesh_VCount(Mesh *m)    { return m->hdr[0]; }
float *Mesh_OutVerts(Mesh *m)  { return (float*)((u8*)m + m->hdr[3]); }  /* src: *(mesh+0xc) */
u32   *Mesh_Records(Mesh *m)   { return (u32*)((u8*)m + m->hdr[4]); }
