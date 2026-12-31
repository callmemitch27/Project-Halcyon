/* run.h: the trade harness's scenarios. Each starts the console afresh from
 * the same ROM and save, both of which are only read.
 * Released under the GNU General Public License v3.0. */
#pragma once
#include "emu.h"

typedef void (*Say_t)(const char *line);

/* The name of the game if the ROM is one the harness knows, else NULL. */
const char *Run_KnownRom(const uint8_t *rom, size_t len);
int Run_Count(void);
const char *Run_Name(int scenario);
/* True: passed. Says what went wrong otherwise. */
bool Run_Scenario(int scenario, const uint8_t *rom, size_t rom_len, const uint8_t save[kEmu_SaveLen], Say_t say);
/* The party the partner offers in the scenarios. */
void Run_Offer(TradeParty_t *p);
