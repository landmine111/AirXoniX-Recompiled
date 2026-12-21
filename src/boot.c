/* boot.c — WinMain (FUN_00407030) boot/init choreography in headless
 * console form. Writes initlog.txt mirroring the original engine's log
 * section by section (version header, SYSTEM INFORMATION, ENUMERATING,
 * START DIALOG, D3DX CONTEXT, DIRECT SOUND, START GAME m1..m15, SHUTDOUN).
 *
 * Loads packs (sprites/sfx/difficulty), setup.bin + hscore.bin + gameinf.bin
 * persistence, creates the Win32 window/framebuffer, runs the real D3D7-ish
 * software renderer (render3d.c), real audio subsystem (sound.c) and the
 * full menu/game screens. The GameAllInit m1..m15 steps mirror the original
 * init order; entries that only built renderer/HUD tables owned elsewhere in
 * the port are documented no-ops.
 */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <cpuid.h>
#include "globals.h"
#include "log.h"
#include "resfile.h"
#include "data_packs.h"
#include "settings.h"
#include "window.h"
#include "input.h"
#include "menu.h"
#include "sound.h"
#include "gameinf.h"
#include "render3d.h"

/* ------------------------------------------------------------- globals -- */
ResFile     *g_music29 = 0;
ResFile     *g_musicTrack = 0;
const u8    *g_wavepackTab = 0; u32 g_wavepackLen = 0;
u8          *g_bmppackTab = 0;  u32 g_bmppackLen = 0;
SpriteRec    g_sprites[MAX_SPRITES]; int g_spriteCount = 0;
SfxRec       g_sfx[MAX_SFX];        int g_sfxCount = 0;
u32          g_difficulty[DIFF_DWORDS];
u32          g_hscore[HSCORE_BYTES / 4];
char         g_levelNames[8][12];   /* DAT_005b0514 — 8 pages x 12B (campaign fills) */
DeviceConfig g_devcfg[MAX_DEVICES];
u32          g_devCount = 0;
u32          g_devSel = 0;
u32          g_resW = 640, g_resH = 480;
char         g_lastError[128];
u8           g_setup[0x398];
u32          g_setA = 1, g_setB = 1, g_setFlags = 0x1F, g_setC = 1;
u32          g_flagMipmap = 1, g_flagDetail = 0xF;
u32          g_soundEnabled = 1;

/* --------------------------------------------------- helpers */
static u8 *ReadWhole(const char *path, u32 *lenout) {
    FILE *f = fopen(path, "rb");
    if (!f) { snprintf(g_lastError, sizeof(g_lastError), "open %s", path); return 0; }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    u8 *buf = (u8 *)malloc(sz > 0 ? (size_t)sz : 1);
    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    if ((long)got != sz) { free(buf); return 0; }
    if (lenout) *lenout = (u32)sz;
    return buf;
}

/* src: FUN_00405db0 EnumerateDevices — desc hash = sum(chars) + len*0x10000 */
static u32 DescHash(const char *s) {
    u32 h = 0;
    for (const u8 *p = (const u8 *)s; *p; p++) h += *p + 0x10000u;
    return h;
}

