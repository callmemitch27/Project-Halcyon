#pragma once

#include "settings_table.h"

extern const UiScreen_t SettingsUI_Main;
/* Wi-Fi & USB > Link cable (LinkCablePage). */
extern const UiScreen_t SettingsUI_LinkCable, SettingsUI_TradePartner;
const UiScreen_t *SettingsUI_Pick(void);
/* See-through screens ask this: a game is running behind the menu. */
void SettingsUI_RegisterGameRunning(bool (*Running)(void));
bool SettingsUI_GameRunning(void);
