#include "silent.h"

#include "esp_log.h"
#include "osd_shared.h"
#include "lvgl.h"
#include "mutex.h"

typedef struct SilentMode {
    SilentModeState_t eCurrentState;
    fnOnUpdateCb_t fnOnUpdateCb;
} SilentMode_t;

static const char* TAG = "SilentMode";
static SilentMode_t _Ctx;

static void SaveToSettings(const SilentModeState_t eNewState);

void SilentMode_Update(const SilentModeState_t eNewState)
{
    if ((unsigned)eNewState >= kNumSilentModeStates)
    {
        return;
    }

    if (Mutex_Take(kMutexKey_SilentMode) == kMutexResult_Ok)
    {
        const SilentModeState_t eCurrentState = _Ctx.eCurrentState;
        _Ctx.eCurrentState = eNewState;

        if (eNewState != eCurrentState)
        {
            SaveToSettings(eNewState);
        }

        (void) Mutex_Give(kMutexKey_SilentMode);
    }

    if (_Ctx.fnOnUpdateCb != NULL)
    {
        _Ctx.fnOnUpdateCb();
    }
}

OSD_Result_t SilentMode_OnButton(const Button_t Button, const ButtonState_t State, void* arg)
{
    (void)arg;

    switch (Button)
    {
        case kButton_A:
        {
            if (State == kButtonState_Pressed)
            {
                SilentModeState_t NewState = _Ctx.eCurrentState + 1;
                NewState %= kNumSilentModeStates;

                SilentMode_Update(NewState);
            }
            break;
        }
        case kButton_B:
        {
            if (State == kButtonState_Pressed)
            {
                SilentModeState_t NewState = _Ctx.eCurrentState;
                if (NewState > 0)
                {
                    NewState--;
                }
                else
                {
                    NewState = kNumSilentModeStates - 1;
                }

                SilentMode_Update(NewState);
            }
            break;
        }
        default:
            break;
    }
    return kOSD_Result_Ok;
}

SilentModeState_t SilentMode_GetState(void)
{
    return _Ctx.eCurrentState;
}

OSD_Result_t SilentMode_ApplySetting(SettingValue_t const *const pValue)
{
    if (pValue == NULL)
    {
        return kOSD_Result_Err_NullDataPtr;
    }

    if (pValue->eType == kSettingDataType_U8)
    {
        const SilentModeState_t eState = (pValue->U8 == 0) ? kSilentModeState_Off : kSilentModeState_On;
        _Ctx.eCurrentState = eState;
    }
    else
    {
        return kOSD_Result_Err_UnexpectedSettingDataType;
    }

    return kOSD_Result_Ok;
}

void SilentMode_RegisterOnUpdateCb(fnOnUpdateCb_t fnOnUpdate)
{
    _Ctx.fnOnUpdateCb = fnOnUpdate;
}

static void SaveToSettings(const SilentModeState_t eNewState)
{
    OSD_Result_t eResult;
    if ((eResult = Settings_Update(kSettingKey_SilentMode, eNewState)) != kOSD_Result_Ok)
    {
        ESP_LOGE(TAG, "Silent mode save failed: %d", eResult);
    }
}
