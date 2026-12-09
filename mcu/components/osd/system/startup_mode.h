#pragma once

/* What a power-on does: resume the last SD game (the default; an inserted
 * cartridge plays instead) or open the GAMES menu (with or without a
 * cartridge; its games are in the Cartridge folder). Read once by
 * boot_resume.c. */

#include <stdbool.h>
#include "osd_shared.h"
#include "settings.h"

typedef enum StartUpMode
{
    kStartUpMode_LastGame,
    kStartUpMode_GamesMenu,
    kNumStartUpModes,
} StartUpMode_t;

OSD_Result_t StartUp_Draw(void *arg);
OSD_Result_t StartUp_OnButton(const Button_t Button, const ButtonState_t State, void *arg);
OSD_Result_t StartUp_OnTransition(void *arg);
StartUpMode_t StartUp_GetMode(void);
OSD_Result_t StartUp_ApplySetting(SettingValue_t const *const pValue);
