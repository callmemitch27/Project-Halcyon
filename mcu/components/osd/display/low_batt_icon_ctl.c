#include "low_batt_icon_ctl.h"

#include "esp_log.h"
#include "osd_shared.h"
#include "lvgl.h"
#include "mutex.h"
#include "settings.h"

typedef struct LowBattIconCtl {
    LowBattIconCtlState_t eCurrentState;
    fnOnUpdateCb_t fnOnUpdateCb;
} LowBattIconCtl_t;

static const char* TAG = "LBICtl";
static LowBattIconCtl_t _Ctx ;

static void SaveToSettings(const LowBattIconCtlState_t eNewState);

void LowBattIconCtl_Update(const LowBattIconCtlState_t eNewState)
{
    if ((unsigned)eNewState >= kNumLowBattIconCtlState)
    {
        return;
    }

    if (Mutex_Take(kMutexKey_LowBattIconCtl) == kMutexResult_Ok)
    {
        const LowBattIconCtlState_t eCurrentState = _Ctx.eCurrentState;
        _Ctx.eCurrentState = eNewState;

        if (eNewState != eCurrentState)
        {
            SaveToSettings(eNewState);
        }

        (void) Mutex_Give(kMutexKey_LowBattIconCtl);
    }

    if (_Ctx.fnOnUpdateCb != NULL)
    {
        _Ctx.fnOnUpdateCb();
    }
}

OSD_Result_t LowBattIconCtl_OnButton(const Button_t Button, const ButtonState_t State, void *arg)
{
    (void)arg;

    switch (Button)
    {
        case kButton_A:
        {
            if (State == kButtonState_Pressed)
            {
                LowBattIconCtlState_t NewState = _Ctx.eCurrentState + 1;
                NewState %= kNumLowBattIconCtlState;

                LowBattIconCtl_Update(NewState);
            }
            break;
        }
        case kButton_B:
        {
            if (State == kButtonState_Pressed)
            {
                LowBattIconCtlState_t NewState = _Ctx.eCurrentState;
                if (NewState > 0)
                {
                    NewState--;
                }
                else
                {
                    NewState = kNumLowBattIconCtlState - 1;
                }

                LowBattIconCtl_Update(NewState);
            }
            break;
        }
        default:
            break;
    }
    return kOSD_Result_Ok;
}

LowBattIconCtlState_t LowBattIconCtl_GetState(void)
{
    return _Ctx.eCurrentState;
}

OSD_Result_t LowBattIconCtl_ApplySetting(SettingValue_t const *const pValue)
{
    if (pValue == NULL)
    {
        return kOSD_Result_Err_NullDataPtr;
    }

    if (pValue->eType == kSettingDataType_U8)
    {
        LowBattIconCtlState_t eState = (LowBattIconCtlState_t)(pValue->U8);

        if ((unsigned)eState >= kNumLowBattIconCtlState)
        {
            eState = kLowBattIconCtlState_AlwaysShow;
        }

        _Ctx.eCurrentState = eState;
    }
    else
    {
        return kOSD_Result_Err_UnexpectedSettingDataType;
    }

    return kOSD_Result_Ok;
}

void LowBattIconCtl_RegisterOnUpdateCb(fnOnUpdateCb_t fnOnUpdate)
{
    _Ctx.fnOnUpdateCb = fnOnUpdate;
}

static void SaveToSettings(const LowBattIconCtlState_t eNewState)
{
    ESP_LOGD(TAG, "Saving %d to low battery icon control", eNewState);

    OSD_Result_t eResult;
    if ((eResult = Settings_Update(kSettingKey_LowBattIconCtl, eNewState)) != kOSD_Result_Ok)
    {
        ESP_LOGE(TAG, "Low battery icon save failed: %d", eResult);
    }
}
