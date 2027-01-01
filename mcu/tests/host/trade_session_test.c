/* The trade partner over the bridge's own commands and events
 * (components/trade/trade_session.c), against the model game. Build alone with:
 * gcc -std=c99 -Wall -Wextra -I../../components/trade -I../../components/cwl trade_session_test.c \
 *     ../../components/trade/trade_*.c */
#include "trade_model_game.h"
#include "trade_session.h"
#include "cwl_bridge.h"

static int Failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); Failures++; } } while (0)

typedef struct {
    Game_t g;
    TradeSession_t s;
    bool no_bridge;                     /* a core without one: silence */
    bool on;                            /* the bridge, as CONFIG left it */
    bool echo; uint8_t echo_byte;
    int configs, offs, commands_while_off, replies;
    uint8_t last_cmd, last_byte;
    uint32_t stop_at, now;
    Pick_t picks[16];
    int n_picks, next_pick;
    TradeDeal_t deal;
    TradeChoice_t want;                 /* what the menu says now */
    bool safety;
    TradeTrainer_t met; int meetings;
    bool cant_save; int copies; TradeMon_t last_copy;
    TradeNote_t note_at_trade;
    TradeNote_t notes[16]; int n_notes;  /* as the player sees them when the menu shows */
} Test_t;
static Test_t T;

static void Send(void *ctx, uint8_t cmd, uint8_t byte)
{
    Test_t *t = ctx;
    t->last_cmd = cmd; t->last_byte = byte;
    if (t->no_bridge) return;
    if (cmd == kCwlFpgaCmd_Config)
    {
        t->on = byte == kCwlFpgaConfig_On;
        CHECK(t->on || byte == 0);
        t->configs++;
        t->offs += !t->on;
        t->echo = true; t->echo_byte = byte;
        if (!t->on) t->g.offered = false;
        return;
    }
    if (!t->on) t->commands_while_off++;
    if (cmd == kCwlFpgaCmd_MasterReply) t->replies++;
    Push(&t->g, &t->g.cmds, cmd, byte);
}
static void WantNow(void *ctx, TradeChoice_t *out) { *out = ((Test_t *)ctx)->want; }
static bool Safety(void *ctx) { return ((Test_t *)ctx)->safety; }
static bool SaveCopy(void *ctx, const TradeMon_t *m) { Test_t *t = ctx; t->copies++; t->last_copy = *m; return !t->cant_save; }
static void Given(void *ctx) { Test_t *t = ctx; t->want.ready = false; t->note_at_trade = t->deal.note; }
static void Met(void *ctx, const TradeTrainer_t *who) { Test_t *t = ctx; t->met = *who; t->meetings++; }
static void OnEvent(void *ctx, uint8_t type, uint8_t byte)
{
    Test_t *t = ctx;
    TradeSession_OnFpgaEvent(&t->s, type, byte, NowMs(&t->g));
}
static void Poll(void *ctx)
{
    Test_t *t = ctx;
    if (t->echo) { t->echo = false; TradeSession_OnFpgaEvent(&t->s, kCwlFpgaEv_ConfigEcho, t->echo_byte, NowMs(&t->g)); }
    TradeSession_Poll(&t->s, NowMs(&t->g));
}
static void EveryMs(void *ctx)
{
    Test_t *t = ctx;
    if (t->stop_at && NowMs(&t->g) >= t->stop_at) { t->stop_at = 0; TradeSession_Stop(&t->s, NowMs(&t->g)); }
}
static Pick_t NextPick(void *ctx)
{
    Test_t *t = ctx;
    if (t->n_notes < 16) t->notes[t->n_notes++] = t->deal.note;
    return t->next_pick < t->n_picks ? t->picks[t->next_pick++] : (Pick_t){-1, false, false};
}
static Test_t *Setup(void)
{
    Test_t *t = &T;
    memset(t, 0, sizeof(*t));
    t->g.rng = 7;
    t->g.lat_min = 10; t->g.lat_max = 40;
    t->g.party = TestParty("GOLD", 10, 6);
    t->g.on_event = OnEvent; t->g.poll = Poll; t->g.every_ms = EveryMs; t->g.ctx = t;
    PowerOn(&t->g);
    static TradeDealHost_t host;
    host = (TradeDealHost_t){t, WantNow, Safety, SaveCopy, Given, Met};
    TradeDeal_Init(&t->deal, &host, NULL);
    TradeParty_t ditto;
    TradeParty_Placeholder(&ditto);
    t->want = (TradeChoice_t){.ready = true, .mon = ditto.mon[0]};
    t->safety = true;
    TradeSession_Start(&t->s, &t->deal, Send, t, 0);
    return t;
}
static int Visit(Test_t *t)
{
    const int stop = setjmp(t->g.out);
    if (stop) return -stop;
    const GameResult_t r = Attendant(&t->g, 1, 1500);
    if (r != kGame_Ok) return (int)r;
    Pass(&t->g, 1500 * kTicksPerMs);
    return (int)Console(&t->g, NextPick, t);
}

