#pragma once

#include "button.h"
#include "rom_browser_scroll.h"

/* Up and Down held now, for RomBrowserScroll. */
static inline unsigned HeldScroll(void)
{
    const uint16_t Bits = Button_GetHeldBits();
    return (Bits & kButtonBits_Up ? kScrollUp : 0) | (Bits & kButtonBits_Down ? kScrollDown : 0);
}
