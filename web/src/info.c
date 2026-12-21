/* info.c — the "Informacije" screens (src: FUN_0040fe00 wrapper + the rules
 * page FUN_0040f4c0 + the objects page GameScreen 0x0040f780).
 *
 * Wrapper choreography (src FUN_0040fe00, 100 B):
 *   Music_Fade(0.001f); Music_SetTrack(7, 0.001f);
 *   R3D_Light(1.1774756f, -0.7853981f, 0.7f, 0.3f);
 *   R3D_Camera(0,0,0,0,0,0);
 *   RulesPage(); ObjectsPage();
 *   Music_Fade(0.002f); Music_SetTrack(0, 0.0015f);
 *
 * Both pages share the slide/fade motif of the other screens: int slide
 * grows by dt*3 to the 0x7c0 cap, SysKeyHandler() clears the key rings at the
 * cap, any key plays SfxPlay(0x16) and runs speed = -4 back out; the text grid
 * is flushed through the 32-level ramp as slide >> 6 and the 3D gains are
 * (float)(slide >> 3).
 *
 * Text (verbatim strings, CP1250 bytes; note the renderer's 0x00RRGGBB order,
 * notes_04.md 10.2): title 0xff00 = green, body 0xffff = cyan, objects hint
 * 0xff0000 = red.
 *
 * Backdrop: FUN_0040dea0 full-screen textured quad, texture slot 0 (rules) /
 * slot 1 (objects), UV (ux,vy)..(ux+3,vy+3) = 3x3 repeats, scrolled by
 * dt*0.0003 (UX +scroll, VY -scroll, wrapping at 1.0) and modulated by
 * RGB=(slide>>4) (max 124).  Text grid is flushed through the overlay
 * renderer (slide>>6).
 *
 * The objects page then enumerates the 3D exhibits (src lines 11036-11092):
 * rot += (dt*3)>>1, arms, spinning mine, the six powerup icons, then the
 * tilted-camera orbiting wing/ship/spheres; camera is reset afterwards.
 */
#include <windows.h>
#include <math.h>
#include "info.h"
#include "menu.h"
#include "text.h"
#include "input.h"
#include "sound.h"
#include "render3d.h"
#include "window.h"
#include "wheel_mesh.h"

/* ---- verbatim strings (program.exe, CP1250; hex escapes split where the
 * next char is also a hex digit) ---------------------------------------- */
static const char S_RULES_TITLE[] = "PRAVILA IGRE:";

static const char *const S_RULES[14] = {
    "    Upravlja\x9a" " leta\xe8" "kim ure\xf0" "ajem, koji   ",
    "  se kre\xe6" "e iznad polja za igru.  Tvoj   ",
    "  cilj je  da popuni\x9a" " ve\xe6" "i deo polja.   ",
    "  Da  uspe\x9a" "  u tome,  neophodno je da   ",
    "  leti\x9a" " iznad praznog prostora,  i da   ",
    "  odse\xe8" "e\x9a" " prostor  u kome nema  lopti   ",
    "  ( ali  lopte  ne  smeju  da preseku   ",
    "  tvoju putanju ). Izbegavaj kontakte   ",
    "  sa minama, koje se kre\xe6" "u popunjenim   ",
    "  prostorom.       Vreme  igranja  je   ",
    "  ograni\xe8" "eno za svaki nivo. Sakupljaj   ",
    "  bonuse  da dobije\x9a" "  \x9e" "ivot,  pove\xe6" "a\x9a" "   ",
    "  rezultat,  vreme  za  igru  ili  da   ",
    "  uspori\x9a" " sve lopte i mine.             ",
};

static const char S_OBJ_TITLE[] = "OBJEKTI U IGRI:";

static const char *const S_OBJECTS[6] = {
    "      Va\x9a" "a letelica:                    ",
    "      Meka lopta                        ",
    "      Tvrda lopta         Mina          ",
    "      Iznena\xf0" "enje         Ubrzavanje    ",
    "      Bonus \x9e" "ivot         Bonus rezultat",
    "      Bonus vreme         Usporavanje   ",
};

static const char S_OBJ_HINT[] = "Pritisni bilo koji taster";

