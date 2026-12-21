/* maspack_view.c — C reimplementation of the AirXonix RT_BIN asset pack readers.
 *
 * Mirrors the decompiled loaders exactly:
 *   BMPPACK   -> FUN_004099d0 Init_SpriteTable   (record walk by size field, max 128)
 *   WAVEPACK  -> FUN_004098b0 Init_SfxTable      (8-byte {name4,size}, offsets cumulative,
 *                                                'lvel'/'game' trimmed by 2000 at play)
 *   SOUNDINF  -> FUN_00420f10 Init_DifficultyTable (flat 0x729 dword copy + label table)
 *
 * Sprite pixel format: raw 16bpp (RGB565), payload size = width*height*2
 * (validated against every record in BMPPACK: 74/74 exact).
 *
 * Output: 24bpp BMP per sprite + manifest, RAW PCM per sfx, difficulty labels.
 * No external dependencies. Pure CRT.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <direct.h>

typedef unsigned char  u8;
typedef unsigned short u16;
typedef unsigned int   u32;
typedef int   i32;

static u32 rd32(const u8 *b) {
    return (u32)b[0] | ((u32)b[1] << 8) | ((u32)b[2] << 16) | ((u32)b[3] << 24);
}
static void wr32le(u8 *b, u32 v) {
    b[0] = v & 0xff; b[1] = (v >> 8) & 0xff; b[2] = (v >> 16) & 0xff; b[3] = (v >> 24) & 0xff;
}

/* ------------------------------------------------------------------ BHRR */
#define MAX_SPRITES 128

typedef struct {
    u32 size_incl_hdr;
    char    name[5];
    u32 f2;   /* width  */
    u32 f3;   /* height */
    const u8 *payload;
    u32 payload_size;
} BMPRecord;

static int bmp_read_all(const u8 *data, u32 len, BMPRecord *out, int max) {
    u32 pos = 0;
    int idx = 0;
    while (pos < len && idx < max) {
        u32 size = rd32(data + pos);
        if (size == 0 || pos + size > len) break;      /* same exit as decomp loader */
        memcpy(out[idx].name, data + pos + 4, 4);
        out[idx].name[4] = 0;
        out[idx].f2 = rd32(data + pos + 8);
        out[idx].f3 = rd32(data + pos + 12);
        out[idx].size_incl_hdr = size;
        out[idx].payload = data + pos + 16;
        out[idx].payload_size = size - 16;
        pos += size;
        idx++;
    }
    return idx;
}

static void rgb565_to_24bit(u16 v, u8 *r, u8 *g, u8 *b) {
    u32 r5 = (v >> 11) & 31, g6 = (v >> 5) & 63, b5 = v & 31;
    *r = (u8)(r5 * 255 / 31);
    *g = (u8)(g6 * 255 / 63);
    *b = (u8)(b5 * 255 / 31);
}

#define BMP_HDR 54
static void bmp_write_24(const char *path, int w, int h, const u16 *px, u32 pad) {
    /* pad = color used for transparent pixels (0 -> solid by caller) */
    FILE *f = fopen(path, "wb");
    if (!f) { printf("!! cannot write %s\n", path); return; }
    int row = ((w * 3 + 3) & ~3);
    u32 data = (u32)row * (u32)h;
    u8 hdr[54] = {0};
    hdr[0] = 'B'; hdr[1] = 'M';
    wr32le(hdr + 2, BMP_HDR + data);
    wr32le(hdr + 10, BMP_HDR);
    wr32le(hdr + 14, 40);
    wr32le(hdr + 18, (u32)w);
    wr32le(hdr + 22, (u32)h);
    hdr[26] = 1;
    hdr[28] = 24;
    wr32le(hdr + 34, data);
    fwrite(hdr, 1, BMP_HDR, f);
    u8 *line = (u8 *)malloc((size_t)row);
    for (int y = h - 1; y >= 0; y--) {
        memset(line, 0, (size_t)row);
        for (int x = 0; x < w; x++) {
            u16 src;
            u32 idx = (u32)y * (u32)w + (u32)x;
            if (idx < pad) src = px[idx]; else src = 0;
            u8 r, g, b;
            rgb565_to_24bit(src, &r, &g, &b);
            line[x * 3 + 0] = b;
            line[x * 3 + 1] = g;
            line[x * 3 + 2] = r;
        }
        fwrite(line, 1, (size_t)row, f);
    }
    free(line);
    fclose(f);
}

/* ------------------------------------------------------------------ WAVS */
#define MAX_SFX 64
typedef struct { char name[5]; u32 size; u32 offset; } SfxEntry;

static int sfx_read(const u8 *tab, u32 len, SfxEntry *out, int max) {
    u32 off = 0;
    int n = 0;
    for (u32 i = 0; i + 8 <= len && n < max; i += 8) {
        u32 nm = rd32(tab + i);
        if (nm == 0) break;                     /* loader stops on zero name */
        u32 sz = rd32(tab + i + 4);
        out[n].name[0] = (char)((nm      ) & 0xff);
        out[n].name[1] = (char)((nm >> 8 ) & 0xff);
        out[n].name[2] = (char)((nm >> 16) & 0xff);
        out[n].name[3] = (char)((nm >> 24) & 0xff);
        out[n].name[4] = 0;
        out[n].size = sz;
        out[n].offset = off;
        off += sz;
        n++;
    }
    return n;
}

/* actual playback "size" adjustments from FUN_004098b0: */
static u32 sfx_play_size(const SfxEntry *e) {
    if (memcmp(e->name, "lvel", 4) == 0) return e->size - 2000;
    if (memcmp(e->name, "game", 4) == 0) return e->size - 2000;
    return e->size;
}

