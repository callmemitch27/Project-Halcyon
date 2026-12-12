#pragma once
/* Halcyon: how long each game has been played, for the time shown on auto saves.
 * Counted in memory while a game runs with the menu closed, and added to one
 * small file when the card is in use for the game anyway. */
#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>

/* A game starts: forget what is counted and not yet written. */
void PlayTime_Reset(void);
/* Called often. Counts the time since the last call if the game ran then and runs now. */
void PlayTime_Tick(uint32_t NowMs, bool Playing);
/* SD card mounted: adds the counted seconds to the game's record. *Total is all
 * its time, 0 on failure, when the counted time is kept for the next call. */
esp_err_t PlayTime_Flush(const char *Path, uint32_t *Total);
