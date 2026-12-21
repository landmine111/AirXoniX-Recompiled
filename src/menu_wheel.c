/* menu_wheel.c — C.4 port of FUN_00411df0 (the 5-item main menu wheel).
 *
 * Decompiled state machine, ported 1:1:
 *   slide   (local_74): accumulates dt*speed; input is live while >= 0x7c1;
 *             negative slide runs the destination screen for item (prev sel).
 *             src choreography: slide in [0, 0x7c0] jumps to the same
 *             bVar3-guarded key/rot block the armed state uses; post-confirm
 *             the block is inert (bVar3 = false), so the port's split is
 *             behaviour-identical.
 *   speed   (local_78): 2 scroll-in, -4 confirm, -7 for item 1, -2 for item 4,
 *             4/7 back out (item 1's scene keeps no binder pair and sets 7).
 *   item    (local_84): selected entry 0..4. prev (iVar8) tracks it per frame
 *             (iVar7 = item snapshot taken BEFORE the key pass).
 *   rot     (local_88): eases toward -item*0.003 at dt*5e-05; arrow keys only
 *             while rot == target (float-equality as in the decompile).
 *   destinations (src lines 12056-12077):
 *             0 -> FUN_00421ea0() + FUN_00422af0() + FUN_004219d0()
 *             1 -> Scene_MainMenu()            (no binder pair, speed 7)
 *             2 -> FUN_00421ea0() + HighScoreScreen(0,DAT_005b21d0) + FUN_004219d0()
 *             3 -> FUN_00421ea0() + FUN_0040fe00() + FUN_004219d0()
 *             4 -> return (EXIT)
 *   item-4 confirm extras (src 12104-12108): DAT_0043dc5c = 0xb9d1b717,
 *             FUN_0040af20(0x3a83126f), and SfxPlay(0x28) when DAT_005b21e4.
 *
 * Draw (src 12141-12200): zoom = slide >> 3 (FUN_0040bc90), per item
 *   FUN_0040bc90(zoom * FxAlpha[i]) / FUN_00401480(FxScale[i]) then
 *   mesh DAT_005803f4[i]/DAT_005b0434[i] offset z = -i*0.003 - 0.0015;
 *   item 4 uses mesh idx 5 (DAT_00580408/DAT_005b0448 — the "Izlaz" strip,
 *   band 5) at the same formula's z = -4*0.003-0.0015 = -0.0135.
 *   SetTexture(slot 3) is active (FUN_004056c0(3)) and the label bands
 *   (FUN_00420770 mesh UVs) sample the right half of slot 3:
 *     band 0 = "101m" Igraj igru @(128,0)   band 1 = "201m" Opcije @(128,24)
 *     band 2 = "301m" Rezultati @(128,48)   band 3 = "401m" Informacije @(128,72)
 *     band 4 = EMPTY (the pack has no m5xx — a genuine gap in the original)
 *     band 5 = "601m" Izlaz @(128,120)      milk banner "klim" @(128,144)
 *   The two arm calls FUN_0040be20(DAT_0057e0b0, x = -+0.009, 0, rot-0.0015)
 *   render the hub/arm pair; rot drives it.
 *
 * C.4c: the REAL 3D wheel pipeline is ported - the FUN_00420770 band meshes
 * + FUN_0041f510 arm lathes render through the decoded FUN_0040be20
 * transform/clip/pack chain and the own TLVERTEX rasterizer (render3d.c).
 * C.5 step 3: the real FUN_004111a0 scrolling sky pass lives in sky.c; the
 * FUN_00411310 animated exhibit pass (3D swinging title, A/R coins, ball,
 * mines, powerup ring, 3D wrapped parcel) lives in wheel_mesh.c and runs
 * between the sky and the wheel camera, exactly as in the original.
 */
#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include "menu.h"
#include "globals.h"
#include "atlas.h"
#include "mesh.h"
#include "render3d.h"
#include "text.h"
#include "highscore.h"
#include "gameinf.h"
#include "options.h"
#include "info.h"
#include "campaign.h"
#include "sky.h"
#include "wheel_mesh.h"
#include "log.h"
#include "input.h"
#include "window.h"
#include "sound.h"
#include <math.h>