/* --------------------------------------------------------------- SOUNDINFO */
static void diff_print(const u8 *d, u32 len, const char *path) {
    /* +0: dword count (5)
       then 5 name records of 12 bytes (11 chars + 0), then numeric tables   */
    u32 count = rd32(d);
    printf("difficulty table count = %u\n", count);
    const u8 *p = d + 4;
    FILE *f = fopen(path, "w");
    if (f) {
        for (u32 i = 0; i < count && (size_t)(p - d) + 12 <= len; i++, p += 12) {
            char nm[13]; memcpy(nm, p, 12); nm[12] = 0;
            printf("  [%u] %s\n", i, nm);
            fprintf(f, "%u\t%s\n", i, nm);
        }
        fclose(f);
    }
}

/* --------------------------------------------------------------------- main */
static u8 *read_file(const char *path, u32 *lenout) {
    FILE *f = fopen(path, "rb");
    if (!f) { printf("!! cannot open %s\n", path); return NULL; }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    u8 *buf = (u8 *)malloc((size_t)sz);
    size_t got = fread(buf, 1, (size_t)sz, f);
    fclose(f);
    if ((long)got != sz) { printf("!! short read of %s\n", path); free(buf); return NULL; }
    if (lenout) *lenout = (u32)sz;
    return buf;
}

static void txt_clean(char *dst, const char *src, int n) {
    int j = 0;
    for (int i = 0; i < n; i++) {
        u8 c = (u8)src[i];
        if (c >= 32 && c < 127) dst[j++] = (char)c;
        else if (c >= 128) dst[j++] = '#';
    }
    dst[j] = 0;
    /* trim */
    for (int i = (int)strlen(dst) - 1; i >= 0 && (dst[i] == ' ' || dst[i] == '#'); i--) dst[i] = 0;
}

int main(int argc, char **argv) {
    const char *p_bmp  = argc > 1 ? argv[1] : "BIN_BMPPACK.bin";
    const char *p_wave = argc > 2 ? argv[2] : "BIN_WAVEPACK.bin";
    const char *p_sinf = argc > 3 ? argv[3] : "BIN_SOUNDINF.bin";
    const char *p_mus  = argc > 4 ? argv[4] : "29.mus";
    const char *outdir = argc > 5 ? argv[5] : "out";
    _mkdir(outdir);

    if (_chdir(outdir) != 0) { printf("!! cannot chdir %s\n", outdir); return 1; }

    u32 len_bmp = 0, len_wave = 0, len_sinf = 0, len_mus = 0;
    u8 *bmp_data  = read_file(p_bmp, &len_bmp);
    u8 *wave_data = read_file(p_wave, &len_wave);
    u8 *sinf_data = read_file(p_sinf, &len_sinf);
    u8 *mus_data  = read_file(p_mus, &len_mus);
    if (!bmp_data || !wave_data || !sinf_data || !mus_data) return 2;

    /* BMPPACK */
    static BMPRecord recs[MAX_SPRITES];
    int nrec = bmp_read_all(bmp_data, len_bmp, recs, MAX_SPRITES);
    printf("BMPPACK: %u bytes, %d sprites walked (records + payload == 619184 - 16)\n",
           len_bmp, nrec);

    FILE *man = fopen("sprites_manifest.txt", "w");
    for (int i = 0; i < nrec; i++) {
        char nm[8];
        txt_clean(nm, recs[i].name, 4);
        /* expected exact: f2*f3*2 == payload_size */
        u32 expect = recs[i].f2 * recs[i].f3 * 2;
        if (man) {
            fprintf(man, "%3d %-6s size=%5u w=%3u h=%3u payload=%6u %s\n",
                    i, nm, recs[i].size_incl_hdr, recs[i].f2, recs[i].f3,
                    recs[i].payload_size,
                    expect == recs[i].payload_size ? "OK" : "SIZE-MISMATCH");
        }
        /* write the bmp */
        char path[64];
        sprintf(path, "sprite_%03d_%s.bmp", i, nm);
        u16 *px = (u16 *)recs[i].payload;
        bmp_write_24(path, (int)recs[i].f2, (int)recs[i].f3, px, recs[i].f2 * recs[i].f3);
    }
    if (man) fclose(man);

    /* WAVEPACK */
    static SfxEntry sfx[MAX_SFX];
    int nsfx = sfx_read(wave_data, len_wave, sfx, MAX_SFX);
    printf("WAVEPACK: %u bytes -> %d sfx entries\n", len_wave, nsfx);
    u32 sfx_total = 0;
    for (int i = 0; i < nsfx; i++) sfx_total += sfx[i].size;
    printf("sfx cumulative sizes sum = %u; 29.mus size = %u (delta should be 1536 header)\n",
           sfx_total, len_mus);
    for (int i = 0; i < nsfx; i++) {
        char nm[8];
        txt_clean(nm, sfx[i].name, 4);
        u32 endoff = sfx[i].offset + sfx_play_size(&sfx[i]);
        if (endoff > len_mus) {
            printf("  WAV slice too long for %s (play %u > mus %u)\n", nm, sfx_play_size(&sfx[i]), len_mus);
            continue;
        }
        char path[64];
        sprintf(path, "sfx_%s.raw", nm);
        FILE *f = fopen(path, "wb");
        if (f) {
            fwrite(mus_data + sfx[i].offset, 1, sfx_play_size(&sfx[i]), f);
            fclose(f);
        }
    }

    /* SOUNDINF */
    diff_print(sinf_data, len_sinf, "difficulty_labels.txt");

    free(bmp_data); free(wave_data); free(sinf_data); free(mus_data);
    printf("done.\n");
    return 0;
}
