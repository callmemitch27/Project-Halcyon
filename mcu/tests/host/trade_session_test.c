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
    Pick_t picks[4];
    int n_picks, next_pick;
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
    return t->next_pick < t->n_picks ? t->picks[t->next_pick++] : (Pick_t){-1, false, false};
}
static Test_t *Setup(void)
{
    (void)TestGiveMail;
    Test_t *t = &T;
    memset(t, 0, sizeof(*t));
    t->g.rng = 7;
    t->g.lat_min = 10; t->g.lat_max = 40;
    t->g.party = TestParty("GOLD", 10, 6);
    t->g.on_event = OnEvent; t->g.poll = Poll; t->g.every_ms = EveryMs; t->g.ctx = t;
    PowerOn(&t->g);
    TradeSession_Start(&t->s, Send, t, 0);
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
    CHECK(t->g.trades == 2 && t->g.saves == 2 && t->s.trades == 2);
    CHECK(t->g.party.count == 6 && t->g.party.mon[4].listed == 132 && t->g.party.mon[5].listed == 132);
    CHECK(!memcmp(&t->g.party.mon[0], &before.mon[1], sizeof(before.mon[0])));
    CHECK(TradeSession_State(&t->s) == kTradeLink_InRoom && !TradeSession_Done(&t->s));
    CHECK(t->s.exchange_ms > 1000 && t->s.exchange_ms < 10000);
    /* Said again every second, in case the core was loaded again. */
    const int secs = (int)(NowMs(&t->g) / 1000);
    CHECK(t->configs >= secs && t->configs <= secs + 2 && t->offs == 0);
}
static void TestNoBridge(void)
{
    Test_t *t = Setup();
    t->no_bridge = true;
    memset(&t->s, 0, sizeof(t->s));
    TradeSession_Start(&t->s, Send, t, 0);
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
        CHECK(t->g.trades == t->g.saves && (int)t->s.trades == t->g.trades);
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
    TestTradesForDitto(); TestNoBridge(); TestOldEcho(); TestTurnedOffBeforeReady(); TestTurnedOffAnywhere(); TestEvents(); TestGameGone(); TestFinishingForNobody();
    if (Failures) { printf("%d failed\n", Failures); return 1; }
    puts("trade session: ok");
    return 0;
}
