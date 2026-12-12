#include "fast_forward_ui.h"
#include <stdatomic.h>
#include <stddef.h>

static FastForwardAvailable AvailableHook;
static FastForwardSend SendHook;
static FastForwardKeep KeepHook;
static volatile SpeedMode_t Mode;
static volatile bool Sent;
static atomic_uint Held;

static void Apply(void)
{
    const bool Want = Mode != kSpeedOff && !atomic_load(&Held);
    if (Want == Sent) return;
    Sent = Want;
    if (SendHook) SendHook(Want);
}
void FastForwardUI_Register(FastForwardAvailable Available, FastForwardSend Send, FastForwardKeep Keep)
{
    AvailableHook = Available; SendHook = Send; KeepHook = Keep;
}
bool FastForwardUI_Available(void) { return AvailableHook && AvailableHook(); }
SpeedMode_t FastForwardUI_Mode(void) { return Mode; }
bool FastForwardUI_SetMode(SpeedMode_t Want)
{
    if (!FastForwardUI_Available()) return false;
    bool Kept = true;
    if ((Want == kSpeedAlways) != (Mode == kSpeedAlways)) Kept = KeepHook && KeepHook(Want == kSpeedAlways);
    /* Always that can't be kept goes round to Off, or A could never turn it off. */
    Mode = !Kept && Want == kSpeedAlways ? kSpeedOff : Want;
    Apply();
    return Kept;
}
void FastForwardUI_Started(bool Always) { Mode = Always && FastForwardUI_Available() ? kSpeedAlways : kSpeedOff; Apply(); }
void FastForwardUI_Off(void) { Mode = kSpeedOff; Apply(); }
void FastForwardUI_Hold(void) { atomic_fetch_add(&Held, 1); Apply(); }
void FastForwardUI_Release(void) { atomic_fetch_sub(&Held, 1); Apply(); }
