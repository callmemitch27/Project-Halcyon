#pragma once

/* Halcyon: which AA batteries are in, Rechargeable (NiMH, the default) or
 * Alkaline. It picks the voltage steps of the battery icon's 4 bars; the
 * chemistry can't be measured (docs/battery-level.md). */

#include "osd_shared.h"
#include "settings.h"
#include "battery_level.h"

OSD_Result_t AAType_OnButton(const Button_t Button, const ButtonState_t State, void *arg);
BatteryAAType_t AAType_GetState(void);
OSD_Result_t AAType_ApplySetting(SettingValue_t const *const pValue);
