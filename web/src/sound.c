/* sound.c — C.5: the decoded audio subsystem.
 *
 * Everything here is ported from the decompile (+ raw-asm confirmations).
 * DAT_ names in the comments point back to the .bss/.data globals; see
 * analysis/notes/notes_04.md section 6 for the decode ground truth.
 *
 * Verified shape:
 *   ring   176,400 dwords init 0x80   (DAT_0046a6a4, 0xac440 bytes)
 *   mixer  += gain rows at head+cbec, wrap 0xac440 (FUN_0040a2b0/a390 twins)
 *   tick   FUN_0040a550(d/2) mixes the streams; FUN_0040a6d0(d<<2) clears
 *          d dwords at head and head += d<<2; FUN_0040a740 converts ring
 *          dwords into the DSound Lock region (byte = clamp(I,0,255))
 *   thread FUN_0040a7b0: mode1 write-primary (Sleep 40, Lock 3000b at
 *          playpos, lookahead 11200) / mode2 (x6/x5/x5 one-time scalers,
 *          Sleep 200, Lock 18000b at (playpos+0x1800)%size, lookahead
 *          56000, static 0x10000 buffer)
 *   music  FUN_0040ad90 stepper fades vb04 by DAT_00516b08*dt and rebuilds
 *          the L/R gain rows; queued tracks open once the mixer drains.
 *   sfx    FUN_0040ab10: row = ftol(cbdc*63), Mix(ptr,len,row,row)
 *
 * Deviations (documented):
 *   - dsound.dll loaded at run time (LoadLibraryA) with hand-typed COM
 *     vtables: identical ABI, no dsound import lib needed in build.bat.
 *   - ResOpen shim = files read into RAM (no CreateFileMapping). The
 *     obj+0x10 view / +0x14 size semantics are preserved; the 0x400
 *     page-warm prefetch loop is kept (harmless over an array).
 *   - FUN_00408e60 (thread prologue helper) skipped — semantics open.
 *   - the puVar2[-1] slot-adjacent dword zeroing is not modelled: the
 *     target dword sits past the channel pool and nothing reads it.
 *   - FUN_0040a740's clamp lookup reads adjacent globals outside its real
 *     table once the accumulated ring value leaves [-1280,1535] (more than
 *     eight simultaneously overdriven streams); the port clamps to 0/255
 *     for any out-of-range value, which is identical for all normal mixes.
 *   - the original computes positional rows, listener trig and music/SFX
 *     row products with 80-bit x87 intermediates before truncating to the
 *     float globals / int rows; the port uses float intermediates.  Data,
 *     gain table, rows, fade state machine and output format are identical.
 */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "sound.h"
#include "globals.h"
#include "render3d.h"
#include "window.h"
#include "log.h"
#include "resfile.h"

#ifndef DSERR_BUFFERLOST
#define DSERR_BUFFERLOST 0x88780096u
#endif

/* ------------------------------------------------------------- constants -- */
#define RING_BYTES   0xac440u            /* 705,600 = 176,400 dwords       */
#define RING_LIMIT   0xac43fu
#define RING_DWORDS  (RING_BYTES / 4u)
#define SFX_ROWSCALE 63.0f               /* .rdata 0x438278                */
#define GAIN_K       0.015625f           /* .rdata 0x43826c = 1/64         */
#define ROW_MAX      0x55                /* the decoded a470 clamp         */
#define MODE2_UAHEAD 0x1800u             /* mode2 Lock offset (6144b)      */

/* ------------------------------------------------------------ COM typing -- */
/* dsound.dll is loaded at run time; vtables follow the shipped dsound.h
 * declaration order (verified against w64devkit include/dsound.h — the
 * mingw header is the binary-compatible source, DON'T invent an order). */
typedef struct IDsVT {
    unsigned long (__stdcall *QueryInterface)(void*, const void*, void**);
    unsigned long (__stdcall *AddRef)(void*);
    unsigned long (__stdcall *Release)(void*);
    unsigned long (__stdcall *CreateSoundBuffer)(void*, const void*, void**, void*);
    unsigned long (__stdcall *GetCaps)(void*, void*);
    unsigned long (__stdcall *DuplicateSoundBuffer)(void*, void*, void**);
    unsigned long (__stdcall *SetCooperativeLevel)(void*, HWND, unsigned long);
    unsigned long (__stdcall *Compact)(void*);
    unsigned long (__stdcall *GetSpeakerConfig)(void*, unsigned long*);
    unsigned long (__stdcall *SetSpeakerConfig)(void*, unsigned long);
    unsigned long (__stdcall *Initialize)(void*, const void*);
} IDsVT;

typedef struct IDirectSound { const IDsVT *vt; } IDirectSound;

typedef struct DsbVT {
    unsigned long (__stdcall *QueryInterface)(void*, const void*, void**);
    unsigned long (__stdcall *AddRef)(void*);
    unsigned long (__stdcall *Release)(void*);
    unsigned long (__stdcall *GetCaps)(void*, void*);
    unsigned long (__stdcall *GetCurrentPosition)(void*, unsigned long*, unsigned long*);
    unsigned long (__stdcall *GetFormat)(void*, void*, unsigned long, unsigned long*);
    unsigned long (__stdcall *GetVolume)(void*, long*);
    unsigned long (__stdcall *GetPan)(void*, long*);
    unsigned long (__stdcall *GetFrequency)(void*, unsigned long*);
    unsigned long (__stdcall *GetStatus)(void*, unsigned long*);
    unsigned long (__stdcall *Initialize)(void*, void*, const void*);
    unsigned long (__stdcall *Lock)(void*, unsigned long, unsigned long,
                        void**, unsigned long*, void**, unsigned long*, unsigned long);
    unsigned long (__stdcall *Play)(void*, unsigned long, unsigned long, unsigned long);
    unsigned long (__stdcall *SetCurrentPosition)(void*, unsigned long);
    unsigned long (__stdcall *SetFormat)(void*, const void*);
    unsigned long (__stdcall *SetVolume)(void*, long);
    unsigned long (__stdcall *SetPan)(void*, long);
    unsigned long (__stdcall *SetFrequency)(void*, unsigned long);
    unsigned long (__stdcall *Stop)(void*);
    unsigned long (__stdcall *Unlock)(void*, void*, unsigned long, void*, unsigned long);
    unsigned long (__stdcall *Restore)(void*);
} DsbVT;

