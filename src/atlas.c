/* atlas.c — D3DX texture-slot shim (src: FUN_004055c0 / FUN_004219d0 /
 * FUN_00421ea0). The slot pixel buffers stand in for the D3DX texture
 * surfaces; MenuWheel_Run's FxClose and the sub-screen entries' FxOpen fill
 * them exactly like the original binders.
 */
#include <string.h>
#include <math.h>
#include "atlas.h"
#include "assets_bmppack.h"
#include "globals.h"
#include "sound.h"

/* slot dimensions — src: size table at DAT_0043C040 {64,64,64,256,256} */
static const u32 s_w[ATLAS_SLOTS] = { 64, 64, 64, 256, 256 };
static const u32 s_h[ATLAS_SLOTS] = { 64, 64, 64, 256, 256 };
static u16 s_tex[ATLAS_SLOTS][256 * 256];   /* slots 0..2 only use 64*64 */
static u32 s_version;                       /* bumps on every slot write   */

/* src: FUN_00409a50 SpriteFind — value compare on the 4-byte name dword */
static const AirxPackRec *PackFind(u32 name)
{
    int i;
    for (i = 0; i < g_packCount; i++) {
        if (g_packRecs[i].name == name) {
            return &g_packRecs[i];
        }
    }
    return 0;
}

void Atlas_BindRecord(u32 name, int slot, int x, int y)  /* src: FUN_004055c0 */
{
    const AirxPackRec *sp;
    const SpriteRec *sr = 0;
    const u8 *src = 0;
    u16 *dst;
    u32 tw, sw = 0, sh = 0, row, col;
    int j, i;

    if (slot < 0 || slot >= ATLAS_SLOTS) {
        return;
    }
    sp = PackFind(name);
    if (sp != 0) {
        sw = sp->w;
        sh = sp->h;
        src = &g_packBlob[sp->off];
    } else {
        /* src: FUN_00409a50 SpriteFind scans the live Init_SpriteTable
         * array; g_packRecs is the generated subset, so fall back to the
         * runtime table for sprites the generator omitted (lvel, vrzv...). */
        for (i = 0; i < g_spriteCount; i++) {
            u32 nm;
            memcpy(&nm, g_sprites[i].name, 4);
            if (nm == name) {
                sr = &g_sprites[i];
                break;
            }
        }
        if (sr == 0) {
            return;     /* src: lookup failure skips just this record */
        }
        sw = sr->w;
        sh = sr->h;
        src = sr->payload;
    }
    tw = s_w[slot];
    /* src: row copy into the locked texture stride tw*2 (no clip in the
     * original; D3DX texture lock clamps — we clip the same way) */
    for (row = 0; row < sh; row++) {
        if (y + (int)row < 0 || y + (int)row >= (int)s_h[slot]) {
            continue;
        }
        dst = &s_tex[slot][(u32)(y + (int)row) * tw];
        for (col = 0; col < sw; col++) {
            j = x + (int)col;
            if (j < 0 || j >= (int)tw) {
                continue;
            }
            dst[j] = (u16)(src[(row * sw + col) * 2] |
                           (src[(row * sw + col) * 2 + 1] << 8));
        }
    }
    s_version++;
}

void Atlas_BindList(const u32 *recs)   /* src: FUN_004055c0 record walk */
{
    while (*recs != 0) {
        Atlas_BindRecord(recs[0], (int)recs[1], (int)recs[2], (int)recs[3]);
        recs += 4;
    }
}

/* src: FUN_004219d0 — the menu binder. Record order and coordinates are the
 * decompiled locals. The two terrain records carry RUNTIME names in the
 * original (src: DAT_005b21b4 -> slot 0, DAT_005b049c -> slot 1, set by the
 * gameinf.bin load); until that port lands these are the embedded terrain /
 * sky snaps. The 0-name terminator must stay LAST (the walk stops on it). */
