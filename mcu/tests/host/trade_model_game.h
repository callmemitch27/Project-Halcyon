/* A model of what Pokemon Crystal does on the link cable, from the attendant to
 * the end of a trade, and of the FPGA bridge between it and the partner.
 *
 * Written for Project Halcyon from how the game behaves (pret/pokecrystal
 * cd787f9: home/serial.asm, engine/link/link.asm) and how the bridge behaves
 * (link.v, link_net_cdc.v). It is a model, not the game: passing here says
 * nothing about an emulator or a console.
 *
 * The game is ordinary blocking code. Whenever its time passes, Tick() moves
 * the bridge and the partner, so the two run side by side. */
#pragma once
#include "trade_link.h"
#include "trade_test_mon.h"

#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>

enum { kTicksPerMs = 20, kFrame = 335, kQueue = 64 };   /* a tick is 50 us */
enum { kStatus_None = 0xFF, kStatus_External = 1, kStatus_Internal = 2 };
enum { kStop_Reset = 1, kStop_Hung = 2 };

typedef struct { uint8_t type, byte; uint64_t due; } Msg_t;
typedef struct { Msg_t m[kQueue]; unsigned head, tail; uint64_t last; } Queue_t;
enum { kCmd_Reply = 1, kCmd_Offer = 2, kCmd_Withdraw = 6, kEv_Master = 3, kEv_Taken = 4, kEv_Withdrawn = 5 };

typedef struct {
    /* time */
    uint64_t now;
    unsigned lat_min, lat_max;          /* one way, in ticks */
    unsigned pause_every, pause_len;    /* the ESP32 busy with something else, in ticks */
    uint32_t rng;

    /* the bridge and the game's serial port */
    Queue_t cmds, events;
    bool running, internal;             /* SC: a transfer is wanted; whose clock */
    uint8_t sb;
    uint64_t held_since;
    bool offered; uint8_t offered_byte;
    bool irq;
    long drop_taken, drop_offer;        /* lose the nth message of that kind (0: never) */
    long taken, offers;
    unsigned loss_outside;              /* outside the blocks, lose one message in this many (0: none) */
    uint64_t freeze_from, freeze_to;    /* the ESP32 does nothing at all */
    bool standing;                      /* offered, and the partner has not heard back */

    /* the game's memory */
    uint8_t status, send, receive;
    bool new_data;
    bool serial_only;                   /* inside a block: the byte time limit is on */
    uint8_t my_action, other_action, other_mode;
    unsigned timeout;                   /* wLinkTimeoutFrames */
    TradeParty_t party, ot;
    uint8_t evolve_from, evolve_to;     /* a received Pokemon that evolves */
    unsigned deaf_ms;                   /* its port is off for this long during the animation */
    int saves, trades;
    bool in_block, committed;           /* what a cable pulled now would do */
    const char *step;

    /* stopping the game from outside */
    jmp_buf out;
    uint64_t reset_at;                  /* 0: never */
    uint64_t wait_since;                /* start of a wait only the partner can end */

    /* the partner */
    TradeLink_t link;
    void (*on_event)(void *ctx, uint8_t type, uint8_t byte);    /* instead of `link`, with poll */
    void (*poll)(void *ctx);
    void (*every_ms)(void *ctx);
    void *ctx;
} Game_t;

static unsigned Rand(Game_t *g, unsigned below)
{
    g->rng = g->rng * 1664525u + 1013904223u;
    return below ? (g->rng >> 8) % below : 0;
}
static uint32_t NowMs(const Game_t *g) { return (uint32_t)(g->now / kTicksPerMs); }

/* ------------------------------------------------------------ the bridge */

