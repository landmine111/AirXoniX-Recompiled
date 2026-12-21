/* highscore.c — C.5 port of HighScoreScreen (src: FUN_0040e830, 3208 bytes).
 *
 * Verbatim state machine (all_functions.c 10508-10878):
 *   hscore blob: 8 pages x 0xC8 bytes (10 names x 16B + 10 scores x 4B);
 *   staging arrays DAT_00540100 names / DAT_005401a0 scores / header
 *   DAT_005401f4; page helpers FUN_0040e760 (store->stage), FUN_0040e790
 *   (stage->store), FUN_0040e7c0 (13-char centered page header from the
 *   level-name table DAT_005b0514, 12B/page).
 *
 *   insert: if stage.scores[9] < enterScore walk k=8..0 until enterScore <=
 *   scores[k], idx=k+1; shift entries idx..8 down, place score + 16 dots.
 *   typing (qualify): pulse phase += dt*5 & 0x7ff, pulse v = ftol((sin+1)*63
 *   +128); row = idx+3; key ring 2 (FUN_00409160): printable append (<=16),
 *   other controls append '~', backspace deletes, 0x0d trims trailing
 *   ' '/'.' (all-empty restarts), ESC-empty exits without saving; confirm
 *   commits via FUN_0040e790.
 *   browse: key ring 1; ESC/BS/CR or any vk>0x100 != cfg keys -> exit
 *   (speed -4); LEFT/DOWN/cfgLeft/cfgDown -> page-1 wrap; UP/RIGHT/cfg ->   *   page+1 wrap. slide pins at 0x7c0; exit saves iff touched.
 *   title sheen: tint phase += dt*4; 11 cells at (15+i,1) recolored
 *   fun 0xff0000 - v*0xff00, v = PULSE((tint + i*0x190) & 0x7ff).
 *   hint row: "UKUCAJ IME" at (0xf,0xe) red + row fill v*0x10101 while
 *   typing, else 15 spaces at (0xc,0xe) red.
 *   Text grid flush level = slide >> 6.
 *
 * 3D exhibits are implemented (highscore.c): the scrolling tinted terrain
 * backdrop and overlay text, the zoom gain ramp (slide>>3), the two
 * spinning coins (DAT_0057f320/out DAT_0057df4c), the rotating mine mesh
 * (DAT_005803bc), six orbiting mines on the wire columns (DAT_00579f18), and
 * the two arms (DAT_00579ec8/out DAT_0057e0b0 and DAT_00579ed0/out
 * DAT_0057e0b8).
 */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "highscore.h"
#include "wheel_mesh.h"
#include "settings.h"
#include "globals.h"
#include "input.h"
#include "text.h"
#include "window.h"
#include "sound.h"
#include "render3d.h"
#include "log.h"

/* staging mirrors (src: DAT_00540100 / DAT_005401a0 / DAT_005401f4) */
static u8  StgNames[HSCORE_ENTRIES][16];
static u32 StgScores[HSCORE_ENTRIES];
static char StgHdr[13];

/* page geometry in the blob: page stride 0xC8, scores at +0xA0 */
#define HS_PAGE_STRIDE 0xC8
#define HS_SCORE_OFF   0xA0

static u8 *HsPage(int page) { return (u8 *)g_hscore + (u32)page * HS_PAGE_STRIDE; }

/* src: FUN_0040e760 — store -> staging */
static void HsStage(int page) {
    u8 *p = HsPage(page);
    memcpy(StgNames, p, 160);
    memcpy(StgScores, p + HS_SCORE_OFF, 40);
}

/* src: FUN_0040e790 — staging -> store (commit on name confirm) */
static void HsCommit(int page) {
    u8 *p = HsPage(page);
    memcpy(p, StgNames, 160);
    memcpy(p + HS_SCORE_OFF, StgScores, 40);
}

/* src: FUN_0040e7c0 — 13-char centered page header from the level-name
 * table (g_levelNames[page], 12 bytes; name = chars up to the first space,
 * clamped 11). The original fills the rest with spaces. */