/* --------------------------------------------------- registry / sysinfo -- */
static void SysInfoSection(void) {
    LogHead("==== SYSTEM INFORMATION ====");
    MEMORYSTATUSEX ms;
    memset(&ms, 0, sizeof(ms));
    ms.dwLength = sizeof(ms);
    GlobalMemoryStatusEx(&ms);
    LogF("Total phys.memory = %llu\nAvail phys.memory = %llu\n", ms.ullTotalPhys, ms.ullAvailPhys);
    LogF("Total page file = %lld\nAvail page file = %lld\n",
         (long long)ms.ullTotalPageFile, (long long)ms.ullAvailPageFile);
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    LogF("Number of processors = %lu\n", si.dwNumberOfProcessors);
    unsigned int eax, ebx, ecx, edx;
    char vendor[16];
    if (__get_cpuid(0, &eax, &ebx, &ecx, &edx)) {
        memcpy(vendor + 0, &ebx, 4);
        memcpy(vendor + 4, &edx, 4);
        memcpy(vendor + 8, &ecx, 4);
        vendor[12] = 0;
    } else {
        strcpy(vendor, "unknown");
    }
    unsigned int fam = 0, model = 0;
    if (__get_cpuid(1, &eax, &ebx, &ecx, &edx)) {
        fam = (eax >> 8) & 0xF;                     /* base family     */
        if (fam == 0xF) fam += (eax >> 20) & 0xFF;  /* extended family */
        model = ((eax >> 4) & 0xF) | (((eax >> 16) & 0xF) << 4);
    }
    /* the original read ~MHz / Identifier / VendorIdentifier from
     * HKLM\HARDWARE\DESCRIPTION\System\CentralProcessor\0 and printed the
     * id/vend pair TWICE — reproduce that choreography verbatim. */
    unsigned int mhz = 0;
    char id[128] = "unknown", vend[64] = "unknown";
    HKEY k;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
                      0, KEY_READ, &k) == ERROR_SUCCESS) {
        DWORD sz, tt;
        sz = sizeof(mhz); tt = 0;
        if (RegQueryValueExA(k, "~MHz", 0, &tt, (BYTE *)&mhz, &sz) != ERROR_SUCCESS || tt != REG_DWORD) mhz = 0;
        sz = sizeof(id); tt = 0;
        if (RegQueryValueExA(k, "Identifier", 0, &tt, (BYTE *)id, &sz) != ERROR_SUCCESS || tt != REG_SZ)
            snprintf(id, sizeof(id), "unknown");
        sz = sizeof(vend); tt = 0;
        if (RegQueryValueExA(k, "VendorIdentifier", 0, &tt, (BYTE *)vend, &sz) != ERROR_SUCCESS || tt != REG_SZ)
            snprintf(vend, sizeof(vend), "unknown");
        RegCloseKey(k);
    }
    LogF("VendorID = %s\n", vendor);
    LogF("Processor type = %lu\n", (unsigned long)si.dwProcessorType);
    LogF("Processor family = %lu\n", (unsigned long)fam);
    LogF("Processor model = %lu\n", (unsigned long)model);
    LogF("Processor freq = %lu\n", (unsigned long)mhz);

    /* DirectX version from the same registry key the game itself queries */
    char dxver[64] = "unknown";
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "Software\\Microsoft\\DirectX", 0, KEY_READ, &k) == ERROR_SUCCESS) {
        char v[64]; DWORD sz = sizeof(v), tt = 0;
        if (RegQueryValueExA(k, "Version", 0, &tt, (BYTE *)v, &sz) == ERROR_SUCCESS && tt == REG_SZ)
            snprintf(dxver, sizeof(dxver), "%s", v);
        RegCloseKey(k);
    }
    LogF("\n-- Registry information --\n\n");
    LogF("DirectX version : %s\n", dxver);
    LogF("Processor id : %s\n", id);
    LogF("Vendor id : %s\n", vend);
    LogF("Processor id : %s\n", id);
    LogF("Vendor id : %s\n\n\n", vend);
}

/* ------------------------------------------------------------ headless D3D */
static void EnumerateHeadless(void) {
    LogRaw("---------------------------");
    LogTaskOpen("Init D3DX");
    LogTaskClose();
    LogHead("========== ENUMERATING ==========");
    g_devCount = 1;
    DeviceConfig *d = &g_devcfg[0];
    memset(d, 0, sizeof(*d));
    d->index = 0;
    d->isHW = 0;   /* headless shim = software framebuffer */
    snprintf(d->desc, sizeof(d->desc), "AirXonix Shim \\ Software RGB Framebuffer Emulation");
    d->descHash = DescHash(d->desc);
    static const u32 MODES[7][2] = {
        {640,480},{800,600},{1024,768},{1152,864},{1280,960},{1440,1080},{1600,1200}
    };
    for (int m = 0; m < 7 && m < MAX_DEVICES; m++) {
        d->modes[m].idx = (u32)m;
        d->modes[m].w = MODES[m][0];
        d->modes[m].h = MODES[m][1];
        d->modes[m].bpp = 16;
        d->modeCount = (u32)m + 1;
    }
    LogF("Total device count = %lu\n\n", (unsigned long)g_devCount);
    for (u32 i = 0; i < g_devCount; i++) {
        LogF("-----------------Device number = %lu --------------\n", (unsigned long)i);
        LogF("%s\n", g_devcfg[i].desc);
        LogF("%s device type\n", g_devcfg[i].isHW ? "Hardware" : "Software");
        LogF("\nTotal videomode count = %lu\n", (unsigned long)g_devcfg[i].modeCount);
        LogF("16bit 4/3 VIDEOMODES:\n");
        for (u32 m = 0; m < g_devcfg[i].modeCount; m++)
            LogF("\t%lu * %lu\t - ok\n", (unsigned long)g_devcfg[i].modes[m].w,
                 (unsigned long)g_devcfg[i].modes[m].h);
        LogF("\nVideoModes count = %lu\n", (unsigned long)g_devcfg[i].modeCount);
        LogF("Sorting VideoModes:\n");
        for (u32 m = 0; m < g_devcfg[i].modeCount; m++)
            LogF("\t%lu * %lu\n", (unsigned long)g_devcfg[i].modes[m].w,
                 (unsigned long)g_devcfg[i].modes[m].h);
        LogF("\n");
    }
    LogRaw("--------------------------");
    LogF("\nUseful device count = %lu\n", (unsigned long)g_devCount);
    LogRaw("======= END OF ENUMERATING ========");
}

