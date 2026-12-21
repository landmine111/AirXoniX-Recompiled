/* resfile.c — the CResFile shim. The original memory-maps each file
 * (CreateFileA + CreateFileMappingA + MapViewOfFile); we read the file into
 * RAM and hand back (view, size). Semantics match what the game code used. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "resfile.h"

ResFile *ResOpen(const char *path, int mode_writable) {
    FILE *f = fopen(path, mode_writable ? "r+b" : "rb");
    if (!f) return 0;
    ResFile *r = (ResFile *)calloc(1, sizeof(ResFile));
    snprintf(r->name, sizeof(r->name), "%s", path);
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    r->size = (u32)sz;
    r->opened = 1;
    if (mode_writable) {
        r->fh = 1;
        /* keep the FILE* in view? we use malloc buffer + writeback in ResClose */
        r->maphandle = (u32)(size_t)f;  /* stash */
    } else {
        u8 *buf = (u8 *)malloc(sz > 0 ? (size_t)sz : 1);
        fread(buf, 1, (size_t)sz, f);
        r->view = buf;
        fclose(f);
    }
    return r;
}

void ResClose(ResFile *r) {
    if (!r) return;
    if (r->fh) {
        FILE *f = (FILE *)(size_t)r->maphandle;
        if (f && r->view && r->size) {
            fseek(f, 0, SEEK_SET);
            fwrite(r->view, 1, r->size, f);
        }
        if (f) fclose(f);
    }
    free(r->view);
    free(r);
}

u32 ResSize(ResFile *r) { return r ? r->size : 0; }

i32 HeapReadFile(const char *path, void *buf, u32 len) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    size_t got = fread(buf, 1, len, f);
    fclose(f);
    return (i32)got;
}

i32 HeapWriteFile(const char *path, const void *buf, u32 len) {
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    size_t put = fwrite(buf, 1, len, f);
    fclose(f);
    return (i32)put;
}