static void HsHeader(int page) {
    const char *name = g_levelNames[page];
    int len = 0;
    int x;
    memset(StgHdr, ' ', 13);
    while (len < 11 && name[len] != ' ') len++;
    x = (11 - len) >> 1;
    if (len > 0) memcpy(StgHdr + x, name, (size_t)len);
}

/* src: the sin-table pulse used by the typing prompt / hint row:
 * ftol((sin[idx] + 1.0) * 63.0 + 128.0) — in [128, 254]. */
static int Pulse(u32 phase) {
    float s, c;
    R3D_TblSinCos((int)(phase & 0x7ff), &s, &c);
    return (int)((s + 1.0f) * 63.0f + 128.0f);
}

/* full list redraw (src: the puVar5/puVar12 loops after Text_Clear and on
 * every page flip) */
static void HsDrawList(void) {
    int i;
    char num[16];
    for (i = 0; i < 10; i++) {
        int len = IntToStr(StgScores[i], num);
        Text_Write((const char *)StgNames[i], 16, 0xffff, 7, 3 + i);
        Text_Write("..........", 10, 0xffff, 23, 3 + i);
        Text_Write(num, len, 0xffff00, 33 - len, 3 + i);
    }
}

/* helper: header for a given page (both rows) */
static void HsDrawPageHeaders(int page) {
    HsHeader(page);
    Text_Write(StgHdr, 11, 0xffffff, 15, 2);
    Text_Write(StgHdr, 11, 0xffffff, 15, 13);
}

int IntToStr(u32 v, char *out) {
    int n = sprintf(out, "%u", (unsigned)v);
    return n;
}

