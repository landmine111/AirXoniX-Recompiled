/* options.c — the Opcije options screen (src: Scene_MainMenu FUN_00412440).
 *
 * Faithful port of the scene's state machine:
 *   entry binder FUN_00421bf0 (options atlas list), slide-in at speed 7,
 *   6 rows (music/sfx/third slider + on/off toggle + controls + back),
 *   rot-target = -row*0.0028 with dt*5e-05 easing, slider keys read the raw
 *   key-state bytes (held LEFT/RIGHT), ambient loop 7 with row-1 attenuation,
 *   band rows 6..11, rail lathes under the sliders, knob arm 3, pointer
 *   arm 0, hub = band out[1].
 *
 * 3D scene: sky pass FUN_004111a0 (sky.c), menu exhibit/ornament pass
 * FUN_00411310 (MenuProps_Draw in wheel_mesh.c), then the six option rows
 * and hub/pointer. The controls screen is controls.c (src: FUN_0040fe70).
 */
#include <windows.h>
#include <stdlib.h>
#include "options.h"
#include "controls.h"
#include "menu.h"
#include "sky.h"
#include "atlas.h"
#include "gameinf.h"
#include "window.h"
#include "wheel_mesh.h"
#include "mesh.h"
#include "render3d.h"
#include "text.h"
#include "input.h"
#include "sound.h"
#include "log.h"

/* binder wrappers (src: FUN_00421bf0 / FUN_00421ea0 / FUN_004219d0) */
static void OptionsBind(void) { Atlas_BindList(Options_Atlas_List()); Text_Setup(); }
static void ScreenBind(void)  { Atlas_BindList(Screen_Atlas_List());  Text_Setup(); }
static void MenuBind(void)    { Atlas_BindList(Menu_Atlas_List());    Text_Setup(); }

/* alpha/scale animation tables (src: DAT_0043dc98 / DAT_0043dcb0, .data all
 * 1.0) - globals in the original, so they persist across scene entries. */
static float s_alpha[6] = { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f };
static float s_scale[6] = { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f };

