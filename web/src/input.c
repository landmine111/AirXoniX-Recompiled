/* input.c — port of the decompiled keyboard system.
 * Original layout:
 *   DAT_0044b3b4 .. +0x120 : u8 state[288], indexed by VK, 0x80 = down
 *   DAT_0044b320..0044b340 : u32 ring1[8]   (write DAT_0044b36c, read DAT_0044b300)
 *   DAT_0044b344..0044b364 : u32 ring2[8]   (write DAT_0044b364, read DAT_0044b304)
 * SysKeyHandler FUN_004090c0 / KeyDownHandler FUN_00409120 /
 * FUN_004090f0 ring reader / FUN_00409160 ring-2 reader.
 * The joystick code writes state bytes directly (see FUN_004089b0) — the
 * WndProc feeds KeyDownHandler + state byte the same way.
 */
#include <string.h>
#include "input.h"

u8 g_keys[288];
u32 g_cfgUp, g_cfgDown, g_cfgLeft, g_cfgRight;   /* DAT_005b21d4/d8/dc/e0 */

#define KEYQ_N 8
static u32 g_q1[KEYQ_N], g_q1r, g_q1w;    /* DAT_0044b320 / b300 / b36c */
static u32 g_q2[KEYQ_N], g_q2r, g_q2w;    /* DAT_0044b344 / b304 / b364 */

void SysKeyHandler(void) {
    memset(g_keys, 0, sizeof(g_keys));
    g_q1r = g_q1w = 0;
    g_q2r = g_q2w = 0;
}

void KeyDownHandler(u32 vk) {
    u32 old = g_q1w;
    g_q1[g_q1w] = vk;
    g_q1w = (g_q1w + 1) % KEYQ_N;
    if (g_q1w == g_q1r) g_q1w = old;      /* identical overflow-drop to decompile */
}

u32 KeyEventGet(void) {
    if (g_q1r == g_q1w) return 0;
    u32 vk = g_q1[g_q1r];
    g_q1r = (g_q1r + 1) % KEYQ_N;
    return vk;
}

void KeyDownHandler2(u32 vk) {
    u32 old = g_q2w;
    g_q2[g_q2w] = vk;
    g_q2w = (g_q2w + 1) % KEYQ_N;
    if (g_q2w == g_q2r) g_q2w = old;
}

u32 KeyEventGet2(void) {
    if (g_q2r == g_q2w) return 0;
    u32 vk = g_q2[g_q2r];
    g_q2r = (g_q2r + 1) % KEYQ_N;
    return vk;
}

/* WndProc-side helpers (mirror the WM_KEYDOWN path of the original WndProc) */
void OnKeyStateDown(u32 vk) {  /* state byte 0x80 + BOTH key queues (src: the
                                * WndProc feeds ring1 menus and ring2 text) */
    if (vk < sizeof(g_keys)) {
        g_keys[vk] |= 0x80;
        KeyDownHandler(vk);
        KeyDownHandler2(vk);
    }
}
void OnKeyStateUp(u32 vk) {
    if (vk < sizeof(g_keys)) g_keys[vk] = 0;
}