void HighScoreScreen(u32 enterScore, int page) {
    static const char DASH26[] = "--------------------------";   /* s_0043c11c */
    int  idx = 0;              /* local_64 — insertion row */
    int  qualify = 0;          /* bVar2     — typing state */
    int  touched = 0;          /* local_68  — save on exit */
    u32  myLen = 0;            /* local_8c  */
    int  slide = 0;            /* local_84  */
    int  speed = 3;            /* local_78  */
    int  armed = 0;            /* bVar3     */
    u32  pulseAcc = 0;         /* local_58  */
    u32  tintAcc = 0;          /* local_60  */
    u32  hintAcc = 0;          /* local_5c  */
    u32  rot = 0;              /* local_54 — exhibit rotation accumulator */
    float scroll = 0.0f;       /* local_80 — backdrop scroll */
    float wire[6] = {          /* local_50 — orbiting mine heights */
        0.08f, 0.02666f, -0.02666f, 0.05333f, 0.0f, -0.05333f
    };
    char num[16];
    int  numLen = 0;
    DWORD prevTick;

    HighScore_Load();
    HsStage(page);
    R3D_Light(0.7853981f, -0.7853981f, 0.7f, 0.3f);
    R3D_Camera(0.0f, 0.0f, 0.0f, 0, 0, 0);

    /* ---- insertion scan (src 10550-10583) ---- */
    if (StgScores[9] < enterScore) {
        int k;
        touched = 1;
        qualify = 1;
        k = 8;
        while (k >= 0) {
            if (enterScore <= StgScores[k]) break;
            k--;
        }
        idx = k + 1;
        if (idx < 9) {
            int j;
            for (j = 9; j > idx; j--) {
                StgScores[j] = StgScores[j - 1];
                memcpy(StgNames[j], StgNames[j - 1], 16);
            }
        }
        StgScores[idx] = enterScore;
        memset(StgNames[idx], '.', 16);
        myLen = 0;
        numLen = IntToStr(enterScore, num);
    }

    /* ---- initial static draw (src 10590-10610) ---- */
    Text_Clear(0);
    HsDrawList();
    Text_Write("REZULTATI", 9, 0xff0000, 16, 1);
    Text_Write(DASH26, 26, 0xff, 7, 2);
    HsDrawPageHeaders(page);
    Text_Write(DASH26, 26, 0xff, 7, 13);

    prevTick = GetTickCount();

    for (;;) {
        /* src: FUN_0040e670 — dt in ms, cap 100 */
        DWORD now = GetTickCount();
        int dt = (int)(now - prevTick);
        prevTick = now;
        if (dt > 100) dt = 100;
        Music_Stepper((float)dt);

        if (qualify) {
            int row = idx + 3;
            int v;
            u32 k;
            pulseAcc = (pulseAcc + (u32)dt * 5) & 0x7ff;
            v = Pulse(pulseAcc);
            Text_Write((const char *)StgNames[idx], 16, 0xffffff, 7, row);
            Text_Write("..........", 10, 0xffffff, 23, row);
            Text_Write(num, numLen, (u32)v * 0x10101, 33 - numLen, row);
            Text_Write("_", 1, (u32)v * 0x10101, 7 + (int)myLen, row);
            slide += dt * speed;
            if (slide > 0x7c0) {
                slide = 0x7c0;
                if (!armed) { SysKeyHandler(); armed = 1; }
                k = KeyEventGet2();
                if (k != 0) {
                    int goto_end = 0;
                    if (k < 0x20) {
                        if (k != 8 && k != 0x1b && k != 0x0d) {
                            if (myLen < 16) {
                                myLen++;
                                StgNames[idx][myLen - 1] = '~';
                                SfxPlay(0x15);
                            }
                            goto_end = 1;
                        }
                    } else if (myLen < 16) {
                        myLen++;
                        StgNames[idx][myLen - 1] = (u8)k;
                        SfxPlay(0x15);
                    }
                    if (!goto_end) {
                        /* LAB_0040ec2c */
                        if (k != 8) {
                            if (k == 0x1b) {
                                if (myLen == 0) {
                                    SfxPlay(0x16);
                                    speed = -4;
                                    qualify = 0;
                                    touched = 0;
                                }
                            } else if (k == 0x0d) {
                                int j;
                                for (j = 15; j >= 0; j--) {
                                    u8 ch = StgNames[idx][j];
                                    if (ch != ' ' && ch != '.') break;
                                    StgNames[idx][j] = '.';
                                }
                                if (j == -1) {
                                    myLen = 0;
                                } else {
                                    SfxPlay(0x16);
                                    SysKeyHandler();
                                    qualify = 0;
                                    HsCommit(page);
                                    Text_Write((const char *)StgNames[idx], 16, 0xffff, 7, row);
                                    Text_Write("..........", 10, 0xffff, 23, row);
                                    Text_Write(num, numLen, 0xffff00, 33 - numLen, row);
                                }
                            }
                        } else if (myLen != 0) {
                            myLen--;
                            StgNames[idx][myLen] = '.';
                            SfxPlay(0x15);
                        }
                    }
                }
            }
        } else {
            slide += dt * speed;
            if (slide < 0x7c1) {
                if (slide < 0) {
                    if (touched) HighScore_Save();
                    return;
                }
            } else {
                u32 k;
                if (!armed) { SysKeyHandler(); armed = 1; }
                k = KeyEventGet();
                if (k == 0x1b || k == 8 || k == 0x0d) {
                    SfxPlay(0x16);
                    speed = -4;
                }
                if (k > 0x100 && k != g_cfgUp && k != g_cfgDown &&
                    k != g_cfgLeft && k != g_cfgRight) {
                    SfxPlay(0x16);
                    speed = -4;
                }
                if (k != 0 && (k == 0x25 || k == 0x28 || k == g_cfgLeft || k == g_cfgDown)) {
                    SfxPlay(0x15);
                    page--;
                    if (page < 0) page += 8;
                    HsStage(page);
                    HsDrawList();
                    HsDrawPageHeaders(page);
                }
                if (k != 0 && (k == 0x27 || k == 0x26 || k == g_cfgRight || k == g_cfgUp)) {
                    SfxPlay(0x15);
                    page++;
                    if (page == 8) page = 0;
                    HsStage(page);
                    HsDrawList();
                    HsDrawPageHeaders(page);
                }
                slide = 0x7c0;
            }
        }

        /* ---- title sheen (src 10785-10793) ---- */
        tintAcc += (u32)dt * 4;
        {
            int i;
            for (i = 0; i < 11; i++) {
                u32 phase = (tintAcc + (u32)i * 0x190) & 0x7ff;
                int v = Pulse(phase);
                u32 col = 0xff0000u - (u32)v * 0xff00u;
                Text_Retint(col, 15 + i, 1);
            }
        }

        /* ---- hint row (src 10794-10802) ---- */
        hintAcc = (hintAcc + (u32)dt * 2) & 0x7ff;
        if (qualify) {
            int v = Pulse(hintAcc);
            Text_Write("UKUCAJ IME", 10, 0xff0000, 15, 14);
            Text_FillRow((u32)v * 0x10101, 14);
        } else {
            Text_Write("               ", 15, 0xff0000, 12, 14);
        }

        {
            float g = (float)(slide >> 3);
            R3D_Gains(g, g, g);                      /* src: FUN_0040bc90 */
        }

        /* ---- frame ---- */
        if (!Win_Frame()) return;
        Win_Clear(0);
        /* src: FUN_0040dea0 — slot 1 backdrop, UV (-scroll,-scroll) */
        scroll += (float)dt * 0.0003f;
        if (scroll > 1.0f) scroll -= 1.0f;
        Win_DrawTiledBackdrop(1, -scroll, -scroll, 3.0f, 3.0f, slide >> 4);
        Text_FlushOverlay(slide >> 6);               /* src: FUN_0040ba90 */

        rot += (u32)((dt * 3) >> 1);
        R3D_ClearZ();
        R3D_SetTexture(3);
        {
            Mat10 mt;
            int i;
            int r = (int)rot;

            Mat_Identity(mt);
            Mat_RotateZ(mt, r);
            Mat_RotatePairs(mt, 400);
            Mesh_Transform(MenuPwMesh[0], mt);
            R3D_Draw(MenuPwOut[0], 0.035f, 0.048f, 0.08f);

            Mat_Identity(mt);
            Mat_RotateZ(mt, 200 - r);
            Mat_RotatePairs(mt, 400);
            Mesh_Transform(MenuPwMesh[0], mt);
            R3D_Draw(MenuPwOut[0], -0.035f, 0.048f, 0.08f);

            Mat_Identity(mt);
            Mat_RotateZ(mt, r);
            Mat_RotatePairs(mt, r >> 1);
            Mesh_Transform(MenuMineMesh, mt);

            for (i = 3; i < 6; i++) {
                float v = wire[i] + (float)dt * 4e-05f;
                if (v > 0.08f) v -= 0.16f;
                wire[i] = v;
            }
            for (i = 0; i < 3; i++) {
                float v = wire[i] - (float)dt * 4e-05f;
                if (v < -0.08f) v += 0.16f;
                wire[i] = v;
            }
            R3D_Draw(MenuMineOut, 0.08f,  wire[0], 0.1f);
            R3D_Draw(MenuMineOut, 0.08f,  wire[1], 0.1f);
            R3D_Draw(MenuMineOut, 0.08f,  wire[2], 0.1f);
            R3D_Draw(MenuMineOut, -0.08f, wire[3], 0.1f);
            R3D_Draw(MenuMineOut, -0.08f, wire[4], 0.1f);
            R3D_Draw(MenuMineOut, -0.08f, wire[5], 0.1f);

            Mat_Identity(mt);
            Mat_RotateZ(mt, r);
            Mat_RotatePairs(mt, r >> 1);
            Mesh_Transform(ArmMesh[0], mt);
            R3D_Draw(ArmOut[0], 0.08f, -0.095f, 0.14f);
            Mesh_Transform(ArmMesh[2], mt);
            R3D_Draw(ArmOut[2], -0.08f, -0.095f, 0.14f);
        }
        R3D_Flush();
        Win_EndScene();
    }
}