typedef struct IDirectSoundBuffer { const DsbVT *vt; } IDirectSoundBuffer;

/* DSBUFFERDESC, exact 0x24 layout the original passes (16-byte GUID tail) */
typedef struct {
    unsigned long dwSize;                 /* 0x24                            */
    unsigned long dwFlags;                /* 0x81 primary / 0 secondary     */
    unsigned long dwBufferBytes;          /* 0x10000 for the secondary       */
    unsigned long dwReserved;
    const void   *lpwfxFormat;
    unsigned char guid3DAlgorithm[16];
} AirxDsbDesc;

/* DSBCAPS: only dwSize/dwBufferBytes are read here */
typedef struct {
    unsigned long dwSize, dwFlags, dwBufferBytes, dwUnlockTransferRate, dwPlayCpuOverhead;
} AirxDsbCaps;

/* --------------------------------------------------------------- globals -- */
static IDirectSound       *g_dsound = 0;      /* DAT_00516ae4            */
static IDirectSoundBuffer *g_dsPrim = 0;      /* DAT_00516ae8            */
static IDirectSoundBuffer *g_dsSec  = 0;      /* DAT_00516aec            */
static IDirectSoundBuffer *g_dsBuf  = 0;      /* DAT_0044c01c            */
static u32 g_bufSize   = 0;                   /* DAT_00452688            */
static u32 g_dsLevel   = 0;                   /* DAT_00516af0            */
static u32 g_threadRun = 0;                   /* DAT_0043cc4c            */
static HANDLE g_thread = 0;

/* timing/lookahead (DAT_0043cbe4/cbe8/cbec, .data inits; mode2 scales once) */
static u32 g_lockSize  = 3000;
static u32 g_sleepMs   = 40;
static u32 g_lookahead = 11200;

/* accumulator ring + heads */
static i32 g_ring[RING_DWORDS];               /* DAT_0046a6a4            */
static u32 g_head      = 0;                   /* DAT_00516af4            */
static u32 g_readerPos = 0;                   /* DAT_0044c000            */

/* volume estate */
static float g_masterSfx   = 1.0f;            /* DAT_0043cbdc            */
static float g_musicMaster = 1.0f;            /* DAT_0043cbe0            */
static float g_balL        = 1.0f;            /* DAT_0043cc50            */
static float g_balR        = 1.0f;            /* DAT_0043cc54            */
static float g_musicVol    = 0.0f;            /* DAT_00516b04 (vb04)     */
static float g_fadeRate    = 0.0f;            /* DAT_00516b08            */
static float g_queuedVol   = 1.0f;            /* DAT_0046a69c            */
static int   g_queuedTrack = -1;              /* DAT_0043cc58            */
static u32   g_fPlaying    = 0;               /* DAT_00516af8            */
static u32   g_musMissing  = 0;               /* DAT_0043cbf0            */
static i32   g_musicRowL   = 0;               /* DAT_0046a68c            */
static i32   g_musicRowR   = 0;               /* DAT_0044c004            */
static i32   g_posRowL     = 0;               /* DAT_0044c128            */
static i32   g_posRowR     = 0;               /* DAT_0046a694            */

/* listener estate: initial parameters (FUN_0040a090), orientation rows
 * (FUN_0040a110) and world position (FUN_0040a280); see FUN_0040a470. */
static float s_4c130, s_4c134, s_4c138, s_4c13c, s_4c140, s_4c144;
static float s_4c148, s_4c14c, s_4c150, s_4c154, s_4c158, s_4c15c;
static float s_4c160, s_4c164, s_4c168;
static float s_lisX, s_lisY, s_lisZ;

/* music stream (DAT_0044c00c/c018/c020 + the mapped obj DAT_00516b0c) */
static const u8 *g_musStart = 0, *g_musHead = 0, *g_musEnd = 0;
static ResFile  *g_trackObj = 0;
static char g_musicDir[MAX_PATH] = "";        /* port deviation          */

/* pause handshake */
static volatile u32 g_pausing = 0;            /* DAT_00516afc            */
static volatile u32 g_paused  = 0;            /* DAT_00516b00            */

/* gain table + SFX slot table (DAT_0045268c / DAT_0044c284) */
static i32 g_gain[96 * 256];
typedef struct { const u8 *ptr; u32 len; } SfxSlot;
static SfxSlot g_slots[MAX_SFX];

/* channel pool (DAT_0044c180: 8 slots x 0x20; the tick walks the first 7) */
typedef struct PoolSlot {
    const u8 *start;          /* [+0x00] loop start + ACTIVE flag        */
    const u8 *end;            /* [+0x04]                                 */
    const u8 *head;           /* [+0x08] play cursor                     */
    u32       pad;            /* [+0x0c]                                 */
    float     x, y, z;        /* [+0x10..0x18]                           */
    float     gain;           /* [+0x1c] raw float gain multiplier       */
} PoolSlot;
static PoolSlot g_pool[8];

/* per-tick scratch for the wrap copies (DAT_0044c688, .bss gap = 0x6000) */
static u8 g_scratch[0x6000];

/* debug counters kept for parity (DAT_0044c680 / DAT_0044c024) */
static u32 g_dbgPass1 = 0, g_dbgLeftover = 0;