static void Push(Game_t *g, Queue_t *q, uint8_t type, uint8_t byte)
{
    if (g->loss_outside && !g->serial_only && Rand(g, g->loss_outside) == 0) return;
    if (q->tail - q->head >= kQueue) { printf("model queue full\n"); abort(); }
    uint64_t due = g->now + g->lat_min + Rand(g, g->lat_max - g->lat_min + 1);
    if (due < q->last) due = q->last;   /* one wire: nothing overtakes */
    q->last = due;
    q->m[q->tail++ % kQueue] = (Msg_t){type, byte, due};
}
static bool Pop(Game_t *g, Queue_t *q, Msg_t *m)
{
    if (q->head == q->tail || q->m[q->head % kQueue].due > g->now) return false;
    *m = q->m[q->head++ % kQueue];
    return true;
}

static void Exchange(Game_t *g)
{
    const uint8_t out = g->sb;
    g->sb = g->offered_byte;
    g->offered = g->running = false;
    g->irq = true;
    if (++g->taken != g->drop_taken) Push(g, &g->events, kEv_Taken, out);
}
static void StartExternal(Game_t *g)
{
    g->running = true; g->internal = false;
    if (g->offered) Exchange(g);
}
static void StartInternal(Game_t *g)
{
    if (g->running && g->internal) return;      /* a restart keeps the held transfer */
    g->running = g->internal = true;
    g->held_since = g->now;
    Push(g, &g->events, kEv_Master, g->sb);
}

static void Interrupt(Game_t *g)
{
    while (g->irq)
    {
        g->irq = false;
        if (g->status == kStatus_None)
        {
            if (g->sb == kStatus_External || g->sb == kStatus_Internal)
            {
                g->status = g->receive = g->sb;
                g->sb = 0;
                if (g->status == kStatus_External) StartExternal(g);
            }
        }
        else
        {
            g->receive = g->sb;
            g->sb = g->send;
            if (g->status == kStatus_External) StartExternal(g);
        }
        g->new_data = true;
        g->send = kTradeByte_NoData;
    }
}

static void Tick(Game_t *g)
{
    Msg_t m;
    g->now++;
    while (Pop(g, &g->cmds, &m))
    {
        if (m.type == kCmd_Offer)
        {
            if (++g->offers == g->drop_offer) continue;
            g->offered = true; g->offered_byte = m.byte;
            if (g->running && !g->internal) Exchange(g);
        }
        else if (m.type == kCmd_Withdraw && g->offered)
        {
            g->offered = false;
            Push(g, &g->events, kEv_Withdrawn, g->sb);
        }
        else if (m.type == kCmd_Reply && g->running && g->internal)
        {
            g->running = false; g->sb = m.byte; g->irq = true;
        }
    }
    if (g->running && g->internal && g->now - g->held_since > 2000 * kTicksPerMs)
    {
        g->running = false; g->sb = 0xFF; g->irq = true;
    }
    Interrupt(g);

    const bool busy = g->pause_every && g->now % g->pause_every < g->pause_len;
    const bool frozen = g->now >= g->freeze_from && g->now < g->freeze_to;
    if (!busy && !frozen)
    {
        while (Pop(g, &g->events, &m))
        {
            if (m.type != kEv_Master) g->standing = false;
            if (g->on_event) g->on_event(g->ctx, m.type, m.byte);
            else if (m.type == kEv_Taken) TradeLink_OnTaken(&g->link, m.byte, NowMs(g));
            else if (m.type == kEv_Withdrawn) TradeLink_OnWithdrawn(&g->link, NowMs(g));
            else TradeLink_OnMaster(&g->link, m.byte, NowMs(g));
        }
        if (g->now % kTicksPerMs == 0) { if (g->poll) g->poll(g->ctx); else TradeLink_Poll(&g->link, NowMs(g)); }
    }
    if (g->now % kTicksPerMs == 0 && g->every_ms) g->every_ms(g->ctx);
}

/* Time while the game is not running at all (switched off, or before a test). */
static void Idle(Game_t *g, unsigned ms) { for (unsigned i = 0; i < ms * kTicksPerMs; i++) Tick(g); }