static void TestTradesForDitto(void)
{
    Test_t *t = Setup();
    Idle(&t->g, 50);
    CHECK(TradeSession_Ready(&t->s) && TradeSession_State(&t->s) == kTradeLink_Waiting);
    const TradeParty_t before = t->g.party;
    t->picks[t->n_picks++] = (Pick_t){2, true, false};
    t->picks[t->n_picks++] = (Pick_t){0, true, false};
    CHECK(Visit(t) == kGame_Ok);
    CHECK(t->g.trades == 1 && t->g.saves == 1 && t->deal.trades == 1);
    CHECK(t->g.party.count == 6 && t->g.party.mon[4].listed != 132 && t->g.party.mon[5].listed == 132);
    /* Given once. The copy of what went away was written before the yes. */
    CHECK(t->copies == 1 && !memcmp(&t->last_copy, &before.mon[2], sizeof(before.mon[0])));
    CHECK(t->n_notes == 3 && t->notes[0] == kTradeNote_None && t->notes[1] == kTradeNote_Choose);
    CHECK(TradeSession_State(&t->s) == kTradeLink_InRoom && !TradeSession_Done(&t->s));
    CHECK(t->s.exchange_ms > 1000 && t->s.exchange_ms < 10000);
    /* Said again every second, in case the core was loaded again. */
    const int secs = (int)(NowMs(&t->g) / 1000);
    CHECK(t->configs >= secs && t->configs <= secs + 2 && t->offs == 0);
}
/* ---- the player's own party */
static Pick_t Yes(int slot) { return (Pick_t){slot, true, false}; }
static const Pick_t Cancel = {-1, false, false};
static void Picks(Test_t *t, const Pick_t *p, int n) { for (int i = 0; i < n; i++) t->picks[t->n_picks++] = p[i]; }
#define PICKS(...) Picks(t, (const Pick_t[]){__VA_ARGS__}, (int)(sizeof((const Pick_t[]){__VA_ARGS__}) / sizeof(Pick_t)))

