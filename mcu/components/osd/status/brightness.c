#include "brightness.h"

#include "osd_shared.h"
#include "menu_theme.h"
#include "esp_log.h"
#include "lvgl.h"
#include "mutex.h"
#include "settings.h"

#include <stdint.h>
#include <stdbool.h>
#include <string.h>

//#define BRIGHTNESS_DISP_TEST

static const char* TAG = "bright";

enum {
    kMinBrightness = 1,
    kMaxBrightness = 16,   /* the FPGA has 15 levels */
};

typedef struct Brightness {
    int8_t BrightnessLevel;
    bool LowPowerOverride;

    #ifdef BRIGHTNESS_DISP_TEST
    int32_t TestMode;
    #endif

    fnOnUpdateCb_t fnOnUpdateCb;
} Brightness_t;

static Brightness_t _Ctx = {
    #ifdef BRIGHTNESS_DISP_TEST
    .TestMode = -1,
    #endif
};

static void SaveToSettings(const uint8_t Brightness);

uint8_t Brightness_GetLevel(void)
{
    if (_Ctx.BrightnessLevel == 0)
    {
        return 0;
    }
    else if (_Ctx.LowPowerOverride)
    {
        return kMinBrightness - 1;
    }
    else
    {
        return _Ctx.BrightnessLevel - 1;
    }
}

uint8_t Brightness_GetChosen(uint8_t *Max)
{
    *Max = kMaxBrightness;
    return _Ctx.BrightnessLevel;
}

bool Brightness_IsOverridden(void) { return _Ctx.LowPowerOverride; }

void Brightness_Update(const uint8_t NewBrightness)
{
    #ifdef BRIGHTNESS_DISP_TEST
    if (_Ctx.TestMode != 0)
    {
        if (_Ctx.TestMode == 1)
        {
            _Ctx.BrightnessLevel--;
            if (_Ctx.BrightnessLevel <= 0) {
                _Ctx.TestMode = -1;
            }
        }
        else
        {
            _Ctx.BrightnessLevel++;
            if (_Ctx.BrightnessLevel >= kMaxBrightness) {
                _Ctx.TestMode = 1;
            }
        }
    }
    else
    #endif
    if (_Ctx.LowPowerOverride)
    {
        return;
    }
    else if ((NewBrightness > 0) && (NewBrightness <= kMaxBrightness))
    {
        if (Mutex_Take(kMutexKey_Brightness) == kMutexResult_Ok)
        {
            const int8_t CurrentBrightness = _Ctx.BrightnessLevel;

            if (CurrentBrightness != NewBrightness)
            {
                SaveToSettings(NewBrightness);
            }

            _Ctx.BrightnessLevel = NewBrightness;

            (void) Mutex_Give(kMutexKey_Brightness);
        }

        if (_Ctx.fnOnUpdateCb != NULL)
        {
            _Ctx.fnOnUpdateCb();
        }
    }
}

OSD_Result_t Brightness_OnButton(const Button_t Button, const ButtonState_t State, void *arg)
{
    (void)arg;

    switch (Button)
    {
        case kButton_B:
            if (State == kButtonState_Pressed)
            {
                Brightness_Update(_Ctx.BrightnessLevel - 1);
            }
            break;
        case kButton_A:
            if (State == kButtonState_Pressed)
            {
                Brightness_Update(_Ctx.BrightnessLevel + 1);
            }
            break;
        default:
            break;
    }
    return kOSD_Result_Ok;
}

OSD_Result_t Brightness_ApplySetting(SettingValue_t const *const pValue)
{
    if (pValue == NULL)
    {
        return kOSD_Result_Err_NullDataPtr;
    }

    if (pValue->eType == kSettingDataType_U8)
    {
        _Ctx.BrightnessLevel = MIN(pValue->U8, kMaxBrightness);
        _Ctx.BrightnessLevel = MAX(_Ctx.BrightnessLevel, kMinBrightness);
    }
    else
    {
        return kOSD_Result_Err_UnexpectedSettingDataType;
    }

    return kOSD_Result_Ok;
}

void Brightness_RegisterOnUpdateCb(fnOnUpdateCb_t fnOnUpdate)
{
    _Ctx.fnOnUpdateCb = fnOnUpdate;
}

void Brightness_SetLowPowerOverride(const bool Enable)
{
    _Ctx.LowPowerOverride = Enable;

    if (_Ctx.fnOnUpdateCb != NULL)
    {
        _Ctx.fnOnUpdateCb();
    }
}

static void SaveToSettings(const uint8_t Brightness)
{
    OSD_Result_t eResult;
    if ((eResult = Settings_Update(kSettingKey_Brightness, Brightness)) != kOSD_Result_Ok)
    {
        ESP_LOGE(TAG, "Brightness save failed: %d", eResult);
    }
}