static float FxAlpha[5] = { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f };  /* DAT_0043dc68 (.data: all 1.0)  */
static float FxScale[5] = { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f };  /* DAT_0043dc80 (.data: all 1.0)  */

/* src: DAT_0043dc58/5c/60 now live in sky.c (Sky_Dc58/Sky_Dc5c/Sky_Dc60,
 * FUN_004111a0's state); dc64 stays here as the wheel's one-shot counter. */
static int   Dc64 = 4;          /* FUN_00405b80 one-shot counter (visual no-op)  */

/* wheel item -> band case map (src: item 4 reads DAT_00580408 = case 5). */
static const int WHEEL_CASE[5] = { 0, 1, 2, 3, 5 };

/* slot-3 label-row map (right half), src: the band cases' v windows:
 * case 0 "101m" @(128,0), 1 "201m" @(128,24), 2 "301m" @(128,48),
 * 3 "401m" @(128,72), case 4 = empty spacer (no m5xx in the pack),
 * case 5 "601m" @(128,120) = the wheel's "Izlaz" strip. */

/* sound lives in sound.c (src: FUN_0040ab10 SfxPlay + the whole C.5 bank);
 * the wheel only calls SfxPlay(0x15/0x16/0x28) and pumps Music_Stepper. */

static int SmokeOn(void) {
    static int on = -1;
    if (on < 0) on = getenv("AIRX_BOOT_SMOKE") != NULL;
    return on;
}

/* fx wrappers (src: FUN_00421ea0 open / FUN_004219d0 close). Both binders are
 * among the 3 callers of the text setup FUN_0040ba00, so each also runs it. */
static void FxOpen(void)  { Atlas_BindList(Screen_Atlas_List()); Text_Setup(); } /* src: FUN_00421ea0 */
static void FxClose(void) { Atlas_BindList(Menu_Atlas_List());   Text_Setup(); } /* src: FUN_004219d0 */

/* sqrt of the platter approx removed with it (interim-only helper) */

/* (Text-screen backdrop now uses the authentic FUN_0040dea0 port,
 *  Win_DrawTiledBackdrop in window.c. The 3D menu backdrop is the real
 *  FUN_004111a0 pass in sky.c.) */

/* ---- mesh bake (14 bands + rail + 4 arms) lives in wheel_mesh.c ------- */


/* (HighScore screen is now the real port in highscore.c — src FUN_0040e830;
 *  Informacije is the real port in info.c — src FUN_0040fe00;
 *  Igraj igru is the campaign front-end in campaign.c — src FUN_00422af0) */