/* FUN_00420f60's 53 .data constants (slot = index; zero terminates bind) */
static const u32 SFX_IDS[64] = {
    0x6d696e30U, 0x6d696e30U, 0x626f6c31U, 0x626f6c32U, 0x66697265U,
    0x66697231U, 0x75703031U, 0x76696e74U, 0x73666c79U, 0x65666c79U,
    0x626f6e30U, 0x626f6e31U, 0x626f6e32U, 0x626f6e33U, 0x66697231U,
    0x62666c79U, 0x62706f70U, 0x66697232U, 0x7469636bU, 0x62767a72U,
    0x6c65766cU, 0x636c6331U, 0x636c6332U, 0x636f6d70U, 0x68616861U,
    0x67616d65U, 0x77656c6bU, 0x636f7732U, 0x636f7734U, 0x636f7731U,
    0x636f7733U, 0x676f7665U, 0x6c696665U, 0x626f6e75U, 0x62656570U,
    0x626f7572U, 0x74696d65U, 0x736c6f77U, 0x61636365U, 0x6f757421U,
    0x62796562U, 0x73747274U, 0x6c657473U, 0x61616161U, 0x6f686f68U,
    0x79657331U, 0x636f6f6cU, 0x74686174U, 0x73757231U, 0x77686970U,
    0x77686970U, 0x636d6578U, 0x6f796f79U, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
};

/* --------------------------------------------------------------- helpers -- */
/* the decoded "if (off > 0xac43f) off -= 0xac440" wrap; all offsets stay
 * below 2*RING_BYTES so one subtract suffices (same as the original) */
static u32 RingWrap(u32 off) {
    if (off > RING_LIMIT) off -= RING_BYTES;
    return off;
}

/* FUN_00409ab0 — gain table: tbl[r][s] = ftol((s-128)*r*0.015625) */
static void BuildGainTable(void) {
    for (int r = 0; r < 96; r++) {
        float rf = (float)r;
        for (int s = 0; s < 256; s++)
            g_gain[s + r * 256] = (i32)((float)(s - 128) * rf * GAIN_K);
    }
}

/* FUN_0040a2b0 / FUN_0040a390 — the twin mixers. len = source bytes =
 * pairs (8 ring bytes each). Two-part copy across the ring wrap with the
 * same continuing source pointer. */
static void Mix(const u8 *src, u32 len, i32 rowL, i32 rowR) {
    u32 pos = RingWrap(g_head + g_lookahead);
    u32 room = (RING_BYTES - pos) / 8u;
    u32 part1 = (len < room) ? len : room;
    u32 rest = len - part1;
    g_dbgPass1 = part1;                          /* DAT_0044c680           */
    g_dbgLeftover = rest;                        /* DAT_0044c024           */
    i32 *dst = g_ring + pos / 4u;
    for (u32 i = 0; i < part1; i++) {
        int s = src[i];
        dst[0] += g_gain[(u32)rowL * 256u + (u32)s];
        dst[1] += g_gain[(u32)rowR * 256u + (u32)s];
        dst += 2;
    }
    dst = g_ring;
    for (u32 i = 0; i < rest; i++) {
        int s = src[part1 + i];
        dst[0] += g_gain[(u32)rowL * 256u + (u32)s];
        dst[1] += g_gain[(u32)rowR * 256u + (u32)s];
        dst += 2;
    }
}

/* FUN_0040a6d0 — clear d dwords at head to 0x80, head += param bytes
 * (param == d<<2 == 4d bytes == d dwords). The clear walks the wrap so a
 * crossing clear wraps exactly once. */
static void ClearAdvance(u32 bytes) {
    u32 ndw = bytes / 4u;
    u32 w = g_head / 4u;
    for (u32 i = 0; i < ndw; i++)
        g_ring[(w + i) % RING_DWORDS] = 0x80;
    g_head = RingWrap(g_head + bytes);
}

/* FUN_0040a740 — the reader: n bytes out of the ring into the Lock region.
 * v = I >> 8 (arith) picks the mask/add cell; decoded entries net out to
 * byte = clamp(I,0,255) (v<0 -> 0, v>=1 -> 255, v==0 -> I). */
static void Reader(u8 *out, u32 n) {
    for (u32 i = 0; i < n; i++) {
        i32 I = g_ring[g_readerPos / 4u];
        int v = I >> 8;
        u8 b;
        if (v == 0)     b = (u8)I;
        else if (v < 0) b = 0;
        else            b = 0xFF;
        out[i] = b;
        g_readerPos += 4;
        g_readerPos = RingWrap(g_readerPos);
    }
}

/* FUN_0040a090 — listener head parameters: cone half-angle a1, rolloff a2,
 * projection height a3.  a1 is the float constant 3.1415927 (pi). */
void Sound_ListenerInit(float a1, float a2, float a3) {
    float f1;
    s_4c140 = 0.0f;
    s_4c134 = 0.0f;
    f1 = (3.1415927f - a1) * 0.5f;
    s_4c160 = a3;
    s_4c164 = a2;
    s_4c13c = cosf(f1);
    s_4c144 = sinf(f1);
    s_4c130 = cosf(3.1415927f - f1);
    s_4c138 = sinf(3.1415927f - f1);
    s_4c168 = 64.0f / (a2 + 1.0f);
}

/* FUN_0040a110 — listener orientation basis from three sin/cos table
 * indices (yaw, pitch, roll), producing the two 3x3 row sets used by the
 * positional projection. */
void Sound_ListenerOrient(u32 a1, u32 a2, u32 a3) {
    float s1, c1, s2, c2, s3, c3;
    float f5, f6, f7, f8, f9;
    R3D_TblSinCos((int)(a1 & 0x7ff), &s1, &c1);
    R3D_TblSinCos((int)(a2 & 0x7ff), &s2, &c2);
    R3D_TblSinCos((int)(a3 & 0x7ff), &s3, &c3);
    f9 = s_4c140 * c3 + s_4c13c * s3;
    f8 = s_4c13c * c3 - s_4c140 * s3;
    f7 = s_4c144 * c2 + f9 * s2;
    s_4c154 = f8 * c1 + f7 * s1;
    s_4c158 = f9 * c2 - s_4c144 * s2;
    s_4c15c = f7 * c1 - f8 * s1;
    f7 = s_4c134 * c3 + s_4c130 * s3;
    f6 = s_4c130 * c3 - s_4c134 * s3;
    f5 = s_4c138 * c2 + f7 * s2;
    s_4c148 = f6 * c1 + f5 * s1;
    s_4c14c = f7 * c2 - s_4c138 * s2;
    s_4c150 = f5 * c1 - f6 * s2;
}

/* FUN_0040a280 — listener world position */
void Sound_ListenerPos(float x, float y, float z) {
    s_lisX = x;
    s_lisY = y;
    s_lisZ = z;
}

