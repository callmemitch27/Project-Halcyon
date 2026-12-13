#pragma once
/* Halcyon: save-state slot 3 is the automatic slot "A". Quitting a game, or
 * switching to another from the menu, saves a state there; Start on the
 * Continue card starts the last game and then loads it. Slots 1 and 2 stay
 * manual. The game's own save is never touched (states are separate files). */
#include "esp_err.h"
#include <stdbool.h>
#include <stddef.h>

enum { kAutoStateSlot = 3 };

/* Worker tasks only: save slot A for the running SD game (best effort; on
 * success the game is remembered as having an automatic state). */
esp_err_t AutoState_Save(void);
/* Whether Path's slot A was written by AutoState_Save (NVS; no SD access). */
bool AutoState_Has(const char *Path);
/* A load of slot A waiting for Path to start (kept in NVS across a core
 * switch's restart). Taken by the save-state controller. */
esp_err_t AutoState_SetPendingLoad(const char *Path);
bool AutoState_GetPendingLoad(char *Path, size_t Size);
void AutoState_ClearPendingLoad(void);
