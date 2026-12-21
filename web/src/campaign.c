/* campaign.c — C.6 campaign front-end: driver (src: FUN_00422af0), pack
 * select screen (src: FUN_00410420), load screen (src: FUN_00410d90) and save
 * screen (src: FUN_00410940).
 *
 * Pack/level tables come straight from the SOUNDINF blob in g_difficulty
 * (src: DAT_005b0510): +0x00 pack count, +0x04 8 x 12-byte names,
 * +0x64 level counts, +0x84 level bases, +0xa4 256 x 28-byte level records.
 *
 * The in-game pause save/load hooks (FUN_004175e0 / FUN_004176a0) are wired
 * in game.c; the driver below repeats the campaign loop on resume requests
 * (src: DAT_005b04e4) exactly like FUN_00422af0.
 */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include "campaign.h"
#include "game.h"
#include "gameinf.h"
#include "globals.h"
#include "input.h"
#include "text.h"
#include "window.h"
#include "sound.h"
#include "render3d.h"
#include "atlas.h"
#include "menu.h"
#include "highscore.h"
#include "wheel_mesh.h"

/* ---------------------------------------------------------- pack tables */
static const u8 *DiffBlob(void) { return (const u8 *)g_difficulty; }
static int  PackCount(void)     { return (int)g_difficulty[0]; }
static const char *PackName(int i) {
    if (i < 0 || i > 7) i = 0;
    return (const char *)(DiffBlob() + 0x04 + i * 12);
}
static u32 PackLevels(int i) {
    u32 v = 0;
    if (i >= 0 && i < 8) memcpy(&v, DiffBlob() + 0x64 + i * 4, 4);
    return v;
}
static u32 PackBase(int i) {
    u32 v = 0;
    if (i >= 0 && i < 8) memcpy(&v, DiffBlob() + 0x84 + i * 4, 4);
    return v;
}
static const u8 *LevelRec(int i) { return DiffBlob() + 0xa4 + i * 0x1c; }

/* the port's shadow of DAT_005b0514 (highscore.c reads g_levelNames) */
static void SyncLevelNames(void) {
    int i;
    for (i = 0; i < 8; i++) memcpy(g_levelNames[i], DiffBlob() + 0x04 + i * 12, 12);
}

/* src: FUN_0040e670 timing — dt in ms, capped at 100, plus the music pump */
static int FrameDt(DWORD *prev) {
    DWORD now = GetTickCount();
    int dt = (int)(now - *prev);
    *prev = now;
    if (dt > 100) dt = 100;
    Music_Stepper((float)dt);
    return dt;
}

/* src: FUN_0040dea0(0, -scroll, 4, 4, (slide>>4)*0x10101) for the mission
 * sub-screens: one fullscreen quad sampling slot 0 (64x64 terrain) 4x4 with
 * RGB modulation slide>>4 and vertical scroll += dt*0.0005 wrapped at 1. */
static void CampaignBackdrop(int slide, float scroll) {
    int t = slide >> 4;
    if (t < 0) t = 0;
    if (t > 255) t = 255;
    /* 4x4 tiles over the 640x480 logical canvas, scaled uniformly and
     * continued across the full client on wide/fullscreen windows. */
    Win_DrawTiledBackdrop(0, 0.0f, -scroll, 4.0f, 4.0f, t);
}

/* Save/Load/Select 3D arm pass after the text grid.  src: FUN_004012b0 ->
 * FUN_004012f0(mat, rot) -> FUN_00401480(.13) -> FUN_00401610(ArmMesh[0])
 * -> FUN_0040be20(ArmOut[0], -0.013, 0, z). */
static void CampaignArmDraw(float z, int rotAcc) {
    Mat10 mat;
    Mat_Identity(mat);
    Mat_RotatePairs(mat, rotAcc);
    Mat_Scale9(mat, 0.13f);
    Mesh_Transform(ArmMesh[0], mat);
    R3D_SetTexture(3);
    R3D_Draw(ArmOut[0], -0.013f, 0.0f, z);
}

