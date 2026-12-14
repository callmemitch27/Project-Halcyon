#include "frameblend.h"

#include "esp_log.h"
#include "osd_shared.h"
#include "lvgl.h"
#include "mutex.h"
#include "settings.h"

typedef struct FrameBlend {
    FrameBlendState_t eCurrentState;
    fnOnUpdateCb_t fnOnUpdateCb;
} FrameBlend_t;

static const char* TAG = "FrameBlend";
static FrameBlend_t _Ctx;

static void SaveToSettings(const uint8_t eNewState);

void FrameBlend_Update(const FrameBlendState_t eNewState)
{
    if ((unsigned)eNewState >= kNumFrameBlendState)
    {
        return;
    }

    if (Mutex_Take(kMutexKey_FrameBlend) == kMutexResult_Ok)
    {
        const FrameBlendState_t eCurrentState = _Ctx.eCurrentState;
        _Ctx.eCurrentState = eNewState;

        if (eNewState != eCurrentState)
        {
            SaveToSettings(eNewState);
        }

        (void) Mutex_Give(kMutexKey_FrameBlend);
    }

    if (_Ctx.fnOnUpdateCb != NULL)
    {
        _Ctx.fnOnUpdateCb();
    }
}

OSD_Result_t FrameBlend_OnButton(const Button_t Button, const ButtonState_t State, void *arg)
{
    (void)arg;

    switch (Button)
    {
        case kButton_A:
        {
            if (State == kButtonState_Pressed)
            {
                FrameBlendState_t NewState = _Ctx.eCurrentState + 1;
                NewState %= kNumFrameBlendState;

                FrameBlend_Update(NewState);
            }
            break;
        }
        case kButton_B:
        {
            if (State == kButtonState_Pressed)
            {
                FrameBlendState_t NewState = _Ctx.eCurrentState;

                if (NewState > 0)
                {
                    NewState--;
                }
                else
                {
                    NewState = kNumFrameBlendState - 1;
                }

                FrameBlend_Update(NewState);
            }
            break;
        }
        default:
            break;
    }
    return kOSD_Result_Ok;
}

FrameBlendState_t FrameBlend_GetState(void)
{
    return _Ctx.eCurrentState;
}

OSD_Result_t FrameBlend_ApplySetting(SettingValue_t const *const pValue)
{
    if (pValue == NULL)
    {
        return kOSD_Result_Err_NullDataPtr;
    }

    if (pValue->eType == kSettingDataType_U8)
    {
        const FrameBlendState_t eState = (pValue->U8 == 0) ? kFrameBlendState_Off: kFrameBlendState_On;
        _Ctx.eCurrentState = eState;
    }
    else
    {
        return kOSD_Result_Err_UnexpectedSettingDataType;
    }

    return kOSD_Result_Ok;
}

void FrameBlend_RegisterOnUpdateCb(fnOnUpdateCb_t fnOnUpdate)
{
    _Ctx.fnOnUpdateCb = fnOnUpdate;
}

static void SaveToSettings(const uint8_t eNewState)
{
    OSD_Result_t eResult;
    if ((eResult = Settings_Update(kSettingKey_FrameBlend, eNewState)) != kOSD_Result_Ok)
    {
        ESP_LOGE(TAG, "Frame blend save failed: %d", eResult);
    }
}
