#pragma once

#include "ui_nav.h"

#include <stddef.h>

/* A game's cheats, over the screen that asked for them; changes count from the next
 * start. A caller in the game list first frees its cover, as for LoadingUI. */
extern const UiScreen_t CheatsUI;
void CheatsUI_Open(size_t Index);
void CheatsUI_OpenRunning(void);
