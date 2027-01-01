// trade_session.c: see trade_session.h.
// Released under the GNU General Public License v3.0.
#include "trade_session.h"
#include "cwl_bridge.h"

#include <string.h>

// ---------------------------------------------------------------- what the link wants

static void Offer(void *ctx, uint8_t byte) { const TradeSession_t *s = ctx; s->send(s->ctx, kCwlFpgaCmd_SlaveXfer, byte); }
static void Withdraw(void *ctx) { const TradeSession_t *s = ctx; s->send(s->ctx, kCwlFpgaCmd_SlaveWithdraw, 0); }
static void Reply(void *ctx, uint8_t byte) { const TradeSession_t *s = ctx; s->send(s->ctx, kCwlFpgaCmd_MasterReply, byte); }

#define DEAL ((TradeSession_t *)ctx)->deal
static bool NextParty(void *ctx, TradeParty_t *out) { return TradeDeal_NextParty(DEAL, out); }
static void Received(void *ctx, const TradeParty_t *game) { TradeDeal_Received(DEAL, game); }
static uint8_t Choose(void *ctx, uint8_t game_slot) { return TradeDeal_Choose(DEAL, game_slot); }
static TradeAnswer_t Approve(void *ctx, uint8_t game_slot, uint8_t my_slot) { return TradeDeal_Approve(DEAL, game_slot, my_slot); }
static void Traded(void *ctx, uint8_t game_slot, uint8_t my_slot) { TradeDeal_Traded(DEAL, game_slot, my_slot); }

// ---------------------------------------------------------------- the bridge

static void Config(TradeSession_t *s, uint8_t value, uint32_t now_ms)
{
    s->config_ms = now_ms;
    s->send(s->ctx, kCwlFpgaCmd_Config, value);
}

static void Finish(TradeSession_t *s, uint32_t now_ms)
{
    s->done = true;
    Config(s, 0, now_ms);
}

void TradeSession_Start(TradeSession_t *s, TradeDeal_t *deal, void (*send)(void *ctx, uint8_t cmd, uint8_t byte), void *ctx, uint32_t now_ms)
{
    memset(s, 0, sizeof(*s));
    s->deal = deal;
    s->send = send;
    s->ctx = ctx;
    s->host = (TradeLinkHost_t){s, Offer, Withdraw, Reply, NextParty, Received, Choose, Approve, Traded};
    s->start_ms = now_ms;
    TradeLink_Init(&s->link, &s->host);
    Config(s, kCwlFpgaConfig_On, now_ms);
}

void TradeSession_OnFpgaEvent(TradeSession_t *s, uint8_t type, uint8_t byte, uint32_t now_ms)
{
    if (s->done) return;
    const TradeLinkState_t before = TradeSession_State(s);
    if (type == kCwlFpgaEv_Master || type == kCwlFpgaEv_SlaveDone) s->byte_ms = now_ms;
    switch (type)
    {
    case kCwlFpgaEv_ConfigEcho:
        if (byte != kCwlFpgaConfig_On || s->ready) break;
        s->ready = true;
        TradeLink_Start(&s->link, now_ms);
        break;
    case kCwlFpgaEv_Master: TradeLink_OnMaster(&s->link, byte, now_ms); break;
    case kCwlFpgaEv_SlaveDone: TradeLink_OnTaken(&s->link, byte, now_ms); break;
    case kCwlFpgaEv_SlaveNak: TradeLink_OnWithdrawn(&s->link, now_ms); break;
    // The game writes to its port while its own transfer is still held, and
    // stands still until that is answered. Its answer may have been lost.
    case kCwlFpgaEv_Abandon: Reply(s, 0); break;
    // Armed and Disarm are hints. After SlaveNakStalled the byte still stands.
    default: break;
    }
    const TradeLinkState_t state = TradeSession_State(s);
    if (state == before) return;
    if (state == kTradeLink_Exchanging) s->exchange_start_ms = now_ms;
    if (before == kTradeLink_Exchanging && state == kTradeLink_Choosing) s->exchange_ms = now_ms - s->exchange_start_ms;
}

void TradeSession_Poll(TradeSession_t *s, uint32_t now_ms)
{
    if (s->done) return;
    if (s->stopping && TradeSession_State(s) == kTradeLink_Finishing && now_ms - s->byte_ms >= kTradeSession_Silent_ms)
        TradeLink_GameGone(&s->link, now_ms);
    if (s->ready) TradeLink_Poll(&s->link, now_ms);
    else if (now_ms - s->start_ms >= kTradeSession_Echo_ms) s->no_bridge = s->stopping = true;
    if (s->stopping && TradeSession_State(s) == kTradeLink_Off) { Finish(s, now_ms); return; }
    // The bridge forgets that it is on when the core is loaded again.
    if (now_ms - s->config_ms >= kTradeSession_Config_ms) Config(s, kCwlFpgaConfig_On, now_ms);
}

void TradeSession_Stop(TradeSession_t *s, uint32_t now_ms)
{
    s->stopping = true;
    TradeLink_Stop(&s->link, now_ms);
}

void TradeSession_GameGone(TradeSession_t *s, uint32_t now_ms)
{
    TradeDeal_Forget(s->deal);
    TradeLink_GameGone(&s->link, now_ms);
}
