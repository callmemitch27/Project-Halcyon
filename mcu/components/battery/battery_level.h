#pragma once

/* Battery percentage and bars from the voltage the FPGA reports (Halcyon,
 * docs/battery-level.md). Pure functions, no state: battery.c smooths the
 * voltage and keeps the shown value steady.
 *
 * The rechargeable pack (Li-ion, BQ24296M charger, no fuel gauge) gets a
 * percentage from a voltage curve. AA cells get 0 to 4 bars: their chemistry
 * can't be measured, so the AA batteries setting picks the curve. Both curves
 * are first guesses until discharge logs (battlog) from a Chromatic replace
 * them. */

typedef enum BatteryAAType {
    kBatteryAAType_Rechargeable,   /* NiMH, 1.2 V: ModRetro's tuning, the default */
    kBatteryAAType_Alkaline,       /* 1.5 V */
    kNumBatteryAAType,
} BatteryAAType_t;

/* What the pack's charger (BQ24296M, REG08 CHRG_STAT) says. */
typedef enum BatteryCharge {
    kBatteryCharge_Off,        /* not charging: on battery, or USB without charging */
    kBatteryCharge_Charging,   /* pre-charge or fast charge */
    kBatteryCharge_Done,       /* charge terminated: the pack is full */
} BatteryCharge_t;

/* 0 to 100 for the pack, from the voltage as the FPGA reports it. That reads
 * about 0.4 V under the cell: a full pack reads about 3.73 V. */
unsigned BatteryLevel_PackPercent(float Volts);
/* 0 to 4 bars for 3 AA cells, from the reported voltage. */
unsigned BatteryLevel_AABars(float Volts, BatteryAAType_t Type);

/* The percentage to show next. Shown is what is on screen now (-1 for
 * nothing yet; a restart or a new battery starts from -1). Readings move with
 * the load, so on battery the number only goes down and while charging only
 * up. Once the charger says done it shows 100. */
int BatteryLevel_NextShown(int Shown, unsigned Now, BatteryCharge_t Charge);