static Test_t *SetupOwn(void)
{
    Test_t *t = Setup();
    t->want = (TradeChoice_t){.own = true};
    return t;
}
static int Again(Test_t *t)
{
    Pass(&t->g, 2000 * kTicksPerMs);
    return (int)Console(&t->g, NextPick, t);
}
static void TestOwn(void)
{
    Test_t *t = SetupOwn();
    TestGiveMail(&t->g.party.mon[3]);
    t->g.party.mon[1].listed = kTrade_Egg;
    t->g.party.mon[2].data[kTradeData_Happiness] = 200;
    const TradeParty_t before = t->g.party;
    /* The first time it only looks, whatever is picked. */
    PICKS(Yes(2), Cancel, Yes(2), Yes(5), Yes(2), Yes(1), Cancel);
    CHECK(Visit(t) == kGame_Ok);
    CHECK(t->g.trades == 0 && t->notes[0] == kTradeNote_Copied && !memcmp(&t->g.party, &before, sizeof(before)));
    const int stop = setjmp(t->g.out);
    CHECK(!stop);
    if (stop) return;
    CHECK(Again(t) == kGame_Ok);
    CHECK(t->g.trades == 4 && t->deal.trades == 4 && t->copies == 0);
    /* All of them are still there, each once. What came back is as friendly as a new one. */
    CHECK(t->g.party.count == before.count);
    for (int i = 0; i < before.count; i++)
    {
        int found = 0;
        for (int j = 0; j < before.count; j++)
        {
            TradeMon_t a = before.mon[i], b = t->g.party.mon[j];
            a.data[kTradeData_Happiness] = b.data[kTradeData_Happiness] = 0;
            found += !memcmp(&a, &b, sizeof(a));
        }
        CHECK(found == 1);
    }
}
/* One that evolves comes back changed: it is recognised again the round after. */
static void TestOwnEvolves(void)
{
    Test_t *t = SetupOwn();
    t->g.party.mon[2].listed = t->g.party.mon[2].data[0] = 64;
    t->g.evolve_from = 64; t->g.evolve_to = 65;
    PICKS(Cancel, Yes(2), Yes(5), Yes(0), Yes(4), Cancel);
    CHECK(Visit(t) == kGame_Ok);
    const int stop = setjmp(t->g.out);
    CHECK(!stop);
    if (stop) return;
    CHECK(Again(t) == kGame_Ok);
    CHECK(t->g.trades == 3 && t->deal.trades == 3);
    CHECK(t->deal.copy.count == 6);
    bool found = false;
    for (int i = 0; i < 6; i++) found |= t->g.party.mon[i].listed == 65;
    CHECK(found);
}
/* Changed between the two visits: only what is the same can go. */
static void TestOwnChanged(void)
{
    for (int what = 0; what < 6; what++)
    {
        Test_t *t = SetupOwn();
        TestGiveMail(&t->g.party.mon[2]);
        PICKS(Cancel, Yes(2), Yes(1), Yes(1), Cancel);
        CHECK(Visit(t) == kGame_Ok);
        TradeMon_t *m = &t->g.party.mon[2];
        switch (what)
        {
        case 0: m->data[kTradeData_Exp + 2] ^= 1; break;
        case 1: m->nick[0] ^= 1; break;
        case 2: m->ot[0] ^= 1; break;
        case 3: m->mail[0] = 0x84; break;
        case 4: { const TradeMon_t x = t->g.party.mon[1]; t->g.party.mon[1] = *m; *m = x; break; }
        default: t->g.party.count = 2; break;
        }
        const int stop = setjmp(t->g.out);
        CHECK(!stop);
        if (stop) continue;
        if (what == 5) { t->picks[1].slot = 1; t->g.party.mon[1].data[kTradeData_Hp + 1] ^= 1; }
        CHECK(Again(t) == kGame_Ok);
        CHECK(t->g.trades == (what >= 4 ? 0 : 2));
        CHECK(t->notes[2] == kTradeNote_Changed);
    }
}
static void TestOwnForgetsWithTheGame(void)
{
    Test_t *t = SetupOwn();
    PICKS(Cancel, Yes(2), Cancel);
    CHECK(Visit(t) == kGame_Ok);
    TradeSession_GameGone(&t->s, NowMs(&t->g));
    CHECK(Visit(t) == kGame_Ok && t->g.trades == 0 && t->notes[1] == kTradeNote_Copied);
}

