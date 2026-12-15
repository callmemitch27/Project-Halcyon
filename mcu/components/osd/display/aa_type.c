#include "aa_type.h"

#include "battery.h"
#include "esp_log.h"

static const char *TAG = "AAType";
static BatteryAAType_t Current = kBatteryAAType_Rechargeable;

static void Set(BatteryAAType_t Type)
{
    if (Type == Current) return;
    Current = Type;
    Battery_SetAAType(Type);
    const OSD_Result_t eResult = Settings_Update(kSettingKey_AAType, (uint8_t)Type);
    if (eResult != kOSD_Result_Ok) ESP_LOGE(TAG, "AA type save failed: %d", eResult);
}

OSD_Result_t AAType_OnButton(const Button_t Button, const ButtonState_t State, void *arg)
{
    (void)arg;
    if (State != kButtonState_Pressed) return kOSD_Result_Ok;
    if (Button == kButton_A) Set((BatteryAAType_t)((Current + 1) % kNumBatteryAAType));
    else if (Button == kButton_B) Set((BatteryAAType_t)((Current + kNumBatteryAAType - 1) % kNumBatteryAAType));
    return kOSD_Result_Ok;
}

BatteryAAType_t AAType_GetState(void) { return Current; }

OSD_Result_t AAType_ApplySetting(SettingValue_t const *const pValue)
{
    if (pValue == NULL) return kOSD_Result_Err_NullDataPtr;
    if (pValue->eType != kSettingDataType_U8) return kOSD_Result_Err_UnexpectedSettingDataType;
    Current = pValue->U8 < kNumBatteryAAType ? (BatteryAAType_t)pValue->U8 : kBatteryAAType_Rechargeable;
    Battery_SetAAType(Current);
    return kOSD_Result_Ok;
}