static void StartDialogSection(void) {
    LogHead("==== START DIALOG =====");
    LogRaw("Selected parametrs:");
    LogF("\nDevice number = %lu\n", (unsigned long)g_devSel);
    LogF("Device index = %lu\n", (unsigned long)g_devcfg[g_devSel].index);
    LogF("xRes = %lu\n", (unsigned long)g_resW);
    LogF("yRes = %lu\n", (unsigned long)g_resH);
    LogF("bMipmap = %lu\n", (unsigned long)g_devcfg[g_devSel].opt[0]);
    LogF("bWait = %lu\n", (unsigned long)g_devcfg[g_devSel].opt[1]);
    LogF("bHQ = %lu\n", (unsigned long)g_devcfg[g_devSel].opt[2]);
    LogF("bHTxrRes = %lu\n", (unsigned long)g_devcfg[g_devSel].opt[3]);
    LogF("bHardware = %lu\n", (unsigned long)g_devcfg[g_devSel].isHW);
    LogF("bSound = %lu\n\n", (unsigned long)g_soundEnabled);
}

static void PrepareResources(const char *binDir, const char *musDir) {
    char path[MAX_PATH * 2];
    /* src template is "music\NN.mus" (FUN_0040ac80 composes the letters
     * "music\" itself), so the port dir prefix must be the folder ABOVE
     * music\ — strip a trailing "\music" when present. */
    char root[MAX_PATH * 2];
    snprintf(root, sizeof(root), "%s", musDir);
    size_t rl = strlen(root);
    if (rl > 6 && _stricmp(root + rl - 6, "\\music") == 0) root[rl - 6] = 0;
    Music_SetMusicDir(root);
    /* header of the run: window + static memory + the three prepare lines */
    LogTaskOpen("Creating main window");   /* src: FUN_00407890 CreateGameWindow */
    Win_Create();
    LogTaskClose();
    LogTaskOpen("Init StaticMemorySystem");
    LogTaskClose();
    /* --- wave resources: WAVEPACK + music\29.mus (src: FUN_004098b0) --- */
    snprintf(path, sizeof(path), "%s\\BIN_WAVEPACK.bin", binDir);
    g_wavepackTab = ReadWhole(path, &g_wavepackLen);
    snprintf(path, sizeof(path), "%s\\29.mus", musDir);
    g_music29 = ResOpen(path, 0);
    LogRaw("Prepare wave resources");
    if (g_wavepackTab && g_music29)
        Init_SfxTable(g_wavepackTab, g_wavepackLen, g_music29->view, g_music29->size);
    /* --- bmp resources: BMPPACK (src: FUN_004099d0) --- */
    snprintf(path, sizeof(path), "%s\\BIN_BMPPACK.bin", binDir);
    g_bmppackTab = ReadWhole(path, &g_bmppackLen);
    LogRaw("Prepare bmp resources");
    if (g_bmppackTab) Init_SpriteTable(g_bmppackTab, g_bmppackLen);
    /* --- third pack: SOUNDINF (src: FUN_00420f10) --- */
    snprintf(path, sizeof(path), "%s\\BIN_SOUNDINF.bin", binDir);
    u32 sl = 0;
    u8 *si = ReadWhole(path, &sl);
    LogRaw("Prepare arif.mas.");
    if (si) Init_DifficultyTable(si, sl);
    free(si);
    /* src: FUN_0040bb70 — trig table + fade BSS default, called once after
     * the resource tables are up and before the D3D context/menu. */
    R3D_Init();
}

