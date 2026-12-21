/* window.c (Emscripten/web build) — browser shim for the Win32 window,
 * framebuffer, input and frame-pump layers.  Keeps the same window.h API and
 * all the software framebuffer drawing helpers as the Windows shim; only the
 * HWND/GDI/present/message-loop parts are replaced with browser equivalents.
 *
 *   - Win_EndScene(): converts the RGB565 framebuffer to RGBA and blits it to
 *     the HTML canvas via EM_JS (with a 64K-entry RGB565->ABGR lookup table).
 *   - Input: DOM key events are translated to Windows VK codes and fed into
 *     OnKeyStateDown/Up. F10 cycles the render size, F11/Alt+Enter toggles
 *     browser fullscreen.
 *   - Win_Frame(): yields to the browser event loop via Asyncify
 *     (emscripten_sleep) once per frame and paces at ~60 Hz.
 */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <emscripten.h>
#include "window.h"
#include "render3d.h"
#include "globals.h"
#include "log.h"
#include "input.h"
#include "sound.h"

static u16   *s_fb16 = 0;
static u32    s_w = 0, s_h = 0;
static int    s_quit = 0;
static int    s_reactPending = 0;
static int    s_shown = 0;
static int    s_pendingCycle = 0;
static double s_nextFrame = 0.0;

static const u32 s_resModes[][2] = {
    { 640, 480 }, { 800, 600 }, { 1024, 768 }, { 1280, 960 }, { 1600, 1200 }
};
static int s_resIndex = 0;

/* Auto (native/adaptive) resolution state.  Default is Auto: the framebuffer
 * follows the browser viewport * devicePixelRatio, starting at full native
 * pixels and scaling down in steps if needed to hold ~30 fps.  F10 cycles
 * Auto -> 640x480 -> 800x600 -> 1024x768 -> 1280x960 -> 1600x1200 -> Auto. */
static int    s_webAuto = 1;
static int    s_nativeW = 640, s_nativeH = 480;
static int    s_nativeDirty = 0;
static double s_autoScale = 1.0;
static int    s_autoDirty = 0;
static double s_autoT0 = 0.0;
static int    s_autoFrames = 0;

static void Win_CycleRenderSize(void);

/* ----------------------------------------------------------- JS bindings -- */
EM_JS(void, Web_Present, (const void *fbPtr, int w, int h), {
    var canvas = Module['canvas'] || document.getElementById('game');
    if (!canvas) return;
    if (canvas.width !== w) canvas.width = w;
    if (canvas.height !== h) canvas.height = h;
    var ctx = Module['_canvasCtx'];
    if (!ctx) { ctx = Module['_canvasCtx'] = canvas.getContext('2d'); }
    if (!ctx) return;
    var img = Module['_canvasImg'];
    if (!img || img.width !== w || img.height !== h) {
        img = Module['_canvasImg'] = ctx.createImageData(w, h);
        Module['_canvasImg32'] = new Uint32Array(img.data.buffer);
    }
    var lut = Module['_rgb565Lut'];
    if (!lut) {
        lut = Module['_rgb565Lut'] = new Uint32Array(65536);
        for (var i = 0; i < 65536; i++) {
            var r = (i >> 11) & 31, g = (i >> 5) & 63, b = i & 31;
            r = (r << 3) | (r >> 2);
            g = (g << 2) | (g >> 4);
            b = (b << 3) | (b >> 2);
            lut[i] = (255 << 24) | (b << 16) | (g << 8) | r;
        }
    }
    var src = HEAPU16.subarray(fbPtr >> 1, (fbPtr >> 1) + w * h);
    var dst = Module['_canvasImg32'];
    for (var i = 0, n = w * h; i < n; i++) dst[i] = lut[src[i]];
    ctx.putImageData(img, 0, 0);
    if (typeof Module['onCanvasSize'] === 'function') Module['onCanvasSize'](w, h);
});

EM_JS(void, Web_ToggleFullscreen, (void), {
    var el = document.getElementById('stage') || document.documentElement;
    if (!document.fullscreenElement) {
        if (el.requestFullscreen) el.requestFullscreen().catch(function(){});
    } else if (document.exitFullscreen) {
        document.exitFullscreen().catch(function(){});
    }
});

