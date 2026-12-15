/* Battery percentage, bars and the steady shown value (docs/battery-level.md). */
#include "battery_level.h"

#include <assert.h>
#include <stdio.h>

int main(void)
{
    /* Pack: the ends, a table point, in between, and never upwards as volts fall. */
    assert(BatteryLevel_PackPercent(4.30f) == 100 && BatteryLevel_PackPercent(4.10f) == 100);
    assert(BatteryLevel_PackPercent(3.80f) == 62 && BatteryLevel_PackPercent(3.76f) == 54);
    assert(BatteryLevel_PackPercent(3.15f) == 0 && BatteryLevel_PackPercent(2.90f) == 0);
    unsigned Last = 101;
    for (float V = 4.3f; V > 2.8f; V -= 0.005f) {
        const unsigned P = BatteryLevel_PackPercent(V);
        assert(P <= Last && P <= 100);
        Last = P;
    }

    /* AA: 4 bars to none, per type; the same voltage reads lower as alkaline. */
    assert(BatteryLevel_AABars(3.80f, kBatteryAAType_Rechargeable) == 4);
    assert(BatteryLevel_AABars(3.40f, kBatteryAAType_Rechargeable) == 3);
    assert(BatteryLevel_AABars(3.20f, kBatteryAAType_Rechargeable) == 2);
    assert(BatteryLevel_AABars(3.00f, kBatteryAAType_Rechargeable) == 1);
    assert(BatteryLevel_AABars(2.70f, kBatteryAAType_Rechargeable) == 0);
    assert(BatteryLevel_AABars(4.20f, kBatteryAAType_Alkaline) == 4);
    assert(BatteryLevel_AABars(3.80f, kBatteryAAType_Alkaline) == 3);
    assert(BatteryLevel_AABars(3.40f, kBatteryAAType_Alkaline) == 2);
    assert(BatteryLevel_AABars(3.00f, kBatteryAAType_Alkaline) == 1);
    assert(BatteryLevel_AABars(2.80f, kBatteryAAType_Alkaline) == 0);
    assert(BatteryLevel_AABars(3.50f, (BatteryAAType_t)7) == 3);   /* a bad type reads as rechargeable */
    for (int T = 0; T < kNumBatteryAAType; ++T) {
        unsigned Bars = 5;
        for (float V = 4.4f; V > 2.5f; V -= 0.01f) {
            const unsigned B = BatteryLevel_AABars(V, (BatteryAAType_t)T);
            assert(B <= Bars);
            Bars = B;
        }
        assert(Bars == 0);
    }

    /* Shown: first reading at once; on battery only down, on the charger only up;
     * a jump of 8 or more either way. */
    assert(BatteryLevel_NextShown(-1, 57, 0) == 57);
    assert(BatteryLevel_NextShown(57, 59, 0) == 57 && BatteryLevel_NextShown(57, 55, 0) == 55);
    assert(BatteryLevel_NextShown(57, 55, 1) == 57 && BatteryLevel_NextShown(57, 60, 1) == 60);
    assert(BatteryLevel_NextShown(40, 48, 0) == 48 && BatteryLevel_NextShown(40, 32, 1) == 32);
    assert(BatteryLevel_NextShown(40, 47, 0) == 40);
    puts("battery_level: all checks passed");
    return 0;
}
