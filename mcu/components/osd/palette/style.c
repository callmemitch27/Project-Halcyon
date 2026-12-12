#include "style.h"
#include "palette.h"
#include "custom_palettes.h"

#include "esp_log.h"
#include "osd_shared.h"
#include "lvgl.h"
#include "settings.h"

enum {
    kStyle_Clr3 = 48,
    kStyle_Clr2 = 32,
    kStyle_Clr1 = 16,
};

typedef struct PaletteCtl {
    StyleID_t CurrStyleID;
    StyleID_t SavedStyleID;
    StyleID_t HotKeyStyleID;
    fnOnUpdateCb_t fnOnUpdateCb;
    bool GBCMode;   // True if the current game is a GBC game
    bool Initialized;
    bool HotKeyUsedAtBoot;
} PaletteCtl_t;

static const char* TAG = "PaletteCtl";
static PaletteCtl_t _Ctx;

static void SaveToSettings(const StyleID_t ID );

void Style_Update(const StyleID_t NewID)
{
    if ((unsigned)NewID >= Style_Count())
    {
        ESP_LOGE(TAG, "Invalid style ID: %u", NewID);
        return;
    }

    _Ctx.CurrStyleID = NewID;

    // Notify the registered callback about the style update
    if (_Ctx.fnOnUpdateCb != NULL)
    {
        _Ctx.fnOnUpdateCb();
    }
    else
    {
        ESP_LOGW(TAG, "No callback registered for style updates");
    }
}

void Style_Save(void)
{
    _Ctx.SavedStyleID = _Ctx.CurrStyleID;
    SaveToSettings(_Ctx.SavedStyleID);
}

StyleID_t Style_GetCurrID(void)
{
    return _Ctx.CurrStyleID;
}

OSD_Result_t Style_ApplySetting(const SettingValue_t* pValue)
{
    if (pValue == NULL)
    {
        return kOSD_Result_Err_NullDataPtr;
    }

    if (pValue->eType == kSettingDataType_U8)
    {
        _Ctx.SavedStyleID = pValue->U8;
    }
    else
    {
        return kOSD_Result_Err_UnexpectedSettingDataType;
    }

    return kOSD_Result_Ok;
}

unsigned Style_Count(void)
{
    return kNumPalettes + CustomPal_Count();
}

void Style_RegisterOnUpdateCb(fnOnUpdateCb_t fnOnUpdate)
{
    _Ctx.fnOnUpdateCb = fnOnUpdate;
}

void Style_SetGBCMode(const bool GBCMode)
{
    _Ctx.GBCMode = GBCMode;
}

bool Style_IsGBCMode(void)
{
    return _Ctx.GBCMode;
}

/* ModRetro v4.6: MENU + UP/DOWN cycles the palette in Game Boy games. */
void Style_CycleFromHotkey(bool upPressed)
{
    if (_Ctx.GBCMode)
    {
        return;
    }

    const StyleID_t NewID = upPressed ?
        (_Ctx.CurrStyleID > 0 ? _Ctx.CurrStyleID - 1 : Style_Count() - 1) :
        ((_Ctx.CurrStyleID + 1) % Style_Count());

    Style_Update(NewID);
}

void Style_SetHKPalette(const uint64_t bootPalette)
{
    for (StyleID_t i = 0; i < Style_Count(); i++) {
        // Get BG and OBJ1 palettes for this style
        const uint64_t bgPalette = Pal_GetColor(i, kPalette_Bg);
        const uint64_t obj1Palette = Pal_GetColor(i, kPalette_Obj1);

        // Extract clr0x01 and clr0x02 from BG palette
        const uint16_t bgClr1 = (bgPalette >> kStyle_Clr1) & 0xFFFF;
        const uint16_t bgClr2 = (bgPalette >> kStyle_Clr2) & 0xFFFF;

        // Extract clr0x01 and clr0x02 from OBJ1 palette
        const uint16_t obj1Clr1 = (obj1Palette >> kStyle_Clr1) & 0xFFFF;
        const uint16_t obj1Clr2 = (obj1Palette >> kStyle_Clr2) & 0xFFFF;

        // layout should be [obj1clr2][obj1clr1][bgclr2][bgclr1]
        const uint64_t combinedPalette = ((uint64_t)obj1Clr2 << kStyle_Clr3) | ((uint64_t)obj1Clr1 << kStyle_Clr2) |
                                         ((uint64_t)bgClr2 << kStyle_Clr1) | ((uint64_t)bgClr1);
        if (combinedPalette == bootPalette)
        {
            _Ctx.HotKeyStyleID = i;
            break;
        }
    }
}

bool Style_IsInitialized(void)
{
    return _Ctx.Initialized;
}

void Style_Initialize(void)
{
    Style_Update(_Ctx.SavedStyleID);
    _Ctx.HotKeyUsedAtBoot = false;
    ESP_LOGI(TAG, "Palette initialized to: Saved palette=%u",
             _Ctx.SavedStyleID);

    _Ctx.Initialized = true;
}

void Style_ReapplySaved(void)
{
    /* The FPGA task applies the saved palette within milliseconds of power-on, before the SD card
     * is read; a saved custom palette was out of range then and Default was used. */
    if (_Ctx.Initialized && _Ctx.CurrStyleID != _Ctx.SavedStyleID && (unsigned)_Ctx.SavedStyleID < Style_Count())
        Style_Update(_Ctx.SavedStyleID);
}

static void SaveToSettings(const StyleID_t ID)
{
    OSD_Result_t eResult;

    if ((eResult = Settings_Update(kSettingKey_PaletteStyleID, ID)) != kOSD_Result_Ok)
    {
        ESP_LOGE(TAG, "Palette style save failed: %d", eResult);
    }
}

