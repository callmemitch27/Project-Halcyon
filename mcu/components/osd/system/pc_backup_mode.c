#include "pc_backup_mode.h"
#include "menu_theme.h"
#include "wifi_files_ui.h"

#include "esp_log.h"
#include "lvgl.h"
#include "mutex.h"

#include <stdbool.h>

enum {
    kToggleX = 77,
    kToggleY = 55,
    kStateOnX = kToggleX + 14,
    kStateOffX = kToggleX + 44,
    kStateY = kToggleY + 12,
};

typedef struct {
    PCBackupModeState_t State;
    fnOnUpdateCb_t OnUpdate;
} PCBackupModeContext_t;

static const char *TAG = "PCBackupMode";
static PCBackupModeContext_t Context;
static const char *(*Unavailable)(void);

void PCBackupMode_RegisterUnavailable(const char *(*UnavailableText)(void)) { Unavailable = UnavailableText; }

void PCBackupMode_Update(PCBackupModeState_t NewState)
{
    if ((unsigned)NewState >= kNumPCBackupModeStates)
    {
        return;
    }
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

const char *PCBackupMode_Blocked(void)
{
    if (Unavailable && Unavailable()) return Unavailable();
#ifdef CONFIG_CHROMAGIC_WIFI_FILES
    if (WifiFilesUI_IsBusy()) return "Turn Wi-Fi off to use\nUSB transfers.";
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