EM_JS(void, Web_QueryViewport, (int *outW, int *outH), {
    var dpr = window.devicePixelRatio || 1;
    var w = Math.max(1, Math.round((window.innerWidth || 640) * dpr));
    var h = Math.max(1, Math.round((window.innerHeight || 480) * dpr));
    HEAP32[outW >> 2] = w;
    HEAP32[outH >> 2] = h;
});

EM_JS(void, Web_SetAutoMode, (int autoMode), {
    if (document.body) {
        document.body.classList.toggle('fixed4x3', !autoMode);
    }
});

EM_JS(void, Web_InitInput, (void), {
    if (Module['_webInputReady']) return;
    Module['_webInputReady'] = 1;
    function mapCode(e) {
        var c = e.code;
        if (!c) return 0;
        if (c.length === 4 && c.indexOf('Key') === 0) return c.charCodeAt(3);
        if (c.length === 6 && c.indexOf('Digit') === 0) return 0x30 + (c.charCodeAt(5) - 48);
        if (c.length === 7 && c.indexOf('Numpad') === 0) return 0x60 + (c.charCodeAt(6) - 48);
        if (c.charAt(0) === 'F') {
            var n = parseInt(c.slice(1), 10);
            if (n >= 1 && n <= 12 && c === 'F' + n) return 0x6F + n;
        }
        switch (c) {
            case 'ArrowLeft': return 0x25; case 'ArrowUp': return 0x26;
            case 'ArrowRight': return 0x27; case 'ArrowDown': return 0x28;
            case 'Enter': case 'NumpadEnter': return 0x0D;
            case 'Space': return 0x20; case 'Escape': return 0x1B;
            case 'Backspace': return 0x08; case 'Tab': return 0x09;
            case 'Pause': return 0x13; case 'Insert': return 0x2D;
            case 'Delete': return 0x2E; case 'Home': return 0x24;
            case 'End': return 0x23; case 'PageUp': return 0x21; case 'PageDown': return 0x22;
            case 'ShiftLeft': case 'ShiftRight': return 0x10;
            case 'ControlLeft': case 'ControlRight': return 0x11;
            case 'AltLeft': case 'AltRight': return 0x12;
            case 'Semicolon': return 0xBA; case 'Equal': return 0xBB;
            case 'Comma': return 0xBC; case 'Minus': return 0xBD;
            case 'Period': return 0xBE; case 'Slash': return 0xBF;
            case 'Backquote': return 0xC0; case 'BracketLeft': return 0xDB;
            case 'Backslash': return 0xDC; case 'BracketRight': return 0xDD;
            case 'Quote': return 0xDE; case 'NumpadMultiply': return 0x6A;
            case 'NumpadAdd': return 0x6B; case 'NumpadSubtract': return 0x6D;
            case 'NumpadDecimal': return 0x6E; case 'NumpadDivide': return 0x6F;
        }
        return 0;
    }
    window.addEventListener('keydown', function (e) {
        if (e.ctrlKey || e.metaKey) return;
        if (e.code === 'F11' || (e.altKey && e.code === 'Enter')) {
            e.preventDefault();
            if (!e.repeat) Module['_web_toggle_fullscreen']();
            return;
        }
        if (e.code === 'F10') {
            e.preventDefault();
            if (!e.repeat) Module['_web_cycle_resolution']();
            return;
        }
        var vk = mapCode(e);
        if (!vk) return;
        e.preventDefault();
        if (e.repeat) return;
        Module['_web_key_down'](vk);
    });
    window.addEventListener('keyup', function (e) {
        var vk = mapCode(e);
        if (!vk) return;
        Module['_web_key_up'](vk);
    });
    window.addEventListener('blur', function () {
        if (Module['_web_release_keys']) Module['_web_release_keys']();
    });
    document.addEventListener('visibilitychange', function () {
        if (document.hidden && Module['_web_release_keys']) Module['_web_release_keys']();
    });
    function notifySize() {
        if (!Module['_web_set_native_size']) return;
        var dpr = window.devicePixelRatio || 1;
        var w = Math.max(1, Math.round((window.innerWidth || 640) * dpr));
        var h = Math.max(1, Math.round((window.innerHeight || 480) * dpr));
        Module['_web_set_native_size'](w, h);
    }
    window.addEventListener('resize', notifySize);
    window.addEventListener('fullscreenchange', function () { setTimeout(notifySize, 60); });
});

