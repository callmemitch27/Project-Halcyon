#include "battery.h"
#include "battery_level.h"

#include "osd_shared.h"
#include "lvgl.h"
#include "mutex.h"
#include "esp_log.h"

#if defined(ESP_PLATFORM)
#include "freertos/FreeRTOS.h"
#endif

#include <stdint.h>
#include <stdbool.h>

// FPGA sends battery data, on average, every second
#define SAMPLING_INTERVAL_S     1.3f
#define SAMPLING_INTERVAL_HZ    ( 1.0f / SAMPLING_INTERVAL_S)

// Choice is to yield a smoother bu eliminate most noise
#define CUTOFF_FREQ_HZ          0.05f

#if !defined(ESP_PLATFORM)
typedef uint32_t TickType_t;
#endif

// #define BATT_DISP_TEST
// #define FILTER_BATT_DATA

// All values are expected in Volts
typedef struct Threshold {
    float Level_High;
    float Level_Mid;
    float Level_Low;
    float Level_Depleted;
} Thresholds_t;

// There's a ~400mV drop loaded down by the ADC mux (SN74LVC1G3157DSFR).
// Originally tuned for 3x 1.5V AA, but later tuned for 3x 1.2V AA.
const float kAA_Level_High_V = 3.60f;
const float kAA_Level_Mid_V  = 3.15f;
const float kAA_Level_Low_V  = 2.80f;
const float kAA_Level_Depleted_V = 2.60f;

const float kLiPo_Level_High_V = 3.60f;
const float kLiPo_Level_Mid_V  = 3.40f;
const float kLiPo_Level_Low_V  = 3.10f;
const float kLiPo_Level_Depleted_V = 3.00f;

// Device limitation
const float kLevel_MinValid_V = 2.0f;

const Thresholds_t _Thresholds[kNumBatteryKind] = {
    [kBatteryKind_AA] = {
        .Level_High     = kAA_Level_High_V,
        .Level_Mid      = kAA_Level_Mid_V,
        .Level_Low      = kAA_Level_Low_V,
        .Level_Depleted = kAA_Level_Depleted_V,
    },
    [kBatteryKind_LiPo] = {
        .Level_High     = kLiPo_Level_High_V,
        .Level_Mid      = kLiPo_Level_Mid_V,
        .Level_Low      = kLiPo_Level_Low_V,
        .Level_Depleted = kLiPo_Level_Depleted_V,
    },
};

enum {
    kColor_Red = 0xFF0000,
    kColor_Yellow = 0xFFCC00,

    kBattVSettleTime_ms = 7000,
};

static const float kJump_V = 0.3f;
static const float kSmoothing = 0.115f;   /* 1.3 s / (10 s + 1.3 s) */

typedef struct Battery {
    float battLevel_V;
    BatteryKind_t eBattKind;
    LipoChargeStatus_t LiPoIsCharging;
    TickType_t BootTime_ticks;

    #ifdef FILTER_BATT_DATA
    float FilterAlpha;
    #endif

    #ifdef BATT_DISP_TEST
    uint8_t TestMode;
    #endif

    /* Halcyon battery level: the smoothed voltage, the percentage shown for
     * the pack (-1: none yet) and the AA type that picks the bars. */
    float Smoothed_V, LastRaw_V;
    bool HaveReading;
    int ShownPercent;
    BatteryAAType_t AAType;

    lv_color_t Ink;
    lv_obj_t *pIcon, *pBody, *pFill, *pTerminal, *pCharge;

} Battery_t;

static Battery_t _ctx;

const char* TAG = "battery";

static OSD_Result_t Battery_Draw(void* arg);
#if defined(ESP_PLATFORM)
static bool hasPowerUpSettlingElapsed(void);
#endif

#ifdef FILTER_BATT_DATA
static float calculate_alpha(const float Cutoff_Freq_Hz, const float SampleRate_Hz);
static float low_pass_filter(float NewInput, float *pPrevOutput, float Alpha);
#endif

