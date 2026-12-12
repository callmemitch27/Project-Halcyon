#pragma once

#include "osd_shared.h"
#include "settings.h"

typedef enum PCBackupModeState
{
    kPCBackupModeState_Off,
    kPCBackupModeState_On,
    kNumPCBackupModeStates,
} PCBackupModeState_t;

OSD_Result_t PCBackupMode_Draw(void *pArg);
void PCBackupMode_Update(PCBackupModeState_t NewState);
OSD_Result_t PCBackupMode_OnButton(Button_t Button, ButtonState_t State,
                                   void *pArg);
OSD_Result_t PCBackupMode_OnTransition(void *pArg);
PCBackupModeState_t PCBackupMode_GetState(void);
OSD_Result_t PCBackupMode_ApplySetting(const SettingValue_t *pValue);
void PCBackupMode_RegisterOnUpdateCb(fnOnUpdateCb_t Callback);
/* True while USB transfers can't work (the Atari Lynx core has no USB). */
/* Returns the text shown in place of the toggle while the loaded core can't do USB TRANSFERS
 * (three short lines), or NULL when it can. */
/* Why the setting cannot change now (Wi-Fi is on, or the core has no USB), or NULL. */
const char *PCBackupMode_Blocked(void);
void PCBackupMode_RegisterUnavailable(const char *(*UnavailableText)(void));
