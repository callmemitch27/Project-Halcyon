#include "color_correct_usb.h"

#include "esp_log.h"
#include "osd_shared.h"
#include "lvgl.h"
#include "mutex.h"
#include "settings.h"

typedef struct ColorCorrectUSB {
    ColorCorrectUSBState_t eCurrentState;
    fnOnUpdateCb_t fnOnUpdateCb;
} ColorCorrectUSB_t;

static const char* TAG = "ColorCorrectUSB";
static ColorCorrectUSB_t _Ctx;

static void SaveToSettings(const ColorCorrectUSBState_t eNewState);

void ColorCorrectUSB_Update(ColorCorrectUSBState_t eNewState)
{
    if ((unsigned)eNewState >= kNumColorCorrectUSBState)
    {
        return;
    }

    if (Mutex_Take(kMutexKey_ColorCorrectUSB) == kMutexResult_Ok)
    {
        const ColorCorrectUSBState_t eCurrentState = _Ctx.eCurrentState;
        _Ctx.eCurrentState = eNewState;

        if (eNewState != eCurrentState)
        {
            SaveToSettings(eNewState);
        }

        (void) Mutex_Give(kMutexKey_ColorCorrectUSB);
    }

    if (_Ctx.fnOnUpdateCb != NULL)
    {
        _Ctx.fnOnUpdateCb();
    }
}

OSD_Result_t ColorCorrectUSB_OnButton(const Button_t Button, const ButtonState_t State, void *arg)
{
    (void)arg;

    switch (Button)
    {
        case kButton_A:
        {
            if (State == kButtonState_Pressed)
            {
                ColorCorrectUSBState_t NewState = _Ctx.eCurrentState + 1;
                NewState %= kNumColorCorrectUSBState;

                ColorCorrectUSB_Update(NewState);
            }
            break;
        }
        case kButton_B:
        {
            if (State == kButtonState_Pressed)
            {
                ColorCorrectUSBState_t NewState = _Ctx.eCurrentState;
                if (NewState > 0)
                {
                    NewState--;
                }
                else
                {
                    NewState = kNumColorCorrectUSBState - 1;
                }

                ColorCorrectUSB_Update(NewState);
            }
            break;
        }
        default:
            break;
    }
    return kOSD_Result_Ok;
}

ColorCorrectUSBState_t ColorCorrectUSB_GetState(void)
{
    return _Ctx.eCurrentState;
}

OSD_Result_t ColorCorrectUSB_ApplySetting(SettingValue_t const *const pValue)
{
    if (pValue == NULL)
    {
        return kOSD_Result_Err_NullDataPtr;
    }

    if (pValue->eType == kSettingDataType_U8)
    {
        const ColorCorrectUSBState_t eState = (pValue->U8 == 0) ? kColorCorrectUSBState_Off : kColorCorrectUSBState_On;
        _Ctx.eCurrentState = eState;
    }
    else
    {
        return kOSD_Result_Err_UnexpectedSettingDataType;
    }

    return kOSD_Result_Ok;
}

void ColorCorrectLCD_RegisterOnUpdateCb(fnOnUpdateCb_t fnOnUpdate)
{
    _Ctx.fnOnUpdateCb = fnOnUpdate;
}

static void SaveToSettings(const ColorCorrectUSBState_t eNewState)
{
    OSD_Result_t eResult;
    if ((eResult = Settings_Update(kSettingKey_ColorCorrectUSB, eNewState)) != kOSD_Result_Ok)
    {
        ESP_LOGE(TAG, "USB color correction save failed: %d", eResult);
    }
}
