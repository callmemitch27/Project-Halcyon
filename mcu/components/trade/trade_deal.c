// trade_deal.c: see trade_deal.h. Released under the GNU General Public License v3.0.
#include "trade_deal.h"

#include <stddef.h>
#include <string.h>

void TradeDeal_Init(TradeDeal_t *d, const TradeDealHost_t *host, const TradeTrainer_t *player)
{
    memset(d, 0, sizeof(*d));
    d->host = host;
    if (player) d->player = *player;
}

void TradeDeal_Forget(TradeDeal_t *d)
{
    d->copied = d->shown = false;
    d->same = 0;
    d->game = NULL;
    d->note = kTradeNote_None;
}

// Everything a player could miss: data, trainer, nickname and letter.
static bool Same(const TradeMon_t *a, const TradeMon_t *b)
{
    return a->listed == b->listed && memcmp(a->data, b->data, sizeof(a->data)) == 0 &&
           memcmp(a->ot, b->ot, sizeof(a->ot)) == 0 && memcmp(a->nick, b->nick, sizeof(a->nick)) == 0 &&
           (!TradeMon_HoldsMail(a) || memcmp(a->mail, b->mail, sizeof(a->mail)) == 0);
}

bool TradeDeal_NextParty(TradeDeal_t *d, TradeParty_t *out)
{
    d->game = NULL;
    d->same = 0;
    d->host->choice(d->host->ctx, &d->now);
    if (d->now.own)
    {
        d->shown = d->copied;
        if (d->shown) *out = d->copy;
        return d->shown;
    }
    d->shown = d->now.ready && !TradeMon_HoldsMail(&d->now.mon) && (!d->now.as_player || d->player.known);
    if (!d->shown) return false;
    TradeParty_Placeholder(out);
    out->mon[0] = d->now.mon;
    if (d->now.as_player)
    {
        memcpy(out->mon[0].ot, d->player.name, kTrade_NameLen);
        memcpy(&out->mon[0].data[kTradeData_Id], d->player.id, 2);
    }
    return true;
}

static bool SameTrainer(const TradeTrainer_t *t, const TradeParty_t *game)
{
    return t->known && memcmp(t->name, game->name, kTrade_NameLen) == 0 && memcmp(t->id, game->id, 2) == 0;
}

void TradeDeal_Received(TradeDeal_t *d, const TradeParty_t *game)
{
    d->game = game;
    d->note = kTradeNote_None;
    if (!game)
    {
        d->copied = d->shown = false;
        d->note = kTradeNote_CantCopy;
        return;
    }
    const bool trainer = SameTrainer(&d->player, game);
    if (!trainer)
    {
        memcpy(d->player.name, game->name, kTrade_NameLen);
        memcpy(d->player.id, game->id, 2);
        d->player.known = true;
        d->host->trainer(d->host->ctx, &d->player);
    }
    if (d->now.own)
    {
        if (d->shown)
            for (int i = 0; i < game->count && i < d->copy.count; i++)
                if (Same(&game->mon[i], &d->copy.mon[i])) d->same |= (uint8_t)(1u << i);
        d->copied = TradeParty_Check(game) == kTradeCheck_Ok;
        if (d->copied) d->copy = *game;
        if (!d->copied) d->note = kTradeNote_CantCopy;
        else if (!d->shown) d->note = kTradeNote_Copied;
    }
    else if (!d->now.ready) d->note = kTradeNote_Choose;
    else if (d->now.as_player && !trainer)
    {
        d->shown = false;
        d->note = kTradeNote_Trainer;
    }
}

uint8_t TradeDeal_Choose(TradeDeal_t *d, uint8_t game_slot)
{
    if (!d->shown || !d->game || game_slot >= d->game->count) return kTradeSlot_Refuse;
    d->note = kTradeNote_None;
    if (d->now.own)
    {
        if (d->same >> game_slot & 1) return game_slot;
        d->note = kTradeNote_Changed;
        return kTradeSlot_Refuse;
    }
    if (d->host->safety(d->host->ctx) && TradeMon_HoldsMail(&d->game->mon[game_slot]))
    {
        d->note = kTradeNote_Mail;
        return kTradeSlot_Refuse;
    }
    return 0;
}

TradeAnswer_t TradeDeal_Approve(TradeDeal_t *d, uint8_t game_slot, uint8_t my_slot)
{
    if (TradeDeal_Choose(d, game_slot) != my_slot) return kTradeAnswer_No;
    if (d->now.own || !d->host->safety(d->host->ctx)) return kTradeAnswer_Yes;
    if (d->host->save_copy(d->host->ctx, &d->game->mon[game_slot])) return kTradeAnswer_Yes;
    d->note = kTradeNote_NoCopy;
    return kTradeAnswer_No;
}

void TradeDeal_Traded(TradeDeal_t *d, uint8_t game_slot, uint8_t my_slot)
{
    d->trades++;
    if (!d->now.own) { d->host->given(d->host->ctx); return; }
    // The game closes the gap and puts the new one last, no friendlier than a
    // caught one. If it evolves, that slot will not be the same.
    if (game_slot >= d->copy.count || my_slot != game_slot) { d->copied = false; return; }
    TradeMon_t back = d->copy.mon[my_slot];
    if (back.listed != kTrade_Egg) back.data[kTradeData_Happiness] = 70;
    const int last = d->copy.count - 1;
    memmove(&d->copy.mon[game_slot], &d->copy.mon[game_slot + 1], (size_t)(last - game_slot) * sizeof(back));
    d->copy.mon[last] = back;
}
