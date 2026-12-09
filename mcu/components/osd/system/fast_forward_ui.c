#include "fast_forward_ui.h"
#include <stddef.h>

static FastForwardAvailable AvailableHook;
static FastForwardSend SendHook;
static volatile bool On;

void FastForwardUI_Register(FastForwardAvailable Available, FastForwardSend Send) {
    AvailableHook = Available; SendHook = Send;
}
bool FastForwardUI_Available(void) { return AvailableHook && AvailableHook(); }
bool FastForwardUI_IsOn(void) { return On; }
void FastForwardUI_Set(bool Want) {
    if (Want && !FastForwardUI_Available()) Want = false;
    if (Want == On) return;
    On = Want;
    if (SendHook) SendHook(Want);
}
void FastForwardUI_Off(void) { FastForwardUI_Set(false); }
