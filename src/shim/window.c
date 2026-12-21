/* window.c — C.3/C.4: real window + framebuffer + frame-pump shim.
 * src mapping:
 *   FUN_00409200 CreateGameWindow — class "AIRXONIX" + CreateWindowExA
 *   WndProc — WM_ACTIVATE logs "deactivating"/"activating" and sets the
 *             re-activate pending flag (DAT_0044b4e4 analog); keys feed the
 *             state array EFAY_0044b3b4 analog via OnKeyStateDown/Up.
 *   MsgPump (FUN_00409780) — drained inside Win_Frame each frame.
 *   FramePump_BeginScene (FUN_00405c60) — Win_Frame: pump, reactivation
 *             Sleep(300)+log, "BeginScene ok" -> 1; quit pending -> 0.
 *   FUN_00405cf0 EndScene/present — Win_EndScene: BitBlt the framebuffer.
 * Framebuffer: native-resolution 16bpp RGB565 top-down DIB (CreateDIBSection,
 * BI_BITFIELDS); the rasterizer and 2D drawing write straight into it and GDI
 * presents it 1:1, so the full client resolution is rendered natively.
 */
#include <windows.h>
#include <mmsystem.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "window.h"
#include "render3d.h"
#include "globals.h"
#include "log.h"
#include "input.h"
#include "sound.h"

static HWND    s_hwnd = 0;
static u16    *s_fb16 = 0;        /* internal backbuffer (RGB565 DIB)     */
static HBITMAP s_hbmp = 0;
static HDC     s_hdcMem = 0;
static HDC     s_hdcWin = 0;
static u32     s_w = 0, s_h = 0;       /* internal render size            */
static u32     s_clientW = 0, s_clientH = 0; /* actual client area         */
static int     s_quit = 0;
static int     s_reactPending = 0;   /* DAT_0044b4e4 analog */
static int     s_fullscreen = 0;
static int     s_savedMaximized = 0;
static LONG    s_savedStyle = 0;
static RECT    s_savedRect;
static ULONGLONG s_nextFrame = 0;

static const u32 s_resModes[][2] = {
    { 640, 480 }, { 800, 600 }, { 1024, 768 }, { 1280, 960 }, { 1600, 1200 }
};
static int s_resIndex = 0;

static void Win_ToggleFullscreen(void);
static void Win_CycleRenderSize(void);

/* --------------------------------------------------------------- WndProc */
static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_ACTIVATE: {                    /* src: the activate cycle */
        int active = (LOWORD(w) != WA_INACTIVE) ? 1 : 0;
        LogRaw(active ? "activating" : "deactivating");
        if (active) {                      /* first activation prints "m0" */
            static int s_firstActivate = 1;
            if (s_firstActivate) { s_firstActivate = 0; LogRaw("m0"); }
            Sound_Resume();                /* src: FUN_0040a040 pump resume */
        } else {
            s_reactPending = 1;            /* src: DAT_0044b4e4 = 1        */
            Sfx_PauseRequested();          /* src: MsgPump 0x1c analog     */
        }
        return 0;
    }
    /* src: the WndProc key path feeds DAT_0044b3b4 + the key ring */
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        if (w == VK_F11 ||
            (w == VK_RETURN && (GetKeyState(VK_MENU) & 0x8000) != 0)) {
            Win_ToggleFullscreen();
            return 0;
        }
        if (w == VK_F10) {
            Win_CycleRenderSize();
            return 0;
        }
        OnKeyStateDown((u32)w);
        return 0;
    case WM_KEYUP:
    case WM_SYSKEYUP:
        OnKeyStateUp((u32)w);
        return 0;
    case WM_SIZE:
        if (w != SIZE_MINIMIZED) {
            s_clientW = (u32)LOWORD(l);
            s_clientH = (u32)HIWORD(l);
            InvalidateRect(h, 0, FALSE);
        }
        return 0;
    case WM_GETMINMAXINFO: {
        MINMAXINFO *mm = (MINMAXINFO *)l;
        mm->ptMinTrackSize.x = 320;
        mm->ptMinTrackSize.y = 240;
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_SETCURSOR: {                   /* the game hid the cursor in-client */
        static int s_cursorHidden = 0;
        if (LOWORD(l) == HTCLIENT) {
            if (!s_cursorHidden) { ShowCursor(FALSE); s_cursorHidden = 1; }
            return 1;
        }
        if (s_cursorHidden) { ShowCursor(TRUE); s_cursorHidden = 0; }
        break;
    }
    case WM_PAINT: {                       /* frame pump redraws; invalidate here */
        PAINTSTRUCT ps;
        BeginPaint(h, &ps);
        EndPaint(h, &ps);
        return 0;
    }
    /* Standard WM_PRINT support: lets a test harness read the rendered frame
     * straight from the DIB even while the window is minimized or on another
     * desktop.  No effect on normal play. */
    case WM_PRINT:
    case WM_PRINTCLIENT: {
        HDC dc = (HDC)w;
        if (s_hdcMem && s_fb16 && s_w && s_h) {
            BitBlt(dc, 0, 0, (int)s_w, (int)s_h, s_hdcMem, 0, 0, SRCCOPY);
        }
        return 0;
    }
    case WM_CLOSE:   DestroyWindow(h);  return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcA(h, m, w, l);
}