static void Pass(Game_t *g, unsigned ticks)
{
    while (ticks--)
    {
        Tick(g);
        if (g->reset_at && g->now >= g->reset_at) longjmp(g->out, kStop_Reset);
    }
}
static void Frames(Game_t *g, unsigned n) { Pass(g, n * kFrame); }

/* A wait the game never gives up on by itself. */
static void WaitBegin(Game_t *g) { g->wait_since = g->now; }
static void WaitCheck(Game_t *g)
{
    if (g->now - g->wait_since > 60000ull * kTicksPerMs) longjmp(g->out, kStop_Hung);
}

/* ------------------------------------------------------------ the game: bytes */

static void PowerOn(Game_t *g)
{
    g->running = g->internal = g->irq = g->serial_only = false;
    g->status = kStatus_None;
    g->sb = 0; g->send = g->receive = 0; g->new_data = false; g->timeout = 0;
    g->in_block = g->committed = false;
    g->step = "off";
}

static uint8_t ExchangeByte(Game_t *g, uint8_t send)
{
    for (;;)
    {
        g->send = send;
        g->new_data = false;
        const uint64_t start = g->now;
        while (!g->new_data)
        {
            Pass(g, 1);
            if (g->serial_only) { if (g->now - start > 1000 * kTicksPerMs) break; }
            else WaitCheck(g);
        }
        g->new_data = false;
        if (g->receive != kTradeByte_NoData || g->serial_only) return g->receive;
        Frames(g, 1);
    }
}

/* first_only: the mail block drops one byte; the others wait for a preamble. */
static void ExchangeBlock(Game_t *g, const uint8_t *send, uint8_t *got, unsigned len, bool first_only)
{
    bool ignoring = true;
    WaitBegin(g);
    for (unsigned i = 0; i < len;)
    {
        const uint8_t c = ExchangeByte(g, send[i]);
        Pass(g, 4);
        WaitCheck(g);
        if (!ignoring) { got[i++] = c; g->in_block = true; }
        else if (first_only || c == kTradeByte_Preamble) ignoring = false;
    }
}

static void Receive(Game_t *g, uint8_t prefix)
{
    g->other_mode = g->receive;
    if ((g->receive & 0xF0) != prefix) return;
    g->receive = 0;
    g->other_action = g->other_mode & 0x0F;
}
static void LinkTransfer(Game_t *g, uint8_t prefix)
{
    Receive(g, prefix);
    g->send = (uint8_t)(prefix + g->my_action);
    Receive(g, prefix);
}
static bool Nibble(Game_t *g, uint8_t prefix, uint8_t action);
/* The steps the player sees: "Waiting...!" is on screen for 50 frames first. */
static void ShownNibble(Game_t *g, uint8_t action) { Frames(g, 50); Nibble(g, 0x70, action); }
/* False: the time limit ran out. */
static bool Nibble(Game_t *g, uint8_t prefix, uint8_t action)
{
    g->my_action = action;
    g->other_action = 0xFF;
    WaitBegin(g);
    do
    {
        LinkTransfer(g, prefix);
        Frames(g, 1);
        if (g->timeout) { if (--g->timeout == 0) return false; }
        else WaitCheck(g);
    } while (g->other_action == 0xFF);
    for (int i = 0; i < 10; i++) { Frames(g, 1); LinkTransfer(g, prefix); }
    for (int i = 0; i < 10; i++) { Frames(g, 1); g->send = 0; }
    g->other_mode = g->other_action;
    return true;
}
static bool TimedNibble(Game_t *g, uint8_t prefix, uint8_t action, unsigned frames, unsigned retry)
{
    for (int attempt = 0; attempt < 2; attempt++)
    {
        g->timeout = attempt ? retry : frames;
        if (Nibble(g, prefix, action)) { g->timeout = 0; return true; }
        for (int i = 0; i < 10; i++) { Frames(g, 1); g->send = 0; }
    }
    return false;
}

