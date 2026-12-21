/* sound.h — C.5 audio subsystem (src: FUN_00409b70 init ladder, FUN_0040a7b0
 * streamer thread, FUN_0040ab10 SfxPlay, the FUN_0040ac80 music track set).
 *
 * Shape (all verified against decompile + raw asm — see notes_04.md 6.x):
 *   output          = DirectSound, 22050 Hz stereo 8-bit unsigned WAVE
 *   ring            = 176,400 dwords (DAT_0046a6a4), initialized 0x80; each
 *                     dword is one OUTPUT byte (L,R,L,R...), drained by the
 *                     reader into the DSound buffer 0.3/18 KB-ahead
 *   mixers          = += gain-table rows at (head + lookahead), wrap @0xac440
 *   gain table      = 96 rows x 256, tbl[r][s] = ftol((s-128)*r*0.015625)
 *   SFX master row  = ftol(DAT_0043cbdc * 63.0)  (both L and R)
 *   music rows      = ftol(43cbe0 * 43cc50/54 * vb04 * 63.0)
 */
#ifndef AIRX_SOUND_H
#define AIRX_SOUND_H
#include "game_types.h"

/* Sound_Initialize (src: FUN_00409b70) — pool/ring/table setup, the DSOUND
 * mode1 (write-primary) -> mode2 (locked secondary) ladder and the streamer
 * thread spawn. DAT_00516af0 = 0 (silent) / 1 (mode1) / 2 (mode2) decides
 * every later call site, exactly like the decompile. */
void Sound_Initialize(void);

/* Sound_Shutdown (src: FUN_00409b10 + the 0040a080 thread-exit stop) */
void Sound_Shutdown(void);

/* pause/resume handshake (src: MsgPump's 0x1c handler + FUN_0040a080 /
 * FUN_004058a0->FUN_0040a040). The msg pump sets DAT_00516afc, the thread
 * spin writes DAT_00516b00, then the buffer is Stopped; resume Plays again
 * and clears the pause flag. */
void Sfx_PauseRequested(void);   /* pump side: afc=1 + b00 wait + Stop()  */
void Sound_Stop(void);           /* FUN_0040a080 — Stop buffer            */
void Sound_Resume(void);         /* FUN_0040a040 — Play(0,0,1) + afc = 0  */

/* SFX one-shot (src: FUN_0040ab10, 23 callers) */
void SfxPlay(int idx);
/* positional SFX one-shot (src: FUN_0040ab50, 13 callers) */
void SfxPlayAt(int idx, float x, float y, float z, float gain);

/* listener estate (src: FUN_0040a090 init, FUN_0040a110 orientation table
 * indices, FUN_0040a280 world position; consumed by FUN_0040a470 rows) */
void Sound_ListenerInit(float a1, float a2, float a3);
void Sound_ListenerOrient(u32 a1, u32 a2, u32 a3);
void Sound_ListenerPos(float x, float y, float z);

/* positional / looping channels (src: FUN_0040ab50/FUN_0040abb0/FUN_0040ac30/
 * FUN_0040ac60; FUN_0040a470 positional row calc). Returns the handle
 * (slot index + 1, 0 = none). */
int  Sfx_StartLoop(int idx, float x, float y, float z, float gain);
void Sfx_MoveChannel(int handle, float x, float y, float z);
void Sfx_StopChannel(int handle);

/* music (src: FUN_0040ac80 TrackOpen / FUN_0040af00 SetTrack / FUN_0040af20
 * Fade / FUN_0040ad60 Close-on-switch / FUN_0040ad90 the per-frame stepper) */
void Music_SetTrack(int track, float vol);   /* queue track + target vol  */
void Music_Fade(float f);                    /* fade rate = -f, queue=-1  */
void Music_Stepper(float dt_ms);             /* pump per frame            */

/* in-game track rotation (src: FUN_00420ca0 reset / FUN_00420ce0 pick) */
void Music_RotationReset(void);
int  Music_RotationNext(void);

/* shared LCG (src: FUN_0042ec1f) — state DAT_0043f670 is one global used by
 * both the music rotation and the game entity code. */
u32  Sound_Rand(void);

/* options-screen hooks (src: the DAT_005B21C4*0.00075+0.25 sites — C.5.2) */
void Sfx_SetMasterVolume(float v);           /* DAT_0043cbdc              */
float Sfx_GetMasterVolume(void);             /* read-back for cinematics  */
void Music_SetMasterVolume(float v);
float Music_GetMasterVolume(void);         /* DAT_0043cbe0              */
void Music_SetBalance(float l, float r);     /* src: FUN_0040af40 (L/R)   */

/* slot binding for m6 (src: FUN_00420f60 Init_SfxNames + FUN_0040aac0) */
void Sfx_BindNames(void);

/* port deviation: where "music\NN.mus" lives (the original ran with CWD =
 * the game folder; the shim keeps the tracks next to the passed mus dir) */
void Music_SetMusicDir(const char *dir);

#endif
