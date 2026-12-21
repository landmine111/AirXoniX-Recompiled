/* mesh.h — the mesh/emit pipeline of the 3D wheel (C.4c).
 *
 * src: FUN_00401000 Mesh_Reset (scratch counters zero),
 *      FUN_00403510 MESH_BandEmitter (beveled band strand, 20 verts / 5 quads),
 *      FUN_00402a00 LatheBuilder (profile revolve + interior normals),
 *      FUN_00401010 finalize (heap block: header + 2 raw copies + out + recs),
 *      FUN_00401570 transform-light (copy2 -> out),
 *      FUN_00401610 transform-matrix (copy1 -> out),
 *      FUN_004012b0 / FUN_004012f0 / FUN_00401480 matrix trio.
 */
#ifndef AIRX_MESH_H
#define AIRX_MESH_H
#include "game_types.h"

typedef struct Mesh Mesh;
typedef float Mat10[10];   /* src: the 10-float matrix m0..m9 */

/* Builder API (mirrors the decompile's call sites in FUN_00420770 /
 * FUN_0041f510).  Raw verts stack in scratch at DAT_00442698 (8 floats per
 * vert: x y z nx ny nz u v, count DAT_00440690); records at DAT_00440698
 * (4 dwords per quad/tri, count DAT_0044068c). */
void   Mesh_Reset(void);                       /* src: FUN_00401000 */
void   Mesh_Band(float x, float y, float z,     /* src: FUN_00403510 */
                 float hw, float bev, float hh,
                 float uL, float uR, float vT, float vB);
/* FUN_00403e50: the six faceted death-effect meshes built by FUN_0041ff80. */
void   Mesh_EffectBox(const float p[10]);
/* FUN_004042d0: horizontal beveled slab, 32 verts / 14 quad records.
 * Also the builders for FUN_00420120 mesh indices 3 (plaque), 2 (pause)
 * and 1 (level-intro slab). */
Mesh  *Mesh_SlabEx(float x0, float yHalf, float z0, float w, float h,
                   float bevel, float u0, float u1, float v0, float v1);
Mesh  *Mesh_Plaque(void);
Mesh  *Mesh_PausePlaque(void);
Mesh  *Mesh_IntroSlab(void);
/* Exact 8-vertex / 3-quad top plate built by FUN_00420120 through FUN_00403e50
 * for the COMPLETE and GAME banners (bevel .001, y=0, normal +Y). */
Mesh  *Mesh_FlatSlab(float x0, float z0, float w, float h,
                     float u0, float u1, float v0, float v1);
Mesh  *Mesh_FlatSlabBevel(float x0, float z0, float w, float h,
                          float bevel, float u0, float u1, float v0, float v1);
void   Mesh_Lathe(const float *pts, int npts,   /* src: FUN_00402a00 */
                  float ang0, float ang1, int nseg,
                  float u0, float u1, float v0, float v1, float scale);
/* FUN_00402510: an extruded 2D outline used by the heart powerup. */
void   Mesh_Extrude(const float *pts, int npts,
                    float ang0, float ang1, float zFront, float zBack,
                    float u, float v, float scale);
/* FUN_00403250 / FUN_004033b0: the two textured faces of the coin. */
void   Mesh_Disc(int n, float cx, float cy, float cz, float radius,
                 float uCenter, float vCenter, float uvRadius, int back);
/* FUN_00403cb0: one horizontal textured quad (the 3D Milka wrapper face,
 * menu mesh 6).  (uL,vNear) at (x,z), (uL,vFar) at (x,z+dz), etc. */
void   Mesh_QuadXZ(float x, float y, float z, float dx, float dz,
                   float uL, float uR, float vFar, float vNear);
/* FUN_004020d0: the player's hemisphere shell (equator at y=0, pole at +y,
 * V=v1 at the equator and v0 at the pole).  FUN_0041e730 appends it twice:
 * once upright and once flipped, leaving the equatorial gap where the red
 * belt sits. */
void   Mesh_HemiSphere(int nseg, float radius,
                       float u0, float u1, float v0, float v1);
/* FUN_00401750: full-sphere variant (two hemispheres), used for the tiny
 * orbiting balls on the objects page. */
void   Mesh_Sphere(int nseg, float radius,
                   float u0, float u1, float v0, float v1);
void   Mesh_Sweep(const float *pts, int npts,   /* src: FUN_00402d80 */
                  float ang0, float ang1, int nseg,
                  float n0ang, float n1ang,
                  float u0, float u1, float v0, float v1, float scale);
Mesh  *Mesh_Finalize(int arg);                  /* src: FUN_00401010 */

/* One-time transforms baked into the finalized block. */
void   Mesh_TransformLight(Mesh *m);            /* src: FUN_00401570 */
void   Mesh_Transform(Mesh *m, const Mat10 mt); /* src: FUN_00401610 */

/* Compound builders: append a transformed copy of m into the current
 * scratch (src: FUN_00401490 copy1->copy2 + FUN_00403110 append), and the
 * per-frame Y spin used by the homing orb (src: FUN_00401160). */
void   Mesh_Append(Mesh *m, const Mat10 mt,
                   float tx, float ty, float tz);  /* FUN_00401490+403110 */
/* append copy2 verbatim (translated) — src: FUN_00403110 after a spin */
void   Mesh_AppendCopy2(Mesh *m, float tx, float ty, float tz);
void   Mesh_SpinY(Mesh *m, float angle);           /* src: FUN_00401160 */
void   Mesh_SpinZ(Mesh *m, float angle);           /* src: FUN_00401240 */
void   Mesh_SpinX(Mesh *m, float angle);           /* src: FUN_004011d0 */

/* Runtime views into the finalized block (the wheel reads mesh+0xc = out). */
u32    Mesh_VCount(Mesh *m);
float *Mesh_OutVerts(Mesh *m);   /* out verts, 6 floats per vert {x,y,z,u,v,W} */
u32   *Mesh_Records(Mesh *m);    /* {count, off0.., off0.., 0} word stream     */

/* Matrix trio (the wheel uses Identity / RotatePairs(0) / Scale9). */
void   Mat_Identity(Mat10 m);                   /* src: FUN_004012b0 */
void   Mat_RotatePairs(Mat10 m, int idx);       /* src: FUN_004012f0 */
void   Mat_RotateX(Mat10 m, int idx);           /* src: FUN_004011d0 */
void   Mat_RotateY(Mat10 m, int idx);           /* src: FUN_00401380 */
void   Mat_RotateZ(Mat10 m, int idx);           /* src: FUN_00401400 */
void   Mat_Scale9(Mat10 m, float v);            /* src: FUN_00401480 */

#endif
