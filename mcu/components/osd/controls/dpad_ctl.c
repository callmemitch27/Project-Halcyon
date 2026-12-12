#include "dpad_ctl.h"

#include "esp_log.h"
#include "osd_shared.h"
#include "lvgl.h"
#include "mutex.h"
#include "settings.h"

typedef struct DPadCtl {
    DPadCtlState_t eCurrentState;
    fnOnUpdateCb_t fnOnUpdateCb;
} DPadCtl_t;

static const char* TAG = "DPad";
static DPadCtl_t _Ctx;

static void SaveToSettings(const DPadCtlState_t eNewState);

void DPadCtl_Update(const DPadCtlState_t eNewState)
{
    if ((unsigned)eNewState >= kNumDPadCtlState)
    {
        return;
    }

    if (Mutex_Take(kMutexKey_DPadCtl) == kMutexResult_Ok)
    {
        const DPadCtlState_t eCurrentState = _Ctx.eCurrentState;
        _Ctx.eCurrentState = eNewState;

        if (eNewState != eCurrentState)
        {
            SaveToSettings(eNewState);
        }

        (void) Mutex_Give(kMutexKey_DPadCtl);
    }

    if (_Ctx.fnOnUpdateCb != NULL)
    {
        _Ctx.fnOnUpdateCb();
    }
}

OSD_Result_t DPadCtl_OnButton(const Button_t Button, const ButtonState_t State, void *arg)
{
    (void)arg;

    switch (Button)
    {
        case kButton_A:
        {
            if (State == kButtonState_Pressed)
            {
                DPadCtlState_t NewState = _Ctx.eCurrentState + 1;
                NewState %= kNumDPadCtlState;

                DPadCtl_Update(NewState);
            }
            break;
        }
        case kButton_B:
        {
            if (State == kButtonState_Pressed)
            {
                DPadCtlState_t NewState = _Ctx.eCurrentState;
                if (NewState > 0)
                {
                    NewState--;
                }
                else
                {
                    NewState = kNumDPadCtlState - 1;
                }

                DPadCtl_Update(NewState);
            }
            break;
        }
        default:
            break;
    }
    return kOSD_Result_Ok;
}

DPadCtlState_t DPadCtl_GetState(void)
{
    return _Ctx.eCurrentState;
}

OSD_Result_t DPadCtl_ApplySetting(SettingValue_t const *const pValue)
{
    if (pValue == NULL)
    {
        return kOSD_Result_Err_NullDataPtr;
    }

    if (pValue->eType == kSettingDataType_U8)
    {
        const DPadCtlState_t eState = (pValue->U8 == 0) ? kDPadCtlState_AcceptDiag : kDPadCtlState_RejectDiag;
        _Ctx.eCurrentState = eState;
    }
    else
    {
        return kOSD_Result_Err_UnexpectedSettingDataType;
    }

    return kOSD_Result_Ok;
}

void DPadCtl_RegisterOnUpdateCb(fnOnUpdateCb_t fnOnUpdate)
{
    _Ctx.fnOnUpdateCb = fnOnUpdate;
}

static void SaveToSettings(const DPadCtlState_t eNewState)
{
    OSD_Result_t eResult;
    if ((eResult = Settings_Update(kSettingKey_DPadCtl, eNewState)) != kOSD_Result_Ok)
    {
        ESP_LOGE(TAG, "Screen transition control save failed: %d", eResult);
    }
}
