#include "battery_level.h"

#include <stddef.h>

typedef struct Point { float Volts; unsigned Percent; } Point_t;

/* A typical Li-ion curve, highest first, scaled to how the FPGA reads the
 * pack: a full pack (charger "done") read 3.734 V, so 100% starts at 3.72 V,
 * and 0% sits just above ModRetro's depleted level (3.00 V) so it shows
 * before the unit turns off. The steps in between are still a guess: replace
 * them with a battlog discharge curve. */
static const Point_t Pack[] = {
    {3.72f, 100}, {3.65f, 90}, {3.58f, 78}, {3.51f, 62}, {3.45f, 45},
    {3.41f, 30}, {3.37f, 18}, {3.30f, 9}, {3.19f, 4}, {3.05f, 0},
};

unsigned BatteryLevel_PackPercent(float Volts)
{
    const size_t Count = sizeof(Pack) / sizeof(Pack[0]);
    if (Volts >= Pack[0].Volts) return 100;
    for (size_t I = 1; I < Count; ++I) {
        if (Volts >= Pack[I].Volts) {
            const Point_t *Hi = &Pack[I - 1], *Lo = &Pack[I];
            const float Part = (Volts - Lo->Volts) / (Hi->Volts - Lo->Volts);
            return Lo->Percent + (unsigned)(Part * (float)(Hi->Percent - Lo->Percent) + 0.5f);
        }
    }
    return 0;
}

/* Lowest voltage for 4, 3, 2 and 1 bars; below the last, 0 bars. The
 * rechargeable steps sit around ModRetro's thresholds (high 3.60 V, mid
 * 3.15 V, low 2.80 V, depleted 2.60 V). Alkaline cells start higher and fall
 * more evenly. */
static const float Bars[kNumBatteryAAType][4] = {
    [kBatteryAAType_Rechargeable] = {3.55f, 3.35f, 3.15f, 2.90f},
    [kBatteryAAType_Alkaline]     = {3.95f, 3.60f, 3.25f, 2.90f},
};

unsigned BatteryLevel_AABars(float Volts, BatteryAAType_t Type)
{
    if ((unsigned)Type >= kNumBatteryAAType) Type = kBatteryAAType_Rechargeable;
    for (unsigned I = 0; I < 4; ++I)
        if (Volts >= Bars[Type][I]) return 4 - I;
    return 0;
}

int BatteryLevel_NextShown(int Shown, unsigned Now, BatteryCharge_t Charge)
{
    if (Charge == kBatteryCharge_Done) return 100;
    if (Shown < 0) return (int)Now;
    if (Charge == kBatteryCharge_Charging ? (int)Now > Shown : (int)Now < Shown) return (int)Now;
    return Shown;
}
