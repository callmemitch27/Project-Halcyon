#pragma once

/* How game folders are shown: the selected game's cover and clip with the list on demand
 * (COVERS, the default) or always the list (LIST ONLY: A starts a game, no art is read). */

#include <stdbool.h>
#include "osd_shared.h"
#include "settings.h"

typedef enum GameListMode
{
    kGameListMode_Covers,
    kGameListMode_ListOnly,
    kNumGameListModes,
} GameListMode_t;

OSD_Result_t GameList_OnButton(const Button_t Button, const ButtonState_t State, void *arg);
bool GameList_IsListOnly(void);
OSD_Result_t GameList_ApplySetting(SettingValue_t const *const pValue);