/* FUN_0040a470 — project a source position through the listener basis and
 * attenuate toward the 0x55/2^? gain row ceiling.  x87 ROUND (fistp with the
 * default nearest-even control word) gives the same row as rintf; the
 * unsigned clamp matches the original's > 0x55 test. */
static void ComputePositionalRows(float x, float y, float z, float gain) {
    float dx = x - s_lisX;
    float dy = y - s_lisY;
    float dz = z - s_lisZ;
    float inv = 1.0f / sqrtf(dx * dx + dy * dy + dz * dz);
    float f1 = inv * s_4c160 * gain * s_4c168;
    i32 rowL = (i32)rintf((dz * inv * s_4c150 + dy * inv * s_4c14c +
                           dx * inv * s_4c148 + s_4c164) * f1);
    i32 rowR = (i32)rintf(f1 * (dx * inv * s_4c154 + dy * inv * s_4c158 +
                                dz * inv * s_4c15c + s_4c164));
    if ((u32)rowL > ROW_MAX) rowL = ROW_MAX;
    if ((u32)rowR > ROW_MAX) rowR = ROW_MAX;
    g_posRowL = rowL;
    g_posRowR = rowR;
}

/* FUN_0040a550 — the tick mixer: 7 pool channels + the music stream, all
 * adding quant pairs at head+lookahead. Channel/music wrap handling uses
 * the scratch copy + loop-start continuation, like the decode. */
static void MixTick(int quant) {
    if (quant < 0) quant = 0;
    for (int i = 0; i < 7; i++) {
        PoolSlot *sl = &g_pool[i];
        if (sl->start == 0) continue;
        ComputePositionalRows(sl->x, sl->y, sl->z,
                              g_masterSfx * sl->gain);
        u32 avail = (u32)(sl->end - sl->head);
        if ((u32)quant < avail) {
            Mix(sl->head, (u32)quant, g_posRowL, g_posRowR);
            sl->head += quant;
        } else {
            /* avail <= quant here: the scratch holds the drained tail then
             * the (quant-avail) fresh bytes from the loop start */
            u32 put = avail;
            memcpy(g_scratch, sl->head, put);
            memcpy(g_scratch + put, sl->start,
                   (size_t)((u32)quant - put) < sizeof(g_scratch) - put
                       ? (size_t)((u32)quant - put)
                       : sizeof(g_scratch) - put);
            sl->head = sl->start + ((u32)quant - put);
            Mix(g_scratch, (u32)quant, g_posRowL, g_posRowR);
        }
    }
    /* music stream (src: a550's tail branch) */
    if (g_fPlaying == 0) { g_musMissing = 1; return; }  /* DAT_0043cbf0 */
    g_musMissing = 0;
    {
        u32 avail = (u32)(g_musEnd - g_musHead);
        if ((u32)quant < avail) {
            Mix(g_musHead, (u32)quant, g_musicRowL, g_musicRowR);
            g_musHead += quant;
        } else {
            memcpy(g_scratch, g_musHead, avail);
            memcpy(g_scratch + avail, g_musStart,
                   (size_t)((u32)quant - avail) < sizeof(g_scratch) - avail
                       ? (size_t)((u32)quant - avail)
                       : sizeof(g_scratch) - avail);
            g_musHead = g_musStart + ((u32)quant - avail);
            Mix(g_scratch, (u32)quant, g_musicRowL, g_musicRowR);
        }
    }
}

/* ------------------------------------------------------ wavepack binding -- */
/* src: FUN_0040aac0 — slot i binds the FIRST wavepack entry whose id dword
 * matches SFX_IDS[i] (the "{id,ptr,len}" triple search of FUN_00409990). */
void Sfx_BindNames(void) {                                   /* FUN_00420f60 */
    const u8 *bank = g_music29 ? g_music29->view : 0;
    u32 bankLen = g_music29 ? g_music29->size : 0;
    for (int i = 0; i < MAX_SFX; i++) {
        u32 id = SFX_IDS[i];
        if (id == 0) continue;
        for (int e = 0; e < g_sfxCount; e++) {
            u32 nm;
            memcpy(&nm, g_sfx[e].name, 4);
            if (nm != id) continue;
            if (g_sfx[e].offset < bankLen &&
                bankLen - g_sfx[e].offset >= g_sfx[e].size) {
                g_slots[i].ptr = bank + g_sfx[e].offset;
                g_slots[i].len = g_sfx[e].size;
            }
            break;    /* FIRST match wins (dup ids resolve to entry #first) */
        }
    }
}

/* --------------------------------------------------------------- music ---- */
/* src: FUN_0040ac80 Music_TrackOpen — name template "music\00.mus" with the
 * two digit chars at [6]/[7]; the 0x400 page-warm prefetch is kept. */
static int Music_TrackOpen(int num) {
    if (g_trackObj) return 0;
    int tens = num / 10, ones = 0;
    ones = num - tens * 10;
    char name[MAX_PATH * 2];
    snprintf(name, sizeof(name), "%smusic/%c%c.mus",
             g_musicDir, (char)('0' + tens), (char)('0' + ones));
    ResFile *obj = ResOpen(name, 0);
    g_trackObj = obj;                            /* DAT_00516b0c          */
    if (!obj || !obj->view) {
        if (obj) { ResClose(obj); g_trackObj = 0; }
        return 0;
    }
    g_musStart = obj->view;                      /* DAT_0044c00c          */
    g_musHead  = obj->view;                      /* DAT_0044c018          */
    g_musEnd   = obj->view + obj->size;          /* DAT_0044c020          */
    for (volatile const char *p = (volatile const char *)obj->view;
         p < (volatile const char *)(obj->view + obj->size); p += 0x400) {
        (void)*p;
    }
    return 1;
}

/* the switch-close pair of FUN_0040ad60 (release mapping + free obj) */
static void Music_CloseTrack(void) {
    if (g_trackObj) { ResClose(g_trackObj); g_trackObj = 0; }
}

void Music_SetTrack(int track, float vol) {      /* FUN_0040af00          */
    g_queuedTrack = track;                       /* DAT_0043cc58          */
    g_queuedVol   = vol;                         /* DAT_0046a69c          */
}

