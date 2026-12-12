#include "menu_theme_ctl.h"

#include <stdio.h>

#include "esp_log.h"
#include "lvgl.h"
#include "menu_theme.h"

enum {
    kListX_px = 76,
    kListY_px = 44,
    kListW_px = 68,
    kRowH_px = 11,
    kHintY_px = kListY_px + kNumMenuThemes * kRowH_px + 2,
};

static const char *TAG = "MenuTheme";

LV_FONT_DECLARE(fingfai);

/* One label for all the names and a bar over the chosen one, to save LVGL memory. */
static struct {
    lv_obj_t *pList, *pBar, *pHint;
} _Ctx;

static lv_obj_t *Label(lv_obj_t *pScreen, lv_coord_t Y, lv_style_t *pStyle)
{
    lv_obj_t *pLabel = lv_label_create(pScreen);
    lv_obj_add_style(pLabel, pStyle, 0);
    lv_obj_set_pos(pLabel, kListX_px, Y);
    lv_obj_set_width(pLabel, kListW_px);
    return pLabel;
}

OSD_Result_t MenuThemeCtl_Draw(void *arg)
{
    if (arg == NULL) return kOSD_Result_Err_NullDataPtr;
    if (_Ctx.pList != NULL) return kOSD_Result_Ok;  /* a new theme makes these again */
    lv_obj_t *const pScreen = (lv_obj_t *)arg;

    char Names[kNumMenuThemes * 12];
    size_t Used = 0;
    for (unsigned i = 0; i < kNumMenuThemes; i++)
    {
        Used += snprintf(Names + Used, sizeof(Names) - Used, "%s%s", i ? "\n" : "", MenuTheme_Name(i));
    }
    _Ctx.pList = Label(pScreen, kListY_px, OSD_GetStyleTextWhite());
    lv_obj_set_style_pad_left(_Ctx.pList, 4, 0);
    lv_obj_set_style_text_line_space(_Ctx.pList, kRowH_px - lv_font_get_line_height(&fingfai), 0);
    lv_label_set_text(_Ctx.pList, Names);

    _Ctx.pBar = Label(pScreen, kListY_px + MenuTheme_Get() * kRowH_px - 2, OSD_GetStyleTextBlack());
    lv_obj_set_height(_Ctx.pBar, kRowH_px);
    lv_obj_set_style_pad_left(_Ctx.pBar, 4, 0);
    lv_obj_set_style_pad_top(_Ctx.pBar, 2, 0);
    lv_obj_set_style_bg_color(_Ctx.pBar, MenuTheme_Selected(MenuTheme_TabAccent()), 0);
    lv_obj_set_style_bg_opa(_Ctx.pBar, LV_OPA_COVER, 0);
    lv_label_set_text_static(_Ctx.pBar, MenuTheme_Name(MenuTheme_Get()));

    _Ctx.pHint = Label(pScreen, kHintY_px, OSD_GetStyleTextGrey());
    lv_obj_set_style_pad_left(_Ctx.pHint, 4, 0);
    lv_label_set_text_static(_Ctx.pHint, "A: NEXT  B: PREV");
    return kOSD_Result_Ok;
}

OSD_Result_t MenuThemeCtl_OnTransition(void *arg)
{
    (void)arg;
    lv_obj_t **ToDelete[] = {&_Ctx.pHint, &_Ctx.pBar, &_Ctx.pList};
    for (size_t i = 0; i < ARRAY_SIZE(ToDelete); i++)
    {
        if (*ToDelete[i] != NULL) { lv_obj_del(*ToDelete[i]); *ToDelete[i] = NULL; }
    }
    return kOSD_Result_Ok;
}

OSD_Result_t MenuThemeCtl_OnButton(const Button_t Button, const ButtonState_t State, void *arg)
{
    (void)arg;
    if (State != kButtonState_Pressed || (Button != kButton_A && Button != kButton_B)) return kOSD_Result_Ok;
    MenuTheme_Set((MenuTheme_Get() + (Button == kButton_A ? 1 : kNumMenuThemes - 1)) % kNumMenuThemes);
    const OSD_Result_t eResult = Settings_Update(kSettingKey_MenuTheme, (uint8_t)MenuTheme_Get());
    if (eResult != kOSD_Result_Ok) ESP_LOGE(TAG, "menu theme save failed: %d", eResult);
    return kOSD_Result_Ok;
}

OSD_Result_t MenuThemeCtl_ApplySetting(SettingValue_t const *const pValue)
{
    if (pValue == NULL) return kOSD_Result_Err_NullDataPtr;
    if (pValue->eType != kSettingDataType_U8) return kOSD_Result_Err_UnexpectedSettingDataType;
    MenuTheme_Set((MenuTheme_t)pValue->U8);
    return kOSD_Result_Ok;
}
