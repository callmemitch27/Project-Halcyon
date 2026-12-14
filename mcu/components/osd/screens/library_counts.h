#pragma once

#include "rom_browser_ui.h"

/* The numbers beside the systems, Games and Favourites, kept between screens so that
 * they show at once. They are read in the background. */
void LibraryCounts_Want(void);          /* read them again */
void LibraryCounts_Tick(void);          /* from the screen that shows them */
const RomCounts_t *LibraryCounts(void);
/* All games, when every listed system has a number; "" otherwise. */
void LibraryCounts_Total(char Text[16]);
/* 2135 as "2,135". */
const char *LibraryCounts_Text(uint32_t Number, char Text[16]);