EMSCRIPTEN_KEEPALIVE void web_key_down(int vk) { OnKeyStateDown((u32)vk); }
EMSCRIPTEN_KEEPALIVE void web_key_up(int vk)   { OnKeyStateUp((u32)vk); }
EMSCRIPTEN_KEEPALIVE void web_release_keys(void) {
    memset(g_keys, 0, sizeof(g_keys));
}
EMSCRIPTEN_KEEPALIVE void web_cycle_resolution(void) {
    /* Defer to Win_Frame so the resize runs on the main game stack (like the
     * Win32 message pump did) instead of re-entering wasm from a JS event. */
    s_pendingCycle++;
}
EMSCRIPTEN_KEEPALIVE void web_toggle_fullscreen(void) { Web_ToggleFullscreen(); }

static void SetNativeTarget(int w, int h) {
    if (w < 320) w = 320;
    if (h < 240) h = 240;
    double pix = (double)w * (double)h;
    const double maxPix = 2500000.0;   /* cap huge DPR / 4K screens */
    if (pix > maxPix) {
        double s = sqrt(maxPix / pix);
        w = (int)(w * s + 0.5);
        h = (int)(h * s + 0.5);
    }
    if (w < 320) w = 320;
    if (h < 240) h = 240;
    if (w != s_nativeW || h != s_nativeH) {
        s_nativeW = w;
        s_nativeH = h;
        s_nativeDirty = 1;
    }
}
EMSCRIPTEN_KEEPALIVE void web_set_native_size(int w, int h) { SetNativeTarget(w, h); }

/* --------------------------------------------------------- create / fb ---- */
int Win_Create(void) {
    int qw = 640, qh = 480;
    Web_InitInput();
    Web_QueryViewport(&qw, &qh);
    SetNativeTarget(qw, qh);
    Web_SetAutoMode(1);
    for (int i = 0; i < (int)(sizeof(s_resModes) / sizeof(s_resModes[0])); i++) {
        if (s_resModes[i][0] == g_resW && s_resModes[i][1] == g_resH) {
            s_resIndex = i;
            break;
        }
    }
    return 0;
}

static void Win_ReleaseBuffers(void) {
    if (s_fb16) { free(s_fb16); s_fb16 = 0; }
}

static int Win_AllocBuffers(u32 w, u32 h) {
    s_w = w; s_h = h;
    s_fb16 = (u16 *)malloc((size_t)w * (size_t)h * 2u);
    if (!s_fb16) { LogLastErrorSet("framebuffer malloc"); return -1; }
    memset(s_fb16, 0, (size_t)w * h * 2u);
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

void Win_SetRenderSize(int w, int h) {
    if (w <= 0 || h <= 0) return;
    if ((u32)w == s_w && (u32)h == s_h && s_fb16) return;
    Win_ResizeTarget((u32)w, (u32)h);
}

static void Win_CycleRenderSize(void) {
    const int nModes = (int)(sizeof(s_resModes) / sizeof(s_resModes[0]));
    if (s_webAuto) {
        s_webAuto = 0;
        s_resIndex = 0;                    /* first fixed mode: 640x480 */
    } else {
        s_resIndex++;
        if (s_resIndex >= nModes) {
            s_resIndex = 0;
            s_webAuto = 1;                 /* wrap back to Auto (native) */
        }
    }
    Web_SetAutoMode(s_webAuto);
    if (s_webAuto) {
        s_autoDirty = 1;
        s_nativeDirty = 1;
        s_autoT0 = 0.0;
        s_autoFrames = 0;
    } else {
        g_resW = s_resModes[s_resIndex][0];
        g_resH = s_resModes[s_resIndex][1];
        Win_SetRenderSize((int)g_resW, (int)g_resH);
    }
}

/* -------------------------------------------------------- draw helpers ---- */
void Win_Clear(u16 color) {
    if (!s_fb16) return;
    for (u32 i = 0; i < s_w * s_h; i++) s_fb16[i] = color;
}

void Win_DrawQuad(int x, int y, int w, int h, u16 color, float alpha) {
    if (!s_fb16 || w <= 0 || h <= 0) return;
    if (alpha < 0.0f) alpha = 0.0f;
    if (alpha > 1.0f) alpha = 1.0f;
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
            dst[px] = (u16)(src[x * 2] | (src[x * 2 + 1] << 8));
        }
    }
}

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
            u16 c = (u16)(src[sx * 2] | (src[sx * 2 + 1] << 8));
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

