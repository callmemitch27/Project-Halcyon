// trade_link.c: see trade_link.h. Released under the GNU General Public License v3.0.
#include "trade_link.h"

#include <stddef.h>
#include <string.h>

// Bytes of the steps outside the blocks.
enum {
    kNeutral = 0x00,            // means nothing at any step
    kSearchExternal = 0x01,     // makes a searching game the clocked side
    kSearchInternal = 0x02,     // what a searching game has ready to send
    kAttendant = 0x61,
    kRoom = 0xD0,
    kTradeCenter = 0xD1,
    kLinkCheck1 = 0x75,
    kLinkCheck2 = 0x76,
    kSlot = 0x70,
    kCancel = 0x7F,
    kNo = 0x71,
    kYes = 0x72,

    kRoomHold = 10,             // room bytes still sent after the game's last one
    kSearchingCount = 3,
};

// What follows an answer, once the game has moved on.
enum { kAfter_Stay, kAfter_Blocks, kAfter_Confirm, kAfter_Choose, kAfter_Leave, kAfter_Traded };

enum { kBlock_Seed, kBlock_Party, kBlock_Patch, kBlock_Mail };

static void Enter(TradeLink_t *t, TradeLinkState_t state, uint32_t now_ms)
{
    t->state = state;
    t->answering = false;
    t->since_ms = now_ms;
}

static void Answer(TradeLink_t *t, uint8_t byte, uint8_t after)
{
    t->answering = true;
    t->answer = byte;
    t->after = after;
}

// ---------------------------------------------------------------- the blocks

// Only its frame matters: a trade uses none of these numbers.
static uint8_t SeedByte(unsigned i) { return i < kTradeWire_SeedPreamble ? kTradeByte_Preamble : (uint8_t)(i * 13u); }

static unsigned BlockLen(uint8_t block)
{
    static const uint16_t len[] = {kTradeWire_SeedLen, kTradeWire_PartyLen, kTradeWire_PatchLen, kTradeWire_MailLen};
    return len[block];
}

static uint8_t BlockByte(const TradeLink_t *t)
{
    const unsigned i = t->synced ? t->pos : 0;
    switch (t->block)
    {
    case kBlock_Seed: return SeedByte(i);
    case kBlock_Party: return t->out.party[i];
    case kBlock_Patch: return t->out.patch[i];
    default: return t->out.mail[i];
    }
}

static void StartBlock(TradeLink_t *t, uint8_t block, uint32_t now_ms)
{
    t->block = block;
    t->synced = false;
    t->pos = 0;
    t->since_ms = now_ms;
}

static void PartiesExchanged(TradeLink_t *t, uint32_t now_ms)
{
    const bool ok = TradeWire_Decode(&t->in, &t->game);
    if (!ok) t->refuse_all = true;
    Enter(t, kTradeLink_Choosing, now_ms);
    t->host->received(t->host->ctx, ok ? &t->game : NULL);
}

static void BlockTaken(TradeLink_t *t, uint8_t byte, uint32_t now_ms)
{
    if (!t->synced)
    {
        // The first byte of a block is repeated until the other side is there
        // too. The mail block has no such wait: both sides drop one byte.
        t->synced = t->block == kBlock_Mail || byte == kTradeByte_Preamble;
        return;
    }
    switch (t->block)
    {
    case kBlock_Party: t->in.party[t->pos] = byte; break;
    case kBlock_Patch: t->in.patch[t->pos] = byte; break;
    case kBlock_Mail: t->in.mail[t->pos] = byte; break;
    default: break;
    }
    if (++t->pos < BlockLen(t->block)) return;
    if (t->block == kBlock_Mail) PartiesExchanged(t, now_ms);
    else StartBlock(t, (uint8_t)(t->block + 1), now_ms);
}

// ---------------------------------------------------------------- the steps

static void PrepareParty(TradeLink_t *t)
{
    // t->game is free until the parties have been exchanged.
    t->refuse_all = !t->host->next_party(t->host->ctx, &t->game) || !TradeWire_Encode(&t->game, &t->out);
    if (t->refuse_all)
    {
        TradeParty_Placeholder(&t->game);
        TradeWire_Encode(&t->game, &t->out);
    }
    t->count = t->game.count;
}

static void Picked(TradeLink_t *t, uint8_t slot)
{
    uint8_t mine = kTradeSlot_Refuse;
    if (!t->refuse_all && slot < t->game.count) mine = t->host->choose(t->host->ctx, slot);
    if (mine >= t->count) { Answer(t, kCancel, kAfter_Choose); return; }
    t->game_slot = slot;
    t->my_slot = mine;
    Answer(t, (uint8_t)(kSlot + mine), kAfter_Confirm);
}

static void SayYes(TradeLink_t *t)
{
    // From here to the game's last check there is no way back.
    t->state = kTradeLink_Finishing;
    Answer(t, kYes, kAfter_Stay);
}

static void PlayerSaidYes(TradeLink_t *t)
{
    switch (t->host->approve(t->host->ctx, t->game_slot, t->my_slot))
    {
    case kTradeAnswer_Yes: SayYes(t); break;
    case kTradeAnswer_Later: t->waiting_approval = true; break;
    default: Answer(t, kNo, kAfter_Choose); break;
    }
}

