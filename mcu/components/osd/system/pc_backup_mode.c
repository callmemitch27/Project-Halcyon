#include "pc_backup_mode.h"
#include "menu_theme.h"
#include "wifi_files_ui.h"

#include "esp_log.h"
#include "lvgl.h"
#include "mutex.h"

#include <stdbool.h>

LV_IMG_DECLARE(img_toggle_on);
LV_IMG_DECLARE(img_toggle_off);

enum {
    kToggleX = 77,
    kToggleY = 55,
    kStateOnX = kToggleX + 14,
    kStateOffX = kToggleX + 44,
    kStateY = kToggleY + 12,
};

typedef struct {
    lv_obj_t *pToggle;
    lv_obj_t *pState;
    PCBackupModeState_t State;
    fnOnUpdateCb_t OnUpdate;
} PCBackupModeContext_t;

static const char *TAG = "PCBackupMode";
static PCBackupModeContext_t Context;
static const char *(*Unavailable)(void);

void PCBackupMode_RegisterUnavailable(const char *(*UnavailableText)(void)) { Unavailable = UnavailableText; }

OSD_Result_t PCBackupMode_Draw(void *pArg)
{
    if (pArg == NULL)
    {
        return kOSD_Result_Err_NullDataPtr;
    }
    lv_obj_t *const pScreen = pArg;
    if (Context.pToggle == NULL)
    {
        Context.pToggle = lv_img_create(pScreen);
        lv_obj_align(Context.pToggle, LV_ALIGN_TOP_LEFT, kToggleX, kToggleY);
    }
    if (Context.pState == NULL)
    {
        Context.pState = lv_label_create(pScreen);
        lv_obj_add_style(Context.pState, OSD_GetStyleTextBlack(), 0);
        lv_obj_set_align(Context.pState, LV_ALIGN_TOP_LEFT);
    }

    /* Cores where USB TRANSFERS can't run (Lynx has no USB; NES can't show a picture once its game is stopped). */
    const char *NoUsb = Unavailable != NULL ? Unavailable() : NULL;
#ifdef CONFIG_CHROMAGIC_WIFI_FILES
    if(WifiFilesUI_IsBusy() || NoUsb)
    {
        lv_obj_add_flag(Context.pToggle,LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_pos(Context.pState,77,44);lv_obj_set_width(Context.pState,65);
        lv_obj_set_style_text_color(Context.pState,MenuTheme_Text(),0);
        lv_label_set_text_static(Context.pState,NoUsb?NoUsb:"TURN OFF WI-FI\nTO USE\nUSB TRANSFERS");
        return kOSD_Result_Ok;
    }
    lv_obj_clear_flag(Context.pToggle,LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_width(Context.pState,LV_SIZE_CONTENT);
    lv_obj_set_style_text_color(Context.pState,lv_color_black(),0);
#endif
    const bool Enabled = Context.State == kPCBackupModeState_On;
    lv_img_set_src(Context.pToggle,
                   Enabled ? &img_toggle_on : &img_toggle_off);
    lv_obj_set_pos(Context.pState, Enabled ? kStateOnX : kStateOffX,
                   kStateY);
    lv_label_set_text_static(Context.pState, Enabled ? "ON" : "OFF");
    lv_obj_move_foreground(Context.pState);
    return kOSD_Result_Ok;
}

void PCBackupMode_Update(PCBackupModeState_t NewState)
{
    if ((unsigned)NewState >= kNumPCBackupModeStates)
    {
        return;
    }
    PCBackupMode_OnTransition(NULL);
    if (Mutex_Take(kMutexKey_PCBackupMode) == kMutexResult_Ok)
    {
        const bool Changed = Context.State != NewState;
        Context.State = NewState;
        if (Changed)
        {
            OSD_Result_t Result = Settings_Update(kSettingKey_PCBackupMode,
                                                  NewState);
            if (Result == kOSD_Result_Ok)
            {
                Result = Settings_Commit();
            }
            if (Result != kOSD_Result_Ok)
            {
                ESP_LOGE(TAG, "PC backup mode save failed: %d", Result);
            }
        }
        (void)Mutex_Give(kMutexKey_PCBackupMode);
    }
    if (Context.OnUpdate != NULL)
    {
        Context.OnUpdate();
    }
}

OSD_Result_t PCBackupMode_OnButton(Button_t Button, ButtonState_t State,
                                   void *pArg)
{
    (void)pArg;
#ifdef CONFIG_CHROMAGIC_WIFI_FILES
    if(WifiFilesUI_IsBusy())return kOSD_Result_Ok;
#endif
    if(Unavailable != NULL && Unavailable() != NULL)return kOSD_Result_Ok;
    if ((Button == kButton_A || Button == kButton_B) &&
        State == kButtonState_Pressed)
    {
        PCBackupMode_Update(Context.State == kPCBackupModeState_On
                                ? kPCBackupModeState_Off
                                : kPCBackupModeState_On);
    }
    return kOSD_Result_Ok;
}

OSD_Result_t PCBackupMode_OnTransition(void *pArg)
{
    (void)pArg;
    if (Context.pToggle != NULL)
    {
        lv_obj_del(Context.pToggle);
        Context.pToggle = NULL;
    }
    if (Context.pState != NULL)
    {
        lv_obj_del(Context.pState);
        Context.pState = NULL;
    }
    return kOSD_Result_Ok;
}

const char *PCBackupMode_Blocked(void)
{
    if (Unavailable && Unavailable()) return Unavailable();
#ifdef CONFIG_CHROMAGIC_WIFI_FILES
    if (WifiFilesUI_IsBusy()) return "Turn Wi-Fi off to use\nUSB transfers";
#endif
    return NULL;
}

PCBackupModeState_t PCBackupMode_GetState(void)
{
    return Context.State;
}

OSD_Result_t PCBackupMode_ApplySetting(const SettingValue_t *pValue)
{
    if (pValue == NULL)
    {
        return kOSD_Result_Err_NullDataPtr;
    }
    if (pValue->eType != kSettingDataType_U8)
    {
        return kOSD_Result_Err_UnexpectedSettingDataType;
    }
    Context.State = pValue->U8 == 0 ? kPCBackupModeState_Off
                                    : kPCBackupModeState_On;
    return kOSD_Result_Ok;
}

void PCBackupMode_RegisterOnUpdateCb(fnOnUpdateCb_t Callback)
{
    Context.OnUpdate = Callback;
}