static const u32 s_menuList[] = {
    0x766F6C39u, 0, 0,    0,       /* terrain "9lov" teal blobs -> slot 0 */
    0x736B3032u, 1, 0,    0,       /* sky "20ks" blue clouds   -> slot 1 */
    0x74656D70u, 3, 0,    0x9c,    /* "pmet" black bar -> slot 3 (0,156)    */
    0x666E7432u, 4, 0,    0,       /* "2tnf" font       -> slot 4 (0,0)     */
    0x62616C6Cu, 3, 0,    0,       /* "llab" ball       -> slot 3 (0,0)     */
    0x786F6E69u, 3, 0x20, 0,       /* "inox"            -> slot 3 (32,0)    */
    0x73706565u, 3, 0,    0x20,    /* "eeps" spee       -> slot 3 (0,32)    */
    0x6D6F6E79u, 3, 0x20, 0x20,    /* "ynom" mony       -> slot 3 (32,32)   */
    0x61616161u, 3, 0x40, 0,       /* "aaaa"            -> slot 3 (64,0)    */
    0x72727272u, 3, 0x40, 0x20,    /* "rrrr"            -> slot 3 (64,32)   */
    0x6D313031u, 3, 0x80, 0,       /* "101m" Igraj igru  -> slot 3 (128,0)  */
    0x6D313032u, 3, 0x80, 0x18,    /* "201m" Opcije      -> slot 3 (128,24) */
    0x6D313033u, 3, 0x80, 0x30,    /* "301m" Rezultati   -> slot 3 (128,48) */
    0x6D313034u, 3, 0x80, 0x48,    /* "401m" Informacije -> slot 3 (128,72) */
    0x6D313036u, 3, 0x80, 0x78,    /* "601m" Izlaz       -> slot 3 (128,120)*/
    0x6D696C6Bu, 3, 0x80, 0x90,    /* "klim" old Milka banner -> slot 3 (128,144) */
    0x6F67616Cu, 3, 0,    0xD0,    /* "logo" RealArcade corner logo -> slot 3 (0,208) */
    0
};

/* src: FUN_00421ea0 — the sub-screen binder: terrain pair + pmet @ (0,92)
 * (note the different pmet y vs the menu binder) + font + the four small
 * sprites; no label strips. Runtime terrain names stand-in as above. */
static const u32 s_screenList[] = {
    0x766F6C34u, 0, 0,    0,       /* terrain snap "4lov" -> slot 0 (src: DAT_005b21b4) */
    0x736B3031u, 1, 0,    0,       /* sky snap "10ks"    -> slot 1 (src: DAT_005b049c) */
    0x74656D70u, 3, 0,    0x5c,   /* "pmet" -> slot 3 (0,92)  */
    0x666E7432u, 4, 0,    0,      /* "2tnf" -> slot 4 (0,0)   */
    0x62616C6Cu, 3, 0,    0,      /* "llab" -> slot 3 (0,0)   */
    0x786F6E69u, 3, 0x20, 0,      /* "inox" -> slot 3 (32,0)  */
    0x73706565u, 3, 0,    0x20,   /* "eeps" -> slot 3 (0,32)  */
    0x6D6F6E79u, 3, 0x20, 0x20,   /* "ynom" -> slot 3 (32,32) */
    0
};

/* src: FUN_00421bf0 — the Opcije binder list (18 records + the dynamic
 * terrain/sky pair). Adds the six label strips (402m/102m/202m/502m/602m/
 * 302m), the 201m title, the on/off icons ("++no"/"+ffo") and the milka
 * banner; all UI sprites land in slot 3. */
