#pragma once

#include "osd_shared.h"
#include "battery_level.h"
#include <stdint.h>
#include <stdbool.h>

typedef enum BatteryKind {
    kBatteryKind_AA,
    kBatteryKind_LiPo,
    kNumBatteryKind,
} BatteryKind_t;

typedef enum LiPoChargeStatus {
    kLipoChargeStatus_Disabled,
    kLipoChargeStatus_Enabled,
} LipoChargeStatus_t;

OSD_Result_t Battery_Init(OSD_Widget_t *const pWidget);
void Battery_UpdateVoltage(const float batt_V, const BatteryKind_t eKind);
void Battery_SetChargingStatus(const bool IsCharging);
/* UI task only: the colour of the icon in the menu's title bar. A low battery
 * keeps its yellow or red filling. */
void Battery_SetInk(lv_color_t Ink);

/* Halcyon battery level (docs/battery-level.md). */
void Battery_SetAAType(BatteryAAType_t Type);
/* 0 to 100 for the rechargeable pack, -1 with AA cells or no reading yet. */
int Battery_ShownPercent(void);
typedef struct BatteryReading {
    BatteryKind_t Kind;
    float Raw_V, Smoothed_V;
    bool Charging;
    int Percent;        /* -1 with AA cells */
    unsigned Bars;      /* 0 to 4 by the AA batteries setting */
} BatteryReading_t;
/* For the battlog: false before the first reading. */
bool Battery_GetReading(BatteryReading_t *pOut);
