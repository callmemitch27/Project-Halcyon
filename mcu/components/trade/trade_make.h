// trade_make.h: makes a Pokemon from a few choices, and knows which moves it
// can have together in Pokemon Crystal. Needs trade_data.c.
// The rules: docs/superpowers/specs/2026-12-31-trade-partner-design.md.
// Portable C, host-tested (tests/host/trade_make_test.c).
// Released under the GNU General Public License v3.0.
#pragma once

#include "trade_wire.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { kTradeStats_Average, kTradeStats_Random, kTradeStats_Best, kNumTradeStats } TradeStats_t;

typedef struct {
    uint8_t species, level, item;
    bool shiny;                         // not with the best stats: shiny fixes some of them
    TradeStats_t stats;
    uint8_t moves[4];                   // 0: none
} TradeRecipe_t;

enum { kTradeFrom_Tm = 101, kTradeFrom_Hm, kTradeFrom_Tutor, kTradeFrom_Start };
typedef struct { uint8_t move, from; } TradeMove_t;     // from: a level, or one of the above
enum { kTradeMake_MaxChoices = 96, kTradeMake_NameSize = 16 };

// The lowest level at which the species can be had, 5 or more.
unsigned TradeMake_MinLevel(uint8_t species);
// True if some way of raising it gives all these moves, with at least one.
bool TradeMake_MovesFit(uint8_t species, unsigned level, const uint8_t moves[4]);
// The moves that fit in a slot beside the other three, by level and then the machines.
unsigned TradeMake_Choices(uint8_t species, unsigned level, const uint8_t moves[4], unsigned slot,
                           TradeMove_t out[kTradeMake_MaxChoices]);
void TradeMake_DefaultMoves(uint8_t species, unsigned level, uint8_t moves[4]);
// What it becomes when it is received holding this item, or 0.
uint8_t TradeMake_BecomesOnTrade(uint8_t species, uint8_t item);

// The Pokemon. False if the recipe is not allowed. Its trainer is Halcyon.
bool TradeMake_Build(const TradeRecipe_t *r, uint32_t random, TradeMon_t *out);
// Level and experience belong together.
bool TradeMake_ExpFits(const TradeMon_t *m);
uint32_t TradeMake_ExpAt(uint8_t species, unsigned level);

// As a menu writes them: "Nidoran (F)", "Thunder Wave".
void TradeMake_Name(uint8_t species, char out[kTradeMake_NameSize]);
void TradeMake_MoveName(uint8_t move, char out[kTradeMake_NameSize]);

#ifdef __cplusplus
}
#endif
