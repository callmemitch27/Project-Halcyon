#pragma once
/* Halcyon: the in-game quick sheet. Opening the menu while an SD game runs
 * shows it over the menu: Resume, fast forward (GB/GBC), save or load a state, all games (switch
 * without quitting), the game's cheats, the full menu underneath and Quit. B goes back to the game, like Resume. */
#include "osd_shared.h"
#include "lvgl.h"
#include <stdbool.h>

typedef enum { kQuickSheetRequestNone, kQuickSheetRequestQuit, kQuickSheetRequestCheats, kQuickSheetRequestGames } QuickSheetRequest_t;

/* Opens the sheet when an SD game is running; returns whether it opened. */
bool QuickSheetUI_OpenIfPlaying(void);
bool QuickSheetUI_IsOpen(void);
void QuickSheetUI_Close(void);
void QuickSheetUI_Draw(lv_obj_t *Screen);
OSD_Result_t QuickSheetUI_OnButton(Button_t Button, ButtonState_t State);
/* All games, Quit and Cheats happen in the Games tab: the menu manager takes the request,
 * switches to that tab and hands it to the games browser. */
QuickSheetRequest_t QuickSheetUI_TakeRequest(void);