/* ------------------------------------------------------------ the game: its party on the cable
 * Kept apart from trade_wire.c on purpose, so that one mistake can't hide in both. */

static void PartyToWire(const TradeParty_t *p, uint8_t *party, uint8_t *patch, uint8_t *mail)
{
    memset(party, 0, 450); memset(patch, 0, 200); memset(mail, 0, 390);
    memset(party, 0xFD, 6); memset(patch, 0xFD, 3); memset(mail, 0x20, 5);
    memcpy(party + 6, p->name, 11);
    party[17] = p->count;
    for (int i = 0; i < p->count; i++)
    {
        party[18 + i] = p->mon[i].listed;
        memcpy(party + 27 + 48 * i, p->mon[i].data, 48);
        memcpy(party + 315 + 11 * i, p->mon[i].ot, 11);
        memcpy(party + 381 + 11 * i, p->mon[i].nick, 11);
        memcpy(mail + 5 + 33 * i, p->mon[i].mail, 33);
        memcpy(mail + 203 + 14 * i, p->mon[i].mail + 33, 14);
    }
    party[18 + p->count] = 0xFF;
    memcpy(party + 25, p->id, 2);
    int at = 10;
    for (int i = 0; i < 290; i++)
    {
        if (i == 252) patch[at++] = 0xFF;
        if (party[25 + i] == 0xFE) { party[25 + i] = 0xFF; patch[at++] = (uint8_t)(i % 252 + 1); }
    }
    patch[at] = 0xFF;
    for (int i = 5; i < 203; i++) if (mail[i] == 0xFE) mail[i] = 0x21;
    at = 287;
    for (int i = 0; i < 84; i++) if (mail[203 + i] == 0xFE) { mail[203 + i] = 0xFF; mail[at++] = (uint8_t)(i + 1); }
    mail[at] = 0xFF;
}

/* The game does not check what it is given; the model stops the test instead. */
static bool WireToParty(const uint8_t *party, const uint8_t *patch, const uint8_t *mail, TradeParty_t *p)
{
    uint8_t body[441], letters[385];
    int at = 0, n = 0;
    memset(p, 0, sizeof(*p));
    while (at < 450 && (party[at] == 0 || party[at] >= 0xFD) && party[at] != 0xFF) at++;
    while (at < 450 && n < 441) { if (party[at] != 0xFE) body[n++] = party[at]; at++; }
    if (n < 441) return false;
    int part = 0;
    for (at = 0; part < 2; at++)
    {
        if (at == 200) return false;
        if (patch[at] == 0xFF) part++;
        else if (patch[at] != 0 && patch[at] < 0xFD) body[19 + part * 252 + patch[at] - 1] = 0xFE;
    }
    at = 0;
    while (at < 390 && mail[at] != 0x20) at++;
    while (at < 390 && (mail[at] == 0x20 || mail[at] == 0xFE)) at++;
    if (at > 390 - 283) return false;
    memset(letters, 0xFF, sizeof(letters));
    memcpy(letters, mail + at, (size_t)(390 - at < 385 ? 390 - at : 385));
    for (int i = 0; i < 198; i++) if (letters[i] == 0x21) letters[i] = 0xFE;
    for (int i = 282; letters[i] != 0xFF; i++) letters[198 + letters[i] - 1] = 0xFE;

    memcpy(p->name, body, 11);
    p->count = body[11];
    if (p->count < 1 || p->count > 6 || body[12 + p->count] != 0xFF) return false;
    memcpy(p->id, body + 19, 2);
    for (int i = 0; i < p->count; i++)
    {
        p->mon[i].listed = body[12 + i];
        memcpy(p->mon[i].data, body + 21 + 48 * i, 48);
        memcpy(p->mon[i].ot, body + 309 + 11 * i, 11);
        memcpy(p->mon[i].nick, body + 375 + 11 * i, 11);
        memcpy(p->mon[i].mail, letters + 33 * i, 33);
        memcpy(p->mon[i].mail + 33, letters + 198 + 14 * i, 14);
    }
    return true;
}