void Music_Fade(float f) {                       /* FUN_0040af20          */
    g_fadeRate = -f;                             /* DAT_00516b08          */
    g_queuedTrack = -1;
}

void Music_SetMusicDir(const char *dir) {
    size_t n;
    if (!dir) { g_musicDir[0] = 0; return; }
    snprintf(g_musicDir, sizeof(g_musicDir), "%s", dir);
    n = strlen(g_musicDir);
    while (n > 1 && (g_musicDir[n - 1] == '\\' || g_musicDir[n - 1] == '/'))
        g_musicDir[--n] = 0;
    if (n > 6 && (_stricmp(g_musicDir + n - 6, "\\music") == 0 ||
                  _stricmp(g_musicDir + n - 6, "/music") == 0)) {
        g_musicDir[n - 6] = 0;
        n = n - 6;
    }
    if (n == 0 || (g_musicDir[n - 1] != '\\' && g_musicDir[n - 1] != '/')) {
        if (n + 1 < sizeof(g_musicDir)) {
            g_musicDir[n++] = '/';
            g_musicDir[n] = 0;
        }
    }
}

/* in-game track rotation (src: FUN_00420ca0 reset / FUN_00420ce0 LRU pick).
 * Ten counters, min = least recently played; the pick scans cyclically and
 * stops on the (rand & 0x15)+1-th min entry (slot 0 pre-armed to 1). The
 * decompile's FUN_0042ec1f LCG (state DAT_0043f670) is shared with the game
 * entity code, which is not ported yet; keep the exact sequence here and
 * merge the state when FUN_0042ec1f lands. */
static u32 g_trackRot[10];
static u32 g_randState = 1;                    /* DAT_0043f670 (.data init = 1) */
void Music_RotationReset(void) {               /* FUN_00420ca0 */
    int i;
    g_trackRot[0] = 1;
    for (i = 1; i < 10; i++) g_trackRot[i] = 0;
}
u32 Sound_Rand(void) {                         /* FUN_0042ec1f */
    g_randState = g_randState * 0x343fdu + 0x269ec3u;
    return (g_randState >> 16) & 0x7fff;
}
int Music_RotationNext(void) {                 /* FUN_00420ce0 */
    u32 minv = 1000, r, matched = 0;
    int i;
    for (i = 0; i < 10; i++) if (g_trackRot[i] < minv) minv = g_trackRot[i];
    r = Sound_Rand();
    i = 0;
    for (;;) {
        if (++i == 10) i = 0;
        if (g_trackRot[i] != minv) continue;
        if (++matched >= (r & 0x15) + 1) break;
    }
    g_trackRot[i]++;
    return i;
}

/* Music_Stepper (src: FUN_0040ad90): the fade state machine + the L/R row
 * refresh; the queued track opens only once the mixer reports the stream
 * drained (DAT_0043cbf0). Rows stay stale when sound is off (1:1). */
void Music_Stepper(float dt) {
    if (g_dsLevel == 0) return;
    if (g_fPlaying) {
        float rate = g_fadeRate;
        if (rate > 0.0f) {
            g_musicVol += dt * rate;
            if (g_musicVol > 1.0f) { g_musicVol = 1.0f; g_fadeRate = 0.0f; }
        } else if (rate < 0.0f) {
            g_musicVol += dt * rate;
            if (g_musicVol < 0.0f) {
                g_musicVol = 0.0f;
                g_fadeRate = 0.0f;
                g_fPlaying = 0;
            }
        }
    } else {
        if (g_queuedTrack != -1 && g_musMissing) {
            Music_CloseTrack();
            if (Music_TrackOpen(g_queuedTrack)) {
                g_fPlaying = 1;
                g_fadeRate = g_queuedVol;        /* instant-reach quirk   */
            }
            g_queuedTrack = -1;
        }
    }
    g_musicRowL = (i32)(g_musicMaster * g_balL * g_musicVol * SFX_ROWSCALE);
    g_musicRowR = (i32)(g_musicMaster * g_balR * g_musicVol * SFX_ROWSCALE);
}

/* ----------------------------------------------------------------- SFX ---- */
void Sfx_SetMasterVolume(float v) { g_masterSfx = v; }    /* DAT_0043cbdc */
float Sfx_GetMasterVolume(void) { return g_masterSfx; }
void Music_SetMasterVolume(float v) { g_musicMaster = v; }
float Music_GetMasterVolume(void) { return g_musicMaster; } /* DAT_0043cbe0 */
void Music_SetBalance(float l, float r) { g_balL = l; g_balR = r; } /* FUN_0040af40 */

/* FUN_0040ab10 SfxPlay — master-row one-shot into the accumulation ring */
void SfxPlay(int idx) {
    if (g_dsLevel == 0) return;
    if (idx < 0 || idx >= MAX_SFX) return;   /* defensive; callers < 64    */
    const u8 *ptr = g_slots[idx].ptr;
    u32 len = g_slots[idx].len;
    if (!ptr || len == 0) return;            /* unbound slot = silent      */
    i32 row = (i32)(g_masterSfx * SFX_ROWSCALE);
    Mix(ptr, len, row, row);
}

/* FUN_0040ab50 SfxPlayAt — positional one-shot */
void SfxPlayAt(int idx, float x, float y, float z, float gain) {
    if (g_dsLevel == 0) return;
    if (idx < 0 || idx >= MAX_SFX) return;
    const u8 *ptr = g_slots[idx].ptr;
    u32 len = g_slots[idx].len;
    if (!ptr || len == 0) return;
    ComputePositionalRows(x, y, z, g_masterSfx * gain);
    Mix(ptr, len, g_posRowL, g_posRowR);
}

/* FUN_0040abb0 — start a looped positional channel.  Sound-off returns 7
 * without touching the pool; otherwise the first free slot of the seven
 * mixed slots wins.  If all seven are busy the original still writes slot 7
 * (never mixed) and returns its handle 8. */
