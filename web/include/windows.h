/* Minimal Win32 compatibility layer for the Emscripten (web) build.
 * Only the types/macros/functions the port actually references are provided. */
#ifndef AIRX_WEB_WINDOWS_H
#define AIRX_WEB_WINDOWS_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <strings.h>
#include <emscripten.h>

#ifndef MAX_PATH
#define MAX_PATH 260
#endif

typedef uint8_t  BYTE;
typedef uint16_t WORD;
typedef uint32_t DWORD;
typedef int32_t  LONG;
typedef uint32_t ULONG;
typedef uint64_t ULONGLONG;
typedef int64_t  LONGLONG;
typedef int      BOOL;
typedef uint32_t UINT;
typedef uint32_t ATOM;
typedef uint16_t SHORT;
typedef uintptr_t WPARAM;
typedef intptr_t  LPARAM;
typedef intptr_t  LRESULT;
typedef void *HANDLE;
typedef void *HWND;
typedef void *HDC;
typedef void *HINSTANCE;
typedef void *HICON;
typedef void *HCURSOR;
typedef void *HBRUSH;
typedef void *HBITMAP;
typedef void *HMODULE;
typedef void *HKEY;
typedef void *LPVOID;
typedef const void *LPCVOID;
typedef char *LPSTR;
typedef const char *LPCSTR;

#ifndef TRUE
#define TRUE 1
#endif
#ifndef FALSE
#define FALSE 0
#endif

#define WINAPI
#define CALLBACK
#ifndef __stdcall
#define __stdcall
#endif
#ifndef __cdecl
#define __cdecl
#endif

/* Keystate / virtual-key constants used by the game code */
#define VK_BACK     0x08
#define VK_TAB      0x09
#define VK_RETURN   0x0D
#define VK_SHIFT    0x10
#define VK_CONTROL  0x11
#define VK_MENU     0x12
#define VK_PAUSE    0x13
#define VK_ESCAPE   0x1B
#define VK_SPACE    0x20
#define VK_PRIOR    0x21
#define VK_NEXT     0x22
#define VK_END      0x23
#define VK_HOME     0x24
#define VK_LEFT     0x25
#define VK_UP       0x26
#define VK_RIGHT    0x27
#define VK_DOWN     0x28
#define VK_INSERT   0x2D
#define VK_DELETE   0x2E
#define VK_F1       0x70
#define VK_F10      0x79
#define VK_F11      0x7A

/* Timing: emscripten_get_now() is milliseconds since the page/runtime started. */
static inline DWORD GetTickCount(void) {
    return (DWORD)(uint32_t)emscripten_get_now();
}
static inline ULONGLONG GetTickCount64(void) {
    return (ULONGLONG)emscripten_get_now();
}
static inline void Sleep(DWORD ms) {
    (void)ms; /* web version of the frame loop yields in Win_Frame */
}

/* GetAsyncKeyState is implemented in shim/window.c (reads the input key array). */
SHORT GetAsyncKeyState(int vk);

/* StringBuilder-ish / simple C library helper used by the Windows sources */
static inline int _stricmp(const char *a, const char *b) { return strcasecmp(a, b); }

/* ---- single-threaded stubs for render3d.c's optional worker pool ---- */
typedef struct {
    DWORD dwNumberOfProcessors;
    DWORD dwProcessorType;
} SYSTEM_INFO;
static inline void GetSystemInfo(SYSTEM_INFO *si) {
    if (si) { si->dwNumberOfProcessors = 1; si->dwProcessorType = 0; }
}

typedef DWORD (WINAPI *LPTHREAD_START_ROUTINE)(LPVOID);
#define INFINITE 0xFFFFFFFFu
#define WAIT_TIMEOUT 258u
static inline HANDLE CreateEventA(void *sa, BOOL manual, BOOL init, const char *name) {
    (void)sa; (void)manual; (void)init; (void)name; return (HANDLE)0;
}
static inline BOOL SetEvent(HANDLE h) { (void)h; return TRUE; }
static inline BOOL ResetEvent(HANDLE h) { (void)h; return TRUE; }
static inline DWORD WaitForSingleObject(HANDLE h, DWORD ms) { (void)h; (void)ms; return 0; }
static inline HANDLE CreateThread(void *sa, size_t stack, LPTHREAD_START_ROUTINE fn,
                                  LPVOID param, DWORD flags, DWORD *tid) {
    (void)sa; (void)stack; (void)fn; (void)param; (void)flags;
    if (tid) *tid = 0;
    return (HANDLE)0;
}
static inline BOOL SetThreadPriority(HANDLE h, int prio) { (void)h; (void)prio; return TRUE; }
static inline BOOL TerminateThread(HANDLE h, DWORD code) { (void)h; (void)code; return TRUE; }
static inline BOOL CloseHandle(HANDLE h) { (void)h; return TRUE; }
static inline LONG InterlockedDecrement(volatile LONG *p) { return --(*p); }
static inline LONG InterlockedExchange(volatile LONG *p, LONG v) {
    LONG old = *p; *p = v; return old;
}

/* ---- misc Win32 bits referenced by headers ---- */
#define ERROR_SUCCESS 0L
#define HKEY_LOCAL_MACHINE ((HKEY)0)
#define KEY_READ 0
#define REG_SZ 1
#define REG_DWORD 4
typedef struct {
    DWORD dwLength;
    DWORD dwMemoryLoad;
    ULONGLONG ullTotalPhys, ullAvailPhys;
    ULONGLONG ullTotalPageFile, ullAvailPageFile;
    ULONGLONG ullTotalVirtual, ullAvailVirtual, ullAvailExtendedVirtual;
} MEMORYSTATUSEX;
static inline BOOL GlobalMemoryStatusEx(MEMORYSTATUSEX *m) {
    if (m) {
        m->dwLength = (DWORD)sizeof(*m);
        m->dwMemoryLoad = 50;
        m->ullTotalPhys = 256ull * 1024ull * 1024ull;
        m->ullAvailPhys = 128ull * 1024ull * 1024ull;
        m->ullTotalPageFile = m->ullTotalPhys;
        m->ullAvailPageFile = m->ullAvailPhys;
        m->ullTotalVirtual = m->ullTotalPhys;
        m->ullAvailVirtual = m->ullAvailPhys;
        m->ullAvailExtendedVirtual = 0;
    }
    return TRUE;
}
static inline LONG RegOpenKeyExA(HKEY k, const char *sub, DWORD opt, DWORD sam, HKEY *out) {
    (void)k; (void)sub; (void)opt; (void)sam; if (out) *out = 0; return 2;
}
static inline LONG RegQueryValueExA(HKEY k, const char *name, DWORD *res, DWORD *type,
                                    BYTE *data, DWORD *len) {
    (void)k; (void)name; (void)res; (void)type; (void)data; (void)len; return 2;
}
static inline LONG RegCloseKey(HKEY k) { (void)k; return 0; }

#endif /* AIRX_WEB_WINDOWS_H */