/* ---- a chosen one */
static void TestMailIsNotLost(void)
{
    Test_t *t = Setup();
    TestGiveMail(&t->g.party.mon[2]);
    PICKS(Yes(2), Cancel);
    CHECK(Visit(t) == kGame_Ok && t->g.trades == 0 && t->copies == 0 && t->notes[1] == kTradeNote_Mail && t->want.ready);
    t = Setup();
    TestGiveMail(&t->g.party.mon[2]);
    t->safety = false;
    PICKS(Yes(2), Cancel);
    CHECK(Visit(t) == kGame_Ok && t->g.trades == 1 && t->copies == 0);
}
static void TestNoCopyNoTrade(void)
{
    Test_t *t = Setup();
    t->cant_save = true;
    PICKS(Yes(2), Cancel);
    CHECK(Visit(t) == kGame_Ok && t->g.trades == 0 && t->copies == 1 && t->notes[1] == kTradeNote_NoCopy && t->want.ready);
}
/* The card is put right and the same one picked again: the old reason is gone. */
static Pick_t FixCard(void *ctx)
{
    Test_t *t = ctx;
    if (t->next_pick == 1) t->cant_save = false;
    return NextPick(ctx);
}
static void TestNoteGoes(void)
{
    Test_t *t = Setup();
    t->cant_save = true;
    PICKS(Yes(2), Yes(2), Cancel);
    const int stop = setjmp(t->g.out);
    CHECK(!stop);
    if (stop) return;
    CHECK(Attendant(&t->g, 1, 1500) == kGame_Ok);
    Pass(&t->g, 1500 * kTicksPerMs);
    CHECK(Console(&t->g, FixCard, t) == kGame_Ok && t->g.trades == 1 && t->copies == 2);
    CHECK(t->note_at_trade == kTradeNote_None);
}
/* The safety copy does what the menu says now, not what it said at the exchange. */
static Pick_t SafetyOn(void *ctx) { ((Test_t *)ctx)->safety = true; return NextPick(ctx); }
static void TestSafetyIsLive(void)
{
    Test_t *t = Setup();
    t->safety = false;
    PICKS(Yes(2), Cancel);
    const int stop = setjmp(t->g.out);
    CHECK(!stop);
    if (stop) return;
    CHECK(Attendant(&t->g, 1, 1500) == kGame_Ok);
    Pass(&t->g, 1500 * kTicksPerMs);
    CHECK(Console(&t->g, SafetyOn, t) == kGame_Ok && t->g.trades == 1 && t->copies == 1);
}
/* A party that can't be read is explained, whatever is being given. */
static void TestUnreadable(void)
{
    Test_t *t = Setup();
    TradeDeal_t *d = &t->deal;
    TradeParty_t p;
    CHECK(TradeDeal_NextParty(d, &p));
    TradeDeal_Received(d, NULL);
    CHECK(d->note == kTradeNote_CantCopy && TradeDeal_Choose(d, 0) == kTradeSlot_Refuse && d->note == kTradeNote_CantCopy);
}
static void TestNothingChosen(void)
{
    Test_t *t = Setup();
    t->want.ready = false;
    PICKS(Yes(2), Cancel);
    CHECK(Visit(t) == kGame_Ok && t->g.trades == 0 && t->notes[0] == kTradeNote_Choose);
}
static void TestAsPlayer(void)
{
    Test_t *t = Setup();
    t->want.as_player = true;
    PICKS(Yes(2), Cancel, Yes(2), Cancel, Yes(0), Cancel);
    CHECK(Visit(t) == kGame_Ok && t->g.trades == 0 && t->notes[0] == kTradeNote_Trainer);
    CHECK(t->meetings == 1 && !memcmp(t->met.name, t->g.party.name, kTrade_NameLen) && !memcmp(t->met.id, t->g.party.id, 2));
    int stop = setjmp(t->g.out);
    CHECK(!stop);
    if (stop) return;
    CHECK(Again(t) == kGame_Ok && t->g.trades == 1 && t->meetings == 1);
    const TradeMon_t *m = &t->g.party.mon[5];
    CHECK(m->listed == 132 && !memcmp(m->ot, t->g.party.name, kTrade_NameLen) && !memcmp(&m->data[kTradeData_Id], t->g.party.id, 2));
    /* Another game: it must not get one with the first player's name. */
    t->want.ready = true;
    t->g.party.id[1] ^= 1;
    stop = setjmp(t->g.out);
    CHECK(!stop);
    if (stop) return;
    CHECK(Again(t) == kGame_Ok && t->g.trades == 1 && t->meetings == 2 && t->want.ready);
}
/* Choosing something else at the trade menu waits for the next exchange. */
static Pick_t SwapChoice(void *ctx)
{
    Test_t *t = ctx;
    if (t->next_pick == 0) { t->want.mon.nick[0] = 0x99; t->want.own = false; }
    return NextPick(ctx);
}
static void TestChangeWaits(void)
{
    Test_t *t = Setup();
    PICKS(Yes(2), Cancel);
    const int stop = setjmp(t->g.out);
    CHECK(!stop);
    if (stop) return;
    CHECK(Attendant(&t->g, 1, 1500) == kGame_Ok);
    Pass(&t->g, 1500 * kTicksPerMs);
    CHECK(Console(&t->g, SwapChoice, t) == kGame_Ok && t->g.trades == 1);
    CHECK(t->g.party.mon[5].nick[0] == 0x83);
}

static void TestNoBridge(void)
{
    Test_t *t = Setup();
    t->no_bridge = true;
    memset(&t->s, 0, sizeof(t->s));
    TradeSession_Start(&t->s, &t->deal, Send, t, 0);
    t->echo = false;
    Idle(&t->g, 2900);
    CHECK(!TradeSession_Done(&t->s) && !TradeSession_Ready(&t->s));
    Idle(&t->g, 200);
    CHECK(TradeSession_Done(&t->s) && TradeSession_NoBridge(&t->s));
    CHECK(t->last_cmd == kCwlFpgaCmd_Config && t->last_byte == 0);
}
/* An echo of "off" from before is not an answer. Nothing is offered before the bridge is on. */
static void TestOldEcho(void)
{
    Test_t *t = Setup();
    t->echo_byte = 0;
    Idle(&t->g, 20);
    CHECK(!TradeSession_Ready(&t->s) && t->g.offers == 0);
    Idle(&t->g, 1100);
    CHECK(TradeSession_Ready(&t->s) && t->g.offers > 0);
}
static void TestTurnedOffBeforeReady(void)
{
    Test_t *t = Setup();
    t->echo = false;
    TradeSession_Stop(&t->s, 0);
    TradeSession_Poll(&t->s, 1);
    CHECK(TradeSession_Done(&t->s) && !TradeSession_NoBridge(&t->s) && t->last_cmd == kCwlFpgaCmd_Config && t->last_byte == 0);
}
/* Turned off at any moment: the game is never left hanging, a trade is whole or
 * did not happen, and the bridge goes off last, once. */
