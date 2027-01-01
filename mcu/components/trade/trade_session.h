// trade_session.h: the trade partner on the FPGA's link-port bridge. Turns the
// bridge's events into what trade_link.c wants to know, and its wishes into
// commands. What is given is decided by trade_deal.c.
// Portable C, host-tested (tests/host/trade_session_test.c).
// See docs/trade-partner.md. Released under the GNU General Public License v3.0.
#pragma once

#include "trade_deal.h"

#ifdef __cplusplus
extern "C" {
#endif

enum {
    kTradeSession_Config_ms = 1000,     // the bridge is told again that it is on
    kTradeSession_Echo_ms = 3000,       // no answer for this long: the core has no bridge
    kTradeSession_Silent_ms = 600000,   // turned off while finishing, and no byte for this long: the game was reset
};

typedef struct {
    TradeLink_t link;
    TradeLinkHost_t host;
    TradeDeal_t *deal;
    void (*send)(void *ctx, uint8_t cmd, uint8_t byte);     // to the FPGA (cwl_bridge.h)
    void *ctx;
    uint32_t start_ms, config_ms, exchange_start_ms, byte_ms;
    bool ready, stopping, no_bridge, done;
    uint32_t exchange_ms;               // how long the last exchange of both parties took
} TradeSession_t;

void TradeSession_Start(TradeSession_t *s, TradeDeal_t *deal, void (*send)(void *ctx, uint8_t cmd, uint8_t byte), void *ctx, uint32_t now_ms);
// One [event, byte] from the FPGA. Pass on all that have arrived before each Poll.
void TradeSession_OnFpgaEvent(TradeSession_t *s, uint8_t type, uint8_t byte, uint32_t now_ms);
// Call every few milliseconds until TradeSession_Done.
void TradeSession_Poll(TradeSession_t *s, uint32_t now_ms);
// Turns the partner off, as soon as the game can be left without hanging.
void TradeSession_Stop(TradeSession_t *s, uint32_t now_ms);
// The game that was running is not there any more.
void TradeSession_GameGone(TradeSession_t *s, uint32_t now_ms);

static inline TradeLinkState_t TradeSession_State(const TradeSession_t *s) { return TradeLink_State(&s->link); }
// The bridge has answered.
static inline bool TradeSession_Ready(const TradeSession_t *s) { return s->ready; }
// Off, and the port is the physical one again. Nothing more is sent.
static inline bool TradeSession_Done(const TradeSession_t *s) { return s->done; }
static inline bool TradeSession_NoBridge(const TradeSession_t *s) { return s->no_bridge; }

#ifdef __cplusplus
}
#endif