static void D3dxContextSection(void) {
    LogHead("====== CREATING D3DX CONTEXT =======");
    LogRaw(g_devcfg[g_devSel].isHW ? "Hardware Mode" : "Software Mode");
    /* src: the ctx ladder's backbuffer = our 16bpp fb + 32bpp present DIB */
    if (Win_AllocFrameBuffer() != 0) {
        LogRaw("Creating context 16 bpp, 16 bz, 1 back-buff - FAILED");
        exit(1);
    }
    LogF("Creating context %lu bpp, 16 bz, 1 back-buff - OK\n", (unsigned long)16);
    LogRaw("Getting Interfaces");
    LogF("\nSelected Device Info:\n");
    LogF("Driver = gdi32.dll\n");            /* headless shim target                   */
    LogF("Description = %s\n", g_devcfg[g_devSel].desc);
    LogF("VendorID = 0\nDeviceID = 0\nSubSysID = 0\nRevision = 0\nWHQLLevel = 0\n");
    MEMORYSTATUSEX ms; memset(&ms, 0, sizeof(ms)); ms.dwLength = sizeof(ms);
    GlobalMemoryStatusEx(&ms);
    LogF("\nVideo Memory :\nTotal = %lld\nFree = %lld\n",
         (long long)ms.ullTotalPhys, (long long)ms.ullAvailPhys);
    LogF("Video Memory for textures:\nTotal = %lld\nFree = %lld\n",
         (long long)ms.ullTotalPhys / 2, (long long)ms.ullAvailPhys / 2);
    LogF("\nGet D3DCAPS\nBlending supported\n");
    LogRaw("Creating Vertex Buffer - OK");
    LogRaw("Setting Render States");
    LogRaw("Creating Texture Surfaces - OK");
    LogRaw("Creating Buf.Texture Surfaces - OK");
}

static void DirectSoundSection(void) {
    /* src: FUN_00409b70 Sound_Initialize — real DirectSound ladder (mode1
     * writeprimary -> mode2 exclusive), streamer thread starts inside. */
    LogF("\n--- DIRECT SOUND INITIALISATION --- \n");
    /* Headless boot smoke never opens DirectSound: it runs unattended in
     * build.bat and must not play the startup jingle/track through the
     * developer's speakers.  Normal launches take the full path below. */
    if (getenv("AIRX_BOOT_SMOKE")) {
        LogRaw("headless smoke: DirectSound init skipped");
        return;
    }
    Sound_Initialize();
}

/* ---------------------------------------------- GameAllInit (m-modules) --
 * The original 12 entity builders (m11) and sky init (m12) are run through
 * WheelMesh_Build/Sky_Init when the menu or game first needs them, and the
 * HUD layout tables (m13) are computed directly by hud.c; the remaining
 * init-side work is performed here at the matching point in the sequence. */
static void Stub_TableWiring(void)      { /* src: FUN_00420c50/FUN_0041ce20/FUN_004130e0/FUN_0040e040 — pointer aliases for the original fixed buffers */ }
static void Stub_RegValidation(void)    { /* src: RegValidation — original registration-string descramble (no port consumer) */ }
static void Stub_DifficultyDone(void)   { /* src: Init_DifficultyTable — loaded in PrepareResources from BIN_SOUNDINF.bin */ }
static void Stub_MiscSetup4(void)       { /* src: FUN_00420ee0 — GameInf_Load already ran above */ }
static void Stub_PhysicsConsts(void)    { /* src: m5 volume multipliers — applied above from g_sfxVol/g_optValue */ }
static void Stub_Module6(void)          { Sfx_BindNames(); /* src: FUN_00420f60 + FUN_0040aac0 */ }
static void Stub_Module7(void)          { /* src: FUN_0040db10 — original 2D text/line table; port draws HUD directly */ }
static void Stub_ScreenBuffers(void)    { /* src: FUN_0040bc10(640,480) — Win_AllocFrameBuffer already sized the viewport */ }
static void Stub_CameraParams(void)     { R3D_Light(0.7853982f, -0.7853982f, 0.8f, 0.2f); /* src: FUN_0040de50(pi/4,-pi/4,.8,.2) */ }
static void Stub_Module10a(void)        { /* src: FUN_0041cf60 + FUN_0041df90 — precomputed original HUD/menu coordinate tables; port derives layout per draw */ }
static void Stub_EntityCtors(void)      { /* src: m11 12 mesh builders — WheelMesh_Build builds bands/rail/arms/exhibits/scenery, game builders build gameplay meshes */ }
static void Stub_Module12(void)         { /* src: FUN_00412f00 = Sky_Init; invoked by WheelMesh_Build */ }
static void Stub_Module13(void)         { /* src: FUN_00421fa0 — HUD layout globals; handled by hud.c layout */ }
static void Stub_TimingInit(void)       { /* src: m14 Sleep(800) + FUN_0040a090(pi,1.5,0.1); listener init done below, no startup sleep in port */ }
static void Stub_Module15(void)         { Music_SetTrack(0, 0.0005f); /* src: FUN_0040af00(0, 0x3a03126f) */ }

