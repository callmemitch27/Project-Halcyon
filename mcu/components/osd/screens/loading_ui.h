#pragma once

#include "ui_nav.h"

#include <stddef.h>

/* A game starting or being closed, over the screen that asked for it. That screen must
 * first free its cover, and asks for it again when it shows next. The load reports
 * through RomBrowserUI_SetProgress, SetComplete and SetError. */
extern const UiScreen_t LoadingUI;
void LoadingUI_Start(size_t Index, const char *Title);
/* Start the game, then carry on from its auto save. */
void LoadingUI_StartAuto(size_t Index, const char *Title);
/* The last game, from its game save or (Auto) from its automatic save. */
void LoadingUI_Continue(bool Auto, const char *Title);
/* Saves and closes the running game, then shows the first menu. */
void LoadingUI_Quit(const char *Title);