/* ------------------------------------------------------------ the game: its steps */

typedef enum { kGame_Ok, kGame_NoFriend, kGame_LinkTimeout, kGame_Gen1, kGame_WrongRoom, kGame_Garbage } GameResult_t;

static void LeaveLink(Game_t *g)
{
    Frames(g, 3);
    g->status = kStatus_None;
    g->sb = 0; g->receive = 0;
    StartInternal(g);
    Frames(g, 3);
    g->sb = 0; g->receive = 0;
    StartExternal(g); Interrupt(g);
    Frames(g, 3);
    g->sb = 0; g->receive = 0; g->running = false;
    Frames(g, 3);
    g->status = kStatus_None;
    g->timeout = 0;
}

/* The attendant: find a friend, ask to save, check the link and the room. */
static GameResult_t Attendant(Game_t *g, uint8_t room, unsigned save_ms)
{
    g->step = "search";
    g->status = kStatus_None;           /* as the game's own reset leaves it */
    g->sb = 2; g->receive = 0;
    StartExternal(g); Interrupt(g);
    Frames(g, 3);
    for (int left = 511; g->status == kStatus_None; left--)
    {
        if (left == 0) { LeaveLink(g); return kGame_NoFriend; }
        g->sb = 2; g->receive = 0;
        StartExternal(g); Interrupt(g);
        g->sb = 1;
        StartInternal(g);
        Frames(g, 1);
    }
    if (g->status == kStatus_Internal)
    {
        /* The game took the clock itself. It asks in vain, then gives up. */
        Frames(g, 53);
        for (int i = 0; i < 768 + 128; i++) { g->sb = 0x61; StartInternal(g); Frames(g, 1); }
        LeaveLink(g);
        return kGame_LinkTimeout;
    }
    g->send = 0; Frames(g, 1); g->send = 0;
    Frames(g, 50);
    g->step = "save question";
    Pass(g, save_ms * kTicksPerMs);

    g->step = "attendant check";
    Frames(g, 2);
    if (!TimedNibble(g, 0x60, 1, 768, 128)) { LeaveLink(g); return kGame_LinkTimeout; }
    if (g->other_mode == 0) return kGame_Gen1;

    g->step = "room check";
    Frames(g, 2);
    const uint8_t mine = (uint8_t)(0xD0 + room);
    const uint8_t sync[3] = {mine, mine, 0};
    uint8_t got[2];
    WaitBegin(g);
    do
    {
        for (int i = 0; i < 3; i++)
        {
            Frames(g, 1);
            const uint8_t c = ExchangeByte(g, sync[i]);
            if (i) got[i - 1] = c;
        }
        WaitCheck(g);
    } while ((got[0] & 0xF0) != 0xD0 && (got[1] & 0xF0) != 0xD0);
    const uint8_t other = (got[0] & 0xF0) == 0xD0 ? got[0] : got[1];
    g->send = 0; Frames(g, 1); g->send = 0;
    if (other != mine)
    {
        Frames(g, 6);
        g->status = kStatus_None; g->sb = 2; g->receive = 0; g->running = false;
        return kGame_WrongRoom;
    }
    g->step = "in room";
    return kGame_Ok;
}

typedef struct {
    int slot;                           /* to trade, or -1: Cancel */
    bool yes;                           /* at the last question */
    bool game_refuses;                  /* the game finds the offer not acceptable */
} Pick_t;

