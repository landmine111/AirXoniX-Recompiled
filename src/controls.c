/* controls.c — the Kontrol key-rebinding screen (src: FUN_0040fe70 @
 * 0x40fe70, size 1452; decompile in analysis/decompiled/selected/).
 *
 * Verbatim port of the state machine:
 *   entry: clear key state, build the display/binding arrays from the four
 *   cfg dwords (printable '0'-'9'/'A'-'Z' shown as-is, special keys looked up
 *   in the 60-entry name table at 0x43d988), fade the music out, clear the
 *   cel-grid text, write the static labels;
 *   per frame: rewrite the 4 action labels + the first 7 chars of each bound
 *   name, update dt (cap 100), slide += dt*speed, pulse highlight on row
 *   bound+7 (grey 0x10101*v, v = ftol((cos+1)*90+75)) and pulse hint rows
 *   0xc/0xd (0x820082 + v2*0x100, v2 = ftol((sin+1)*90+70)), read ONE key
 *   event while armed (ESC cancels, ENTER with all 4 bound commits to
 *   gameinf.bin, printable/special keys bind slot `bound`), then gains =
 *   slide>>3, BeginScene, SetTexture(4), Text_Flush(slide>>6), present.
 *   Exit: slide < 0 (speed -4 after ESC/ENTER), commit only if ENTER.
 *
 * Port notes:
 *   - src: if (DAT_004466a8) FUN_00408750() enumerates WinMM joysticks; the
 *     port has no joystick device layer yet, so the 0x100..0x11B table
 *     entries can never be bound (g_keys stays zero there) — kept for 1:1.
 *   - src: DAT_0044b4d4 = 0 is the text-entry-mode flag (highscore typing
 *     uses it); the port keeps that state local to the typing path.
 *   - src: FUN_004056f0(0) sets D3DRS_ZFUNC = ALWAYS for the text pass; the
 *     port's 2D text raster has no depth state (no-op, noted).
 *   - Win_Frame() == 0 is the port's quit convention (the original keeps
 *     spinning; every ported scene returns instead).
 *   - FramePump_BeginScene clears the backbuffer in the original, so the
 *     port clears the framebuffer explicitly (same as highscore.c).
 */
#include <windows.h>
#include <math.h>
#include <string.h>
#include "controls.h"
#include "text.h"
#include "input.h"
#include "sound.h"
#include "window.h"
#include "render3d.h"
#include "gameinf.h"

/* working display rows (src: DAT_005401c8, 4 rows of stride 10 bytes) and
 * working bindings (src: DAT_00540284). Globals in the original, so values
 * survive re-entry; only slots rebuilt at entry are overwritten. */
static char s_disp[4][10];
static u32  s_bind[4];

/* src: DAT_0043d988 .. 0x43dc58 — 60 x {u32 vk; char name[8]}.
 * Every name is 7 visible chars + NUL; the screen only ever shows the first
 * 7 (the per-frame Text_Write uses len 7). */
static const struct { u32 vk; char name[8]; } s_keyNames[60] = {
    { 0x070, "F1     " }, { 0x071, "F2     " }, { 0x072, "F3     " },
    { 0x073, "F4     " }, { 0x074, "F5     " }, { 0x075, "F6     " },
    { 0x076, "F7     " }, { 0x077, "F8     " }, { 0x078, "F9     " },
    { 0x009, "TAB    " }, { 0x010, "SHIFT  " },
    { 0x021, "PgUp   " }, { 0x022, "PgDown " }, { 0x023, "End    " },
    { 0x024, "Home   " },
    { 0x060, "Num0   " }, { 0x061, "Num1   " }, { 0x062, "Num2   " },
    { 0x063, "Num3   " }, { 0x064, "Num4   " }, { 0x065, "Num5   " },
    { 0x066, "Num6   " }, { 0x067, "Num7   " }, { 0x068, "Num8   " },
    { 0x069, "Num9   " },
    { 0x06A, "*      " }, { 0x06B, "PLUS   " }, { 0x06D, "MINUS  " },
    { 0x06E, "ZAREZ  " }, { 0x06F, "/      " },
    { 0x02D, "INS    " }, { 0x02E, "DEL    " },
    { 0x100, "J1-Righ" }, { 0x101, "J1-Left" }, { 0x102, "J1-Down" },
    { 0x103, "J1-Up  " },
    { 0x104, "J1-but1" }, { 0x105, "J1-but2" }, { 0x106, "J1-but3" },
    { 0x107, "J1-but4" }, { 0x108, "J1-but5" }, { 0x109, "J1-but6" },
    { 0x10A, "J1-but7" }, { 0x10B, "J1-but8" }, { 0x10C, "J1-but9" },
    { 0x10D, "J1-but0" },
    { 0x10E, "J2-but1" }, { 0x10F, "J2-but2" }, { 0x110, "J2-but3" },
    { 0x111, "J2-but4" }, { 0x112, "J2-but5" }, { 0x113, "J2-but6" },
    { 0x114, "J2-but7" }, { 0x115, "J2-but8" }, { 0x116, "J2-but9" },
    { 0x117, "J2-but0" },
    { 0x118, "J1-Righ" }, { 0x119, "J1-Left" }, { 0x11A, "J1-Down" },
    { 0x11B, "J1-Up  " },
};

