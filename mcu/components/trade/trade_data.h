// trade_data.h: what trade_data.c holds. See there.
// Released under the GNU General Public License v3.0.
#pragma once

#include "trade_wire.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { kEvolve_Level = 1, kEvolve_Stone, kEvolve_Trade, kEvolve_Happy };
enum { kTradeData_MachineCount = 60 };

typedef struct {
    uint8_t base[6];
    uint8_t growth;
    uint16_t life;                      // where it begins in TradeData_Life
    uint64_t machines;
} TradeSpecies_t;

typedef struct {
    uint8_t species, level, moves[4];
} TradeStart_t;

// Indexed by number - 1.
extern const TradeSpecies_t TradeData_Species[kTrade_Species];
extern const uint8_t TradeData_MovePp[kTrade_Moves];
extern const uint8_t TradeData_Machines[kTradeData_MachineCount];
extern const uint8_t TradeData_Life[];
extern const TradeStart_t TradeData_Starts[];
extern const unsigned TradeData_StartCount;
extern const char TradeData_Names[], TradeData_MoveNames[];

#ifdef __cplusplus
}
#endif