static void Trade(Game_t *g, int mine, int theirs)
{
    const uint8_t gone = g->party.mon[mine].listed;
    TradeMon_t got = g->ot.mon[theirs];
    for (int i = mine; i + 1 < g->party.count; i++) g->party.mon[i] = g->party.mon[i + 1];
    g->committed = true;
    g->step = "animation";
    Frames(g, 100);
    if (g->deaf_ms)
    {
        g->running = false;
        Pass(g, g->deaf_ms * kTicksPerMs);
        StartExternal(g); Interrupt(g);
    }
    Pass(g, 8000 * kTicksPerMs);
    got.data[kTradeData_Happiness] = 70;
    if (g->evolve_from && got.listed == g->evolve_from) got.listed = got.data[0] = g->evolve_to;
    g->party.mon[g->party.count - 1] = got;
    g->step = "last check";
    uint8_t check = 0;
    if (gone == 151 || got.listed == 151) check = 1;
    else if (gone == 251 || got.listed == 251) check = 2;
    do ShownNibble(g, check); while (check && g->other_action != check);
    g->step = "saving";
    g->committed = false;
    g->trades++;
    Frames(g, 60);
    g->saves++;
    Frames(g, 90);
}

/* The console. `next` gives the player's picks, one for each time the menu shows. */
static GameResult_t Console(Game_t *g, Pick_t (*next)(void *ctx), void *ctx)
{
    uint8_t s_seed[17], s_party[450], s_patch[200], s_mail[390];
    uint8_t r_seed[17], r_party[450], r_patch[200], r_mail[390];
    for (;;)
    {
        g->step = "link check";
        PartyToWire(&g->party, s_party, s_patch, s_mail);
        memset(s_seed, 0xFD, 7);
        for (int i = 7; i < 17; i++) s_seed[i] = (uint8_t)Rand(g, 0xFD);
        Frames(g, 2);
        bool ok = TimedNibble(g, 0x70, 5, 768, 128);
        if (ok) { Pass(g, 437 * kTicksPerMs); ok = g->other_mode == 5; }
        if (ok) ok = TimedNibble(g, 0x70, 6, 50, 12) && g->other_mode == 6;
        if (!ok) { g->step = "in room"; return kGame_LinkTimeout; }

        g->step = "blocks";
        Frames(g, 3);
        g->serial_only = true;
        ExchangeBlock(g, s_seed, r_seed, 17, false);
        ExchangeBlock(g, s_party, r_party, 450, false);
        ExchangeBlock(g, s_patch, r_patch, 200, false);
        ExchangeBlock(g, s_mail, r_mail, 390, true);
        g->serial_only = g->in_block = false;
        if (!WireToParty(r_party, r_patch, r_mail, &g->ot)) return kGame_Garbage;
        Frames(g, 40);

        for (;;)
        {
            g->step = "menu";
            Pick_t pick = next(ctx);
            Pass(g, (50 + Rand(g, 900)) * kTicksPerMs);
            g->step = "choosing";
            ShownNibble(g, pick.slot < 0 ? 0x0F : (uint8_t)pick.slot);
            if (pick.slot < 0)
            {
                if (g->other_mode != 0x0F) continue;
                g->sb = 0; g->send = 0;
                StartInternal(g);
                g->step = "in room";
                Frames(g, 30);
                return kGame_Ok;
            }
            if (g->other_mode == 0x0F) continue;
            const int theirs = g->other_mode;
            Frames(g, 100);
            /* The slot just past the end holds the list's end mark, which the game
             * refuses itself. Further on it finds only zeros and accepts them. */
            if (theirs > g->ot.count) return kGame_Garbage;
            if (theirs == g->ot.count) pick.game_refuses = true;
            g->step = "last question";
            const unsigned think = (50 + Rand(g, 900)) * kTicksPerMs;
            if (pick.game_refuses || !pick.yes)
            {
                if (!pick.game_refuses) Pass(g, think);
                ShownNibble(g, 1);
                Frames(g, 100);
                continue;
            }
            Pass(g, think);
            ShownNibble(g, 2);
            if (g->other_mode == 1) { Frames(g, 100); continue; }
            Trade(g, pick.slot, theirs);
            break;                      /* the parties are exchanged again */
        }
    }
}