static const u32 s_optionsList[] = {
    0x766F6C34u, 0, 0,    0,       /* terrain snap "4lov" -> slot 0 (src: DAT_005b21b4) */
    0x736B3031u, 1, 0,    0,       /* sky snap "10ks"    -> slot 1 (src: DAT_005b049c) */
    0x74656D70u, 3, 0,    0x9c,   /* "pmet" (0,156)  */
    0x666E7432u, 4, 0,    0,      /* "2tnf" (0,0)    */
    0x62616C6Cu, 3, 0,    0,      /* "llab" (0,0)    */
    0x786F6E69u, 3, 0x20, 0,      /* "inox" (32,0)   */
    0x73706565u, 3, 0,    0x20,   /* "eeps" (0,32)   */
    0x6D6F6E79u, 3, 0x20, 0x20,   /* "ynom" (32,32)  */
    0x61616161u, 3, 0x40, 0,      /* "aaaa" (64,0)   */
    0x72727272u, 3, 0x40, 0x20,   /* "rrrr" (64,32)  */
    0x6D323035u, 3, 0x80, 0x60,   /* "502m" (128,96)  */
    0x6D323036u, 3, 0x80, 0x78,   /* "602m" (128,120) */
    0x6D323034u, 3, 0,    0x40,   /* "402m" (0,64)    */
    0x6D323031u, 3, 0,    0x58,   /* "102m" (0,88)    */
    0x6D323032u, 3, 0,    0x70,   /* "202m" (0,112)   */
    0x6D323033u, 3, 0,    0x88,   /* "302m" (0,136)   */
    0x6D313032u, 3, 0x80, 0x18,   /* "201m" (128,24)  */
    0x6F6E2B2Bu, 3, 0x80, 0x30,   /* "++no" (128,48)  */
    0x6F66662Bu, 3, 0xA8, 0x30,   /* "+ffo" (168,48)  */
    0x6D696C6Bu, 3, 0x80, 0x90,   /* "kilm" (128,144) */
    0
};

/* src: FUN_00420d40 — least-used picker over the eight menu theme records
 * at DAT_0043e4a8 (sky, terrain, overlay), with per-record counters at
 * DAT_0043e4b4. Walks cyclically starting at record 1 and stops on the
 * (rand&7)+1-th minimum-counter record. Every screen binder calls this. */
static const u32 s_menuThemePick[8][3] = {
    { 0x736B7933u, 0x766F6C34u, 0 },  /* 3yks / 4lov */
    { 0x736B3031u, 0x766F6C32u, 0 },  /* 10ks / 2lov */
    { 0x736B3031u, 0x766F6C30u, 0 },  /* 10ks / 0lov */
    { 0x736B3032u, 0x766F6C32u, 0 },  /* 20ks / 2lov */
    { 0x736B3032u, 0x766F6C39u, 0 },  /* 20ks / 9lov */
    { 0x736B7937u, 0x30303532u, 0 },  /* 7yks / 2500 */
    { 0x736B7937u, 0x30303439u, 0 },  /* 7yks / 9400 */
    { 0x736B7933u, 0x30303037u, 0 }   /* 3yks / 7000 */
};
static u32 s_menuThemeCount[8];
static u32 s_pickTerrain, s_pickSky;
static u32 s_menuDyn[sizeof(s_menuList) / sizeof(s_menuList[0])];
static u32 s_screenDyn[sizeof(s_screenList) / sizeof(s_screenList[0])];
static u32 s_optionsDyn[sizeof(s_optionsList) / sizeof(s_optionsList[0])];

static void PickMenuTheme(void) {
    u32 minv = 1000, r, matched = 0;
    int i = 0;
    for (i = 0; i < 8; i++)
        if (s_menuThemeCount[i] < minv) minv = s_menuThemeCount[i];
    i = 0;
    r = Sound_Rand();
    for (;;) {
        if (++i == 8) i = 0;
        if (minv != s_menuThemeCount[i]) continue;
        if (++matched >= (r & 7u) + 1u) break;
    }
    s_menuThemeCount[i]++;
    s_pickTerrain = s_menuThemePick[i][1];
    s_pickSky = s_menuThemePick[i][0];
}

static const u32 *PickAndFill(const u32 *tmpl, u32 *dst, unsigned words) {
    PickMenuTheme();
    memcpy(dst, tmpl, (unsigned)words * sizeof(u32));
    dst[0] = s_pickTerrain;   /* terrain -> slot 0 */
    dst[4] = s_pickSky;       /* sky     -> slot 1 */
    return dst;
}

const u32 *Menu_Atlas_List(void)    /* src: FUN_004219d0 */
{
    return PickAndFill(s_menuList, s_menuDyn,
                       (unsigned)(sizeof(s_menuDyn) / sizeof(u32)));
}
const u32 *Screen_Atlas_List(void)  /* src: FUN_00421ea0 */
{
    return PickAndFill(s_screenList, s_screenDyn,
                       (unsigned)(sizeof(s_screenDyn) / sizeof(u32)));
}
const u32 *Options_Atlas_List(void) /* src: FUN_00421bf0 */
{
    return PickAndFill(s_optionsList, s_optionsDyn,
                       (unsigned)(sizeof(s_optionsDyn) / sizeof(u32)));
}