OSD_Result_t Battery_Init(OSD_Widget_t *const pWidget)
{
    if (pWidget == NULL)
    {
        return kOSD_Result_Err_NullDataPtr;
    }

#if defined(ESP_PLATFORM)
    _ctx.BootTime_ticks = xTaskGetTickCount();
#endif

    // Assume no charge and AA chemistry until we get enough data from the FPGA
    _ctx.eBattKind   = kBatteryKind_AA;
    _ctx.battLevel_V = kLevel_MinValid_V;
    _ctx.HaveReading = false;
    _ctx.ShownPercent = -1;

    #ifdef BATT_DISP_TEST
    _ctx.TestMode = 1;
    #endif

    #ifdef FILTER_BATT_DATA
    _ctx.FilterAlpha = calculate_alpha(CUTOFF_FREQ_HZ, SAMPLING_INTERVAL_HZ);
    #endif

    pWidget->fnDraw = Battery_Draw;

    return kOSD_Result_Ok;
}

void Battery_UpdateVoltage(const float batt_V, const BatteryKind_t eKind)
{

    if ((unsigned) eKind >= kNumBatteryKind)
    {
        return;
    }

    if (batt_V < kLevel_MinValid_V)
    {
        // prevent wrong initial measurement to be shown
        return;
    }

    #ifdef BATT_DISP_TEST
    if (_ctx.TestMode != 0)
    {
        if (_ctx.TestMode == 1)
        {
            _ctx.battLevel_V += 0.1;
            if (_ctx.battLevel_V > _Thresholds[_ctx.eBattKind].Level_High)
            {
                _ctx.TestMode = -1;
            }
        }
        else
        {
            _ctx.battLevel_V -= 0.1;
            if (_ctx.battLevel_V < _Thresholds[_ctx.eBattKind].Level_Depleted)
            {
                _ctx.TestMode = 1;
            }
        }

        // Do not update _ctx.eBattKind in test mode
    }
    else
    #endif
    {
        if (Mutex_Take(kMutexKey_Battery) == kMutexResult_Ok)
        {
            #ifdef FILTER_BATT_DATA
            if (eKind == kBatteryKind_AA)
            {
                static float PrevOutput_AA_V = kLevel_MinValid_V;
                const float FilteredLevel_V = low_pass_filter(batt_V, &PrevOutput_AA_V, _ctx.FilterAlpha);
                _ctx.battLevel_V = FilteredLevel_V;
            }
            else if (eKind == kBatteryKind_LiPo)
            {
                static float PrevOutput_LiPo_V = kLevel_MinValid_V;
                const float FilteredLevel_V = low_pass_filter(batt_V, &PrevOutput_LiPo_V, _ctx.FilterAlpha);
                _ctx.battLevel_V = FilteredLevel_V;
            }
            #else
            /* Halcyon: smooth over about 10 s (a reading every ~1.3 s), and
             * start again on a new kind of battery or a jump of 0.3 V. */
            if (!_ctx.HaveReading || eKind != _ctx.eBattKind || batt_V > _ctx.Smoothed_V + kJump_V || batt_V < _ctx.Smoothed_V - kJump_V)
            {
                _ctx.Smoothed_V = batt_V;
                _ctx.ShownPercent = -1;
            }
            else
            {
                _ctx.Smoothed_V += kSmoothing * (batt_V - _ctx.Smoothed_V);
            }
            _ctx.HaveReading = true;
            _ctx.LastRaw_V = batt_V;
            _ctx.battLevel_V = _ctx.Smoothed_V;
            if (eKind == kBatteryKind_LiPo)
            {
                _ctx.ShownPercent = BatteryLevel_NextShown(_ctx.ShownPercent, BatteryLevel_PackPercent(_ctx.Smoothed_V),
                                                           _ctx.LiPoIsCharging == kLipoChargeStatus_Enabled);
            }
            #endif

            _ctx.eBattKind = eKind;

            (void) Mutex_Give(kMutexKey_Battery);
        }
    }
}