static void GameAllInit(void) {
    /* src: FUN_00408e60 + FUN_00408e90 — seed the shared LCG from tick time */
    {
        DWORD t = GetTickCount();
        int n = (int)(((t >> 8) & 0x3f) + 0xd);
        while (n-- > 0) Sound_Rand();
    }
    /* src: FUN_00420ee0 + GameAllInit 22629-22637 — gameinf.bin load and
     * the two sound-master rows derived from sliders 2/3. */
    GameInf_Load();
    Sfx_SetMasterVolume(g_sfxVol == 0.0f ? 0.0f : g_sfxVol * 0.00075f + 0.25f);
    Music_SetMasterVolume(g_optValue == 0.0f ? 0.0f : g_optValue * 0.00075f + 0.25f);

    /* marker prints are plain lines in the original initlog ("m1".."m15") */
    static const struct { int m; void (*fn)(void); } STEPS[] = {
        {1,  Stub_TableWiring},
        {2,  Stub_RegValidation},
        {3,  Stub_DifficultyDone},
        {4,  Stub_MiscSetup4},
        {5,  Stub_PhysicsConsts},
        {6,  Stub_Module6},
        {7,  Stub_Module7},
        {8,  Stub_ScreenBuffers},
        {9,  Stub_CameraParams},
        {10, Stub_Module10a},
        {11, Stub_EntityCtors},
        {12, Stub_Module12},
        {13, Stub_Module13},
        {14, Stub_TimingInit},
        {15, Stub_Module15},
    };
    for (unsigned i = 0; i < sizeof(STEPS) / sizeof(STEPS[0]); i++) {
        char b[16];
        snprintf(b, sizeof(b), "m%d", STEPS[i].m);
        LogRaw(b);
        STEPS[i].fn();
    }
    /* GameAllInit tail (22675-22689): listener state, music balance/queue,
     * optional startup jingle, and the scene fade reset to 1.0f. */
    Sound_ListenerInit(3.1415927f, 1.5f, 0.1f);
    Music_SetBalance(1.0f, 1.0f);
    if (g_optToggle != 0) SfxPlay(0x1a);
    R3D_SetFade(1.0f);
    /* post-m15 tail: FUN_00411df0 (the menu wheel) runs via main() right
     * after GameAllInit; FUN_00420ec0 persists gameinf when it returns. */
}
/* the original section logs exactly m1..m15; "m0" is written later by the
 * window-activate cycle in WinMain (simulated at end of main until C.3). */

static int DirHasFile(const char *dir, const char *name) {
    char p[MAX_PATH * 2];
    FILE *f;
    if (!dir || !dir[0]) return 0;
    snprintf(p, sizeof(p), "%s\\%s", dir, name);
    f = fopen(p, "rb");
    if (!f) return 0;
    fclose(f);
    return 1;
}