/* src: FUN_00410420 prop pass: band 0 at z=.008, two arms, two orbiting mines. */
static void CampaignSelectProps(int sel, int n, int rotAcc) {
    Mat10 mat;
    Mat_Identity(mat);
    Mat_RotatePairs(mat, rotAcc);
    Mat_Scale9(mat, 0.13f);
    Mesh_Transform(ArmMesh[0], mat);
    R3D_SetTexture(3);
    R3D_Draw(BandOut[0], 0.0f, 0.0f, 0.008f);
    {
        float z = (float)sel * -0.00176f;
        if (sel == n) z -= 0.00179f;
        R3D_Draw(ArmOut[0], -0.013f, 0.0f, z);
        R3D_Draw(ArmOut[0], +0.013f, 0.0f, z);
    }
    Mat_Identity(mat);
    Mat_RotatePairs(mat, 0x200);
    Mat_RotateZ(mat, rotAcc);
    Mat_Scale9(mat, sinf((float)rotAcc * 0.005f) * 0.05f + 0.15f);
    Mesh_Transform(MenuMineMesh, mat);
    R3D_Draw(MenuMineOut, -0.01f, 0.0f, 0.008f);
    R3D_Draw(MenuMineOut, +0.0095f, 0.0f, 0.008f);
}

/* ------------------------------------------------------- select screen */
int SelectGameScreen(void) {
    int speed = 3, armed = 0, esc = 0, slide = 0;
    u32 sel = (u32)g_packSel;
    u32 pulse = 0;
    float scroll = 0.0f;
    int rotAcc = 0;
    int n = PackCount();
    DWORD prev = GetTickCount();

    R3D_Camera(0.0f, 0.018f, 0.0f, 0, (int)0xfffffe00, 0);
    R3D_Light(-0.7853981f, -0.7853981f, 0.7f, 0.3f);

    for (;;) {
        int dt = FrameDt(&prev);
        slide += dt * speed;
        if (slide < 0x7c1) {
            if (slide < 0) {
                if (esc) return -1;
                g_packSel = (i32)sel;
                GameInf_Save();
                return (int)sel;
            }
        } else {
            if (!armed) { SysKeyHandler(); armed = 1; }
            slide = 0x7c0;
        }
        if (armed) {
            int k = KeyEventGet();
            if (k == 0x1b || k == 8 || (u32)k == g_cfgLeft) {
                armed = 0; speed = -4; esc = 1; SfxPlay(0x16);
            }
            if ((k == 0x26 || (u32)k == g_cfgUp) && sel > 0) {
                sel--; SfxPlay(0x15);
            }
            if ((k == 0x28 || (u32)k == g_cfgDown) && sel < (u32)n) {
                sel++; SfxPlay(0x15);
            }
            if (k == 0x0d || k == 0x20 || (u32)k == g_cfgRight) {
                armed = 0; speed = -4; SfxPlay(0x16);
            }
        }

        Text_Clear(0);
        Text_Write("Odaberi igru:", 0xd, 0xff00, 0xe, 5);
        {
            int i;
            for (i = 0; i < n; i++) {
                u32 col = ((u32)i == sel) ? 0xffffff : 0x8fff;
                char num[16];
                int len = Airx_IntToStr((int)PackLevels(i), num);
                Text_Write(PackName(i), 0xb, col, 8, 7 + i);
                Text_Write(num, len, col, 0x1a - len, 7 + i);
                Text_Write("nivoa", 5, col, 0x1b, 7 + i);
            }
        }
        Text_Write("U\xe8" "itaj igru", 0xb,
                   (sel == (u32)n) ? 0xffffff : 0x8fff, 8, n + 8);
        {
            float g = (float)(slide >> 3);
            float s, c;
            int v;
            R3D_Gains(g, g, g);
            pulse = (pulse + (u32)dt * 2u) & 0x7ffu;
            R3D_TblSinCos((int)pulse, &s, &c);
            v = (int)((s + 1.0f) * 31.0f + 128.0f);
            Text_FillRow((u32)v << 16, 0xe);   /* src: FUN_0040bb00(v<<16, 0xe) */
        }
        if (!Win_Frame()) return -1;
        Win_Clear(0);
        scroll += (float)dt * 0.0005f;
        if (scroll > 1.0f) scroll -= 1.0f;
        CampaignBackdrop(slide, scroll);
        Text_FlushOverlay(slide >> 6);
        rotAcc += dt * 2;
        R3D_ClearZ();
        CampaignSelectProps((int)sel, n, rotAcc);
        R3D_Flush();
        R3D_Gains(255.0f, 255.0f, 255.0f);
        Win_EndScene();
    }
}