/* src: the 12 theme records at DAT_0043e528 {sky, terrain, overlay, count}. */
static const u32 s_themeList[12][3] = {
    { 0x30303334u, 0x74737431u, 0x30303537u },  /* 0: 4300, 1tst, 7500 */
    { 0x766F6C33u, 0x74737432u, 0x30323132u },  /* 1: 3lov, 2tst, 2120 */
    { 0x736B7937u, 0x74737433u, 0x30303037u },  /* 2: 7yks, 3tst, 7000 */
    { 0x766F6C39u, 0x74737434u, 0x30323134u },  /* 3: 9lov, 4tst, 4120 */
    { 0x736B7933u, 0x74737438u, 0x30303430u },  /* 4: 3yks, 8tst, 0400 */
    { 0x766F6C32u, 0x30323035u, 0x30313137u },  /* 5: 2lov, 5020, 7110 */
    { 0x736B3032u, 0x30323035u, 0x30303331u },  /* 6: 20ks, 5020, 1300 */
    { 0x766F6C30u, 0x30323132u, 0x30303439u },  /* 7: 0lov, 2120, 9400 */
    { 0x736B3031u, 0x30303532u, 0x30303537u },  /* 8: 10ks, 2500, 7500 */
    { 0x766F6C34u, 0x30313036u, 0x30323137u },  /* 9: 4lov, 6010, 7120 */
    { 0x736B7937u, 0x30303331u, 0x30303439u },  /* 10: 7yks, 1300, 9400 */
    { 0x736B3031u, 0x74737434u, 0x30313137u }   /* 11: 10ks, 4tst, 7110 */
};

void Atlas_BindGameThemeAssets(u32 sky, u32 terrain, u32 overlay)
{
    Atlas_BindRecord(terrain, 0, 0, 0);
    Atlas_BindRecord(sky, 1, 0, 0);
    Atlas_BindRecord(overlay, 2, 0, 0);
}

void Atlas_BindGameTheme(int idx)   /* src: FUN_00421170 texture half */
{
    if (idx < 0 || idx >= 12) {
        idx = 6;
    }
    Atlas_BindGameThemeAssets(s_themeList[idx][0], s_themeList[idx][1],
                              s_themeList[idx][2]);
}

/* white radial billboard glow (soft disc). The original entity glows are
 * lathe/Band meshes; our raster path has no alpha, so a black-keyed
 * graduated disc gives the same rounded falloff. */
void Atlas_MakeGlow(int slot, int x, int y, int size)
{
    int px, py;
    if (slot < 0 || slot >= ATLAS_SLOTS || size <= 0) {
        return;
    }
    for (py = 0; py < size; py++) {
        for (px = 0; px < size; px++) {
            float dx = ((float)px + 0.5f) * 2.0f / (float)size - 1.0f;
            float dy = ((float)py + 0.5f) * 2.0f / (float)size - 1.0f;
            float d = sqrtf(dx * dx + dy * dy);
            int v = 0;
            if (d < 1.0f) {
                float a = 1.0f - d;
                a = a * a;
                v = (int)(a * 255.0f + 0.5f);
                if (v > 255) { v = 255; }
            }
            if (x + px >= 0 && x + px < (int)s_w[slot] &&
                y + py >= 0 && y + py < (int)s_h[slot]) {
                s_tex[slot][(u32)(y + py) * s_w[slot] + (u32)(x + px)] =
                    (u16)(((v >> 3) << 11) | ((v >> 2) << 5) | (v >> 3));
            }
        }
    }
    s_version++;
}

const u16 *Atlas_Get(int slot, u32 *w, u32 *h)
{
    if (slot < 0 || slot >= ATLAS_SLOTS) {
        return 0;
    }
    if (w) { *w = s_w[slot]; }
    if (h) { *h = s_h[slot]; }
    return s_tex[slot];
}

/* Monotonic counter used by the rasterizer to keep its RGB8 plane cache in
 * sync with the slot pixels. */
u32 Atlas_Version(void)
{
    return s_version;
}