void Scene_Options(void) {
    int slide = 0;                 /* local_a8 */
    int speed = 7;                 /* local_ac */
    int armed = 0;                 /* bVar2   */
    float rotT = 0.0f;             /* local_bc */
    float rot = 0.0f;              /* local_c0 */
    int row = 0;                   /* local_b8 */
    int lastRow = 0;               /* iVar7 / local_a0 (armed-row snapshot) */
    int loop;                      /* ambient loop handle (src: FUN_0040abb0) */
    int phase;                     /* uVar9 = ftol(dt*2) */
    Mat10 mat;
    DWORD prevTick;

    OptionsBind();                                   /* src: FUN_00421bf0() */
    R3D_Camera(0.0f, 0.0f, 0.0f, 0, 0, 0);           /* src: FUN_0040bd20(0,...) */
    /* src: Scene_MainMenu sets the listener to the origin/orientation 0
     * before starting the positional ambient loop. */
    Sound_ListenerPos(0.0f, 0.0f, 0.0f);              /* FUN_0040a280(0,0,0) */
    Sound_ListenerOrient(0, 0, 0);                   /* FUN_0040a110(0,0,0) */
    loop = Sfx_StartLoop(7, 0.0f, 0.0f, 5.0f, 1.0f); /* src: FUN_0040abb0(7,0,0,5.0,1.0) */
    prevTick = GetTickCount();

    for (;;) {
        DWORD now = GetTickCount();
        int dt = (int)(now - prevTick);
        prevTick = now;
        if (dt > 100) dt = 100;
        Music_Stepper((float)dt);

        int prevRow = row;                           /* iVar6 (frame-start row) */

        /* src: FUN_0040ac30(loop,0,0, iVar7==1 ? 0.1 : 5.0) */
        Sfx_MoveChannel(loop, 0.0f, 0.0f, (lastRow == 1) ? 0.1f : 5.0f);

        slide += dt * speed;
        if (slide < 0x7c1) {
            if (slide < 0) {
                if (lastRow != 4) {
                    GameInf_Save();                  /* src: FUN_00420ec0 */
                    Sfx_StopChannel(loop);           /* src: FUN_0040ac60 */
                    MenuBind();                      /* src: FUN_004219d0 */
                    return;
                }
                slide = 0;
                speed = 6;
                ScreenBind();                        /* src: FUN_00421ea0 */
                ControlsScreen();                    /* src: FUN_0040fe70 */
                OptionsBind();                       /* src: FUN_00421bf0 */
            }
        } else {
            if (!armed) {
                SysKeyHandler();                     /* src: SysKeyHandler() */
                armed = 1;
            }
            slide = 0x7c0;
        }

        if (armed) {
            if (rot == rotT) {
                u32 k;
                lastRow = row;                       /* local_a0 = local_b8 */
                k = KeyEventGet();                   /* src: FUN_004090f0 */

                if ((k == 0x26 || (g_cfgUp != 0 && k == g_cfgUp)) && row > 0) {
                    row--;
                    SfxPlay(0x15);
                }
                if ((k == 0x28 || (g_cfgDown != 0 && k == g_cfgDown)) && row < 5) {
                    row++;
                    SfxPlay(0x15);
                }

                /* held LEFT — raw key state DAT_0044b3d9 / state[cfgLeft] */
                if ((g_keys[0x25] & 0x80) ||
                    (g_cfgLeft != 0 && (g_keys[g_cfgLeft] & 0x80))) {
                    switch (prevRow) {
                    case 0:
                        g_musicVol -= (float)dt * 0.6f;
                        if (g_musicVol < 0.0f) g_musicVol = 0.0f;
                        break;
                    case 1:
                        g_sfxVol -= (float)dt * 0.6f;
                        if (g_sfxVol < 0.0f) {
                            g_sfxVol = 0.0f;
                            Sfx_SetMasterVolume(0.0f);
                        } else {
                            Sfx_SetMasterVolume(g_sfxVol == 0.0f ? 0.0f
                                                : g_sfxVol * 0.00075f + 0.25f);
                        }
                        break;
                    case 2:
                        g_optValue -= (float)dt * 0.6f;
                        if (g_optValue < 0.0f) {
                            g_optValue = 0.0f;
                            Music_SetMasterVolume(0.0f);
                        } else {
                            Music_SetMasterVolume(g_optValue == 0.0f ? 0.0f
                                                 : g_optValue * 0.00075f + 0.25f);
                        }
                        break;
                    default:
                        break;
                    }
                }

                /* held RIGHT — raw key state DAT_0044b3db / state[cfgRight] */
                if ((g_keys[0x27] & 0x80) ||
                    (g_cfgRight != 0 && (g_keys[g_cfgRight] & 0x80))) {
                    switch (prevRow) {
                    case 0:
                        if (g_musicVol < 1000.0f) g_musicVol += (float)dt * 0.6f;
                        if (g_musicVol > 1000.0f) g_musicVol = 1000.0f;
                        break;
                    case 1:
                        if (g_sfxVol < 1000.0f) g_sfxVol += (float)dt * 0.6f;
                        if (g_sfxVol > 1000.0f) g_sfxVol = 1000.0f;
                        Sfx_SetMasterVolume(g_sfxVol * 0.00075f + 0.25f);
                        break;
                    case 2:
                        if (g_optValue < 1000.0f) g_optValue += (float)dt * 0.6f;
                        if (g_optValue > 1000.0f) g_optValue = 1000.0f;
                        Music_SetMasterVolume(g_optValue * 0.00075f + 0.25f);
                        break;
                    default:
                        break;
                    }
                }

                /* row-3 toggle via LEFT key (src: key 0x25 / cfgLeft) */
                if ((k == 0x25 || (g_cfgLeft != 0 && k == g_cfgLeft)) && prevRow == 3) {
                    g_optToggle = !g_optToggle;
                    SfxPlay(0x16);
                }

                /* confirm keys 0x0D/0x20/0x27/cfgRight */
                if (k == 0x0d || k == 0x20 || k == 0x27 ||
                    (g_cfgRight != 0 && k == g_cfgRight)) {
                    if (prevRow == 3) {
                        g_optToggle = !g_optToggle;
                        SfxPlay(0x16);
                    } else if (prevRow == 4 || prevRow == 5) {
                        speed = -6;
                        armed = 0;
                        SfxPlay(0x16);
                    }
                    /* rows 0..2: the original jumps past the sfx call */
                }

                /* ESC / backspace leaves via row 5 (src: 0x1B / 0x08) */
                if (k == 0x1b || k == 0x08) {
                    lastRow = 5;
                    row = 5;
                    speed = -6;
                    armed = 0;
                    SfxPlay(0x16);
                }
            }

            /* src: local_bc = -row*0.0028; eased at dt*5e-05 */
            rotT = -(float)row * 0.0028f;
            if (rotT <= rot) {
                if (rotT < rot) {
                    rot -= (float)dt * 5e-05f;
                    if (rot < rotT) rot = rotT;
                }
            } else {
                rot += (float)dt * 5e-05f;
                if (rotT < rot) rot = rotT;
            }
        }

        /* ---- draw (src: 12b0/12f0/1480/1610 spinner, then the frame) ---- */
        {
            phase = dt * 2;                          /* src: __ftol(dt*2) */
            Mat_Identity(mat);
            Mat_RotatePairs(mat, phase);
            Mat_Scale9(mat, 0.2f);
            Mesh_Transform(ArmMesh[0], mat);         /* src: DAT_00579ec8 */
        }
        {
            float zoomBase = (float)(slide >> 3);
            R3D_Gains(zoomBase, zoomBase, zoomBase); /* src: FUN_0040bc90 */

            if (!Win_Frame()) return; /* port quit shim */
            Win_Clear(0x0000);
            R3D_ClearZ();
            Sky_Draw((float)dt);                     /* src: FUN_004111a0 */
            R3D_SetTexture(3);                       /* src: FUN_004056c0(3) */
            MenuProps_Draw((float)dt);               /* src: FUN_00411310 ornaments */
            R3D_Camera(0.0f, 0.018f, rot * 0.22f - 0.003f, 0, (int)0xfffffe00, 0);
            R3D_Light(-0.7853981f, -0.7853981f, 0.7f, 0.3f);

            for (int b4 = 0; b4 < 6; b4++) {
                float rowZ = (float)b4 * -0.0028f - 0.004f;
                float fz;

                if (b4 == row) {
                    if (s_alpha[b4] < 1.0f) {
                        s_alpha[b4] += (float)dt * 0.002f;
                        if (s_alpha[b4] > 1.0f) s_alpha[b4] = 1.0f;
                    }
                    if (s_scale[b4] < 1.15f) {
                        s_scale[b4] += (float)dt * 0.001f;
                        if (s_scale[b4] > 1.15f) s_scale[b4] = 1.15f;
                    }
                } else {
                    if (s_alpha[b4] > 0.6f) {
                        s_alpha[b4] -= (float)dt * 0.002f;
                        if (s_alpha[b4] < 0.6f) s_alpha[b4] = 0.6f;
                    }
                    if (s_scale[b4] > 1.0f) {
                        s_scale[b4] -= (float)dt * 0.001f;
                        if (s_scale[b4] < 1.0f) s_scale[b4] = 1.0f;
                    }
                }

                fz = zoomBase * s_alpha[b4];
                R3D_Gains(fz, fz, fz);

                Mat_Identity(mat);
                Mat_Scale9(mat, s_scale[b4]);
                Mesh_Transform(BandMesh[6 + b4], mat);        /* src: (&DAT_0058040c)[b4] */
                R3D_Draw(BandOut[6 + b4], -0.006f, 0.0f, rowZ);

                if (b4 == 3) {
                    /* on/off icon: toggle==0 -> case 13, else case 12; the
                     * row matrix is reused (no reset in the original) */
                    if (g_optToggle == 0) {
                        Mesh_Transform(BandMesh[13], mat);
                        R3D_Draw(BandOut[13], 0.005f, 0.0f, -0.0124f);
                    } else {
                        Mesh_Transform(BandMesh[12], mat);
                        R3D_Draw(BandOut[12], 0.005f, 0.0f, -0.0124f);
                    }
                }

                if (b4 < 3) {
                    Mat_Identity(mat);
                    Mat_RotatePairs(mat, 0x200);
                    Mat_Scale9(mat, 0.16f);
                    Mesh_Transform(RailMesh, mat);            /* src: DAT_00579ed8 */
                    R3D_Draw(RailOut, 0.009f, 0.0f, rowZ);
                }

                Mat_Identity(mat);
                Mat_RotatePairs(mat, 0x200);
                Mat_RotatePairs(mat, phase);
                Mat_Scale9(mat, 0.15f);
                Mesh_Transform(ArmMesh[3], mat);              /* src: DAT_00579ed4 */
                if (b4 < 3) {
                    float vol = (b4 == 0) ? g_musicVol
                              : (b4 == 1) ? g_sfxVol : g_optValue;
                    float kx = (vol - 500.0f) * 1e-05f + 0.009f;
                    R3D_Draw(ArmOut[3], kx, 0.0f, rowZ);
                }
            }

            R3D_Gains(zoomBase, zoomBase, zoomBase);
            R3D_Draw(BandOut[1], 0.0f, 0.0f, 0.0f);         /* hub (src: DAT_005b0438) */
            R3D_Draw(ArmOut[0], -0.015f, 0.0f, rot - 0.004f); /* pointer */
            R3D_Flush();
            R3D_Border();                                  /* src: FUN_00405b10 */
            Win_EndScene();                                   /* src: FUN_00405cf0 */
        }
    }
}