u16 *Win_FB(void)   { return s_fb16; }
u32  Win_W(void)    { return s_fb16 ? s_w : 0; }
u32  Win_H(void)    { return s_fb16 ? s_h : 0; }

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
            if (c == 0) continue;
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

    if (!s_fb16) return;
    tex = Atlas_Get(slot, &tw, &th);
    if (!tex || tw == 0 || th == 0) return;
    if (tint < 0) tint = 0;
    if (tint > 255) tint = 255;
    tintf = (float)tint / 255.0f;
    {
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

HWND Win_GetHwnd(void) { return (HWND)(uintptr_t)1; }

SHORT GetAsyncKeyState(int vk) {
    if (vk >= 0 && vk < (int)sizeof(g_keys) && (g_keys[vk] & 0x80)) {
        return (SHORT)0x8000;
    }
    return 0;
}

/* ------------------------------------------------------ frame pump ------- */
void Win_EndScene(void) {
    if (!s_fb16 || s_w == 0 || s_h == 0) return;
    Web_Present(s_fb16, (int)s_w, (int)s_h);
}

void Win_PaceFrame(void) {
    /* pacing is handled in Win_Frame so every screen loop yields fairly */
}

int Win_Frame(void) {
    if (!s_shown) {
        s_shown = 1;
        LogRaw("activating");
        LogRaw("m0");
        Sound_Resume();
    }
    if (s_quit) return 0;
    double now = emscripten_get_now();
    if (s_nextFrame == 0.0) s_nextFrame = now;
    double wait = s_nextFrame - now;
    int ms = 0;
    if (wait > 0.0) {
        ms = (int)(wait + 0.5);
        if (ms < 1) ms = 1;
    }
    /* Always yield to the browser (even sleep(0) returns to the event loop),
     * so input and audio callbacks keep running when a frame runs past the
     * 60 Hz budget. */
    emscripten_sleep(ms);
    now = emscripten_get_now();
    s_nextFrame += 1000.0 / 60.0;
    if (s_nextFrame < now) s_nextFrame = now;
    while (s_pendingCycle > 0) {
        s_pendingCycle--;
        Win_CycleRenderSize();
    }
    if (s_webAuto) {
        if (s_autoT0 == 0.0) s_autoT0 = now;
        if (now - s_autoT0 >= 700.0) {
            double fps = (double)s_autoFrames * 1000.0 / (now - s_autoT0);
            s_autoT0 = now;
            s_autoFrames = 0;
            if (fps < 27.0 && s_autoScale > 0.40) {
                s_autoScale *= 0.86;
                s_autoDirty = 1;
            } else if (fps > 42.0 && s_autoScale < 1.0) {
                s_autoScale *= 1.10;
                if (s_autoScale > 1.0) s_autoScale = 1.0;
                s_autoDirty = 1;
            }
        }
        if (s_autoDirty || s_nativeDirty) {
            int tw = (int)((double)s_nativeW * s_autoScale + 0.5);
            int th = (int)((double)s_nativeH * s_autoScale + 0.5);
            if (tw < 320) tw = 320;
            if (th < 240) th = 240;
            if (tw != (int)s_w || th != (int)s_h) {
                if (Win_ResizeTarget((u32)tw, (u32)th) == 0) {
                    g_resW = (u32)tw;
                    g_resH = (u32)th;
                }
            }
            s_autoDirty = 0;
            s_nativeDirty = 0;
            s_autoT0 = now;
            s_autoFrames = 0;
        }
        s_autoFrames++;
    } else {
        s_autoT0 = 0.0;
        s_autoFrames = 0;
    }
    return s_quit ? 0 : 1;
}

void Win_Destroy(void) {
    Win_ReleaseBuffers();
    s_w = s_h = 0;
}