/* src: FUN_0040f4c0 — rules page. Returns when the slide-out completes. */
static void RulesPage(void) {
    int slide = 0;                 /* local_2c */
    int speed = 3;                 /* local_24 */
    int armed = 0;                 /* local_28 */
    float scroll = 0.0f;           /* local_14 */
    int i;
    DWORD prevTick;

    Text_Clear(0);                                   /* src: FUN_0040b9e0(0) */
    Text_Write(S_RULES_TITLE, 0xd, 0xff00, 0xd, 0);  /* title (0xd,0) green */
    for (i = 0; i < 14; i++)
        Text_Write(S_RULES[i], 0x28, 0xffff, 0, 1 + i);   /* body (0,1..0xe) */

    prevTick = GetTickCount();
    for (;;) {
        DWORD now = GetTickCount();
        int dt = (int)(now - prevTick);
        prevTick = now;
        if (dt > 100) dt = 100;                      /* src: FUN_0040e670 cap */
        Music_Stepper((float)dt);

        slide += dt * speed;
        if (slide < 0x7c1) {
            if (slide < 0) return;                   /* slide-out complete */
        } else {
            if (!armed) { SysKeyHandler(); armed = 1; }
            if (KeyEventGet() != 0) {                /* any key dismisses */
                SfxPlay(0x16);
                speed = -4;
            }
            slide = 0x7c0;
        }

        {
            float g = (float)(slide >> 3);
            R3D_Gains(g, g, g);                      /* src: FUN_0040bc90 */
        }

        if (!Win_Frame()) return;                    /* src: FUN_00405c60 */
        Win_Clear(0x0000);
        /* src: FUN_0040dea0 — rules page backdrop, slot 0, 3x3 repeats */
        scroll += (float)dt * 0.0003f;
        if (scroll > 1.0f) scroll -= 1.0f;
        Win_DrawTiledBackdrop(0, scroll, -scroll, 3.0f, 3.0f, slide >> 4);
        Text_FlushOverlay(slide >> 6);               /* src: FUN_0040ba90 */
        Win_EndScene();                              /* src: FUN_00405cf0 */
    }
}