/* --------------------------------------------------------- load screen */
int LoadGameScreen(void) {
    int speed = 3, armed = 0, esc = 0, slide = 0;
    int sel = (int)g_lastSaveSlot;
    u32 pulse = 0;
    float scroll = 0.0f;
    int rotAcc = 0;
    DWORD prev = GetTickCount();

    R3D_Camera(0.0f, 0.018f, 0.0f, 0, (int)0xfffffe00, 0);
    R3D_Light(-0.7853981f, -0.7853981f, 0.7f, 0.3f);

    for (;;) {
        int dt = FrameDt(&prev);
        slide += dt * speed;
        if (slide < 0x7c1) {
            if (slide < 0) {
                if (!esc && sel != 9 && GameInf_Slot(sel)->used != 0)
                    return sel;
                return -1;
            }
        } else {
            if (!armed) { SysKeyHandler(); armed = 1; }
            slide = 0x7c0;
        }
        if (armed) {
            int k = KeyEventGet();
            if (k == 0x1b || k == 8 || (u32)k == g_cfgLeft) {
                armed = 0; speed = -4; esc = 1; SfxPlay(0x16);
            }
            if ((k == 0x26 || (u32)k == g_cfgUp) && sel > 0) {
                sel--; SfxPlay(0x15);
            }
            if ((k == 0x28 || (u32)k == g_cfgDown) && sel < 9) {
                sel++; SfxPlay(0x15);
            }
            if (k == 0x0d || k == 0x20 || (u32)k == g_cfgRight) {
                armed = 0; speed = -4; SfxPlay(0x16);
                g_lastSaveSlot = (u32)sel;
            }
        }

        Text_Clear(0);
        Text_Write("U\xc8" "ITAJ IGRU", 0xb, 0xffffff, 0xe, 1);
        Text_Write("Izaberi sa\xe8" "uvanu igru i pritisni <Enter>", 0x28,
                   0xff00, 0, 0xe);
        {
            int i;
            for (i = 0; i < 9; i++) {
                GameInfSlot *sl = GameInf_Slot(i);
                u32 col = (i == sel) ? 0xffffff : 0xaf3f;
                int y = 3 + i;
                if (sl->used == 0) {
                    Text_Write("<prazno>", 8, col, 8, y);
                } else {
                    char num[16];
                    int len = Airx_IntToStr((int)sl->level, num);
                    Text_Write(PackName((int)sl->pack), 0xb, col, 8, y);
                    Text_Write(num, len, col, 0x1d - len, y);
                    Text_Write("Nivo:", 5, col, 0x17, y);
                }
            }
        }
        Text_Write("POVRATAK", 8, (sel == 9) ? 0xffffff : 0xff0000, 8, 12);
        {
            float g = (float)(slide >> 3);
            float s, c;
            int v;
            R3D_Gains(g, g, g);
            pulse = (pulse + (u32)dt * 2u) & 0x7ffu;
            R3D_TblSinCos((int)pulse, &s, &c);
            v = (int)((s + 1.0f) * 31.0f + 128.0f);
            Text_FillRow((u32)v * 0x10100u, 0xe);   /* src: gray pulse row 0xe */
        }
        if (!Win_Frame()) return -1;
        Win_Clear(0);
        scroll += (float)dt * 0.0005f;
        if (scroll > 1.0f) scroll -= 1.0f;
        CampaignBackdrop(slide, scroll);
        Text_FlushOverlay(slide >> 6);
        rotAcc += dt * 2;
        R3D_ClearZ();
        CampaignArmDraw(0.0073f - (float)sel * 0.00179f, rotAcc);
        R3D_Flush();
        R3D_Gains(255.0f, 255.0f, 255.0f);
        Win_EndScene();
    }
}

