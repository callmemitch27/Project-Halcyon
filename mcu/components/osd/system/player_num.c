#include "silent.h"

#include "esp_log.h"
#include "osd_shared.h"
#include "lvgl.h"
#include "mutex.h"
#include "settings.h"

enum { kMinPlayerNum = 1, kMaxPlayerNum = 8 };

typedef struct PlayerNum {
    uint8_t Number;
    fnOnUpdateCb_t fnOnUpdateCb;
} PlayerNum_t;

static const char* TAG = "PlayerNum";
static PlayerNum_t _Ctx = {
    .Number = kMinPlayerNum,
};

static void SaveToSettings(const uint8_t PlayerNum);

void PlayerNum_Update(const uint8_t NewNum)
{
    if ((NewNum < kMinPlayerNum) || (NewNum > kMaxPlayerNum))
    {
        return;
    }

    if (Mutex_Take(kMutexKey_PlayerNum) == kMutexResult_Ok)
    {
        const uint8_t Number = _Ctx.Number;
        _Ctx.Number = NewNum;

        if (NewNum != Number)
        {
            SaveToSettings(NewNum);
        }

        (void) Mutex_Give(kMutexKey_PlayerNum);
    }

    if (_Ctx.fnOnUpdateCb != NULL)
    {
        _Ctx.fnOnUpdateCb();
    }
}

OSD_Result_t PlayerNum_OnButton(const Button_t Button, const ButtonState_t State, void *arg)
{
    (void)arg;

    switch (Button)
    {
        case kButton_A:
            if (State == kButtonState_Pressed)
            {
                PlayerNum_Update(_Ctx.Number < kMaxPlayerNum ? _Ctx.Number + 1 : kMinPlayerNum);
            }
            break;
        case kButton_B:
            if (State == kButtonState_Pressed)
            {
                PlayerNum_Update(_Ctx.Number > kMinPlayerNum ? _Ctx.Number - 1 : kMaxPlayerNum);
            }
            break;
        default:
            break;
    }
    return kOSD_Result_Ok;
}

uint8_t PlayerNum_GetNum(void)
{
    return _Ctx.Number;
}

OSD_Result_t PlayerNum_ApplySetting(SettingValue_t const *const pValue)
{
    if (pValue == NULL)
    {
        return kOSD_Result_Err_NullDataPtr;
    }

    if ((pValue->eType == kSettingDataType_U8) && (pValue->U8 >= kMinPlayerNum) && (pValue->U8 <= kMaxPlayerNum))
    {
        _Ctx.Number = pValue->U8;
    }
    else
    {
        return kOSD_Result_Err_UnexpectedSettingDataType;
    }

    return kOSD_Result_Ok;
}

void PlayerNum_RegisterOnUpdateCb(fnOnUpdateCb_t fnOnUpdate)
{
    _Ctx.fnOnUpdateCb = fnOnUpdate;
}

static void SaveToSettings(const uint8_t PlayerNum)
{
    OSD_Result_t eResult;
    if ((eResult = Settings_Update(kSettingKey_PlayerNum, PlayerNum)) != kOSD_Result_Ok)
    {
        ESP_LOGE(TAG, "Player num save failed: %d", eResult);
    }
}
