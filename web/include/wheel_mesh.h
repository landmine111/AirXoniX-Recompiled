/* wheel_mesh.h — shared menu/options 3D mesh tables.
 *
 * src: FUN_00420770 bakes the 14 label bands and the rail lathe;
 *      FUN_0041f510 bakes the four arm lathes. The original keeps them in
 *      pointer tables:
 *        bands   (&DAT_005803f4)[case]   / outs (&DAT_005b0434)[case]
 *        rail    DAT_00579ed8            / DAT_00579f24
 *        arms    DAT_00579ec8/cc/d0/d4   / DAT_0057e0b0/b4/b8/bc
 *
 * Wheel items use band cases {0,1,2,3,5}; options rows use cases 6..11,
 * the on/off icons are cases 12/13.
 */
#ifndef AIRX_WHEEL_MESH_H
#define AIRX_WHEEL_MESH_H
#include "game_types.h"
#include "mesh.h"

extern Mesh  *BandMesh[14];   /* src: (&DAT_005803f4)[0..13] */
extern float *BandOut[14];    /* src: (&DAT_005b0434)[0..13] */
extern Mesh  *RailMesh;       /* src: DAT_00579ed8 */
extern float *RailOut;        /* src: DAT_00579f24 */
extern Mesh  *ArmMesh[4];     /* src: DAT_00579ec8/cc/d0/d4 */
extern float *ArmOut[4];      /* src: DAT_0057e0b0/b4/b8/bc */

/* Animated menu exhibits (src: FUN_00420380 meshes + FUN_00411310 pass). */
extern Mesh  *MenuMesh[7];    /* src: DAT_005803cc[0..6] (5 unused) */
extern float *MenuOut[7];     /* src: DAT_0057e080[0..6] */
extern Mesh  *MenuBallMesh;   /* port-only menu prop (src: FUN_00411310 striped ball) */
extern float *MenuBallOut;
extern Mesh  *MenuMineMesh;   /* src: DAT_005803bc */
extern float *MenuMineOut;    /* src: DAT_00579f18 */
extern Mesh  *MenuPwMesh[6];  /* src: DAT_0057f320..34 */
extern float *MenuPwOut[6];   /* src: DAT_0057df4c..60 */

/* Objects page scenery props (src: FUN_0041e730). */
extern Mesh  *SceneShipMesh;  /* src: DAT_0057e0a4 */
extern float *SceneShipOut;   /* src: DAT_005803f0 */
extern Mesh  *SceneSpinMesh;  /* src: DAT_0057e0a0 */
extern float *SceneSpinOut;   /* src: DAT_0057f338 */
extern Mesh  *SceneBallMesh;  /* src: DAT_0057e29c */
extern float *SceneBallOut;   /* src: DAT_005b046c */

void WheelMesh_Build(void);   /* src: FUN_00420770 + FUN_0041f510 */
void MenuProps_Draw(float dtMs);  /* src: FUN_00411310 */

#endif