int Sfx_StartLoop(int idx, float x, float y, float z, float gain) {
    int i;
    const u8 *ptr;
    u32 len;
    PoolSlot *sl;
    if (g_dsLevel == 0) return 7;
    if (idx < 0 || idx >= MAX_SFX) return 7;
    ptr = g_slots[idx].ptr;
    len = g_slots[idx].len;
    i = 0;
    while (i < 7 && g_pool[i].start != 0) i++;
    sl = &g_pool[i];
    sl->x = x; sl->y = y; sl->z = z;
    sl->gain = gain;
    sl->end   = ptr + len;
    sl->head  = ptr;
    sl->start = ptr;
    return i + 1;                                /* handle = slot+1       */
}

void Sfx_MoveChannel(int handle, float x, float y, float z) {  /* 0040ac30 */
    if (handle < 1 || handle > 8) return;
    PoolSlot *sl = &g_pool[handle - 1];
    sl->x = x; sl->y = y; sl->z = z;
}

/* FUN_0040ac60 — stop: poke the slot start ptr to 0 (the 0x44c160+handle*0x20
 * address resolves to pool slot [handle-1]); the original ignores the call
 * while sound is disabled. */
void Sfx_StopChannel(int handle) {
    if (g_dsLevel == 0) return;
    if (handle < 1 || handle > 8) return;
    g_pool[handle - 1].start = 0;
}

#ifndef __EMSCRIPTEN__
/* ------------------------------------------------- the streamer thread ---- */
/* FUN_0040a7b0 — mode1/mode2 streaming loop with the pause spin */
static DWORD WINAPI SoundThread(LPVOID arg) {
    (void)arg;
    if (g_dsBuf == 0 || g_dsLevel == 0) return 0;
    /* FUN_00408e60 — prologue helper, skipped (semantics open) */

    if (g_dsLevel == 2) {                        /* mode2 one-time scalers */
        g_lockSize  *= 6;                        /* 3000 -> 18000          */
        g_sleepMs   *= 5;                        /* 40 -> 200              */
        g_lookahead *= 5;                        /* 11200 -> 56000         */
    }
    u32 last = 0;                                /* thread-local cursor pin */
    while (g_threadRun) {                        /* DAT_0043cc4c           */
        DWORD pos = 0;                           /* GetCurrentPosition arg3 */
        u32 d = 0;
        void *p1 = 0, *p2 = 0;
        u32 n1 = 0, n2 = 0;
        int lockOk = 0;
        do {
            /* pause spin (src: while(Sleep(cbe8), afc != 0) { b00 = afc; })
             * — pump sets afc, waits for b00, then Stops the buffer */
            do {
                Sleep(g_sleepMs);
            } while (g_pausing != 0 && (g_paused = g_pausing) != 0);
            g_paused = g_pausing;                /* (0 on the clean path)  */
            if (g_threadRun == 0) break;
            /* Original passes NULL for the play cursor and reads the third
             * argument (write cursor): GetCurrentPosition(buf, 0, &pos). */
            g_dsBuf->vt->GetCurrentPosition(g_dsBuf, 0, &pos);
            d = (u32)pos - last;
            if (pos < last) d += g_bufSize;
            last = pos;
        } while (d <= 8);
        if (g_threadRun == 0 || g_bufSize == 0) continue;
        MixTick((int)(d / 2u));                  /* FUN_0040a550(d/2)      */
        ClearAdvance(d << 2);                    /* FUN_0040a6d0(d<<2)     */
        u32 lockPos = (u32)pos;
        if (g_dsLevel == 2) {
            lockPos += MODE2_UAHEAD;
            if (lockPos >= g_bufSize) lockPos -= g_bufSize;
        }
        {
            unsigned long n1b = 0, n2b = 0;
            unsigned long hr = g_dsBuf->vt->Lock(g_dsBuf, lockPos, g_lockSize,
                                                 &p1, &n1b, &p2, &n2b, 0);
            if (hr == 0) {
                lockOk = 1;
                n1 = (u32)n1b; n2 = (u32)n2b;       /* DWORD -> working u32 */
            } else if (hr == DSERR_BUFFERLOST) {
                g_dsBuf->vt->Restore(g_dsBuf);
            }
        }
        if (lockOk) {
            g_readerPos = g_head;                /* DAT_0044c000 sync      */
            if (p1) Reader((u8 *)p1, n1);
            if (n2 && p2) Reader((u8 *)p2, n2);
            g_dsBuf->vt->Unlock(g_dsBuf, p1, n1, p2, n2);
        }
    }
    g_dsBuf->vt->Stop(g_dsBuf);                  /* FUN_0040a080 at exit   */
    return 0;
}

/* pause/resume handshake -------------------------------------------------- */
void Sound_Stop(void) {                          /* FUN_0040a080           */
    if (g_dsBuf) g_dsBuf->vt->Stop(g_dsBuf);
}

void Sound_Resume(void) {                        /* FUN_0040a040 + caller afc=0 */
    if (g_dsBuf) {
        unsigned long hr = g_dsBuf->vt->Play(g_dsBuf, 0, 0, 1);
        if (hr == DSERR_BUFFERLOST) {
            g_dsBuf->vt->Restore(g_dsBuf);
            g_dsBuf->vt->Play(g_dsBuf, 0, 0, 1);
        }
    }
    g_pausing = 0;                               /* FUN_004058a0 clears afc */
}

void Sfx_PauseRequested(void) {
    if (g_dsLevel == 0) return;
    g_pausing = 1;                               /* DAT_00516afc           */
    while (g_paused == 0) Sleep(5);              /* msg pump's b00 wait    */
    Sound_Stop();
}

/* -------------------------------------------------- init + shutdown ------- */
static HMODULE g_dsoundDll = 0;
typedef unsigned long (__stdcall *DsCreateFn)(const void *, void **, void *);

/* FUN_00409b70 — the composite sound boot (pool zero + ring + gain table +
 * the mode1 -> mode2 DSound ladder + thread spawn). */
