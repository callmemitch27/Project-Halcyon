#pragma once

#include "ui_nav.h"
#include "rom_browser_ui.h"

/* The first menu while no game from the SD card runs: Home, or a short menu while a
 * cartridge is playing (so that A never replaces its game by accident). */
extern const UiScreen_t HomeUI, CartridgeUI;
const UiScreen_t *HomeUI_Pick(void);
/* Any game behind the menu: from the SD card or the cartridge. */
bool HomeUI_GameRunning(void);