/* src: FUN_00409200 CreateGameWindow ------------------------------------- */
int Win_Create(void) {
    WNDCLASSA wc;
    memset(&wc, 0, sizeof(wc));
    wc.style = CS_OWNDC;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = GetModuleHandleA(0);
    wc.hIcon = 0;
    wc.hCursor = LoadCursorA(0, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wc.lpszClassName = "AIRXONIX";
    if (!RegisterClassA(&wc)) { LogLastErrorSet("RegisterClassA"); return -1; }
    SetProcessDPIAware();
    timeBeginPeriod(1);
    RECT rc;
    DWORD style = WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX |
                  WS_THICKFRAME | WS_MAXIMIZEBOX;
    rc.left = 0; rc.top = 0;
    rc.right = (LONG)g_resW; rc.bottom = (LONG)g_resH;
    AdjustWindowRect(&rc, style, FALSE);
    s_hwnd = CreateWindowExA(0, wc.lpszClassName, "AirXonix",
                             style,
                             CW_USEDEFAULT, CW_USEDEFAULT,
                             rc.right - rc.left, rc.bottom - rc.top,
                             0, 0, wc.hInstance, 0);
    if (!s_hwnd) { LogLastErrorSet("CreateWindowExA"); return -1; }
    s_clientW = g_resW; s_clientH = g_resH;
    s_savedStyle = style;
    for (int i = 0; i < (int)(sizeof(s_resModes) / sizeof(s_resModes[0])); i++) {
        if (s_resModes[i][0] == g_resW && s_resModes[i][1] == g_resH) {
            s_resIndex = i;
            break;
        }
    }
    /* NOTE: no ShowWindow here — the original activated the window when the
     * message pump began, which is why the activate cycle appears AFTER m15
     * in initlog.txt. Win_Frame shows it. */
    return 0;
}

/* D3DX context ladder analog: fb + present DIB --------------------------- */
static void Win_ReleaseBuffers(void) {
    if (s_hdcMem) { DeleteDC(s_hdcMem); s_hdcMem = 0; }
    if (s_hbmp)   { DeleteObject(s_hbmp); s_hbmp = 0; }   /* fb bits go with it */
    s_fb16 = 0;
}

/* Native render target: 16bpp RGB565 DIB that the rasterizer writes into
 * directly.  GDI presents it 1:1, so the full client resolution is rendered
 * instead of scaling a smaller backbuffer. */
static int Win_AllocBuffers(u32 w, u32 h) {
    if (!s_hwnd) { LogLastErrorSet("no window"); return -1; }
    s_w = w; s_h = h;
    struct {
        BITMAPINFOHEADER hdr;
        DWORD masks[3];
    } bi;
    memset(&bi, 0, sizeof(bi));
    bi.hdr.biSize = sizeof(BITMAPINFOHEADER);
    bi.hdr.biWidth = (LONG)s_w;
    bi.hdr.biHeight = -(LONG)s_h;      /* top-down, matches fb indexing */
    bi.hdr.biPlanes = 1;
    bi.hdr.biBitCount = 16;
    bi.hdr.biCompression = BI_BITFIELDS;
    bi.masks[0] = 0xF800;
    bi.masks[1] = 0x07E0;
    bi.masks[2] = 0x001F;
    void *bits = 0;
    if (!s_hdcWin) s_hdcWin = GetDC(s_hwnd);
    s_hbmp = CreateDIBSection(s_hdcWin, (BITMAPINFO *)&bi, DIB_RGB_COLORS,
                              &bits, 0, 0);
    if (!s_hbmp) { LogLastErrorSet("CreateDIBSection"); return -1; }
    s_fb16 = (u16 *)bits;
    memset(s_fb16, 0, (size_t)s_w * s_h * 2);
    s_hdcMem = CreateCompatibleDC(s_hdcWin);
    SelectObject(s_hdcMem, s_hbmp);
    return 0;
}

static int Win_ResizeTarget(u32 w, u32 h) {
    if (w < 1 || h < 1) return -1;
    if (w == s_w && h == s_h && s_fb16) return 0;
    Win_ReleaseBuffers();
    if (Win_AllocBuffers(w, h) != 0) return -1;
    R3D_Viewport((int)w, (int)h);
    return 0;
}

int Win_AllocFrameBuffer(void) {
    int rc = Win_AllocBuffers(g_resW, g_resH);
    if (rc == 0) R3D_Viewport((int)g_resW, (int)g_resH);
    return rc;
}

/* Change the render resolution and resize the windowed client to match.
 * F10 cycles the original 4:3 mode list; the render target is always the
 * client size, so the present path stays a 1:1 blit. */
void Win_SetRenderSize(int w, int h) {
    if (w <= 0 || h <= 0) return;
    if ((u32)w == s_w && (u32)h == s_h && s_fb16) return;
    if (Win_ResizeTarget((u32)w, (u32)h) != 0) return;
    if (!s_fullscreen) {
        RECT rc;
        DWORD style = (DWORD)GetWindowLongPtrA(s_hwnd, GWL_STYLE);
        rc.left = 0; rc.top = 0; rc.right = w; rc.bottom = h;
        AdjustWindowRect(&rc, style, FALSE);
        SetWindowPos(s_hwnd, 0, 0, 0, rc.right - rc.left, rc.bottom - rc.top,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
}

static void Win_CycleRenderSize(void) {
    s_resIndex = (s_resIndex + 1) % (int)(sizeof(s_resModes) / sizeof(s_resModes[0]));
    g_resW = s_resModes[s_resIndex][0];
    g_resH = s_resModes[s_resIndex][1];
    Win_SetRenderSize((int)g_resW, (int)g_resH);
}

/* ------------------------------------------------- draw shims (BeginScene) */
void Win_Clear(u16 color) {
    if (!s_fb16) return;
    for (u32 i = 0; i < s_w * s_h; i++) s_fb16[i] = color;
}

void Win_DrawQuad(int x, int y, int w, int h, u16 color, float alpha) {
    if (!s_fb16 || w <= 0 || h <= 0) return;
    if (alpha < 0.0f) alpha = 0.0f;
    if (alpha > 1.0f) alpha = 1.0f;
    /* RGB565 pack of the blend color */
    int r = (color >> 11) & 0x1F, g = (color >> 5) & 0x3F, b = color & 0x1F;
    u16 base = 0;
    for (int py = y; py < y + h; py++) {
        if (py < 0 || py >= (int)s_h) continue;
        u16 *row = s_fb16 + (u32)py * s_w;
        for (int px = x; px < x + w; px++) {
            if (px < 0 || px >= (int)s_w) continue;
            if (alpha >= 1.0f) {
                row[px] = color;
            } else {
                u16 d = row[px];
                int dr = (d >> 11) & 0x1F, dg = (d >> 5) & 0x3F, db = d & 0x1F;
                int nr = (int)(dr + (r - dr) * alpha);
                int ng = (int)(dg + (g - dg) * alpha);
                int nb = (int)(db + (b - db) * alpha);
                base = (u16)((nr << 11) | (ng << 5) | nb);
                row[px] = base;
            }
        }
    }
}

/* sprite blit: BMPPACK RGB565 payload -> framebuffer (clip-aware) --------- */
void Win_DrawSprite(int idx, int dx, int dy) {
    if (!s_fb16 || idx < 0 || idx >= g_spriteCount) return;
    const SpriteRec *sp = &g_sprites[idx];
    if (!sp->payload || sp->w == 0 || sp->h == 0) return;
    for (u32 y = 0; y < sp->h; y++) {
        int py = dy + (int)y;
        if (py < 0 || py >= (int)s_h) continue;
        const u8 *src = sp->payload + y * sp->w * 2;
        u16 *dst = s_fb16 + (u32)py * s_w;
        for (u32 x = 0; x < sp->w; x++) {
            int px = dx + (int)x;
            if (px < 0 || px >= (int)s_w) continue;
            dst[px] = (u16)(src[x * 2] | (src[x * 2 + 1] << 8));  /* LE u16 */
        }
    }
}

/* scaled sprite blit: BMPPACK RGB565 payload -> framebuffer, nearest-sample.
 * BMPPACK sprites are rectangular opaque bitmaps (no alpha/colorkey), so every
 * texel is drawn; only the destination rectangle is clipped. */
void Win_DrawSpriteScaled(int idx, int dx, int dy, int dw, int dh, float alpha) {
    if (!s_fb16 || idx < 0 || idx >= g_spriteCount) return;
    const SpriteRec *sp = &g_sprites[idx];
    if (!sp->payload || sp->w == 0 || sp->h == 0 || dw <= 0 || dh <= 0) return;
    if (alpha < 0.0f) alpha = 0.0f;
    if (alpha > 1.0f) alpha = 1.0f;
    for (int py = 0; py < dh; py++) {
        int oy = dy + py;
        if (oy < 0 || oy >= (int)s_h) continue;
        u32 sy = (u32)py * sp->h / (u32)dh;
        const u8 *src = sp->payload + sy * sp->w * 2;
        u16 *dst = s_fb16 + (u32)oy * s_w;
        for (int px = 0; px < dw; px++) {
            int ox = dx + px;
            if (ox < 0 || ox >= (int)s_w) continue;
            u32 sx = (u32)px * sp->w / (u32)dw;
            u16 c = (u16)(src[sx * 2] | (src[sx * 2 + 1] << 8));  /* LE u16 */
            if (alpha >= 1.0f) {
                dst[ox] = c;
            } else {
                u16 d = dst[ox];
                int r = (c >> 11) & 0x1F, g = (c >> 5) & 0x3F, b = c & 0x1F;
                int dr = (d >> 11) & 0x1F, dg = (d >> 5) & 0x3F, db = d & 0x1F;
                dst[ox] = (u16)(((int)(dr + (r - dr) * alpha) << 11) |
                                ((int)(dg + (g - dg) * alpha) << 5) |
                                 (int)(db + (b - db) * alpha));
            }
        }
    }
}

/* texture-slot accessors for the text/atlas rasterizers */
u16 *Win_FB(void)   { return s_fb16; }
u32  Win_W(void)    { return s_fb16 ? s_w : 0; }
u32  Win_H(void)    { return s_fb16 ? s_h : 0; }

/* Aspect-fit logical UI space: the original 640x480 composition is scaled
 * uniformly and centred.  Matches R3D_Viewport's focal: S = focal/320. */
float Win_UIScale(void) {
    if (!s_w || !s_h) return 1.0f;
    float sx = (float)(s_w >> 1) / 320.0f;
    float sy = (float)(s_h >> 1) / 240.0f;
    return (sx < sy) ? sx : sy;
}
float Win_UIX(float x) {
    return (float)(s_w >> 1) + (x - 320.0f) * Win_UIScale();
}
float Win_UIY(float y) {
    return (float)(s_h >> 1) + (y - 240.0f) * Win_UIScale();
}

/* scaled textured blit from an atlas slot rect — the TLVERTEX textured-quad
 * draw of the original (nearest sampling, per-pixel alpha blend, colorkey
 * texel 0x0000 = transparent). Used by the wheel scene for the label strips
 * + banner while the mesh passes are unported. */
static void DrawAtlasRectTinted(int slot, int sx, int sy, int sw, int sh,
                                int dx, int dy, int dw, int dh, float alpha,
                                int tr, int tg, int tb) {
    u32 tw, th;
    const u16 *tex;
    int py, px, ax0, ay0, ax1, ay1;
    if (!s_fb16 || dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0) return;
    if (alpha < 0.0f) alpha = 0.0f;
    if (alpha > 1.0f) alpha = 1.0f;
    if (tr < 0) tr = 0;
    if (tg < 0) tg = 0;
    if (tb < 0) tb = 0;
    if (tr > 255) tr = 255;
    if (tg > 255) tg = 255;
    if (tb > 255) tb = 255;
    tex = Atlas_Get(slot, &tw, &th);
    if (!tex) return;
    /* clip destination window against the framebuffer */
    ax0 = dx < 0 ? -dx : 0;
    ay0 = dy < 0 ? -dy : 0;
    ax1 = dw + dx <= (int)s_w ? dw : (int)s_w - dx;
    ay1 = dh + dy <= (int)s_h ? dh : (int)s_h - dy;
    for (py = ay0; py < ay1; py++) {
        u16 *dst = s_fb16 + (u32)(dy + py) * s_w + dx;
        int syv = sy + (int)((u32)(py * sh) / (u32)dh);
        if (syv < 0 || syv >= (int)th) continue;
        const u16 *srcRow = tex + (u32)syv * tw;
        for (px = ax0; px < ax1; px++) {
            u16 c;
            int sxv = sx + (int)((u32)(px * sw) / (u32)dw);
            int r, g, b;
            if (sxv < 0 || sxv >= (int)tw) continue;
            c = srcRow[sxv];
            if (c == 0) continue;   /* src colorkey: pure black = transparent */
            r = (c >> 11) & 0x1F;
            g = (c >> 5) & 0x3F;
            b = c & 0x1F;
            if (tr != 255) r = (r * tr + 127) / 255;
            if (tg != 255) g = (g * tg + 127) / 255;
            if (tb != 255) b = (b * tb + 127) / 255;
            c = (u16)((r << 11) | (g << 5) | b);
            if (alpha >= 1.0f) {
                dst[px] = c;
            } else {
                u16 d = dst[px];
                int dr = (d >> 11) & 0x1F, dg = (d >> 5) & 0x3F, db = d & 0x1F;
                dst[px] = (u16)(((int)(dr + (r - dr) * alpha) << 11) |
                                ((int)(dg + (g - dg) * alpha) << 5) |
                                 (int)(db + (b - db) * alpha));
            }
        }
    }
}

void Win_DrawTiledBackdrop(int slot, float ux, float vy,
                           float tilesX, float tilesY, int tint)
{
    u32 tw, th, x, y;
    const u16 *tex;
    float sx, sy, du, dv, tintf;
    int t;

    if (!s_fb16) return;
    tex = Atlas_Get(slot, &tw, &th);
    if (!tex || tw == 0 || th == 0) return;
    if (tint < 0) tint = 0;
    if (tint > 255) tint = 255;
    tintf = (float)tint / 255.0f;
    {
        /* 4:3 logical canvas scaled uniformly and centred: on wide/narrow
         * windows the pattern keeps the original texel aspect and simply
         * continues seamlessly across the rest of the window. */
        float S = Win_UIScale();
        float cx = (float)(s_w >> 1), cy = (float)(s_h >> 1);
        du = tilesX / (640.0f * S);
        dv = tilesY / (480.0f * S);
        ux = ux + (320.0f + (0.5f - cx) / S) * tilesX / 640.0f;
        vy = vy + (240.0f + (0.5f - cy) / S) * tilesY / 480.0f;
        sx = ux;
        sy = vy;
    }
    for (y = 0; y < s_h; y++) {
        u16 *dst = s_fb16 + y * s_w;
        float v = sy + (float)y * dv;
        float vf = v - floorf(v);
        float fyp = vf * (float)th - 0.5f;
        float fyfl = floorf(fyp);
        float ay = fyp - fyfl;
        int iy0 = (int)fyfl;
        int iy1;
        float wy0 = 1.0f - ay, wy1 = ay;
        int y0, y1;
        iy1 = iy0 + 1;
        y0 = iy0 % (int)th; if (y0 < 0) y0 += (int)th;
        y1 = iy1 % (int)th; if (y1 < 0) y1 += (int)th;
        for (x = 0; x < s_w; x++) {
            float u = sx + (float)x * du;
            float uf = u - floorf(u);
            float fxp = uf * (float)tw - 0.5f;
            float fxfl = floorf(fxp);
            float ax = fxp - fxfl;
            int ix0 = (int)fxfl;
            int x0 = ix0 % (int)tw; if (x0 < 0) x0 += (int)tw;
            int x1 = (ix0 + 1) % (int)tw; if (x1 < 0) x1 += (int)tw;
            float wx0 = 1.0f - ax, wx1 = ax;
            u16 c00 = tex[y0 * tw + x0];
            u16 c10 = tex[y0 * tw + x1];
            u16 c01 = tex[y1 * tw + x0];
            u16 c11 = tex[y1 * tw + x1];
            float r00 = (float)((c00 >> 11) & 0x1F), g00 = (float)((c00 >> 5) & 0x3F), b00 = (float)(c00 & 0x1F);
            float r10 = (float)((c10 >> 11) & 0x1F), g10 = (float)((c10 >> 5) & 0x3F), b10 = (float)(c10 & 0x1F);
            float r01 = (float)((c01 >> 11) & 0x1F), g01 = (float)((c01 >> 5) & 0x3F), b01 = (float)(c01 & 0x1F);
            float r11 = (float)((c11 >> 11) & 0x1F), g11 = (float)((c11 >> 5) & 0x3F), b11 = (float)(c11 & 0x1F);
            float r = (r00 * wx0 + r10 * wx1) * wy0 + (r01 * wx0 + r11 * wx1) * wy1;
            float g = (g00 * wx0 + g10 * wx1) * wy0 + (g01 * wx0 + g11 * wx1) * wy1;
            float b = (b00 * wx0 + b10 * wx1) * wy0 + (b01 * wx0 + b11 * wx1) * wy1;
            int ir = (int)(r * tintf + 0.5f);
            int ig = (int)(g * tintf + 0.5f);
            int ib = (int)(b * tintf + 0.5f);
            if (ir > 31) ir = 31;
            if (ig > 63) ig = 63;
            if (ib > 31) ib = 31;
            dst[x] = (u16)((ir << 11) | (ig << 5) | ib);
        }
    }
    (void)t;
}

void Win_DrawAtlasRect(int slot, int sx, int sy, int sw, int sh,
                       int dx, int dy, int dw, int dh, float alpha) {
    DrawAtlasRectTinted(slot, sx, sy, sw, sh, dx, dy, dw, dh,
                        alpha, 255, 255, 255);
}

void Win_DrawAtlasRectTint(int slot, int sx, int sy, int sw, int sh,
                           int dx, int dy, int dw, int dh, float alpha,
                           int tr, int tg, int tb) {
    DrawAtlasRectTinted(slot, sx, sy, sw, sh, dx, dy, dw, dh,
                        alpha, tr, tg, tb);
}

HWND Win_GetHwnd(void) { return s_hwnd; }

/* F11 / Alt+Enter: true borderless fullscreen on the current monitor.  The
 * popup is made topmost so it also covers the taskbar; SWP_NOACTIVATE keeps
 * automated/private-desktop toggles from stealing focus from other windows. */
static void Win_ToggleFullscreen(void) {
    if (!s_hwnd) return;
    if (!s_fullscreen) {
        WINDOWPLACEMENT wp;
        MONITORINFO mi;
        HMONITOR mon;
        wp.length = sizeof(wp);
        s_savedMaximized = IsZoomed(s_hwnd) ? 1 : 0;
        if (GetWindowPlacement(s_hwnd, &wp) && s_savedMaximized)
            s_savedRect = wp.rcNormalPosition;
        else
            GetWindowRect(s_hwnd, &s_savedRect);
        s_savedStyle = (LONG)GetWindowLongPtrA(s_hwnd, GWL_STYLE);
        mi.cbSize = sizeof(mi);
        mon = MonitorFromWindow(s_hwnd, MONITOR_DEFAULTTONEAREST);
        if (!GetMonitorInfoA(mon, &mi)) return;
        SetWindowLongPtrA(s_hwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE);
        SetWindowPos(s_hwnd, HWND_TOPMOST,
                     mi.rcMonitor.left, mi.rcMonitor.top,
                     mi.rcMonitor.right - mi.rcMonitor.left,
                     mi.rcMonitor.bottom - mi.rcMonitor.top,
                     SWP_FRAMECHANGED | SWP_SHOWWINDOW | SWP_NOACTIVATE);
        s_fullscreen = 1;
    } else {
        SetWindowLongPtrA(s_hwnd, GWL_STYLE, s_savedStyle);
        SetWindowPos(s_hwnd, HWND_NOTOPMOST,
                     s_savedRect.left, s_savedRect.top,
                     s_savedRect.right - s_savedRect.left,
                     s_savedRect.bottom - s_savedRect.top,
                     SWP_FRAMECHANGED | SWP_SHOWWINDOW | SWP_NOACTIVATE);
        if (s_savedMaximized) {
            WINDOWPLACEMENT wp;
            memset(&wp, 0, sizeof(wp));
            wp.length = sizeof(wp);
            wp.showCmd = SW_SHOWMAXIMIZED;
            wp.rcNormalPosition = s_savedRect;
            SetWindowPlacement(s_hwnd, &wp);
            s_savedMaximized = 0;
        }
        s_fullscreen = 0;
    }
}

/* 60 Hz frame cap.  The old unconditional Sleep(8) added 8 ms to every
 * frame even when the renderer was already late. */
void Win_PaceFrame(void) {
    ULONGLONG now;
    if (!s_nextFrame) { s_nextFrame = GetTickCount64(); return; }
    s_nextFrame += 16;
    now = GetTickCount64();
    if (now < s_nextFrame) {
        ULONGLONG d = s_nextFrame - now;
        if (d) Sleep((DWORD)d);
    } else if (now - s_nextFrame > 100) {
        s_nextFrame = now;
    }
}

/* frame end (src: FUN_00405cf0): present the native RGB565 DIB 1:1. */
void Win_EndScene(void) {
    if (!s_fb16 || !s_hdcMem || !s_hdcWin) return;
    int cw = (int)s_clientW, ch = (int)s_clientH;
    if (cw <= 0 || ch <= 0) return;
    if (cw == (int)s_w && ch == (int)s_h) {
        BitBlt(s_hdcWin, 0, 0, cw, ch, s_hdcMem, 0, 0, SRCCOPY);
    }
}

/* --------------------------------------------------- frame pump shim ---- */
/* src: FramePump_BeginScene FUN_00405c60 — pump; on the re-activate pending
 * flag: Sleep(300) + log the "activating" task pair (FUN_004058a0 shim) —
 * then report BeginScene status. Quit pending -> 0. */
int Win_Frame(void) {
    if (!s_hwnd) return 0;
    if (!s_fb16) return s_quit ? 0 : 1;
    /* first frame: show the window exactly like the original pump start.
     * The build smoke test runs the full boot/menu path off-screen; showing
     * the window there would flash AirXonix over whatever the user is doing. */
    static int s_shown = 0;
    if (!s_shown) {
        s_shown = 1;
        if (!getenv("AIRX_BOOT_SMOKE")) ShowWindow(s_hwnd, SW_SHOW);
    }
    MSG msg;
    while (PeekMessageA(&msg, 0, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) { s_quit = 1; break; }
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    if (s_clientW && s_clientH &&
        (s_clientW != s_w || s_clientH != s_h)) {
        Win_ResizeTarget(s_clientW, s_clientH);
    }
    if (s_reactPending) {                  /* src: DAT_0044b4e4 */
        Sleep(300);
        LogTaskOpen("activating");         /* src: FUN_004058a0 + s_activating */
        LogTaskClose();
        s_reactPending = 0;
    }
    return s_quit ? 0 : 1;                 /* BeginScene ok shim */
}

void Win_Destroy(void) {
    ShowCursor(TRUE);    /* balance any WM_SETCURSOR hide */
    Win_ReleaseBuffers();
    /* CS_OWNDC: the class DC freed with the window; no ReleaseDC needed */
    s_hdcWin = 0;
    s_hwnd = 0;
    timeEndPeriod(1);
}