/* -------------------------------------------------------------- main wheel */
void MenuWheel_Run(void) {
    /* src: FUN_004219d0() — initial fx (menu binder + text setup) */
    FxClose();
    WheelMesh_Build();             /* src: FUN_00420770 bands+rail / FUN_0041f510 arms */
    Sky_Dc5c = 0.0004f;            /* src: DAT_0043dc5c init 0x39d1b717       */

    float dtSpeed = 2.0f;          /* local_78  */
    float slide = 0.0f;            /* local_74  */
    float zoom = 0.0f;             /* src: (float)(slide >> 3) */
    Mat10 Mat;                     /* src: the shared matrix local */
    int inputLive = 0;             /* bVar3     */
    float rotTarget = 0.0f;        /* local_80  */
    float rot = 0.0f;              /* local_88  */
    int prevItem = 0;              /* iVar8     */
    int item = 0;                  /* local_84  */
    float armSpin = 0.0f;          /* src: stack float esp+0x2c (arm spin) */
    DWORD prevTick = GetTickCount();

    for (;;) {
        /* src: FUN_0040e670() timing update; DAT_0053fa20 = dt in ms */
        DWORD now = GetTickCount();
        float dt = (float)(now - prevTick);
        prevTick = now;
        if (dt > 100.0f) dt = 100.0f;   /* guard hitches */
        armSpin += 2.0f * dt;           /* src: acc += (float)(2*(int)dtMs) */
        Music_Stepper(dt);              /* src: FUN_0040ad90 per-frame music step */

        static int s_frame = 0;
        s_frame++;

        /* QA smoke cap: AIRX_BOOT_SMOKE bounds the wheel to 480 frames so the
         * headless boot (build.bat step 3) terminates on its own; the shipped
         * choreography (env unset) is unaffected. */
        if (SmokeOn() && s_frame > 480) {
            LogRaw("smoke frame cap (AIRX_BOOT_SMOKE)");
            return;
        }

        slide += dt * dtSpeed;
        if (slide < 1985.0f) {          /* src: local_74 < 0x7c1 */
            if (slide < 0.0f) {
                /* transition completed OUT: run the destination */
                inputLive = 0;
                slide = 0.0f;
                dtSpeed = 4.0f;
                /* Sky_Dc5c is left untouched: it starts at +0.0004f and the
                 * only original write is the -0.0004f negation on Exit. */
                if (prevItem == 0)      { FxOpen(); Campaign_Start();         FxClose(); }
                else if (prevItem == 1) { Scene_Options(); dtSpeed = 7.0f; }
                else if (prevItem == 2) { FxOpen(); HighScoreScreen(0, (int)g_hsPageCfg); FxClose(); }
                else if (prevItem == 3) { FxOpen(); InfoScreen();          FxClose(); }
                else if (prevItem == 4) return;   /* src: exit */
            }
        } else {
            if (!inputLive) {
                SysKeyHandler();          /* src: SysKeyHandler() */
                inputLive = 1;
                LogRaw("MENU gate open"); /* choreography marker (harness waits for it) */
            }
            slide = 1984.0f;              /* src: local_74 = 0x7c0 */
            if (rot == rotTarget) {
                u32 vk = KeyEventGet();   /* src: FUN_004090f0 */
                if ((vk == 0x26 || (g_cfgUp != 0 && vk == g_cfgUp)) && item > 0) {
                    SfxPlay(0x15);
                    item--;
                }
                if ((vk == 0x28 || (g_cfgDown != 0 && vk == g_cfgDown)) && item < 4) {
                    SfxPlay(0x15);
                    item++;
                }
                if (vk == 0x0d || vk == 0x20 || vk == 0x27 || (g_cfgRight != 0 && vk == g_cfgRight)) {
                    dtSpeed = -4.0f;
                    if (prevItem == 1)      dtSpeed = -7.0f;
                    else if (prevItem == 4) {
                        dtSpeed = -2.0f;
                        Sky_Dc5c = -0.0004f;   /* src 12104-12108:
                                            * DAT_0043dc5c = 0xb9d1b717 */
                        /* src 12104-12108: DAT_0043dc5c = 0xb9d1b717;
                         * FUN_0040af20(0x3a83126f) = Music_Fade(0.001f) —
                         * menu-exit fade-out; SfxPlay(0x28) is gated by
                         * DAT_005b21e4 (g_optToggle). */
                        Music_Fade(0.001f);
                        if (g_optToggle) SfxPlay(0x28);
                    }
                    inputLive = 0;
                    SfxPlay(0x16);
                }
                prevItem = item;
                if ((vk == 0x1b || vk == 0x08) && prevItem != 4) {
                    SfxPlay(0x15);
                    item = 4;
                    prevItem = 4;
                    rot = -0.012f;
                }
            }
            rotTarget = (float)-item * 0.003f;   /* src: local_80 */
            if (rotTarget <= rot) {
                if (rotTarget < rot) {
                    rot -= dt * 5e-05f;
                    if (rot < rotTarget) rot = rotTarget;
                }
            } else {
                rot += dt * 5e-05f;
                if (rotTarget < rot) rot = rotTarget;
            }
        }

        /* selection alpha/scale animation (src: DAT_0043dc68/80 lerp) */
        for (int i = 0; i < 5; i++) {
            if (i == item) {
                if (FxAlpha[i] < 1.0f) {
                    FxAlpha[i] += dt * 0.002f;
                    if (FxAlpha[i] > 1.0f) FxAlpha[i] = 1.0f;
                }
                if (FxScale[i] < 1.15f) {
                    FxScale[i] += dt * 0.001f;
                    if (FxScale[i] > 1.15f) FxScale[i] = 1.15f;
                }
            } else {
                if (FxAlpha[i] > 0.6f) {
                    FxAlpha[i] -= dt * 0.002f;
                    if (FxAlpha[i] < 0.6f) FxAlpha[i] = 0.6f;
                }
                if (FxScale[i] > 1.0f) {
                    FxScale[i] -= dt * 0.001f;
                    if (FxScale[i] < 1.0f) FxScale[i] = 1.0f;
                }
            }
        }

        /* src draw chain (FUN_00411df0 12141-12200): FUN_0040bc90(zoom) ->
         * BeginScene -> FUN_004056f0(0) -> FUN_004111a0 (real sky, sky.c) ->
         * FUN_004056f0(1) -> SetTexture(3) -> FUN_00411310 (menu exhibits,
         * wheel_mesh.c) -> camera -> light -> items 0..4 -> arms.
         */
        zoom = (float)((int)slide >> 3);        /* src: (float)(slide >> 3) */
        R3D_Gains(zoom, zoom, zoom);            /* src: FUN_0040bc90 (before BeginScene) */
        if (Dc64 != 0) Dc64--;                  /* src: one-shot FUN_00405b80 */
        if (!Win_Frame()) break;                /* FramePump_BeginScene shim */
        Win_Clear(0x0000);
        R3D_ClearZ();
        Sky_Draw(dt);                           /* src: FUN_004111a0 sky pass */
        MenuProps_Draw(dt);                     /* src: FUN_00411310 ornament pass */
        R3D_SetTexture(3);                      /* src: FUN_004056c0(3) */
        /* src 12154: FUN_0040bd20(0,0.018 - _DAT_0043dc58*0.1,0xbb449ba6,0,
         * 0xfffffe00,DAT_0043dc60) - 0xbb449ba6 = -0.003f (the earlier port
         * had -0.006f); the pitch-table index is 0xfffffe00 (= -512, masked
         * to 1536 = 270 deg); using +512 inverts the whole projection
         * (mirrored item order + 180-deg plate text). */
        R3D_Camera(0.0f, 0.018f - Sky_Dc58 * 0.1f, -0.003f, 0, (int)0xfffffe00, Sky_Dc60);
        R3D_Light(-0.7853981f, -0.7853981f, 0.7f, 0.3f);                /* de50 */
        /* arms pre-transform once per frame (src: 12b0; 12f0(mat, ftol(acc));
         * 1480(mat, 0.2); FUN_00401610(DAT_00579ec8, mat)) - both draws then
         * share the baked out-vert run.  acc is the persistent 2*dtMs spin. */
        Mat_Identity(Mat);
        Mat_RotatePairs(Mat, (int)armSpin);
        Mat_Scale9(Mat, 0.2f);
        Mesh_Transform(ArmMesh[0], Mat);
        {                                       /* src: the item loop */
            int iy;
            for (iy = 0; iy < 5; iy++) {
                float f = zoom * FxAlpha[iy];
                R3D_Gains(f, f, f);             /* src: FUN_0040bc90(zoom*alpha) */
                Mat_Identity(Mat);
                Mat_Scale9(Mat, FxScale[iy]);
                if (iy == 4) {                  /* src: item 4 = band case 5 */
                    Mesh_Transform(BandMesh[WHEEL_CASE[4]], Mat);
                    R3D_Draw(BandOut[WHEEL_CASE[4]], 0.0f, 0.0f, -0.013493f);
                } else {
                    Mesh_Transform(BandMesh[WHEEL_CASE[iy]], Mat);
                    R3D_Draw(BandOut[WHEEL_CASE[iy]], 0.0f, 0.0f,
                             -(float)iy * 0.003f - 0.0015f);
                }
            }
        }
        R3D_Gains(zoom, zoom, zoom);            /* src: arms re-gain */
        /* src: FUN_0040be20(DAT_0057e0b0, -+0.009, 0, rot - 0.0015) x2 */
        R3D_Draw(ArmOut[0], -0.009f, 0.0f, rot - 0.0015f);
        R3D_Draw(ArmOut[0], +0.009f, 0.0f, rot - 0.0015f);
        R3D_Flush();
        R3D_Border();                           /* src: FUN_00405b10 */
        Win_EndScene();                         /* src: FUN_00405cf0 */
        Win_PaceFrame();
    }
}
