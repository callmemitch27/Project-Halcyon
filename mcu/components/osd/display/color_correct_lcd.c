#include "color_correct_lcd.h"

#include "esp_log.h"
#include "osd_shared.h"
#include "lvgl.h"
#include "settings.h"

typedef struct ColorCorrectLCD {
    ColorCorrectLCDState_t eCurrentState;
    fnOnUpdateCb_t fnOnUpdateCb;
} ColorCorrectLCD_t;

static const char* TAG = "ColorCorrectLCD";
static ColorCorrectLCD_t _Ctx;

static void SaveToSettings(ColorCorrectLCDState_t eNewState);

void ColorCorrectLCD_Update(ColorCorrectLCDState_t eNewState)
{
    if ((unsigned)eNewState >= kNumColorCorrectLCDState)
    {
        return;
    }

    if (eNewState != _Ctx.eCurrentState)
    {
        SaveToSettings(eNewState);
    }

    if (_Ctx.fnOnUpdateCb != NULL)
    {
        _Ctx.fnOnUpdateCb();
    }

    _Ctx.eCurrentState = eNewState;
}

OSD_Result_t ColorCorrectLCD_OnButton(const Button_t Button, const ButtonState_t State, void *arg)
{
    (void)arg;

    switch (Button)
    {
        case kButton_A:
        {
            if (State == kButtonState_Pressed)
            {
                ColorCorrectLCDState_t NewState = _Ctx.eCurrentState + 1;
                NewState %= kNumColorCorrectLCDState;

                ColorCorrectLCD_Update(NewState);
            }
            break;
        }
        case kButton_B:
        {
            if (State == kButtonState_Pressed)
            {
                ColorCorrectLCDState_t NewState = _Ctx.eCurrentState;
                if (NewState > 0)
                {
                    NewState--;
                }
                else
                {
                    NewState = kNumColorCorrectLCDState - 1;
                }

                ColorCorrectLCD_Update(NewState);
            }
            break;
        }
        default:
            break;
    }
    return kOSD_Result_Ok;
}

ColorCorrectLCDState_t ColorCorrectLCD_GetState(void)
{
    return _Ctx.eCurrentState;
}

OSD_Result_t ColorCorrectLCD_ApplySetting(SettingValue_t const *const pValue)
{
    if (pValue == NULL)
    {
        return kOSD_Result_Err_NullDataPtr;
    }

    if (pValue->eType == kSettingDataType_U8)
    {
        const ColorCorrectLCDState_t eState = (pValue->U8 == 0) ? kColorCorrectLCDState_Off : kColorCorrectLCDState_On;
        _Ctx.eCurrentState = eState;
    }
    else
    {
        return kOSD_Result_Err_UnexpectedSettingDataType;
    }

    return kOSD_Result_Ok;
}

void ColorCorrectUSB_RegisterOnUpdateCb(fnOnUpdateCb_t fnOnUpdate)
{
    _Ctx.fnOnUpdateCb = fnOnUpdate;
}

static void SaveToSettings(const ColorCorrectLCDState_t eNewState)
{
    OSD_Result_t eResult;
    if ((eResult = Settings_Update(kSettingKey_ColorCorrectLCD, eNewState)) != kOSD_Result_Ok)
    {
        ESP_LOGE(TAG, "LCD color correction save failed: %d", eResult);
    }
}
