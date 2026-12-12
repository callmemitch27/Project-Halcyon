#pragma once

/* MENU THEME: the menu's colours (menu_theme.h). A picks the next theme, B the one before. */

#include "osd_shared.h"
#include "settings.h"

OSD_Result_t MenuThemeCtl_Draw(void *arg);
OSD_Result_t MenuThemeCtl_OnButton(const Button_t Button, const ButtonState_t State, void *arg);
OSD_Result_t MenuThemeCtl_OnTransition(void *arg);
OSD_Result_t MenuThemeCtl_ApplySetting(SettingValue_t const *const pValue);
