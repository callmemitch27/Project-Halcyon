#pragma once

#include "ui_nav.h"

/* The Game Boy palettes: moving tries one, A keeps it, B or leaving the menu puts the
 * previous one back. */
extern const UiScreen_t PaletteUI;
const char *PaletteUI_CurrentName(void);
