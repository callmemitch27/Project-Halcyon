#pragma once
/* The trade partner's files on the SD card (or the internal store): one Pokemon
 * each, as .pk2 (components/trade/trade_pk2.h), in CHROMAGIC/TRADES. What the
 * player gives away is kept in its GIVEN folder. */
#include <stdbool.h>
#include "trade_deal.h"

/* The menu's list (components/osd/screens/trade_ui.c). */
void TradeFiles_Init(void);
/* Writes a file of its own, closes it, reads it back and compares. Waits for the
 * card. False: there is no whole copy. */
bool TradeFiles_SaveCopy(const TradeMon_t *Mon);