void Sound_Initialize(void) {
    /* 1: channel memory zero (DAT_0044c180..0x44c280, 8 slots) */
    memset(g_pool, 0, sizeof(g_pool));
    /* 2: the ring 0x2b110 ints = 0x80 each */
    for (u32 i = 0; i < RING_DWORDS; i++) g_ring[i] = 0x80;
    g_head = 0;
    /* 3: gain tables */
    BuildGainTable();
    /* (boot.c already prints "\n--- DIRECT SOUND INITIALISATION --- ") */
    LogTaskOpen("Creating DS object...");
    g_dsoundDll = LoadLibraryA("dsound.dll");
    if (!g_dsoundDll) { LogLastErrorSet("dsound.dll"); LogTaskClose();
                        LogRaw("DS init error"); g_dsLevel = 0; return; }
    DsCreateFn create = (DsCreateFn)(void *)GetProcAddress(g_dsoundDll, "DirectSoundCreate");
    if (!create) { LogLastErrorSet("DirectSoundCreate"); LogTaskClose();
                   LogRaw("DS init error"); g_dsLevel = 0; return; }
    if (create(0, (void **)&g_dsound, 0) != 0 || g_dsound == 0) {
        LogLastErrorSet("DirectSoundCreate"); LogTaskClose();
        LogRaw("DS init error"); g_dsLevel = 0; return;
    }
    LogTaskClose();

    WAVEFORMATEX wfx;
    memset(&wfx, 0, sizeof(wfx));
    wfx.wFormatTag = 1;                 /* PCM                                  */
    wfx.nChannels = 2;
    wfx.nSamplesPerSec = 22050;
    wfx.nAvgBytesPerSec = 44100;
    wfx.nBlockAlign = 2;
    wfx.wBitsPerSample = 8;
    wfx.cbSize = 0;

    HWND hwnd = Win_GetHwnd();
    IDirectSoundBuffer *prim = 0, *sec = 0;
    AirxDsbDesc desc;
    unsigned long hr;

    /* --- mode 1: write-primary streaming (lvl 1) -------------------------- */
    LogTaskOpen("Trying first type of initialisation");
    hr = g_dsound->vt->SetCooperativeLevel(g_dsound, hwnd, 4);  /* WRITEPRIMARY */
    if (hr == 0) {
        LogRaw("Setting writeprimary coop.level - ok");
        memset(&desc, 0, sizeof(desc));
        desc.dwSize = sizeof(desc);              /* 0x24                            */
        desc.dwFlags = 0x81;                     /* PRIMARYBUFFER|GETCURPOS2       */
        hr = g_dsound->vt->CreateSoundBuffer(g_dsound, &desc, (void **)&prim, 0);
        if (hr == 0 && prim) {
            LogRaw("Creating primary sound buffer - ok");
            hr = prim->vt->SetFormat(prim, &wfx);
            if (hr == 0) {
                AirxDsbCaps caps;
                LogRaw("Setting primary buffer format - ok");
                memset(&caps, 0, sizeof(caps));
                caps.dwSize = sizeof(caps);
                (void)prim->vt->GetCaps(prim, &caps);  /* original ignores hr */
                g_bufSize = caps.dwBufferBytes;
                g_dsPrim = prim;
                g_dsBuf = prim;
                g_dsLevel = 1;
            } else {
                prim->vt->Release(prim);
                prim = 0;
            }
        } else if (prim) {
            prim->vt->Release(prim);
            prim = 0;
        }
    }
    if (g_dsLevel == 1) {
        LogTaskClose();                       /* closes "Trying first ..."     */
        LogRaw("- first type initialisation successful -");
    }

    /* --- mode 2: exclusive coop + locked secondary (lvl 2) ---------------- */
    if (g_dsLevel == 0) {
        LogLastErrorSet("writeprimary ladder");   /* the first task fails */
        LogTaskClose();
        LogTaskOpen("Trying second type of initialisation");
        hr = g_dsound->vt->SetCooperativeLevel(g_dsound, hwnd, 3);  /* EXCLUSIVE */
        if (hr == 0) {
            memset(&desc, 0, sizeof(desc));
            desc.dwSize = sizeof(desc);
            desc.dwFlags = 0x81;
            hr = g_dsound->vt->CreateSoundBuffer(g_dsound, &desc, (void **)&prim, 0);
            if (hr == 0 && prim) {
                prim->vt->SetFormat(prim, &wfx);   /* ok-or-fail both proceed */
                memset(&desc, 0, sizeof(desc));
                desc.dwSize = sizeof(desc);
                desc.dwFlags = 0;
                desc.dwBufferBytes = 0x10000;
                desc.lpwfxFormat = &wfx;
                hr = g_dsound->vt->CreateSoundBuffer(g_dsound, &desc, (void **)&sec, 0);
                if (hr == 0 && sec) {
                    g_dsPrim = prim;     /* mode2 keeps the primary (09b10 releases it) */
                    g_bufSize = 0x10000;
                    g_dsSec = sec;
                    g_dsBuf = sec;
                    g_dsLevel = 2;
                } else {
                    if (sec) { sec->vt->Release(sec); sec = 0; }
                    if (prim) { prim->vt->Release(prim); prim = 0; }
                }
            }
        }
    }

    if (g_dsLevel == 0) {
        /* the ladder failed: release everything (src: FUN_00409b10 tail) */
        if (prim) prim->vt->Release(prim);
        if (sec)  sec->vt->Release(sec);
        g_dsound->vt->Release(g_dsound);
        g_dsound = 0;
        LogRaw("DS init error");
        return;
    }

    LogTaskClose();                    /* closes the "Trying second ..."-task */
    /* src: WinMain calls FUN_00409b70(); FUN_0040a040(); then spawns the
     * streamer with SetThreadPriority(hThread, 2). */
    Sound_Resume();
    g_threadRun = 1;
    g_thread = CreateThread(0, 0, SoundThread, 0, 0, 0);
    if (g_thread) SetThreadPriority(g_thread, 2);
}

/* FUN_00409b10 — shutdown ladder (release secondary, primary, DSound) +
 * thread wind-down (the 0040a080 Stop happens in the thread's own exit) */