/* --------------------------------------------------------- save screen */
void SaveGameScreen(u32 p1, u32 p2, u32 p3, u32 p4, u32 p5) {
    int speed = 3, armed = 0, esc = 0, slide = 0;
    int sel = (int)g_lastSaveSlot;
    u32 pulse = 0;
    float scroll = 0.0f;
    int rotAcc = 0;
    DWORD prev = GetTickCount();

    R3D_Camera(0.0f, 0.018f, 0.0f, 0, (int)0xfffffe00, 0);
    R3D_Light(-0.7853981f, -0.7853981f, 0.7f, 0.3f);

    for (;;) {
        int dt = FrameDt(&prev);
        slide += dt * speed;
        if (slide < 0x7c1) {
            if (slide < 0) {
                if (!esc && sel < 9) {
                    GameInfSlot *sl = GameInf_Slot(sel);
                    sl->used = 1; sl->pack = p1; sl->level = p2;
                    sl->v2 = p3; sl->v3 = p4; sl->v4 = p5;
                    GameInf_Save();
                }
                return;
            }
        } else {
            if (!armed) { SysKeyHandler(); armed = 1; }
            slide = 0x7c0;
        }
        if (armed) {
            int k = KeyEventGet();
            if (k == 0x1b || k == 8 || (u32)k == g_cfgLeft) {
                armed = 0; speed = -4; esc = 1; SfxPlay(0x16);
            }
            if ((k == 0x26 || (u32)k == g_cfgUp) && sel > 0) {
                sel--; SfxPlay(0x15);
            }
            if ((k == 0x28 || (u32)k == g_cfgDown) && sel < 9) {
                sel++; SfxPlay(0x15);
            }
            if (k == 0x0d || k == 0x20 || (u32)k == g_cfgRight) {
                armed = 0; speed = -4; SfxPlay(0x16);
                g_lastSaveSlot = (u32)sel;
            }
        }

        Text_Clear(0);
        Text_Write("SA\xc8" "UVAJ IGRU", 0xc, 0xffffff, 0xe, 1);
        Text_Write("Izaberi liniju i pritisni <Enter>", 0x21, 0xff00, 3, 0xe);
        {
            int i;
            for (i = 0; i < 9; i++) {
                GameInfSlot *sl = GameInf_Slot(i);
                u32 col = (i == sel) ? 0xffffff : 0x2fff;
                int y = 3 + i;
                if (sl->used == 0) {
                    Text_Write("<prazno>", 8, col, 8, y);
                } else {
                    char num[16];
                    int len = Airx_IntToStr((int)sl->level, num);
                    Text_Write(PackName((int)sl->pack), 0xb, col, 8, y);
                    Text_Write(num, len, col, 0x1d - len, y);
                    Text_Write("Nivo:", 5, col, 0x17, y);
                }
            }
        }
        Text_Write("POVRATAK", 8, (sel == 9) ? 0xffffff : 0xff0000, 8, 12);
        {
            float g = (float)(slide >> 3);
            float s, c;
            int v;
            R3D_Gains(g, g, g);
            pulse = (pulse + (u32)dt * 2u) & 0x7ffu;
            R3D_TblSinCos((int)pulse, &s, &c);
            v = (int)((s + 1.0f) * 31.0f + 128.0f);
            Text_FillRow((u32)v * 0x10100u, 0xe);
        }
        if (!Win_Frame()) return;
        Win_Clear(0);
        scroll += (float)dt * 0.0005f;
        if (scroll > 1.0f) scroll -= 1.0f;
        CampaignBackdrop(slide, scroll);
        Text_FlushOverlay(slide >> 6);
        rotAcc += dt * 2;
        R3D_ClearZ();
        CampaignArmDraw(0.0073f - (float)sel * 0.00179f, rotAcc);
        R3D_Flush();
        R3D_Gains(255.0f, 255.0f, 255.0f);
        Win_EndScene();
    }
}

