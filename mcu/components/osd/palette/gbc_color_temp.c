/* Color temperature level (0 neutral .. 5 warmest). From ModRetro's
 * oss-chromatic-console-mcu v4.6 (components/osd/palette/gbc_color_temp.c,
 * GPL-3.0), unchanged except this note: Magic Trick applies the level to
 * Game Boy Color and Game Gear games.
 * Halcyon: levels 6 to 12 are the night style (5500K to 2700K), sent to the
 * cores as levels 1 to 7 with UART 0x15 set (fpga_tx.c). 0 to 5 are unchanged,
 * so a stored value means the same thing to stock firmware up to 5. */
#include "gbc_color_temp.h"

#include "lvgl.h"
#include "settings.h"
#include "esp_log.h"

#include <string.h>

enum {
    // Numbered from neutral (0) upward through warmer steps.
    kGBCColorTemp_MinLevel = 0,
    kGBCColorTemp_MaxLevel = 12,

};


typedef struct GBCColorTempCtx {
    GBCColorTempLevel_t Level;
    fnOnUpdateCb_t fnOnUpdateCb;
} GBCColorTempCtx_t;

static GBCColorTempCtx_t _Ctx = {
    // Default until persist_storage_init() applies kSettingKey_GBCColorTemp.
    .Level = kGBCColorTemp_MinLevel,
};

static GBCColorTempLevel_t NormalizeStoredLevel(uint32_t raw)
{
    return (GBCColorTempLevel_t)MIN(raw, kGBCColorTemp_MaxLevel);
}

static void SaveToSettings(GBCColorTempLevel_t level);

OSD_Result_t GBCColorTemp_OnButton(const Button_t Button, const ButtonState_t State, void* arg)
{
    (void)arg;

    if (State != kButtonState_Pressed)
    {
        return kOSD_Result_Ok;
    }

    /* Both directions go round, like every other setting. */
    if (Button == kButton_A) _Ctx.Level = _Ctx.Level < kGBCColorTemp_MaxLevel ? _Ctx.Level + 1 : kGBCColorTemp_MinLevel;
    else if (Button == kButton_B) _Ctx.Level = _Ctx.Level > kGBCColorTemp_MinLevel ? _Ctx.Level - 1 : kGBCColorTemp_MaxLevel;
    else return kOSD_Result_Ok;

    SaveToSettings(_Ctx.Level);
    if (_Ctx.fnOnUpdateCb != NULL)
    {
        _Ctx.fnOnUpdateCb();
    }
    return kOSD_Result_Ok;
}

GBCColorTempLevel_t GBCColorTemp_GetLevel(void)
{
    return _Ctx.Level;
}

void GBCColorTemp_RegisterOnUpdateCb(fnOnUpdateCb_t fnOnUpdate)
{
    _Ctx.fnOnUpdateCb = fnOnUpdate;
}

void GBCColorTemp_Update(GBCColorTempLevel_t level)
{
    const GBCColorTempLevel_t normalized = NormalizeStoredLevel(level);

    if (_Ctx.Level == normalized)
    {
        return;
    }

    _Ctx.Level = normalized;
    SaveToSettings(_Ctx.Level);
    // This path is fed by FPGA status messages. Persist it locally, but do not
    // trigger the update callback here to avoid immediately echoing the same
    // value back to the FPGA over UART.
}

OSD_Result_t GBCColorTemp_ApplySetting(const SettingValue_t* pValue)
{
    if (pValue == NULL)
    {
        return kOSD_Result_Err_NullDataPtr;
    }

    if (pValue->eType != kSettingDataType_U8)
    {
        return kOSD_Result_Err_UnexpectedSettingDataType;
    }

    _Ctx.Level = NormalizeStoredLevel(pValue->U8);
    return kOSD_Result_Ok;
}

static void SaveToSettings(GBCColorTempLevel_t level)
{
    (void)Settings_Update(kSettingKey_GBCColorTemp, level);
}
