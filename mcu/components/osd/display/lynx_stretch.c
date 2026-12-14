#include "lynx_stretch.h"

#include "esp_log.h"
#include "osd_shared.h"
#include "lvgl.h"
#include "mutex.h"
#include "settings.h"

typedef struct LynxStretch {
    LynxStretchState_t eCurrentState;
    fnOnUpdateCb_t fnOnUpdateCb;
} LynxStretch_t;

static const char* TAG = "LynxStretch";
static LynxStretch_t _Ctx;

static void SaveToSettings(const LynxStretchState_t eNewState);

void LynxStretch_Update(const LynxStretchState_t eNewState)
{
    if ((unsigned)eNewState >= kNumLynxStretchState)
    {
        return;
    }

    if (Mutex_Take(kMutexKey_LynxStretch) == kMutexResult_Ok)
    {
        if (eNewState != _Ctx.eCurrentState)
        {
            SaveToSettings(eNewState);
            _Ctx.eCurrentState = eNewState;
        }

        (void) Mutex_Give(kMutexKey_LynxStretch);
    }

    if (_Ctx.fnOnUpdateCb != NULL)
    {
        _Ctx.fnOnUpdateCb();
    }
}

OSD_Result_t LynxStretch_OnButton(const Button_t Button, const ButtonState_t State, void *arg)
{
    (void)arg;

    switch (Button)
    {
        case kButton_A:
        {
            if (State == kButtonState_Pressed)
            {
                LynxStretchState_t NewState = _Ctx.eCurrentState + 1;
                NewState %= kNumLynxStretchState;

                LynxStretch_Update(NewState);
            }
            break;
        }
        case kButton_B:
        {
            if (State == kButtonState_Pressed)
            {
                LynxStretchState_t NewState = _Ctx.eCurrentState;
                if (NewState > 0)
                {
                    NewState--;
                }
                else
                {
                    NewState = kNumLynxStretchState - 1;
                }

                LynxStretch_Update(NewState);
            }
            break;
        }
        default:
            break;
    }
    return kOSD_Result_Ok;
}

LynxStretchState_t LynxStretch_GetState(void)
{
    return _Ctx.eCurrentState;
}

OSD_Result_t LynxStretch_ApplySetting(SettingValue_t const *const pValue)
{
    if (pValue == NULL)
    {
        return kOSD_Result_Err_NullDataPtr;
    }

    if (pValue->eType == kSettingDataType_U8)
    {
        const LynxStretchState_t eState = (pValue->U8 == 0) ? kLynxStretchState_Off : kLynxStretchState_On;
        _Ctx.eCurrentState = eState;
    }
    else
    {
        return kOSD_Result_Err_UnexpectedSettingDataType;
    }

    return kOSD_Result_Ok;
}

void LynxStretch_RegisterOnUpdateCb(fnOnUpdateCb_t fnOnUpdate)
{
    _Ctx.fnOnUpdateCb = fnOnUpdate;
}

static void SaveToSettings(const LynxStretchState_t eNewState)
{
    OSD_Result_t eResult;
    if ((eResult = Settings_Update(kSettingKey_LynxStretch, eNewState)) != kOSD_Result_Ok)
    {
        ESP_LOGE(TAG, "Lynx screen save failed: %d", eResult);
    }
}
