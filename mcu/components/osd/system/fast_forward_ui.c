#include "fast_forward_ui.h"
#include <stddef.h>

static FastForwardAvailable AvailableHook;
static FastForwardSend SendHook;
static volatile bool On;
static volatile bool DoubleSpeed;

void FastForwardUI_Register(FastForwardAvailable Available, FastForwardSend Send) {
    AvailableHook = Available; SendHook = Send;
}
static bool OnCore(void) { return AvailableHook && AvailableHook(); }
bool FastForwardUI_Available(void) { return OnCore() && !DoubleSpeed; }
const char *FastForwardUI_Unavailable(void) {
    return OnCore() ? "NOT IN DOUBLE SPEED GAMES" : "GAME BOY GAMES ONLY";
}
void FastForwardUI_SetDoubleSpeed(bool Double) { DoubleSpeed = Double; }
bool FastForwardUI_IsOn(void) { return On; }
void FastForwardUI_Set(bool Want) {
    if (Want && !FastForwardUI_Available()) Want = false;
    if (Want == On) return;
    On = Want;
    if (SendHook) SendHook(Want);
}
void FastForwardUI_Off(void) { FastForwardUI_Set(false); }