void Battery_SetChargingStatus(const bool IsCharging)
{
    #ifdef BATT_DISP_TEST
    static uint32_t ticks = 0;
    ticks++;
    if (ticks > 100)
    {
        ticks = 0;
        _ctx.LiPoIsCharging ^= 1;
    }
    #else
    if (Mutex_Take(kMutexKey_Battery) == kMutexResult_Ok)
    {
        _ctx.LiPoIsCharging = (IsCharging ? kLipoChargeStatus_Enabled : kLipoChargeStatus_Disabled);
        (void) Mutex_Give(kMutexKey_Battery);
    }
    #endif
}

#if defined(ESP_PLATFORM)
static bool hasPowerUpSettlingElapsed(void)
{
    const TickType_t TimeElapsed_ticks = xTaskGetTickCount() - _ctx.BootTime_ticks;
    return (pdTICKS_TO_MS(TimeElapsed_ticks) > kBattVSettleTime_ms);
}
#endif

void Battery_SetInk(lv_color_t Ink) { _ctx.Ink = Ink; }

void Battery_SetAAType(BatteryAAType_t Type)
{
    if ((unsigned)Type < kNumBatteryAAType) _ctx.AAType = Type;
}

int Battery_ShownPercent(void)
{
    int Percent = -1;
    if (Mutex_Take(kMutexKey_Battery) == kMutexResult_Ok)
    {
        if (_ctx.HaveReading && _ctx.eBattKind == kBatteryKind_LiPo) Percent = _ctx.ShownPercent;
        (void) Mutex_Give(kMutexKey_Battery);
    }
    return Percent;
}

bool Battery_GetReading(BatteryReading_t *pOut)
{
    bool Have = false;
    if (pOut && Mutex_Take(kMutexKey_Battery) == kMutexResult_Ok)
    {
        Have = _ctx.HaveReading;
        pOut->Kind = _ctx.eBattKind;
        pOut->Raw_V = _ctx.LastRaw_V;
        pOut->Smoothed_V = _ctx.Smoothed_V;
        pOut->Charging = _ctx.LiPoIsCharging == kLipoChargeStatus_Enabled;
        pOut->Percent = _ctx.eBattKind == kBatteryKind_LiPo ? _ctx.ShownPercent : -1;
        pOut->Bars = BatteryLevel_AABars(_ctx.Smoothed_V, _ctx.AAType);
        (void) Mutex_Give(kMutexKey_Battery);
    }
    return Have;
}