int main(int argc, char **argv) {
    static char binBuf[MAX_PATH + 64], musBuf[MAX_PATH + 64];
    char exePath[MAX_PATH], exeDir[MAX_PATH], probe[MAX_PATH + 64];
    const char *binDir = 0, *musDir = 0;
    int i;

    /* Asset folder lookup.  Explicit argv wins; otherwise keep the original
     * development-relative paths first, then look for assets/bin and
     * assets/music relative to the working directory or the executable so a
     * packaged build runs by double-clicking it. */
    exeDir[0] = 0;
    if (GetModuleFileNameA(0, exePath, MAX_PATH) > 0) {
        char *slash = strrchr(exePath, '\\');
        if (!slash) slash = strrchr(exePath, '/');
        if (slash) { *slash = 0; snprintf(exeDir, sizeof(exeDir), "%s", exePath); }
    }
    if (argc > 1) {
        binDir = argv[1];
    } else {
        static const char *const binCands[] = {
            "..\\..\\analysis\\assets\\bin", "assets\\bin",
            "..\\assets\\bin", "..\\..\\assets\\bin", 0
        };
        for (i = 0; binCands[i]; i++) {
            if (DirHasFile(binCands[i], "BIN_WAVEPACK.bin")) { binDir = binCands[i]; break; }
        }
        if (!binDir && exeDir[0]) {
            snprintf(probe, sizeof(probe), "%s\\assets\\bin", exeDir);
            if (DirHasFile(probe, "BIN_WAVEPACK.bin")) {
                snprintf(binBuf, sizeof(binBuf), "%s", probe);
                binDir = binBuf;
            } else {
                snprintf(probe, sizeof(probe), "%s\\..\\assets\\bin", exeDir);
                if (DirHasFile(probe, "BIN_WAVEPACK.bin")) {
                    snprintf(binBuf, sizeof(binBuf), "%s", probe);
                    binDir = binBuf;
                }
            }
        }
        if (!binDir) binDir = "..\\..\\analysis\\assets\\bin";
    }
    if (argc > 2) {
        musDir = argv[2];
    } else {
        static const char *const musCands[] = {
            "..\\..\\original\\music", "assets\\music",
            "..\\assets\\music", "..\\..\\assets\\music", 0
        };
        for (i = 0; musCands[i]; i++) {
            if (DirHasFile(musCands[i], "29.mus")) { musDir = musCands[i]; break; }
        }
        if (!musDir && exeDir[0]) {
            snprintf(probe, sizeof(probe), "%s\\assets\\music", exeDir);
            if (DirHasFile(probe, "29.mus")) {
                snprintf(musBuf, sizeof(musBuf), "%s", probe);
                musDir = musBuf;
            } else {
                snprintf(probe, sizeof(probe), "%s\\..\\assets\\music", exeDir);
                if (DirHasFile(probe, "29.mus")) {
                    snprintf(musBuf, sizeof(musBuf), "%s", probe);
                    musDir = musBuf;
                }
            }
        }
        if (!musDir) musDir = "..\\..\\original\\music";
    }

    LogInit(AIRX_VERSION_STR);
    time_t t = time(0);
    struct tm *lt = localtime(&t);
    char dbuf[64];
    strftime(dbuf, sizeof(dbuf), "%a %b %d %H:%M:%S %Y", lt);
    LogF("%s\n\n", dbuf);

    SysInfoSection();
    EnumerateHeadless();

    /* settings: original LoadSettings runs before the START DIALOG */
    LoadSettings();
    g_resW = g_devcfg[g_devSel].selW ? g_devcfg[g_devSel].selW : 640;
    g_resH = g_devcfg[g_devSel].selH ? g_devcfg[g_devSel].selH : 480;
    StartDialogSection();

    PrepareResources(binDir, musDir);
    D3dxContextSection();
    DirectSoundSection();

    LogHead("==== START GAME =====");
    GameAllInit();
    /* the menu wheel (FUN_00411df0) is the first interactive screen: the
     * WndProc writes the activate cycle right after m15 ("deactivating"/
     * "activating" + first-"m0"), and the wheel runs until ESC->Napusti. */
    MenuWheel_Run();
    LogRaw("==== EXIT GAME =====");
    LogRaw("");

    /* persist state like the original engine (FUN_00420ec0 after menu) */
    GameInf_Save();
    SaveSettings();
    HighScore_Save();

    LogHead("==== SHUTDOUN =====");
    LogRaw("Release txr surfaces");
    LogRaw("Release DD objects");
    Sound_Shutdown();    /* src: FUN_00409b10 + FUN_0040ad60 release chain */
    LogRaw("Release DirectSound objects");
    LogRaw("D3DX Uninitialize");
    LogRaw("Release resources");
    LogRaw("DestroyWindow");
    Win_Destroy();       /* frees fb/DIB/blit attachments */

    LogDone();

    /* console summary */
    printf("boot ok: sprites=%d sfx=%d difficulty-dwords=%d res=%lux%lu dev=%lu/%lu\n",
           g_spriteCount, g_sfxCount, (int)(DIFF_DWORDS),
           (unsigned long)g_resW, (unsigned long)g_resH,
           (unsigned long)g_devCount, (unsigned long)g_devSel);
    return 0;
}
