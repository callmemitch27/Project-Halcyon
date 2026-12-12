#pragma once

#include "ui_nav.h"

/* Screens that still draw themselves in the old frame. */
extern const UiScreen_t LegacyUI_Games, LegacyUI_Wifi, LegacyUI_CartBackup;
/* Open Games to close the running game (then Home), or with its cheats (then back). */
void LegacyUI_QuitGame(void);
void LegacyUI_GameCheats(void);