static void TestTurnedOffAnywhere(void)
{
    int whole = 0, none = 0;
    for (uint32_t at = 20; at < 30000; at += 730)
    {
        Test_t *t = Setup();
        t->picks[t->n_picks++] = (Pick_t){2, true, false};
        t->stop_at = at;
        const int r = Visit(t);
        CHECK(r != -kStop_Hung && r != kGame_Garbage);
        Idle(&t->g, 8000);
        CHECK(TradeSession_Done(&t->s) && t->offs == 1 && !t->on && t->commands_while_off == 0);
        CHECK(t->last_cmd == kCwlFpgaCmd_Config && t->last_byte == 0);
        CHECK(t->g.trades == t->g.saves && (int)t->deal.trades == t->g.trades);
        if (t->g.trades) whole++; else none++;
    }
    CHECK(whole > 0 && none > 0);
}
static void TestEvents(void)
{
    Test_t *t = Setup();
    Idle(&t->g, 50);
    /* A write that waits behind the game's own transfer is let through. It is not another search. */
    const int before = t->replies;
    for (int i = 0; i < 20; i++) TradeSession_OnFpgaEvent(&t->s, kCwlFpgaEv_Abandon, 1, NowMs(&t->g));
    CHECK(t->replies == before + 20 && t->last_cmd == kCwlFpgaCmd_MasterReply && t->last_byte == 0);
    /* Hints, and a refusal that leaves the byte standing, change nothing. */
    CHECK(t->s.link.offering);
    TradeSession_OnFpgaEvent(&t->s, kCwlFpgaEv_Armed, 1, NowMs(&t->g));
    TradeSession_OnFpgaEvent(&t->s, kCwlFpgaEv_Disarm, 1, NowMs(&t->g));
    TradeSession_OnFpgaEvent(&t->s, kCwlFpgaEv_SlaveNakStalled, 1, NowMs(&t->g));
    CHECK(t->s.link.offering && !t->s.link.withdrawing);
}
static void TestGameGone(void)
{
    Test_t *t = Setup();
    Idle(&t->g, 50);
    t->s.link.state = kTradeLink_Finishing;
    TradeSession_Stop(&t->s, NowMs(&t->g));
    Idle(&t->g, 1000);
    CHECK(!TradeSession_Done(&t->s));
    TradeSession_GameGone(&t->s, NowMs(&t->g));
    Idle(&t->g, 1000);
    CHECK(TradeSession_Done(&t->s) && !t->on);
}
/* The game was reset after the last yes: nothing will ever come. Turned off, the
 * partner gives up once the game has been silent for much longer than any trade. */
static void TestFinishingForNobody(void)
{
    Test_t *t = Setup();
    Idle(&t->g, 50);
    t->s.link.state = kTradeLink_Finishing;
    uint32_t now = NowMs(&t->g);
    TradeSession_OnFpgaEvent(&t->s, kCwlFpgaEv_SlaveDone, 0, now);
    t->s.link.state = kTradeLink_Finishing;
    TradeSession_Poll(&t->s, now + 2 * kTradeSession_Silent_ms);
    CHECK(TradeSession_State(&t->s) == kTradeLink_Finishing);       /* nobody asked */
    TradeSession_Stop(&t->s, now);
    TradeSession_Poll(&t->s, now + kTradeSession_Silent_ms - 1);
    CHECK(!TradeSession_Done(&t->s));
    now += kTradeSession_Silent_ms;
    TradeSession_Poll(&t->s, now);
    TradeSession_OnFpgaEvent(&t->s, kCwlFpgaEv_SlaveNak, 0, now);
    TradeSession_Poll(&t->s, now + 1);
    CHECK(TradeSession_Done(&t->s) && !t->on);
}

int main(void)
{
    TestOwn(); TestOwnEvolves(); TestOwnChanged(); TestOwnForgetsWithTheGame();
    TestMailIsNotLost(); TestNoCopyNoTrade(); TestNoteGoes(); TestSafetyIsLive(); TestUnreadable(); TestNothingChosen(); TestAsPlayer(); TestChangeWaits();
    TestTradesForDitto(); TestNoBridge(); TestOldEcho(); TestTurnedOffBeforeReady(); TestTurnedOffAnywhere(); TestEvents(); TestGameGone(); TestFinishingForNobody();
    if (Failures) { printf("%d failed\n", Failures); return 1; }
    puts("trade session: ok");
    return 0;
}