static void HideBatteryObject(lv_obj_t *Object, bool Hidden)
{
    if (Object == NULL) return;
    if (Hidden) lv_obj_add_flag(Object, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_clear_flag(Object, LV_OBJ_FLAG_HIDDEN);
}

static lv_obj_t *BatteryBox(lv_obj_t *Parent, int X, int Y, int Width, int Height)
{
    lv_obj_t *Box = lv_obj_create(Parent);
    lv_obj_remove_style_all(Box);
    lv_obj_clear_flag(Box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(Box, X, Y);
    lv_obj_set_size(Box, Width, Height);
    return Box;
}

static void DrawIcon(lv_obj_t *Screen, float Voltage, int Percent)
{
    if (_ctx.pIcon == NULL)
    {
        _ctx.pIcon = BatteryBox(Screen, 141, 3, 14, 7);
        _ctx.pBody = BatteryBox(_ctx.pIcon, 0, 0, 12, 7);
        lv_obj_set_style_border_width(_ctx.pBody, 1, 0);
        _ctx.pTerminal = BatteryBox(_ctx.pIcon, 12, 2, 2, 3);
        _ctx.pFill = BatteryBox(_ctx.pIcon, 2, 2, 8, 3);
        lv_obj_set_style_bg_opa(_ctx.pTerminal, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_opa(_ctx.pFill, LV_OPA_COVER, 0);
        static const lv_point_t Bolt[] = {{7, 1}, {4, 4}, {7, 4}, {5, 6}};
        _ctx.pCharge = lv_line_create(_ctx.pIcon);
        lv_line_set_points(_ctx.pCharge, Bolt, ARRAY_SIZE(Bolt));
        lv_obj_set_style_line_width(_ctx.pCharge, 1, 0);
        lv_obj_set_style_line_color(_ctx.pCharge, lv_color_white(), 0);
    }
    /* Halcyon: the pack fills by its percentage, AA cells in 4 bars of 2 px.
     * Low (filled body) at 20% or 1 bar, red at 8% or no bars. */
    unsigned Width;
    bool Low, Red;
    if (_ctx.eBattKind == kBatteryKind_LiPo && Percent >= 0)
    {
        Width = (unsigned)(Percent * 8 + 50) / 100;
        Low = Percent <= 20;
        Red = Percent <= 8;
    }
    else
    {
        const unsigned Bars = BatteryLevel_AABars(Voltage, _ctx.AAType);
        Width = Bars * 2;
        Low = Bars <= 1;
        Red = Bars == 0;
    }
    const lv_color_t Color = lv_color_hex(Red ? kColor_Red : kColor_Yellow);
    lv_obj_set_width(_ctx.pFill, Width ? Width : 1);
    lv_obj_set_style_border_color(_ctx.pBody, _ctx.Ink, 0);
    lv_obj_set_style_bg_color(_ctx.pBody, _ctx.Ink, 0);
    lv_obj_set_style_bg_opa(_ctx.pBody, Low ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_color(_ctx.pTerminal, _ctx.Ink, 0);
    lv_obj_set_style_bg_color(_ctx.pFill, Low ? Color : _ctx.Ink, 0);
    HideBatteryObject(_ctx.pCharge, _ctx.LiPoIsCharging != kLipoChargeStatus_Enabled);
    lv_obj_move_foreground(_ctx.pIcon);
}

static OSD_Result_t Battery_Draw(void* arg)
{
    if (arg == NULL)
    {
        return kOSD_Result_Err_NullDataPtr;
    }

    lv_obj_t *pScreen = (lv_obj_t*)arg;

    float BatteryLevel_V = 0.0f;
    int Percent = -1;
    if (Mutex_Take(kMutexKey_Battery) == kMutexResult_Ok)
    {
        BatteryLevel_V = _ctx.battLevel_V;
        Percent = _ctx.ShownPercent;
        (void) Mutex_Give(kMutexKey_Battery);
    }

#if defined(ESP_PLATFORM)
    // Wait a bit before displaying the battery widget to ensure the FPGA battery voltage sensing stabilizes.
    if ( (BatteryLevel_V <= kLevel_MinValid_V) && (hasPowerUpSettlingElapsed() == false))
    {
        return kOSD_Result_Ok;
    }
#endif

    DrawIcon(pScreen, BatteryLevel_V, Percent);
    return kOSD_Result_Ok;
}

#ifdef FILTER_BATT_DATA
// Function to calculate the smoothing factor alpha
static float calculate_alpha(const float Cutoff_Freq_Hz, const float SampleRate_Hz)
{
    const float PI = 3.14159265358979f;
    float RC = 1.0f / (2.0f * PI * Cutoff_Freq_Hz);
    float dt = 1.0f / SampleRate_Hz;
    float alpha = dt / (RC + dt);

    ESP_LOGD(TAG, "Sample Rate: %f Hz, Cutoff Frequency: %f Hz, Alpha: %f", SampleRate_Hz, Cutoff_Freq_Hz, alpha);

    return alpha;
}

// Function to apply the low-pass filter
static float low_pass_filter(float NewInput, float *pPrevOutput, float Alpha)
{
    float Output = Alpha * NewInput + (1.0f - Alpha) * (*pPrevOutput);
    *pPrevOutput = Output;  // Update the previous Output for the next sample
    return Output;
}
#endif
