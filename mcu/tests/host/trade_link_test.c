/* The trade partner's link (components/trade/trade_link.c) against a model game.
 * Build alone with:
 * gcc -std=c99 -Wall -Wextra -I../../components/trade trade_link_test.c \
 *     ../../components/trade/trade_link.c ../../components/trade/trade_wire.c */
#include "trade_model_game.h"

static int Failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); Failures++; } } while (0)

/* ------------------------------------------------------------ the partner's host */

typedef struct {
    Game_t g;
    TradeLinkHost_t host;
    TradeParty_t offer;                 /* what the partner shows */
    bool nothing;                       /* next_party has nothing */
    uint8_t my_slot;                    /* what it answers a pick with */
    TradeAnswer_t answer;
    uint32_t approve_after_ms;          /* with kTradeAnswer_Later */
    uint32_t approve_at;
    uint32_t stop_at;                   /* 0: never */

    Pick_t picks[8];
    int n_picks, next_pick;

    int parties, received, chosen, approvals, traded;
    TradeParty_t seen;
    uint8_t traded_game, traded_mine;
    int withdrawals;
    uint32_t off_at;
    TradeLinkState_t last;
} Test_t;

static bool InBlock(const Test_t *t) { return TradeLink_State(&t->g.link) == kTradeLink_Exchanging; }

static void Offer(void *ctx, uint8_t byte)
{
    Test_t *t = ctx;
    CHECK(!t->g.standing);              /* one at a time */
    t->g.standing = true;
    Push(&t->g, &t->g.cmds, kCmd_Offer, byte);
}
static void Withdraw(void *ctx)
{
    Test_t *t = ctx;
    t->withdrawals++;
    CHECK(!InBlock(t) && !t->g.in_block);
    CHECK(TradeLink_State(&t->g.link) != kTradeLink_Finishing && !t->g.committed);
    Push(&t->g, &t->g.cmds, kCmd_Withdraw, 0);
}
static void Reply(void *ctx, uint8_t byte)
{
    Test_t *t = ctx;
    CHECK(byte != 1 && byte != 2);
    Push(&t->g, &t->g.cmds, kCmd_Reply, byte);
}
static bool NextParty(void *ctx, TradeParty_t *out)
{
    Test_t *t = ctx;
    t->parties++;
    *out = t->offer;
    return !t->nothing;
}
static void Received(void *ctx, const TradeParty_t *game)
{
    Test_t *t = ctx;
    t->received++;
    if (game) t->seen = *game; else memset(&t->seen, 0, sizeof(t->seen));
}
static uint8_t Choose(void *ctx, uint8_t game_slot)
{
    Test_t *t = ctx;
    (void)game_slot;
    t->chosen++;
    return t->my_slot;
}
static TradeAnswer_t Approve(void *ctx, uint8_t game_slot, uint8_t my_slot)
{
    Test_t *t = ctx;
    (void)game_slot; (void)my_slot;
    t->approvals++;
    if (t->answer == kTradeAnswer_Later) t->approve_at = NowMs(&t->g) + t->approve_after_ms;
    return t->answer;
}
static void Traded(void *ctx, uint8_t game_slot, uint8_t my_slot)
{
    Test_t *t = ctx;
    t->traded++;
    t->traded_game = game_slot;
    t->traded_mine = my_slot;
}
static void EveryMs(void *ctx)
{
    Test_t *t = ctx;
    const uint32_t now = NowMs(&t->g);
    if (t->approve_at && now >= t->approve_at) { t->approve_at = 0; TradeLink_Approve(&t->g.link, true); }
    if (t->stop_at && now >= t->stop_at) { t->stop_at = 0; TradeLink_Stop(&t->g.link, now); }
    const TradeLinkState_t s = TradeLink_State(&t->g.link);
    if (s == kTradeLink_Off && t->last != kTradeLink_Off) t->off_at = now;
    t->last = s;
}
static Pick_t NextPick(void *ctx)
{
    Test_t *t = ctx;
    if (t->next_pick < t->n_picks) return t->picks[t->next_pick++];
    return (Pick_t){-1, false, false};
}
static void Pick(Test_t *t, int slot, bool yes)
{
    t->picks[t->n_picks++] = (Pick_t){slot, yes, false};
}

static Test_t T;                        /* large: not on the stack */

static Test_t *Setup(uint32_t seed)
{
    Test_t *t = &T;
    memset(t, 0, sizeof(*t));
    t->host = (TradeLinkHost_t){t, Offer, Withdraw, Reply, NextParty, Received, Choose, Approve, Traded};
    t->offer = TestParty("PARTNER", 90, 6);
    t->answer = kTradeAnswer_Yes;
    t->g.rng = seed;
    t->g.lat_min = 10; t->g.lat_max = 40;   /* 0.5 to 2 ms each way */
    t->g.party = TestParty("GOLD", 10, 6);
    t->g.every_ms = EveryMs;
    t->g.ctx = t;
    PowerOn(&t->g);
    TradeLink_Init(&t->g.link, &t->host);
    TradeLink_Start(&t->g.link, 0);
    return t;
}
static bool SameMon(const TradeMon_t *a, const TradeMon_t *b) { return memcmp(a, b, sizeof(*a)) == 0; }
static bool SameParty(const TradeParty_t *a, const TradeParty_t *b)
{
    if (a->count != b->count || memcmp(a->name, b->name, 11) || memcmp(a->id, b->id, 2)) return false;
    for (int i = 0; i < a->count; i++) if (!SameMon(&a->mon[i], &b->mon[i])) return false;
    return true;
}

