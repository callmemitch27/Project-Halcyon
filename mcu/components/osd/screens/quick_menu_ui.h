#pragma once

#include "ui_nav.h"

/* The first menu while a game from the SD card runs, with the game showing through. */
extern const UiScreen_t QuickMenuUI;
/* For the first place: this menu, or Home, or the cartridge's menu. */
const UiScreen_t *QuickMenuUI_Pick(void);
