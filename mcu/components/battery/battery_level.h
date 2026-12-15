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

/* 0 to 100 for the pack, from the reported voltage under load. */
unsigned BatteryLevel_PackPercent(float Volts);
/* 0 to 4 bars for 3 AA cells, from the reported voltage. */
unsigned BatteryLevel_AABars(float Volts, BatteryAAType_t Type);

/* The percentage to show next. Shown is what is on screen now (-1 for
 * nothing yet). Readings move with the load, so on battery the number only
 * goes down, and on the charger only up, unless it moves by kJump or more
 * (a pack swapped or charged with the unit off). */
enum { kBatteryLevel_Jump = 8 };
int BatteryLevel_NextShown(int Shown, unsigned Now, int Charging);
