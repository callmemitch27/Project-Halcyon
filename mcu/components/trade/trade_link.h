// trade_link.h: the other end of the link cable in Pokemon Crystal's Trade
// Center. It is the clock side: it offers the game one byte at a time and
// decides the next from what the game sent. Portable C, host-tested against a
// model game (tests/host/trade_link_test.c). It knows nothing about where its
// bytes travel or where the party it shows comes from.
// See docs/superpowers/specs/2026-12-31-trade-partner-design.md.
// Released under the GNU General Public License v3.0.
#pragma once

#include "trade_wire.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
    kTradeSlot_Refuse = 0xFF,

    kTradeLink_Gap_ms = 8,              // between bytes, except inside a block
    kTradeLink_Read_ms = 50,            // for the game to read an answer that is given once (3 frames)
    kTradeLink_NoSign_ms = 1000,        // and then to show that it has moved on
    kTradeLink_BlockGap_ms = 400,       // inside a block the game goes on by itself after about 1 s
    kTradeLink_Retry_ms = 400,          // a byte not taken for this long is taken back and offered again
    kTradeLink_Gone_ms = 3000,          // no byte taken for this long
    kTradeLink_NextStep_ms = 5000,      // from the first link check to the second
    kTradeLink_Withdraw_ms = 250,       // a withdrawal nobody answered
};

typedef enum {
    kTradeLink_Off,
    kTradeLink_Waiting,                 // for a game that looks for a friend
    kTradeLink_Connected,               // the game is asking its player to save
    kTradeLink_Attendant,               // the attendant's two checks
    kTradeLink_InRoom,
    kTradeLink_LinkCheck,
    kTradeLink_Exchanging,              // both parties are on their way
    kTradeLink_Choosing,
    kTradeLink_Confirming,
    kTradeLink_Finishing,               // from the partner's "yes" to the game's last check
    kTradeLink_Lost,                    // step was lost: the game must be restarted
} TradeLinkState_t;

typedef enum {
    kTradeAnswer_No,
    kTradeAnswer_Yes,
    kTradeAnswer_Later,                 // TradeLink_Approve will follow; the game waits
} TradeAnswer_t;

typedef struct {
    void *ctx;

    // The cable. One byte is offered at a time, and stands until the game takes
    // it (TradeLink_OnTaken) or it is taken back (TradeLink_OnWithdrawn).
    void (*offer)(void *ctx, uint8_t byte);
    void (*withdraw)(void *ctx);
    void (*master_reply)(void *ctx, uint8_t byte);  // answers a transfer the game started

    // The party to show, asked for each time the parties are exchanged. False:
    // nothing to offer. Then, or if it fails its check, a placeholder is shown
    // and every trade is refused.
    bool (*next_party)(void *ctx, TradeParty_t *out);
    // The game's party, once both have been exchanged. NULL if it could not be
    // read, and then every trade is refused. Valid until the next exchange.
    void (*received)(void *ctx, const TradeParty_t *game);
    // The player picked a slot (0 to 5): the partner's slot, or kTradeSlot_Refuse.
    uint8_t (*choose)(void *ctx, uint8_t game_slot);
    // The player said yes. The last chance to refuse.
    TradeAnswer_t (*approve)(void *ctx, uint8_t game_slot, uint8_t my_slot);
    // The trade is done and the game is about to save.
    void (*traded)(void *ctx, uint8_t game_slot, uint8_t my_slot);
} TradeLinkHost_t;

typedef struct {
    const TradeLinkHost_t *host;
    TradeLinkState_t state;
    bool stopping;                      // turned off, but the game can't be left yet
    bool leaving;                       // only a standing byte still to take back

    bool offering, withdrawing;
    uint8_t offered;
    uint32_t offer_ms, withdraw_ms, taken_ms, next_ms, since_ms;

    bool answering;                     // sending `answer` until the game moves on
    uint8_t answer;
    bool given;                         // an answer that may be given only once was taken
    uint32_t given_ms;
    uint8_t after;                      // what then (trade_link.c)
    bool doubt;                         // a message was lost: refuse until the player cancels
    uint8_t room, room_hold;            // the room check
    uint8_t searching;                  // transfers of 01 the game started in a row

    uint8_t block;                      // which block (trade_link.c)
    bool synced;
    uint16_t pos;
    TradeWire_t out, in;

    bool refuse_all, waiting_approval;
    uint8_t count;                      // Pokemon shown
    uint8_t game_slot, my_slot;
    TradeParty_t game;
} TradeLink_t;

void TradeLink_Init(TradeLink_t *t, const TradeLinkHost_t *host);
void TradeLink_Start(TradeLink_t *t, uint32_t now_ms);
// The game took the byte on offer; game_byte is what it sent in exchange.
void TradeLink_OnTaken(TradeLink_t *t, uint8_t game_byte, uint32_t now_ms);
void TradeLink_OnWithdrawn(TradeLink_t *t, uint32_t now_ms);
// The game started a transfer itself and holds it until it is answered.
void TradeLink_OnMaster(TradeLink_t *t, uint8_t game_byte, uint32_t now_ms);
// Call every few milliseconds, after passing on all that the cable reported.
void TradeLink_Poll(TradeLink_t *t, uint32_t now_ms);
// The answer to an approve that returned kTradeAnswer_Later. Ignored otherwise.
void TradeLink_Approve(TradeLink_t *t, bool yes);
// Turns the partner off, at once or as soon as the game can be left without
// hanging. Finished when TradeLink_State is kTradeLink_Off.
void TradeLink_Stop(TradeLink_t *t, uint32_t now_ms);
// The game is not there any more: another one was loaded, or it was stopped.
// Whatever it still owed will not come.
void TradeLink_GameGone(TradeLink_t *t, uint32_t now_ms);
static inline TradeLinkState_t TradeLink_State(const TradeLink_t *t) { return t->state; }
static inline bool TradeLink_Stopping(const TradeLink_t *t) { return t->stopping; }

#ifdef __cplusplus
}
#endif