/* From the attendant to leaving the console. -kStop_*: the game was reset or hung. */
static int Visit(Test_t *t)
{
    const int stop = setjmp(t->g.out);
    if (stop) return -stop;
    GameResult_t r = Attendant(&t->g, 1, 1500);
    if (r != kGame_Ok) return (int)r;
    Pass(&t->g, 1500 * kTicksPerMs);
    return (int)Console(&t->g, NextPick, t);
}

/* ------------------------------------------------------------ Task 2: a trade */

static void TestConnect(void)
{
    Test_t *t = Setup(1);
    CHECK(TradeLink_State(&t->g.link) == kTradeLink_Waiting);
    Idle(&t->g, 500);
    if (setjmp(t->g.out)) { CHECK(!"the game hung"); return; }
    CHECK(Attendant(&t->g, 1, 20000) == kGame_Ok);  /* the player takes a while to save */
    Idle(&t->g, 200);
    CHECK(TradeLink_State(&t->g.link) == kTradeLink_InRoom);
    CHECK(t->g.status == kStatus_External);
}

static void TestPartiesArrive(void)
{
    Test_t *t = Setup(2);
    TestGiveMail(&t->g.party.mon[2]);
    t->g.party.mon[2].mail[3] = 0xFE;
    t->g.party.mon[5].data[47] = 0xFE;
    t->g.party.id[0] = 0xFE;
    TestGiveMail(&t->offer.mon[1]);
    t->offer.mon[4].data[10] = 0xFE;
    const TradeParty_t before = t->g.party;
    CHECK(Visit(t) == kGame_Ok);                    /* only looks, then Cancel */
    CHECK(t->parties == 1 && t->received == 1 && t->traded == 0);
    CHECK(SameParty(&t->g.ot, &t->offer));
    CHECK(SameParty(&t->seen, &before));
    CHECK(SameParty(&t->g.party, &before));
    CHECK(TradeLink_State(&t->g.link) == kTradeLink_InRoom);
}

static void CheckTraded(Test_t *t, const TradeParty_t *before, int mine, int theirs)
{
    CHECK(t->g.trades == 1 && t->g.saves == 1 && t->traded == 1);
    CHECK(t->traded_game == mine && t->traded_mine == theirs);
    CHECK(t->g.party.count == before->count);
    for (int i = 0; i + 1 < before->count; i++)
        CHECK(SameMon(&t->g.party.mon[i], &before->mon[i < mine ? i : i + 1]));
    TradeMon_t want = t->offer.mon[theirs];
    want.data[kTradeData_Happiness] = 70;
    CHECK(SameMon(&t->g.party.mon[before->count - 1], &want));
}

/* Every slot against every slot. Slots 2 and 3 are 71 and 72 on the cable, which
 * are "no" and "yes" at the next step: a stale answer must never be read there. */
static void TestEverySlot(void)
{
    for (int mine = 0; mine < 6; mine++)
        for (int theirs = 0; theirs < 6; theirs++)
        {
            Test_t *t = Setup((uint32_t)(100 + mine * 6 + theirs));
            const TradeParty_t before = t->g.party;
            t->my_slot = (uint8_t)theirs;
            Pick(t, mine, true);
            CHECK(Visit(t) == kGame_Ok);
            CheckTraded(t, &before, mine, theirs);
            CHECK(t->parties == 2 && t->approvals == 1);

            t = Setup((uint32_t)(200 + mine * 6 + theirs));
            t->my_slot = (uint8_t)theirs;
            t->answer = kTradeAnswer_No;
            Pick(t, mine, true);
            CHECK(Visit(t) == kGame_Ok);
            CHECK(t->g.trades == 0 && t->traded == 0 && SameParty(&t->g.party, &before));
        }
}

static void TestTwoTrades(void)
{
    Test_t *t = Setup(3);
    Pick(t, 0, true);
    Pick(t, 5, true);                               /* gives back what it just received */
    CHECK(Visit(t) == kGame_Ok);
    CHECK(t->g.trades == 2 && t->traded == 2 && t->parties == 3 && t->received == 3);
    CHECK(SameParty(&t->seen, &t->g.party));        /* the last exchange showed the new party */
}

static void TestMewAndCelebi(void)
{
    static const struct { uint8_t given, offered; } cases[] = {{151, 90}, {10, 151}, {251, 90}, {10, 251}, {151, 251}};
    for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++)
    {
        Test_t *t = Setup(40 + i);
        t->g.party.mon[0].listed = t->g.party.mon[0].data[0] = cases[i].given;
        t->offer.mon[0].listed = t->offer.mon[0].data[0] = cases[i].offered;
        const TradeParty_t before = t->g.party;
        Pick(t, 0, true);
        CHECK(Visit(t) == kGame_Ok);
        CheckTraded(t, &before, 0, 0);
    }
}

static void TestLateApproval(void)
{
    Test_t *t = Setup(5);
    const TradeParty_t before = t->g.party;
    t->answer = kTradeAnswer_Later;
    t->approve_after_ms = 5000;
    Pick(t, 1, true);
    CHECK(Visit(t) == kGame_Ok);
    CheckTraded(t, &before, 1, 0);
    CHECK(t->approvals == 1);
}

int main(void)
{
    TestConnect();
    TestPartiesArrive();
    TestEverySlot();
    TestTwoTrades();
    TestMewAndCelebi();
    TestLateApproval();
    if (Failures) { printf("trade_link: %d failures\n", Failures); return 1; }
    printf("trade_link: all checks passed\n");
    return 0;
}
