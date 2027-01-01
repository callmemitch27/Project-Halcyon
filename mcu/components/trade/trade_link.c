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
    kBlockWait = 1000,          // bytes taken before a block that never begins is given up
};

// What follows an answer, once the game has moved on.
enum { kAfter_Stay, kAfter_Blocks, kAfter_Confirm, kAfter_Choose, kAfter_Leave, kAfter_Traded };

enum { kBlock_Seed, kBlock_Party, kBlock_Patch, kBlock_Mail };

static void Enter(TradeLink_t *t, TradeLinkState_t state, uint32_t now_ms)
{
    t->state = state;
    t->answering = false;
    t->waiting_approval = false;
    t->room_hold = 0;
    t->searching = 0;
    if (state != kTradeLink_Choosing) t->doubt = false;
    t->since_ms = now_ms;
}

static void Answer(TradeLink_t *t, uint8_t byte, uint8_t after)
{
    t->answering = true;
    t->answer = byte;
    t->after = after;
    t->given = false;
    t->searching = 0;
}

// The game keeps the last byte it got until some step reads it. At its last
// question every byte 70 to 7F but "no" means yes, so a slot or a refusal must
// never be left there, not even when this side stops right after sending it.
// The game is waiting when it is given, and reads it once: so it is sent once.
static bool OnlyOnce(const TradeLink_t *t)
{
    return t->answering && (t->after == kAfter_Confirm || t->after == kAfter_Choose);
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

static void BlockTaken(TradeLink_t *t, uint8_t byte, uint32_t gap_ms, uint32_t now_ms)
{
    // After a long gap the game may have filled in bytes of its own, and would
    // show a party that is not the one sent. Only its wait for the first block is safe.
    if (gap_ms >= kTradeLink_BlockGap_ms && (t->synced || t->block != kBlock_Seed))
    {
        Enter(t, kTradeLink_Lost, now_ms);
        return;
    }
    if (!t->synced)
    {
        // The first byte of a block is repeated until the other side is there
        // too. The mail block has no such wait: both sides drop one byte.
        t->synced = t->block == kBlock_Mail || byte == kTradeByte_Preamble;
        // The game takes bytes but never begins: before the first block, its
        // link check failed and it is back in the room. Later there is no such
        // excuse. Counted, not timed: this side may have been stopped meanwhile.
        if (t->synced) t->pos = 0;
        else if (++t->pos >= kBlockWait)
            Enter(t, t->block == kBlock_Seed ? kTradeLink_InRoom : kTradeLink_Lost, now_ms);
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
    // After a lost message this may be the menu, or already the last question,
    // where every byte but "no" means yes. At the menu "no" is the partner's
    // second slot, and the question it leads to is refused in turn.
    if (t->doubt) { Answer(t, kNo, kAfter_Choose); return; }
    uint8_t mine = kTradeSlot_Refuse;
    if (!t->refuse_all && !t->stopping && slot < t->game.count) mine = t->host->choose(t->host->ctx, slot);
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
    if (t->stopping) { Answer(t, kNo, kAfter_Choose); return; }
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

// The game sends its own step until it has the answer, then 0. If a message was
// lost just then, the first sign may be a byte that belongs to the next step.
static bool AtNextStep(const TradeLink_t *t, uint8_t byte)
{
    switch (t->after)
    {
    case kAfter_Blocks: return byte == kTradeByte_Preamble;
    case kAfter_Leave:
    case kAfter_Traded: return byte == kLinkCheck1;
    case kAfter_Stay:
        if (t->answer == kAttendant) return (byte & 0xF0) == kRoom;
        return t->answer == kLinkCheck1 && byte == kLinkCheck2;
    default: return false;
    }
}

// It is not known whether the game got the last answer: refuse from here on.
static void StartDoubt(TradeLink_t *t, uint32_t now_ms)
{
    Enter(t, kTradeLink_Choosing, now_ms);
    t->doubt = true;
}

static void StepTaken(TradeLink_t *t, uint8_t byte, uint32_t now_ms)
{
    if (t->answering)
    {
        const bool next = AtNextStep(t, byte);
        if (OnlyOnce(t) && !t->given)
        {
            t->given = true;
            t->given_ms = now_ms;
            t->next_ms = now_ms + kTradeLink_Read_ms;
            return;
        }
        if (OnlyOnce(t) && byte != 0 && byte >= kSlot && byte <= kCancel && now_ms - t->given_ms >= kTradeLink_NoSign_ms)
        {
            StartDoubt(t, now_ms);      // still asking, or asking the next thing
            return;
        }
        if (byte != 0 && !next) return;
        Answered(t, now_ms);
        if (!next || t->state == kTradeLink_Exchanging) return;
    }
    switch (t->state)
    {
    case kTradeLink_Waiting:
        if (t->offered == kSearchExternal && byte == kSearchInternal) Enter(t, kTradeLink_Connected, now_ms);
        break;
    case kTradeLink_Connected:
        if (byte != kAttendant) break;
        Enter(t, kTradeLink_Attendant, now_ms);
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
        if (byte != kLinkCheck2) break;
        t->since_ms = now_ms;
        Answer(t, kLinkCheck2, kAfter_Blocks);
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
        else if (byte == kLinkCheck1)
        {
            // A lost message hid the check, but it was answered: the 2 of a
            // Celebi is the same byte as "yes".
            t->after = kAfter_Traded;
            Answered(t, now_ms);
        }
        break;
    default: break;
    }
}

static uint8_t NextByte(const TradeLink_t *t)
{
    if (t->state == kTradeLink_Waiting) return kSearchExternal;
    if (t->state == kTradeLink_Exchanging) return BlockByte(t);
    if (t->answering) return t->given ? kNeutral : t->answer;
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

// ---------------------------------------------------------------- when it does not go to plan

// Where the game can be left alone: it is not waiting for the partner, or its
// own time limit ends the wait. Elsewhere it would hang.
static bool CanLeave(const TradeLink_t *t)
{
    switch (t->state)
    {
    case kTradeLink_Waiting:
    case kTradeLink_InRoom:
    case kTradeLink_Lost: return true;
    case kTradeLink_Connected: return !t->answering;
    case kTradeLink_LinkCheck: return !(t->answering && t->answer == kLinkCheck2);
    default: return false;
    }
}

static void TakeBack(TradeLink_t *t, uint32_t now_ms)
{
    if (!t->offering || t->withdrawing) return;
    t->withdrawing = true;
    t->withdraw_ms = now_ms;
    t->host->withdraw(t->host->ctx);
}

static void LeaveIfPossible(TradeLink_t *t, uint32_t now_ms)
{
    if (t->state == kTradeLink_Off || !t->stopping) return;
    if (!t->leaving && !CanLeave(t)) return;
    t->leaving = true;
    TakeBack(t, now_ms);
    if (t->offering) return;
    t->stopping = t->leaving = false;
    Enter(t, kTradeLink_Off, now_ms);
}

// Nothing was standing any more: the game took the byte and the message was
// lost, or the byte never got there. The partner can't know which.
static void MessageLost(TradeLink_t *t, uint32_t now_ms)
{
    t->offering = t->withdrawing = false;
    t->next_ms = now_ms;
    // Most answers mean nothing at a later step and can be repeated. A slot or
    // a refusal could be read as "yes" at the last question, so they are not.
    if (OnlyOnce(t) && !t->given) StartDoubt(t, now_ms);
}

static void CheckTimes(TradeLink_t *t, uint32_t now_ms)
{
    if (t->offering && !t->withdrawing)
    {
        const uint32_t waited = now_ms - t->offer_ms;
        // Inside a block nothing is taken back: that can cross with the game
        // taking the byte, and then nobody knows which one is next.
        if (t->state == kTradeLink_Exchanging)
        {
            if (waited >= kTradeLink_Gone_ms) Enter(t, kTradeLink_Lost, now_ms);
        }
        // Lost: a game that is restarted must not find an old byte.
        else if (waited >= kTradeLink_Retry_ms) TakeBack(t, now_ms);
    }
    if (t->withdrawing && now_ms - t->withdraw_ms >= kTradeLink_Withdraw_ms) MessageLost(t, now_ms);
    if (t->state == kTradeLink_LinkCheck && CanLeave(t) && now_ms - t->since_ms >= kTradeLink_NextStep_ms)
        Enter(t, kTradeLink_InRoom, now_ms);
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
    t->offering = t->withdrawing = false;
    const uint32_t gap_ms = now_ms - t->taken_ms;
    t->taken_ms = now_ms;
    t->next_ms = now_ms + kTradeLink_Gap_ms;
    if (t->leaving) { LeaveIfPossible(t, now_ms); return; }
    if (t->state == kTradeLink_Exchanging) BlockTaken(t, game_byte, gap_ms, now_ms);
    else StepTaken(t, game_byte, now_ms);
    if (t->state == kTradeLink_Exchanging) Offer(t, now_ms);
    else LeaveIfPossible(t, now_ms);
}

void TradeLink_OnWithdrawn(TradeLink_t *t, uint32_t now_ms)
{
    if (!t->offering || !t->withdrawing) return;
    t->offering = t->withdrawing = false;
    t->next_ms = now_ms;
    // The byte had been standing all along: the game is busy or gone. After
    // "yes" the partner stays however long it takes.
    if (!t->leaving && t->state != kTradeLink_Waiting && t->state != kTradeLink_Finishing &&
        t->state != kTradeLink_Lost &&
        now_ms - t->taken_ms >= kTradeLink_Gone_ms)
        Enter(t, kTradeLink_Waiting, now_ms);
    LeaveIfPossible(t, now_ms);
}

void TradeLink_OnMaster(TradeLink_t *t, uint8_t game_byte, uint32_t now_ms)
{
    if (t->state == kTradeLink_Off) return;
    t->host->master_reply(t->host->ctx, kNeutral);
    if (t->state == kTradeLink_Waiting || game_byte != kSearchExternal) return;
    // Once is normal: the search overlaps the moment it succeeds. More means
    // the game was restarted and looks for a friend again.
    if (++t->searching < kSearchingCount) return;
    TradeLink_GameGone(t, now_ms);
}

void TradeLink_GameGone(TradeLink_t *t, uint32_t now_ms)
{
    if (t->state == kTradeLink_Off) return;
    Enter(t, kTradeLink_Waiting, now_ms);
    LeaveIfPossible(t, now_ms);
}

void TradeLink_Poll(TradeLink_t *t, uint32_t now_ms)
{
    if (t->state == kTradeLink_Off) return;
    CheckTimes(t, now_ms);
    LeaveIfPossible(t, now_ms);
    if (t->state == kTradeLink_Off || t->state == kTradeLink_Lost || t->offering) return;
    if ((int32_t)(now_ms - t->next_ms) >= 0) Offer(t, now_ms);
}

void TradeLink_Approve(TradeLink_t *t, bool yes)
{
    if (!t->waiting_approval) return;
    t->waiting_approval = false;
    if (yes && !t->stopping) SayYes(t);
    else Answer(t, kNo, kAfter_Choose);
}

void TradeLink_Stop(TradeLink_t *t, uint32_t now_ms)
{
    if (t->state == kTradeLink_Off) return;
    t->stopping = true;
    TradeLink_Approve(t, false);
    LeaveIfPossible(t, now_ms);
}