/* src: the entry and rebind tests 0x2f < k < 0x3a || 0x40 < k < 0x5b */
static int Printable(u32 k)
{
    return (k > 0x2f && k < 0x3a) || (k > 0x40 && k < 0x5b);
}

/* static strings, .rdata 0x43e0f8..0x43e260 (CP1250 bytes verbatim) */
static const char S_TITLE1[]  = "      Posebno pode\x9a" "avanje kontrola      ";
static const char S_DASHES[]  = "      ----------------------------      ";
static const char S_HEADER[]  = "  AKCIJA:        TASTER:                ";
static const char S_BASIC[]   = "<osnovno>      ";
static const char S_UP[]      = "Strelica na gore ";
static const char S_DOWN[]    = "Strelica na dole ";
static const char S_LEFT[]    = "Strelica na levo ";
static const char S_RIGHT[]   = "Strelica na desno";
static const char S_SPECIAL[] = "<posebno>";
static const char S_PRESS[]   = " Pritisni poseban taster za ovu akciju  ";
static const char S_BLANK[]   = "                                        ";
static const char S_ESC[]     = "Pritisni taster <Escape> za otkazivanje ";
static const char S_ACT_UP[]  = "Napred ";
static const char S_ACT_DN[]  = "Nazad  ";
static const char S_ACT_LF[]  = "Levo   ";
static const char S_ACT_RT[]  = "Desno  ";
static const char S_ENTER[]   = "Pritisni taster <Enter> za potvr\xf0" "ivanje ";

