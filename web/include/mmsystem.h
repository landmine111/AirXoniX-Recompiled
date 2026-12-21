#ifndef AIRX_WEB_MMSYSTEM_H
#define AIRX_WEB_MMSYSTEM_H
#include <windows.h>
static inline DWORD timeBeginPeriod(UINT p) { (void)p; return 0; }
static inline DWORD timeEndPeriod(UINT p) { (void)p; return 0; }
#endif
