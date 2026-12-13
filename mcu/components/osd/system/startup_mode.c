#include "startup_mode.h"

#include "esp_log.h"
#include "lvgl.h"

static const char *TAG = "StartUp";

static struct {
    StartUpMode_t eMode;
} _Ctx;

OSD_Result_t StartUp_OnButton(const Button_t Button, const ButtonState_t State, void *arg)
{
    (void)arg;
    if (State != kButtonState_Pressed || (Button != kButton_A && Button != kButton_B)) return kOSD_Result_Ok;
    /* Two options: A and B both switch to the other one. */
    _Ctx.eMode = (_Ctx.eMode + 1) % kNumStartUpModes;
    OSD_Result_t eResult = Settings_Update(kSettingKey_StartUp, (uint8_t)_Ctx.eMode);
    if (eResult != kOSD_Result_Ok) ESP_LOGE(TAG, "start-up save failed: %d", eResult);
    return kOSD_Result_Ok;
}

StartUpMode_t StartUp_GetMode(void)
{
    return _Ctx.eMode;
}

OSD_Result_t StartUp_ApplySetting(SettingValue_t const *const pValue)
{
    if (pValue == NULL) return kOSD_Result_Err_NullDataPtr;
    if (pValue->eType != kSettingDataType_U8) return kOSD_Result_Err_UnexpectedSettingDataType;
    _Ctx.eMode = pValue->U8 == kStartUpMode_GamesMenu ? kStartUpMode_GamesMenu : kStartUpMode_LastGame;
    return kOSD_Result_Ok;
}
