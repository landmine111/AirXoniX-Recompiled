/* input.h — the keyboard-state + key-event-ring system (C.4 port).
 * Globals mirror DAT_0044b3b4 (state, 288 bytes) and the DWORD ring at
 * DAT_0044b320 (+copy at 0044b344); handlers mirror FUN_004090c0/00409120/004090f0/00409160.
 */
#ifndef AIRX_INPUT_H
#define AIRX_INPUT_H
#include "game_types.h"

extern u8 g_keys[288];       /* DAT_0044b3b4 — 0x80 on down, 0 on release */

/* remappable direction keys from the controls config (gameinf.bin):
 * DAT_005b21d4 up / d8 down / dc left / e0 right; 0 = not bound */
extern u32 g_cfgUp, g_cfgDown, g_cfgLeft, g_cfgRight;

/* src: FUN_004090c0 — zero state + reset both rings */
void SysKeyHandler(void);

/* src: FUN_00409120 — push vk into ring 1 (drop on overflow) */
void KeyDownHandler(u32 vk);

/* src: FUN_004090f0 — pop ring 1 front (0 = empty); THE per-frame key reader */
u32  KeyEventGet(void);

/* src: FUN_00409160 — pop ring 2 front (0 = empty); secondary device events */
void KeyDownHandler2(u32 vk);
u32  KeyEventGet2(void);

/* WndProc-side integration (WM_KEYDOWN/WM_KEYUP path): state byte + ring push */
void OnKeyStateDown(u32 vk);
void OnKeyStateUp(u32 vk);

#endif
