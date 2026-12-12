#include "screen_transit_ctl.h"

#include "esp_log.h"
#include "osd_shared.h"
#include "lvgl.h"
#include "mutex.h"
#include "settings.h"

typedef struct ScreenTransitCtl {
    ScreenTransitCtlState_t eCurrentState;
    fnOnUpdateCb_t fnOnUpdateCb;
} ScreenTransitCtl_t;

static const char* TAG = "ScreenTransitCtl";
static ScreenTransitCtl_t _Ctx;

static void SaveToSettings(const ScreenTransitCtlState_t eNewState);

void ScreenTransitCtl_Update(const ScreenTransitCtlState_t eNewState)
{
    if ((unsigned)eNewState >= kNumScreenTransitCtlState)
    {
        return;
    }

    if (Mutex_Take(kMutexKey_ScreenTransitCtl) == kMutexResult_Ok)
    {
        if (eNewState != _Ctx.eCurrentState)
        {
            SaveToSettings(eNewState);
            _Ctx.eCurrentState = eNewState;
        }

        (void) Mutex_Give(kMutexKey_ScreenTransitCtl);
    }

    if (_Ctx.fnOnUpdateCb != NULL)
    {
        _Ctx.fnOnUpdateCb();
    }
}

OSD_Result_t ScreenTransitCtl_OnButton(const Button_t Button, const ButtonState_t State, void *arg)
{
    (void)arg;

    switch (Button)
    {
        case kButton_A:
        {
            if (State == kButtonState_Pressed)
            {
                ScreenTransitCtlState_t NewState = _Ctx.eCurrentState + 1;
                NewState %= kNumScreenTransitCtlState;

                ScreenTransitCtl_Update(NewState);
            }
            break;
        }
        case kButton_B:
        {
            if (State == kButtonState_Pressed)
            {
                ScreenTransitCtlState_t NewState = _Ctx.eCurrentState;
                if (NewState > 0)
                {
                    NewState--;
                }
                else
                {
                    NewState = kNumScreenTransitCtlState - 1;
                }

                ScreenTransitCtl_Update(NewState);
            }
            break;
        }
        default:
            break;
    }
    return kOSD_Result_Ok;
}

ScreenTransitCtlState_t ScreenTransitCtl_GetState(void)
{
    return _Ctx.eCurrentState;
}

OSD_Result_t ScreenTransitCtl_ApplySetting(SettingValue_t const *const pValue)
{
    if (pValue == NULL)
    {
        return kOSD_Result_Err_NullDataPtr;
    }

    if (pValue->eType == kSettingDataType_U8)
    {
        const ScreenTransitCtlState_t eState = (pValue->U8 == 0) ? kScreenTransitCtlState_Off : kScreenTransitCtlState_On;
        _Ctx.eCurrentState = eState;
    }
    else
    {
        return kOSD_Result_Err_UnexpectedSettingDataType;
    }

    return kOSD_Result_Ok;
}

void ScreenTransitCtl_RegisterOnUpdateCb(fnOnUpdateCb_t fnOnUpdate)
{
    _Ctx.fnOnUpdateCb = fnOnUpdate;
}

static void SaveToSettings(const ScreenTransitCtlState_t eNewState)
{
    OSD_Result_t eResult;
    if ((eResult = Settings_Update(kSettingKey_ScreenTransitCtl, eNewState)) != kOSD_Result_Ok)
    {
        ESP_LOGE(TAG, "Screen transition control save failed: %d", eResult);
    }
}