void ControlsScreen(void)
{
    u32 cfg[4];
    u32 bound = 0;
    int slide = 0;
    int speed = 3;
    int armed = 0;
    int commit = 0;                 /* only read after ESC/ENTER wrote it */
    float phase = 0.0f;
    DWORD prevTick;
    int i;
    u32 u;

    /* src: if (DAT_004466a8) FUN_00408750() — WinMM joystick enumeration;
     * no joystick layer in the port yet (see header note). */
    /* src: DAT_0044b4d4 = 0 — text-entry-mode flag, port keeps it local. */
    SysKeyHandler();

    cfg[0] = g_cfgUp;
    cfg[1] = g_cfgDown;
    cfg[2] = g_cfgLeft;
    cfg[3] = g_cfgRight;

    /* src: build the display + working bindings from the four cfg dwords.
     * Both the printable and the special-table test run, in that order. */
    for (i = 0; i < 4; i++) {
        u32 ks = cfg[i];
        memset(s_disp[i], ' ', 8);
        if (Printable(ks)) {
            s_bind[i] = ks;
            s_disp[i][0] = (char)ks;
        }
        for (u = 0; u < 60; u++) {
            if (ks == s_keyNames[u].vk) {
                memcpy(s_disp[i], s_keyNames[u].name, 8);
                s_bind[i] = ks;
                break;
            }
        }
    }

    Music_Fade(0.001f);                              /* src: FUN_0040af20 */
    Text_Clear(0);                                   /* src: FUN_0040b9e0(0) */
    Text_Write(S_TITLE1,  0x28, 0xffff,   0, 0);
    Text_Write(S_DASHES,  0x28, 0xffff,   0, 1);
    Text_Write(S_HEADER,  0x28, 0xafafaf, 0, 3);
    Text_Write(S_BASIC,   0x0f, 0x8f8f8f, 0x18, 5);
    Text_Write(S_UP,      0x11, 0x8f8f8f, 0x15, 7);
    Text_Write(S_DOWN,    0x11, 0x8f8f8f, 0x15, 8);
    Text_Write(S_LEFT,    0x11, 0x8f8f8f, 0x15, 9);
    Text_Write(S_RIGHT,   0x11, 0x8f8f8f, 0x15, 10);
    Text_Write(S_SPECIAL, 9,    0x8f8f8f, 8, 5);
    Text_Write(S_PRESS,   0x28, 0x80af80, 0, 0xc);
    Text_Write(S_BLANK,   0x28, 0x80af80, 0, 0xd);
    Text_Write(S_ESC,     0x28, 0xff0000, 0, 0xe);

    prevTick = GetTickCount();

    for (;;) {
        Text_Write(S_ACT_UP,    7, 0xcfcf40, 2, 7);
        Text_Write(S_ACT_DN,    7, 0xcfcf40, 2, 8);
        Text_Write(S_ACT_LF,    7, 0xcfcf40, 2, 9);
        Text_Write(S_ACT_RT,    7, 0xcfcf40, 2, 10);
        Text_Write(s_disp[0],   7, 0x9f9fff, 0xb, 7);
        Text_Write(s_disp[1],   7, 0x9f9fff, 0xb, 8);
        Text_Write(s_disp[2],   7, 0x9f9fff, 0xb, 9);
        Text_Write(s_disp[3],   7, 0x9f9fff, 0xb, 10);

        {
            DWORD now = GetTickCount();
            int dt = (int)(now - prevTick);
            prevTick = now;
            if (dt > 100) dt = 100;                  /* src: FUN_0040e670 */
            Music_Stepper((float)dt);

            slide += dt * speed;
            if (slide < 0x7c1) {
                if (slide < 0) {
                    if (commit) {
                        g_cfgUp    = s_bind[0];
                        g_cfgDown  = s_bind[1];
                        g_cfgLeft  = s_bind[2];
                        g_cfgRight = s_bind[3];
                        GameInf_Save();              /* src: FUN_00420ec0 */
                    }
                    Music_SetTrack(0, 0.001f);       /* src: FUN_0040af00 */
                    SysKeyHandler();
                    return;
                }
            } else {
                if (!armed) {
                    SysKeyHandler();
                    armed = 1;
                }
                slide = 0x7c0;
            }

            phase += (float)dt * 0.01f;
            if (phase > 6.2831855f) phase -= 6.2831855f;

            /* src: fcos = (cos+1)*90+75 in x87 (double 1.0 constant), then
             * __ftol (nearest); colour = v*0x10101 */
            {
                double c = cos((double)phase) + 1.0;
                int v = (int)rint(c * 90.0f + 75.0f);
                for (i = 0; i < 0x15; i++)
                    Text_Retint((u32)v * 0x10101u, i, (int)bound + 7);
            }
            /* src: fsin = (sin+1)*90+70, colour = 0x820082 + v2*0x100 */
            {
                double s = sin((double)phase) + 1.0;
                u32 v2 = (u32)rint(s * 90.0f + 70.0f);
                u32 col = v2 * 0x100u + 0x820082u;
                Text_FillRow(col, 0xc);
                Text_FillRow(col, 0xd);
            }

            if (armed) {
                u32 k = KeyEventGet();
                if (k != 0) {
                    if (k == 0x1b) {                 /* ESC — cancel */
                        SfxPlay(0x16);
                        armed = 0;
                        speed = -4;
                        commit = 0;
                    }
                    if (bound == 4) {
                        if (k == 0x0d) {             /* ENTER — commit */
                            SfxPlay(0x16);
                            armed = 0;
                            speed = -4;
                            commit = 1;
                        }
                    } else {
                        int skip = 0;
                        /* src: a second press of an already-bound key is
                         * ignored (goto LAB_00410344) */
                        for (u = 0; u < bound; u++) {
                            if (k == s_bind[u]) { skip = 1; break; }
                        }
                        if (!skip) {
                            int hit = 0;
                            /* printable key ('P' 0x50 excluded, src verbatim) */
                            if (Printable(k) && k != 0x50) {
                                s_bind[bound] = k;
                                s_disp[bound][0] = (char)k;
                                memset(&s_disp[bound][1], ' ', 7);
                                hit = 1;
                            }
                            /* special key: needs the held state byte too */
                            for (u = 0; u < 60; u++) {
                                if (k == s_keyNames[u].vk && (g_keys[k] & 0x80)) {
                                    s_bind[bound] = k;
                                    memcpy(s_disp[bound], s_keyNames[u].name, 8);
                                    hit = 1;
                                    break;
                                }
                            }
                            if (hit) {               /* src: LAB_00410309 */
                                bound++;
                                SfxPlay(0x15);
                                if (bound == 4) {
                                    Text_Write(S_ENTER, 0x28, 0x80af80, 0, 0xc);
                                    Text_Write(S_BLANK, 0x28, 0x80af80, 0, 0xd);
                                }
                            }
                        }
                    }
                }
            }

            {
                float g = (float)(slide >> 3);
                R3D_Gains(g, g, g);                  /* src: FUN_0040bc90 */
            }
        }

        if (!Win_Frame()) return;                    /* port quit convention */
        Win_Clear(0);                  /* src: BeginScene clears the backbuffer */
        R3D_SetTexture(4);             /* src: FUN_004056c0(4) — font slot */
        /* src: FUN_004056f0(0) — D3DRS_ZFUNC = ALWAYS; no depth in 2D text */
        Text_Flush(slide >> 6);        /* src: FUN_0040ba90(slide>>6) */
        Win_EndScene();                /* src: FUN_00405cf0 */
    }
}