/* src: GameScreen 0x0040f780 — objects page. */
static void ObjectsPage(void) {
    int slide = 0;                 /* local_30 */
    int speed = 3;                 /* local_28 */
    int armed = 0;                 /* local_2c */
    u32 pulseAcc = 0;              /* local_20 — sin-table phase, & 0x7ff */
    u32 rot = 0;                   /* uVar8 — exhibit rotation accumulator */
    float scroll = 0.0f;           /* local_64 */
    float orbitPhase = 0.0f;       /* local_60 */
    int i;
    DWORD prevTick;

    Text_Clear(0);                                   /* src: FUN_0040b9e0(0) */
    Text_Write(S_OBJ_TITLE, 0xf, 0xff00, 0xd, 0);    /* title (0xd,0) green */
    for (i = 0; i < 6; i++)
        Text_Write(S_OBJECTS[i], 0x28, 0xffff, 0, 2 + i * 2);  /* y 2,4,..,12 */
    Text_Write(S_OBJ_HINT, 0x19, 0xff0000, 7, 0xe);  /* red hint row 14 */

    prevTick = GetTickCount();
    for (;;) {
        DWORD now = GetTickCount();
        int dt = (int)(now - prevTick);
        prevTick = now;
        if (dt > 100) dt = 100;                      /* src: FUN_0040e670 cap */
        Music_Stepper((float)dt);

        slide += dt * speed;
        if (slide < 0x7c1) {
            if (slide < 0) return;                   /* slide-out complete */
        } else {
            if (!armed) { SysKeyHandler(); armed = 1; }
            if (KeyEventGet() != 0) {                /* any key dismisses */
                SfxPlay(0x16);
                speed = -4;
            }
            slide = 0x7c0;
        }

        /* src 0x40f8c8: phase = (phase + dt*2) & 0x7ff;
         * v = ftol((sin[phase] + 1.0) * 31.0 + 128.0); FillRow(v << 16, 0xe) */
        pulseAcc = (pulseAcc + (u32)dt * 2) & 0x7ff;
        {
            float s, c;
            int v;
            R3D_TblSinCos((int)pulseAcc, &s, &c);    /* table VA 0x538254 */
            v = (int)((s + 1.0f) * 31.0f + 128.0f);  /* [128, 190] */
            Text_FillRow((u32)v << 16, 0xe);
        }

        {
            float g = (float)(slide >> 3);
            R3D_Gains(g, g, g);                      /* src: FUN_0040bc90 */
        }

        if (!Win_Frame()) return;                    /* src: FUN_00405c60 */
        Win_Clear(0x0000);
        /* src: FUN_0040dea0 — objects page backdrop, slot 1, 3x3 repeats */
        scroll += (float)dt * 0.0003f;
        if (scroll > 1.0f) scroll -= 1.0f;
        Win_DrawTiledBackdrop(1, scroll, -scroll, 3.0f, 3.0f, slide >> 4);
        Text_FlushOverlay(slide >> 6);               /* src: FUN_0040ba90 */

        rot += (u32)((dt * 3) >> 1);
        R3D_ClearZ();
        R3D_SetTexture(3);
        {
            Mat10 mt;
            float f1, f2, f3, f4;
            float spinPhase;

            Mat_Identity(mt);
            Mat_RotateZ(mt, (int)rot);
            Mesh_Transform(ArmMesh[2], mt);
            R3D_Draw(ArmOut[2], -0.1f, 0.013f, 0.12f);
            Mesh_Transform(ArmMesh[0], mt);
            R3D_Draw(ArmOut[0], -0.1f, 0.037f, 0.12f);

            Mat_Identity(mt);
            Mat_RotateZ(mt, (int)rot);
            Mat_RotatePairs(mt, (int)(rot >> 1));
            Mesh_Transform(MenuMineMesh, mt);
            R3D_Draw(MenuMineOut, 0.019f, 0.012f, 0.1f);

            Mat_Identity(mt);
            Mat_RotateZ(mt, (int)rot);
            Mat_RotatePairs(mt, 400);
            Mesh_Transform(MenuPwMesh[0], mt);
            R3D_Draw(MenuPwOut[0], 0.019f, -0.03f, 0.1f);
            Mesh_Transform(MenuPwMesh[5], mt);
            R3D_Draw(MenuPwOut[5], -0.081f, -0.0099f, 0.1f);
            Mesh_Transform(MenuPwMesh[3], mt);
            R3D_Draw(MenuPwOut[3], 0.019f, -0.05f, 0.1f);

            Mat_Identity(mt);
            Mat_RotateZ(mt, 200 - (int)rot);
            Mat_RotatePairs(mt, 400);
            Mesh_Transform(MenuPwMesh[1], mt);
            R3D_Draw(MenuPwOut[1], -0.081f, -0.05f, 0.1f);
            Mesh_Transform(MenuPwMesh[4], mt);
            R3D_Draw(MenuPwOut[4], 0.019f, -0.0099f, 0.1f);

            Mat_Identity(mt);
            Mat_RotateY(mt, -(int)rot);
            Mesh_Transform(MenuPwMesh[2], mt);
            R3D_Draw(MenuPwOut[2], -0.081f, -0.03f, 0.1f);

            /* tilted-camera orbiter cluster */
            R3D_Camera(0.0f, 0.0f, 0.0f, 0, -260, 0);
            orbitPhase += (float)dt * 0.005f;
            f1 = cosf(orbitPhase) * 0.004f;
            f2 = sinf(orbitPhase) * 0.004f;
            f3 = cosf(orbitPhase * -0.2f) * 0.03f;
            f4 = sinf(orbitPhase * -0.2f) * 0.02f;
            spinPhase = orbitPhase * -5.0f;
            Mesh_SpinY(SceneSpinMesh, spinPhase);
            Mesh_TransformLight(SceneSpinMesh);
            R3D_Draw(SceneSpinOut, f3 + 0.045f, -0.2f, f4 + 0.1f);
            R3D_Draw(SceneShipOut, f3 + 0.045f, -0.2f, f4 + 0.1f);
            R3D_Draw(SceneBallOut, f3 + f1 + 0.045f, -0.044f, f4 + f2 + 0.1f);
            R3D_Draw(SceneBallOut, f3 + f2 + 0.045f, -0.044f,
                     (0.1f - f1) + f4);
            R3D_Draw(SceneBallOut, (0.045f - f2) + f3, -0.044f,
                     f4 + f1 + 0.1f);
            R3D_Draw(SceneBallOut, (0.045f - f1) + f3, -0.044f,
                     (0.1f - f2) + f4);
            R3D_Camera(0.0f, 0.0f, 0.0f, 0, 0, 0);
        }
        R3D_Flush();
        Win_EndScene();                              /* src: FUN_00405cf0 */
    }
}

void InfoScreen(void) {
    Music_Fade(0.001f);                              /* src: FUN_0040af20 */
    Music_SetTrack(7, 0.001f);                       /* src: FUN_0040af00(7) */
    R3D_Light(1.1774756f, -0.7853981f, 0.7f, 0.3f);  /* src: FUN_0040de50 */
    R3D_Camera(0.0f, 0.0f, 0.0f, 0, 0, 0);           /* src: FUN_0040bd20 */
    RulesPage();                                     /* src: FUN_0040f4c0 */
    ObjectsPage();                                   /* src: GameScreen */
    Music_Fade(0.002f);                              /* src: FUN_0040af20(0x3b03126f) */
    Music_SetTrack(0, 0.0015f);                      /* src: FUN_0040af00(0, 0x3ac49ba6) */
}