static void Answered(TradeLink_t *t, uint32_t now_ms)
{
    t->answering = false;
    switch (t->after)
    {
    case kAfter_Blocks:
        Enter(t, kTradeLink_Exchanging, now_ms);
        StartBlock(t, kBlock_Seed, now_ms);
        break;
    case kAfter_Confirm: Enter(t, kTradeLink_Confirming, now_ms); break;
    case kAfter_Choose: Enter(t, kTradeLink_Choosing, now_ms); break;
    case kAfter_Leave: Enter(t, kTradeLink_InRoom, now_ms); break;
    case kAfter_Traded:
        Enter(t, kTradeLink_InRoom, now_ms);
        t->host->traded(t->host->ctx, t->game_slot, t->my_slot);
        break;
    default: break;
    }
}

static void RoomByte(TradeLink_t *t, uint8_t byte, uint32_t now_ms)
{
    if ((byte & 0xF0) == kRoom)
    {
        t->room = byte;
        t->room_hold = kRoomHold;
    }
    else if (t->room_hold > 0 && --t->room_hold == 0)
        Enter(t, t->room == kTradeCenter ? kTradeLink_InRoom : kTradeLink_Connected, now_ms);
}

static void StepTaken(TradeLink_t *t, uint8_t byte, uint32_t now_ms)
{
    if (t->answering)
    {
        // The game sends its own step until it has the answer, then 0.
        if (byte == 0) Answered(t, now_ms);
        return;
    }
    switch (t->state)
    {
    case kTradeLink_Waiting:
        if (t->offered == kSearchExternal && byte == kSearchInternal) Enter(t, kTradeLink_Connected, now_ms);
        break;
    case kTradeLink_Connected:
        if (byte != kAttendant) break;
        Enter(t, kTradeLink_Attendant, now_ms);
        t->room_hold = 0;
        Answer(t, kAttendant, kAfter_Stay);
        break;
    case kTradeLink_Attendant:
        RoomByte(t, byte, now_ms);
        break;
    case kTradeLink_InRoom:
        if (byte != kLinkCheck1) break;
        PrepareParty(t);
        Enter(t, kTradeLink_LinkCheck, now_ms);
        Answer(t, kLinkCheck1, kAfter_Stay);
        break;
    case kTradeLink_LinkCheck:
        if (byte == kLinkCheck2) Answer(t, kLinkCheck2, kAfter_Blocks);
        break;
    case kTradeLink_Choosing:
        if (byte == kCancel) Answer(t, kCancel, kAfter_Leave);
        else if (byte >= kSlot && byte < kSlot + kTrade_PartyMax) Picked(t, (uint8_t)(byte - kSlot));
        break;
    case kTradeLink_Confirming:
        if (t->waiting_approval) break;
        if (byte == kNo) Answer(t, kNo, kAfter_Choose);
        else if (byte == kYes) PlayerSaidYes(t);
        break;
    case kTradeLink_Finishing:
        // 0, or 1 or 2 with a Mew or Celebi in the trade, repeated by the game
        // until both sides sent the same. So it gets its own value back.
        if (byte >= kSlot && byte <= kSlot + 2) Answer(t, byte, kAfter_Traded);
        break;
    default: break;
    }
}

static uint8_t NextByte(const TradeLink_t *t)
{
    if (t->state == kTradeLink_Waiting) return kSearchExternal;
    if (t->state == kTradeLink_Exchanging) return BlockByte(t);
    if (t->answering) return t->answer;
    if (t->state == kTradeLink_Attendant && t->room_hold > 0) return kTradeCenter;
    return kNeutral;
}

static void Offer(TradeLink_t *t, uint32_t now_ms)
{
    t->offered = NextByte(t);
    t->offering = true;
    t->offer_ms = now_ms;
    t->host->offer(t->host->ctx, t->offered);
}

// ---------------------------------------------------------------- interface

void TradeLink_Init(TradeLink_t *t, const TradeLinkHost_t *host)
{
    memset(t, 0, sizeof(*t));
    t->host = host;
}

void TradeLink_Start(TradeLink_t *t, uint32_t now_ms)
{
    if (t->state != kTradeLink_Off) return;
    Enter(t, kTradeLink_Waiting, now_ms);
    t->next_ms = now_ms;
}

void TradeLink_OnTaken(TradeLink_t *t, uint8_t game_byte, uint32_t now_ms)
{
    if (!t->offering) return;
    t->offering = false;
    t->next_ms = now_ms + kTradeLink_Gap_ms;
    if (t->state == kTradeLink_Exchanging) BlockTaken(t, game_byte, now_ms);
    else StepTaken(t, game_byte, now_ms);
    if (t->state == kTradeLink_Exchanging) Offer(t, now_ms);
}

void TradeLink_OnWithdrawn(TradeLink_t *t, uint32_t now_ms) { (void)t; (void)now_ms; }

void TradeLink_OnMaster(TradeLink_t *t, uint8_t game_byte, uint32_t now_ms)
{
    (void)game_byte; (void)now_ms;
    t->host->master_reply(t->host->ctx, kNeutral);
}

void TradeLink_Poll(TradeLink_t *t, uint32_t now_ms)
{
    if (t->state == kTradeLink_Off || t->offering) return;
    if ((int32_t)(now_ms - t->next_ms) >= 0) Offer(t, now_ms);
}

void TradeLink_Approve(TradeLink_t *t, bool yes)
{
    if (!t->waiting_approval) return;
    t->waiting_approval = false;
    if (yes) SayYes(t);
    else Answer(t, kNo, kAfter_Choose);
}

void TradeLink_Stop(TradeLink_t *t, uint32_t now_ms) { (void)t; (void)now_ms; }
