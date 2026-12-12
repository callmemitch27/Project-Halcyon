#include "menu_theme_ctl.h"

#include <stdio.h>

#include "esp_log.h"
#include "lvgl.h"
#include "menu_theme.h"

static const char *TAG = "MenuTheme";

OSD_Result_t MenuThemeCtl_OnButton(const Button_t Button, const ButtonState_t State, void *arg)
{
    (void)arg;
    if (State != kButtonState_Pressed || (Button != kButton_A && Button != kButton_B)) return kOSD_Result_Ok;
    MenuTheme_Set((MenuTheme_Get() + (Button == kButton_A ? 1 : kNumMenuThemes - 1)) % kNumMenuThemes);
    const OSD_Result_t eResult = Settings_Update(kSettingKey_MenuTheme, (uint8_t)MenuTheme_Get());
    if (eResult != kOSD_Result_Ok) ESP_LOGE(TAG, "menu theme save failed: %d", eResult);
    return kOSD_Result_Ok;
}

OSD_Result_t MenuThemeCtl_ApplySetting(SettingValue_t const *const pValue)
{
    if (pValue == NULL) return kOSD_Result_Err_NullDataPtr;
    if (pValue->eType != kSettingDataType_U8) return kOSD_Result_Err_UnexpectedSettingDataType;
    MenuTheme_Set((MenuTheme_t)pValue->U8);
    return kOSD_Result_Ok;
}
