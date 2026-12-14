#include "game_list_mode.h"

#include "esp_log.h"
#include "lvgl.h"

static const char *TAG = "GameList";

static struct {
    GameListMode_t eMode;
} _Ctx;

OSD_Result_t GameList_OnButton(const Button_t Button, const ButtonState_t State, void *arg)
{
    (void)arg;
    if (State != kButtonState_Pressed || (Button != kButton_A && Button != kButton_B)) return kOSD_Result_Ok;
    /* Two options: A and B both switch to the other one. */
    _Ctx.eMode = (_Ctx.eMode + 1) % kNumGameListModes;
    OSD_Result_t eResult = Settings_Update(kSettingKey_GameList, (uint8_t)_Ctx.eMode);
    if (eResult != kOSD_Result_Ok) ESP_LOGE(TAG, "game list save failed: %d", eResult);
    return kOSD_Result_Ok;
}

bool GameList_IsListOnly(void)
{
    return _Ctx.eMode == kGameListMode_ListOnly;
}

OSD_Result_t GameList_ApplySetting(SettingValue_t const *const pValue)
{
    if (pValue == NULL) return kOSD_Result_Err_NullDataPtr;
    if (pValue->eType != kSettingDataType_U8) return kOSD_Result_Err_UnexpectedSettingDataType;
    _Ctx.eMode = pValue->U8 == kGameListMode_ListOnly ? kGameListMode_ListOnly : kGameListMode_Covers;
    return kOSD_Result_Ok;
}