void Sound_Shutdown(void) {
    g_threadRun = 0;
    if (g_thread) {
        if (WaitForSingleObject(g_thread, 4000) == WAIT_TIMEOUT) {
            TerminateThread(g_thread, 0);
        }
        CloseHandle(g_thread);
        g_thread = 0;
    }
    if (g_dsSec)  { g_dsSec->vt->Release(g_dsSec);  g_dsSec = 0; }
    if (g_dsPrim) { g_dsPrim->vt->Release(g_dsPrim); g_dsPrim = 0; }
    if (g_dsound) { g_dsound->vt->Release(g_dsound); g_dsound = 0; }
    g_dsBuf = 0;
    g_dsLevel = 0;
    if (g_dsoundDll) { FreeLibrary(g_dsoundDll); g_dsoundDll = 0; }
    Music_CloseTrack();   /* mirrors Music_Close (FUN_0040ad60) on the way out */
}

#else  /* __EMSCRIPTEN__ */

/* ---------------------------------------------------- browser audio backend */
/* The software mixer above is unchanged.  Instead of the DirectSound ring
 * thread, the browser's ScriptProcessor pulls mixed PCM via WebAudio_Fill():
 * MixTick/ClearAdvance/Reader advance the original ring and the stereo 8-bit
 * result is converted to float [-1,1].  The ring lookahead gives the same
 * ~63 ms latency as the original streaming pipeline. */
static float g_webOut[2 * 8192];
static u8    g_webPcm[2 * 8192];
static int   g_webPaused = 0;
static int   g_webAudioReady = 0;

EM_JS(void, Web_AudioInit, (void), {
    if (Module['_audioCtx']) return;
    try {
        var AC = window.AudioContext || window.webkitAudioContext;
        var ctx = null;
        try { ctx = new AC({ sampleRate: 22050 }); }
        catch (e0) { ctx = new AC(); }
        Module['_audioCtx'] = ctx;
        var proc = ctx.createScriptProcessor(1024, 2, 2);
        Module['_audioProc'] = proc;
        proc.onaudioprocess = function (ev) {
            var l = ev.outputBuffer.getChannelData(0);
            var r = ev.outputBuffer.getChannelData(1);
            var n = l.length;
            var ratio = 22050 / ctx.sampleRate;
            var inN = (ratio === 1) ? n : Math.max(1, Math.round(n * ratio));
            if (inN > 8192) inN = 8192;
            var ptr = Module['_WebAudio_Fill'](inN);
            if (!ptr) {
                for (var i = 0; i < n; i++) { l[i] = 0; r[i] = 0; }
                return;
            }
            var off = ptr >> 2;
            if (ratio === 1 && inN === n) {
                for (var i = 0; i < n; i++) {
                    l[i] = HEAPF32[off + 2 * i];
                    r[i] = HEAPF32[off + 2 * i + 1];
                }
            } else {
                for (var i = 0; i < n; i++) {
                    var x = i * inN / n;
                    var i0 = Math.floor(x);
                    if (i0 >= inN) i0 = inN - 1;
                    var i1 = i0 + 1; if (i1 >= inN) i1 = inN - 1;
                    var f = x - i0;
                    l[i] = HEAPF32[off + 2 * i0] * (1 - f) + HEAPF32[off + 2 * i1] * f;
                    r[i] = HEAPF32[off + 2 * i0 + 1] * (1 - f) + HEAPF32[off + 2 * i1 + 1] * f;
                }
            }
        };
        proc.connect(ctx.destination);
        var resume = function () {
            if (ctx.state === 'suspended') { ctx.resume(); }
        };
        window.addEventListener('pointerdown', resume);
        window.addEventListener('keydown', resume);
    } catch (e) {
        Module['_audioCtx'] = null;
        console.warn('WebAudio init failed:', e);
    }
});

EM_JS(void, Web_AudioStop, (void), {
    var ctx = Module['_audioCtx'];
    if (ctx && ctx.close) { try { ctx.close(); } catch (e) {} }
    Module['_audioCtx'] = null;
    Module['_audioProc'] = null;
});

EMSCRIPTEN_KEEPALIVE
float *WebAudio_Fill(int frames) {
    int i;
    if (frames < 0) frames = 0;
    if (frames > 8192) frames = 8192;
    if (g_dsLevel == 0 || g_webPaused) {
        for (i = 0; i < frames; i++) {
            g_webOut[2 * i] = 0.0f;
            g_webOut[2 * i + 1] = 0.0f;
        }
        return g_webOut;
    }
    MixTick(frames);
    ClearAdvance((u32)frames * 8u);
    g_readerPos = g_head;
    Reader(g_webPcm, (u32)frames * 2u);
    for (i = 0; i < frames; i++) {
        g_webOut[2 * i]     = ((float)g_webPcm[2 * i] - 128.0f) * (1.0f / 128.0f);
        g_webOut[2 * i + 1] = ((float)g_webPcm[2 * i + 1] - 128.0f) * (1.0f / 128.0f);
    }
    return g_webOut;
}

void Sound_Stop(void) { g_webPaused = 1; }
void Sound_Resume(void) { g_webPaused = 0; g_pausing = 0; }
void Sfx_PauseRequested(void) { g_webPaused = 1; g_pausing = 1; g_paused = 1; }

void Sound_Initialize(void) {
    memset(g_pool, 0, sizeof(g_pool));
    for (u32 i = 0; i < RING_DWORDS; i++) g_ring[i] = 0x80;
    g_head = 0;
    BuildGainTable();
    LogTaskOpen("Creating DS object...");
    LogTaskClose();
    LogRaw("Setting writeprimary coop.level - ok");
    LogTaskOpen("Trying first type of initialisation");
    LogRaw("Creating primary sound buffer - ok");
    LogRaw("Setting primary buffer format - ok");
    LogTaskClose();
    LogRaw("- first type of initialisation successful -");
    g_bufSize = 0x10000;
    g_dsLevel = 1;
    g_threadRun = 1;
    Sound_Resume();
    Web_AudioInit();
    g_webAudioReady = 1;
}

void Sound_Shutdown(void) {
    g_webPaused = 1;
    g_dsLevel = 0;
    g_threadRun = 0;
    if (g_webAudioReady) { Web_AudioStop(); g_webAudioReady = 0; }
    Music_CloseTrack();
}

#endif /* __EMSCRIPTEN__ */
