// trade_deal.h: what the trade partner gives, and when it says no. It sits
// behind trade_link.c and decides everything that is not about the cable.
//  - Own: shows the player's own party as it was last sent, and gives back the
//    Pokemon that is picked, only if it is still exactly the same.
//  - Chosen: gives one Pokemon the player chose, once.
// Portable C, no files: the safety copy is the host's (save_copy).
// Host-tested (tests/host/trade_session_test.c).
// Released under the GNU General Public License v3.0.
#pragma once

#include "trade_link.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    kTradeNote_None,
    kTradeNote_Copied,                  // the party was copied: cancel and use the machine again
    kTradeNote_Changed,                 // not the Pokemon that was copied
    kTradeNote_CantCopy,                // the game's party can't be sent back
    kTradeNote_Choose,                  // nothing chosen, or it was given already
    kTradeNote_Trainer,                 // the trainer was not known yet, or is another one
    kTradeNote_Mail,                    // the safety copy has no room for a letter
    kTradeNote_NoCopy,                  // the safety copy could not be written
} TradeNote_t;

typedef struct {
    uint8_t name[kTrade_NameLen];
    uint8_t id[2];
    bool known;
} TradeTrainer_t;

typedef struct {
    bool own;
    bool ready;                         // there is a Pokemon to give
    bool as_player;                     // with the player as its trainer
    TradeMon_t mon;
} TradeChoice_t;

typedef struct {
    void *ctx;
    // Asked before each exchange. Later changes wait for the next one.
    void (*choice)(void *ctx, TradeChoice_t *out);
    // Whether to keep what the player gives away (not asked for own). Asked at the
    // moment itself, so it is what the menu says then.
    bool (*safety)(void *ctx);
    // Writes the Pokemon the player gives away and reads it back. May take long.
    bool (*save_copy)(void *ctx, const TradeMon_t *m);
    void (*given)(void *ctx);           // the chosen Pokemon is gone
    void (*trainer)(void *ctx, const TradeTrainer_t *t);    // met for the first time
} TradeDealHost_t;

typedef struct {
    const TradeDealHost_t *host;
    TradeChoice_t now;
    TradeTrainer_t player;
    TradeParty_t copy;                  // the player's party, as last received
    bool copied;
    bool shown;                         // the partner has something to give this time
    uint8_t same;                       // bit n: slot n is what was shown
    const TradeParty_t *game;           // the library's, until the next exchange
    TradeNote_t note;
    uint32_t trades;
} TradeDeal_t;

void TradeDeal_Init(TradeDeal_t *d, const TradeDealHost_t *host, const TradeTrainer_t *player);
// Forgets the copied party: another game may be running.
void TradeDeal_Forget(TradeDeal_t *d);

// TradeLinkHost_t's questions (trade_link.h).
bool TradeDeal_NextParty(TradeDeal_t *d, TradeParty_t *out);
void TradeDeal_Received(TradeDeal_t *d, const TradeParty_t *game);
uint8_t TradeDeal_Choose(TradeDeal_t *d, uint8_t game_slot);
TradeAnswer_t TradeDeal_Approve(TradeDeal_t *d, uint8_t game_slot, uint8_t my_slot);
void TradeDeal_Traded(TradeDeal_t *d, uint8_t game_slot, uint8_t my_slot);

#ifdef __cplusplus
}
#endif