/* -------------------------------------------------------------- driver */
void Campaign_Start(void) {
    int pack, result = 0;

    SyncLevelNames();
    Music_Fade(0.001f);
    g_campaignPack = pack = SelectGameScreen();
    while (g_campaignPack != -1) {
        /* Fresh selection defaults; menu Load sets the resume fields. */
        g_pauseResumeMode = 0;
        g_resumeQuota = 5;
        if (g_campaignPack == PackCount()) {
            int slot = LoadGameScreen();
            if (slot == -1) {
                g_campaignPack = pack = SelectGameScreen();
                continue;
            }
            {
                GameInfSlot *sl = GameInf_Slot(slot);
                g_pauseResumeMode = 1;
                g_resumeScore = (int)sl->v2;
                g_resumeLevel = (int)sl->level - 1;
                g_resumeQuota = (int)sl->v4;
                g_resumeLives = (int)sl->v3;
                g_campaignPack = pack = (int)sl->pack;
            }
        }
        Music_RotationReset();
        /* src: LAB_00422ba5 — repeats whenever the pause load/quick-resume
         * flow sets DAT_005b04e4 and returns from Game_Run with -1. */
        for (;;) {
            int round = 0;
            g_resumeRequest = 0;
            g_hsPageCfg = g_campaignPack;
            pack = g_campaignPack;
            Game_Init((g_musicVol - 800.0f) * 0.00025f + 1.0f,
                      (int)PackLevels(pack));
            if (g_pauseResumeMode) {
                /* src: FUN_00417570 — resume from a pause-load or quick-save. */
                g_levelNo = g_resumeLevel;
                g_score = g_resumeScore;
                g_lives = g_resumeLives;
                g_pauseResumeMode = 0;
                round = g_resumeLevel;
            }
            result = 0;
            if (round < (int)PackLevels(pack)) {
                do {
                    /* src: FUN_00408e60 input poll (port: message-driven) */
                    /* src: FUN_00421170(1) HUD sprite list — with the HUD */
                    R3D_Light(0.7853981f, -0.7853981f, 0.8f, 0.2f);
                    Atlas_BindGameTheme(Game_PickTheme()); /* src: FUN_00421170(1) */
                    Game_LoadLevel(LevelRec((int)PackBase(pack) + round));
                    result = Game_Run();
                    if (result != 1) { Music_Fade(0.005f); break; }
                    round++;
                } while (round < (int)PackLevels(pack));
            }

            R3D_SetFade(1.0f);                    /* DAT_00536118 = 1.0f */
            if (result != -1) {
                Atlas_BindList(Screen_Atlas_List());
                HighScoreScreen((u32)result, pack);   /* FUN_00421ea0 + screen */
                break;
            }
            if (!g_resumeRequest) break;
        }
        /* Normal campaign end (quit or high score done) returns to the wheel. */
        break;
    }
    /* src: FUN_004219d0 binder restore is the caller's FxClose in the port */
    Music_SetTrack(0, 0.001f);                /* FUN_0040af00(0, 0.001f) */
    Music_SetBalance(1.0f, 1.0f);             /* FUN_0040af40(1,1) */
}
