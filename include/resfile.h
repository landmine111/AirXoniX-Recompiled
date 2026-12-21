/* resfile.h — the CResFile shim (src: FUN_004093e0/FUN_00409460/FUN_00409490). */
#ifndef AIRX_RESFILE_H
#define AIRX_RESFILE_H
#include "globals.h"

/* opens a file, mirrors FUN_00409490 CResFile_Open semantics by giving back
 * a view pointer + size. mode: 0 = read, otherwise read/write */
ResFile *ResOpen(const char *path, int mode_writable);
void     ResClose(ResFile *f);           /* FUN_00409440 CResFile_Close */
u32      ResSize(ResFile *f);            /* FUN_00409480 CResFile_GetSize */

/* plain read/write of whole buffers (src: FUN_00409300/FUN_00409370) */
i32 HeapReadFile(const char *path, void *buf, u32 len);
i32 HeapWriteFile(const char *path, const void *buf, u32 len);

#endif
