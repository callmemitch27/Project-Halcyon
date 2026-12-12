#pragma once

#include "native_state_ui.h"
#include "ui_nav.h"

/* Save states, see-through like the quick menu. Autos: the last auto saves, from Load. Result: what the Menu shortcuts did. */
extern const UiScreen_t StatesUI_Save, StatesUI_Load, StatesUI_Autos, StatesUI_Result;
/* For the navigator: the result screen once after each shortcut. */
const UiScreen_t *StatesUI_TakeShortcut(void);

/* Shared with the quick menu. */
bool StatesUI_Busy(const NativeStateView *View);
/* Why states can't be used now, or NULL. */
const char *StatesUI_Blocked(const NativeStateView *View);
/* "Saving to slot 1..." and so on; NULL when nothing happens or happened. Text holds it. */
const char *StatesUI_Progress(const NativeStateView *View, char Text[64]);
enum { kGlassListY = 19, kGlassRowH = 17, kGlassNoteY = 109 };
