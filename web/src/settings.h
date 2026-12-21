/* settings.h — setup.bin / hscore.bin engine. */
#ifndef AIRX_SETTINGS_H
#define AIRX_SETTINGS_H
#include "game_types.h"

void SetupFillDefaults(void);   /* src: FUN_004062d0 */
void SetupBuffer_Pack(void);    /* src: FUN_004063d0 — globals -> 920B blob */
i32  SettingsLoad(void);        /* src: FUN_00406490 (<0 = invalid file)    */
void LoadSettings(void);        /* src: FUN_00406690 (defaults + load)      */
void SaveSettings(void);        /* src: FUN_00406670 (pack + write setup.bin) */

void HighScore_Load(void);      /* src: FUN_0040e6d0 */
void HighScore_Save(void);

#endif
