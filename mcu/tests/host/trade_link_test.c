/* The trade partner's link (components/trade/trade_link.c) against a model game.
 * Build alone with:
 * gcc -std=c99 -Wall -Wextra -I../../components/trade trade_link_test.c \
 *     ../../components/trade/trade_link.c ../../components/trade/trade_wire.c */
#include "trade_model_game.h"

static int Failures;
static unsigned Shard, Shards = 1;      /* the sweeps can be split and run side by side */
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
    int approvals_at_stop;
    int freeze_after;                   /* ms from the partner's first pick or refusal, for 4 s; -1: never */
    bool freeze_at_refusal;
    bool lossy;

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
    CHECK(!t->g.standing || t->lossy);  /* one at a time */
    t->g.standing = true;
    Push(&t->g, &t->g.cmds, kCmd_Offer, byte);
}
static void Withdraw(void *ctx)
{
    Test_t *t = ctx;
    t->withdrawals++;
    CHECK(!InBlock(t) && (!t->g.in_block || TradeLink_State(&t->g.link) == kTradeLink_Lost));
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
static void FreezeSoon(Test_t *t)
{
    if (t->freeze_after < 0) return;
    t->g.freeze_from = t->g.now + (uint64_t)t->freeze_after * kTicksPerMs;
    t->g.freeze_to = t->g.freeze_from + 4000 * kTicksPerMs;
    t->freeze_after = -1;
}
static uint8_t Choose(void *ctx, uint8_t game_slot)
{
    Test_t *t = ctx;
    (void)game_slot;
    if (!t->freeze_at_refusal) FreezeSoon(t);
    t->chosen++;
    return t->my_slot;
}
static TradeAnswer_t Approve(void *ctx, uint8_t game_slot, uint8_t my_slot)
{
    Test_t *t = ctx;
    (void)game_slot; (void)my_slot;
    t->approvals++;
    if (t->freeze_at_refusal) FreezeSoon(t);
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
    if (t->stop_at && now >= t->stop_at) { t->stop_at = 0; t->approvals_at_stop = t->approvals; TradeLink_Stop(&t->g.link, now); }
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
    t->freeze_after = -1;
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

/* ------------------------------------------------------------ Task 3: when it does not go to plan */

/* A new visit on a console that was reset, or that left the link. */
static void CheckFreshTrade(Test_t *t)
{
    const int trades = t->g.trades, traded = t->traded;
    PowerOn(&t->g);
    t->g.reset_at = 0;
    t->g.party = TestParty("GOLD", 10, 6);
    const TradeParty_t before = t->g.party;
    t->answer = kTradeAnswer_Yes;
    t->n_picks = t->next_pick = 0;
    t->my_slot = 3;
    Pick(t, 2, true);
    CHECK(Visit(t) == kGame_Ok);
    CHECK(t->g.trades == trades + 1 && t->traded == traded + 1);
    CHECK(SameMon(&t->g.party.mon[1], &before.mon[1]) && SameMon(&t->g.party.mon[2], &before.mon[3]));
    CHECK(t->g.party.mon[5].listed == t->offer.mon[3].listed);
    CHECK(TradeLink_State(&t->g.link) == kTradeLink_InRoom);
}

/* A game that listens for some other reason is not one that looks for a friend. */
static void TestOtherListener(void)
{
    Test_t *t = Setup(13);
    for (int i = 0; i < 5; i++)
    {
        t->g.status = kStatus_External;
        t->g.sb = (uint8_t)(i * 0x33);
        StartExternal(&t->g);
        Idle(&t->g, 100);
        CHECK(TradeLink_State(&t->g.link) == kTradeLink_Waiting);
        t->g.running = false;
        Idle(&t->g, 20);
    }
    CheckFreshTrade(t);
}

static void TestDeafAfterYes(void)
{
    Test_t *t = Setup(14);
    const TradeParty_t before = t->g.party;
    t->g.deaf_ms = 20000;
    Pick(t, 3, true);
    CHECK(Visit(t) == kGame_Ok);
    CheckTraded(t, &before, 3, 0);
}

static void TestCancels(void)
{
    Test_t *t = Setup(6);
    const TradeParty_t before = t->g.party;
    Pick(t, 1, false);                              /* No at the last question */
    t->picks[t->n_picks++] = (Pick_t){2, true, true};   /* the game itself refuses */
    Pick(t, -1, false);
    CHECK(Visit(t) == kGame_Ok);
    CHECK(t->chosen == 2 && t->approvals == 0 && t->g.trades == 0 && t->g.saves == 0);

    t->my_slot = kTradeSlot_Refuse;                 /* the console again, without leaving the room */
    Pick(t, 0, true);
    Pick(t, 5, true);
    if (setjmp(t->g.out)) { CHECK(!"the game hung"); return; }
    CHECK(Console(&t->g, NextPick, t) == kGame_Ok);
    CHECK(t->chosen == 4 && t->approvals == 0 && t->g.trades == 0 && t->parties == 2);
    CHECK(SameParty(&t->g.party, &before));

    t->my_slot = 6;                                 /* a slot that is not there */
    t->offer.count = 6;
    Pick(t, 0, true);
    CHECK(Console(&t->g, NextPick, t) == kGame_Ok);
    CHECK(t->approvals == 0 && t->g.trades == 0);

    t->my_slot = 0;
    Pick(t, 0, true);
    CHECK(Console(&t->g, NextPick, t) == kGame_Ok);
    CHECK(t->g.trades == 1);
}

static void TestWrongRoom(void)
{
    for (uint8_t room = 0; room < 3; room += 2)     /* the Time Capsule, the Colosseum */
    {
        Test_t *t = Setup(7);
        if (setjmp(t->g.out)) { CHECK(!"the game hung"); return; }
        CHECK(Attendant(&t->g, room, 500) == kGame_WrongRoom);
        CHECK(TradeLink_State(&t->g.link) != kTradeLink_InRoom);
        Idle(&t->g, 300);
        CheckFreshTrade(t);
    }
}

static void TestBadOffer(void)
{
    for (int i = 0; i < 2; i++)
    {
        Test_t *t = Setup(8);
        if (i == 0) t->nothing = true;
        else t->offer.mon[4].data[kTradeData_Level] = 0;
        Pick(t, 0, true);
        CHECK(Visit(t) == kGame_Ok);
        CHECK(t->g.ot.count == 1 && t->g.ot.mon[0].listed == 132);
        CHECK(t->chosen == 0 && t->g.trades == 0);
    }
}

static void TestGameGone(void)
{
    Test_t *t = Setup(9);
    if (setjmp(t->g.out)) { CHECK(!"the game hung"); return; }
    CHECK(Attendant(&t->g, 1, 500) == kGame_Ok);
    Idle(&t->g, 300);
    PowerOn(&t->g);                                 /* and it never comes back */
    Idle(&t->g, 2000);
    CHECK(TradeLink_State(&t->g.link) == kTradeLink_InRoom);
    Idle(&t->g, 2000);
    CHECK(TradeLink_State(&t->g.link) == kTradeLink_Waiting);
    CheckFreshTrade(t);
}

/* The console is reset at any moment, also after the partner said yes. */
static void TestResetAnywhere(void)
{
    int finishing = 0;
    for (unsigned ms = 60; ms < 40000; ms += 61)
    {
        if (ms / 61 % Shards != Shard) continue;
        Test_t *t = Setup(ms);
        Pick(t, 2, true);
        t->g.reset_at = (uint64_t)ms * kTicksPerMs;
        if (Visit(t) != -kStop_Reset) continue;
        PowerOn(&t->g);
        t->g.reset_at = 0;
        const bool early = ms % 2;                  /* back at the attendant at once, or later */
        Idle(&t->g, early ? 50 : 5000);
        if (TradeLink_State(&t->g.link) == kTradeLink_Finishing) finishing++;
        const int before = Failures;
        CheckFreshTrade(t);
        if (Failures != before) { printf("  reset at %u ms\n", ms); return; }
    }
    CHECK(finishing > (int)(16 / Shards));                          /* it did stay on through that part */
}

/* The partner is turned off at any moment: the game is never left hanging, and
 * a trade is either finished or not begun. */
static void TestOffAnywhere(void)
{
    int during = 0;
    for (unsigned ms = 20; ms < 40000; ms += 53)
    {
        if (ms / 53 % Shards != Shard) continue;
        const int failures = Failures;
        Test_t *t = Setup(ms);
        const TradeParty_t before = t->g.party;
        Pick(t, 2, true);
        if (ms % 3 == 0) { t->answer = kTradeAnswer_Later; t->approve_after_ms = 2000; }
        t->stop_at = ms;
        const int r = Visit(t);
        CHECK(r != -kStop_Hung);
        if (t->stop_at) break;                      /* the visit was over before */
        CHECK(t->approvals == t->approvals_at_stop);
        Idle(&t->g, 8000);
        CHECK(TradeLink_State(&t->g.link) == kTradeLink_Off);
        CHECK(t->g.trades == t->traded);
        CHECK(t->g.trades == t->g.saves);
        if (t->g.trades == 0) CHECK(SameParty(&t->g.party, &before));
        if (t->g.trades && t->parties == 1) during++;
        const long offers = t->g.offers;
        Idle(&t->g, 500);
        CHECK(t->g.offers == offers);
        TradeLink_Start(&t->g.link, NowMs(&t->g));
        CheckFreshTrade(t);
        if (Failures != failures) { printf("  off at %u ms, result %d\n", ms, r); return; }
    }
    CHECK(during > (int)(16 / Shards));                             /* some were turned off after "yes" */
}

static void TestOffAtOnce(void)
{
    Test_t *t = Setup(10);
    t->stop_at = 1000;
    Idle(&t->g, 1400);
    CHECK(TradeLink_State(&t->g.link) == kTradeLink_Off && t->off_at - 1000 < 300);

    t = Setup(11);
    if (setjmp(t->g.out)) { CHECK(!"the game hung"); return; }
    CHECK(Attendant(&t->g, 1, 500) == kGame_Ok);
    Idle(&t->g, 300);
    t->stop_at = NowMs(&t->g) + 100;
    const uint32_t at = t->stop_at;
    Idle(&t->g, 500);
    CHECK(TradeLink_State(&t->g.link) == kTradeLink_Off && t->off_at - at < 300);
}

/* One message between the FPGA and the ESP32 is lost. Inside a block that is the
 * end of the session; anywhere else the partner recovers. Never a wrong trade. */
static void TestLostMessage(void)
{
    int lost = 0, recovered = 0;
    for (long n = 1; n < 3600; n += 5)
        for (int kind = 0; kind < 2; kind++)
        {
            if ((unsigned)n / 5 % Shards != Shard) continue;
            const int failures = Failures;
            Test_t *t = Setup((uint32_t)n);
            const TradeParty_t before = t->g.party;
            t->lossy = true;
            if (kind) t->g.drop_taken = n; else t->g.drop_offer = n;
            Pick(t, 2, true);
            const int r = Visit(t);
            const TradeLinkState_t s = TradeLink_State(&t->g.link);
            CHECK(r == kGame_Ok || r == kGame_LinkTimeout || r == kGame_NoFriend || s == kTradeLink_Lost);
            CHECK(t->g.trades == t->traded && !t->g.committed && t->g.trades <= t->approvals);
            if (t->g.trades == 0) CHECK(SameParty(&t->g.party, &before));
            else CHECK(t->g.party.mon[5].listed == t->offer.mon[0].listed);
            if (s == kTradeLink_Lost) lost++;
            else if (t->g.trades == 1) recovered++;
            PowerOn(&t->g);
            Idle(&t->g, 500);
            CheckFreshTrade(t);
            if (Failures != failures) { printf("  message %ld (%d), result %d, state %d, step %s\n", n, kind, r, (int)s, t->g.step); return; }
        }
    CHECK(lost > (int)(100 / Shards) && recovered > (int)(50 / Shards));
}

/* Messages lost at random. Whatever is lost, the game never trades unless the
 * partner approved that trade, and a trade that was begun is finished. */
static void LossyVisit(Test_t *t, unsigned loss)
{
    if (setjmp(t->g.out)) return;
    if (Attendant(&t->g, 1, 100) != kGame_Ok) return;
    Idle(&t->g, 300);
    t->lossy = true;
    t->g.loss_outside = loss;           /* the blocks can't survive a loss, so they are spared */
    Console(&t->g, NextPick, t);
}
static void TestManyLost(void)
{
    int done = 0, refused = 0;
    for (uint32_t seed = 1; seed <= 1500; seed++)
    {
        if (seed % Shards != Shard) continue;
        const int failures = Failures;
        Test_t *t = Setup(seed * 104729u);
        const TradeParty_t before = t->g.party;
        t->my_slot = (uint8_t)(seed % 6);
        Pick(t, (int)(seed / 6 % 6), true);
        Pick(t, (int)(seed / 36 % 6), true);
        if (seed % 5 == 0) t->answer = kTradeAnswer_No;
        LossyVisit(t, 40 + seed % 200);
        CHECK(!t->g.committed);
        CHECK(t->g.trades == t->traded && t->g.trades <= t->approvals);
        if (t->answer == kTradeAnswer_No) CHECK(t->g.trades == 0);
        if (t->g.trades == 0) CHECK(SameParty(&t->g.party, &before));
        if (t->g.trades) done++; else refused++;
        t->g.loss_outside = 0;
        if (Failures != failures)
        {
            printf("  seed %u, loss %u, state %d, step %s, trades %d/%d, approvals %d\n", (unsigned)seed, 40 + seed % 200,
                   (int)TradeLink_State(&t->g.link), t->g.step, t->g.trades, t->traded, t->approvals);
            return;
        }
    }
    CHECK(done > (int)(300 / Shards) && refused > (int)(300 / Shards));
}

/* The ESP32 stops for a while at any moment of the visit. */
static void TestFrozenAnywhere(void)
{
    int done = 0;
    for (unsigned i = 0; i < 1600; i++)
    {
        if (i % Shards != Shard) continue;
        const int failures = Failures;
        Test_t *t = Setup(i + 1);
        const unsigned at = 4000 + i / 2 * 25;
        t->my_slot = (uint8_t)(i / 2 % 6);
        t->answer = i / 4 % 2 ? kTradeAnswer_Yes : kTradeAnswer_No;
        t->g.freeze_from = (uint64_t)at * kTicksPerMs;
        t->g.freeze_to = t->g.freeze_from + (2500 + i % 7 * 900) * kTicksPerMs;
        Pick(t, (int)(i / 12 % 6), true);
        const int r = Visit(t);
        CHECK(r == kGame_Ok || r == kGame_LinkTimeout || TradeLink_State(&t->g.link) == kTradeLink_Lost);
        CHECK(t->g.trades == t->traded && t->g.trades <= t->approvals && !t->g.committed);
        if (t->answer == kTradeAnswer_No) CHECK(t->g.trades == 0);
        done += t->g.trades;
        if (Failures != failures) { printf("  frozen at %u ms (%u), slot %d, state %d\n", at, i, t->my_slot, (int)TradeLink_State(&t->g.link)); return; }
    }
    if (done <= (int)(200 / Shards)) printf("  only %d trades\n", done);
    CHECK(done > (int)(200 / Shards));
}

/* The same, at every millisecond after the partner's slot or refusal went out,
 * with a player who answers at once. The game keeps the last byte it got: if
 * that is a slot, it is "yes" at the last question, whoever sent it and when. */
static void TestFrozenAfterAnswer(void)
{
    for (int i = 0; i < 800; i++)
    {
        if ((unsigned)i % Shards != Shard) continue;
        const int failures = Failures;
        Test_t *t = Setup((uint32_t)i + 1);
        const TradeParty_t before = t->g.party;
        t->freeze_at_refusal = i % 2;
        t->freeze_after = i / 2;
        t->my_slot = (uint8_t)(i / 2 % 6);
        t->answer = kTradeAnswer_No;
        Pick(t, 2, true);
        Pick(t, 1, true);
        CHECK(Visit(t) == kGame_Ok);
        CHECK(t->g.trades == 0 && !t->g.committed && SameParty(&t->g.party, &before));
        if (Failures != failures) { printf("  frozen %d ms after, refusal %d, slot %d\n", i / 2, i % 2, t->my_slot); return; }
    }
}

/* Party bytes 01 and 02 mean something to a game that looks for a friend. A
 * reset inside a block may cost one attempt at the attendant, not more, and
 * none once the partner shows that step was lost. */
static void TestResetInBlocks(void)
{
    for (unsigned i = 0; i < 300; i++)
    {
        if (i % Shards != Shard) continue;
        const int failures = Failures;
        Test_t *t = Setup(i + 1);
        for (int k = 0; k < 6; k++)
            for (int b = kTradeData_StatExp; b < kTradeData_Pp; b++) t->offer.mon[k].data[b] = (uint8_t)(1 + (b & 1));
        t->g.reset_at = (uint64_t)(5300 + i * 10) * kTicksPerMs;
        if (Visit(t) != -kStop_Reset) continue;
        PowerOn(&t->g);
        t->g.reset_at = 0;
        const bool late = i / Shards % 2;
        Idle(&t->g, late ? 5000 : 30);
        if (!late && setjmp(t->g.out) == 0) { Attendant(&t->g, 1, 100); Idle(&t->g, 500); }
        CheckFreshTrade(t);
        if (Failures != failures) { printf("  reset in block, run %u, late %d\n", i, late); return; }
    }
}

static void TestFrozenAtLinkCheck(void)
{
    Test_t *t = Setup(12);
    if (setjmp(t->g.out)) { CHECK(!"the game hung"); return; }
    CHECK(Attendant(&t->g, 1, 500) == kGame_Ok);
    t->g.freeze_from = t->g.now + 200 * kTicksPerMs;
    t->g.freeze_to = t->g.now + 18000 * kTicksPerMs;
    CHECK(Console(&t->g, NextPick, t) == kGame_LinkTimeout);
    Idle(&t->g, 9000);
    Pick(t, 0, true);
    CHECK(Console(&t->g, NextPick, t) == kGame_Ok);
    CHECK(t->g.trades == 1);
}

/* Another game is loaded, or this one is stopped: whatever the partner was
 * waiting for will not come, not even the end of a trade. */
static void TestGameGoneAnywhere(void)
{
    static const TradeLinkState_t want[] = {kTradeLink_Waiting, kTradeLink_Off};
    unsigned seen = 0;
    for (unsigned at = 100 + 397 * Shard; at < 26000; at += 397 * Shards)
        for (int stopping = 0; stopping < 2; stopping++)
        {
            Test_t *t = Setup(at);
            Pick(t, 2, true);
            t->g.reset_at = (uint64_t)at * kTicksPerMs;
            if (Visit(t) != -kStop_Reset) continue;
            t->g.reset_at = 0;
            PowerOn(&t->g);
            t->g.offered = t->g.offered && TradeLink_State(&t->g.link) != kTradeLink_Off;
            if (stopping) TradeLink_Stop(&t->g.link, NowMs(&t->g));
            seen |= 1u << TradeLink_State(&t->g.link);
            TradeLink_GameGone(&t->g.link, NowMs(&t->g));
            Idle(&t->g, 700);
            CHECK(TradeLink_State(&t->g.link) == want[stopping]);
            if (!stopping) CheckFreshTrade(t);
        }
    CHECK(seen & (1u << kTradeLink_Finishing));
}

static void TestUnevenTimes(void)
{
    for (uint32_t seed = 1; seed <= 150; seed++)
    {
        if (seed % Shards != Shard) continue;
        const int failures = Failures;
        Test_t *t = Setup(seed * 7919u);
        t->g.lat_min = 8 + Rand(&t->g, 20);
        t->g.lat_max = t->g.lat_min + Rand(&t->g, 100);
        if (seed % 2)
        {
            t->g.pause_every = 4000 + Rand(&t->g, 12000);
            t->g.pause_len = 2000;                  /* 100 ms */
        }
        const TradeParty_t before = t->g.party;
        Pick(t, 1, true);
        CHECK(Visit(t) == kGame_Ok);
        CheckTraded(t, &before, 1, 0);
        CHECK(TradeLink_State(&t->g.link) == kTradeLink_InRoom && t->received == 2);
        if (Failures != failures) { printf("  seed %u, times %u to %u, pause %u\n", (unsigned)seed, t->g.lat_min, t->g.lat_max, t->g.pause_every); return; }
    }
}

/* "trade_link_test 1 4" runs the second of four equal shares of the sweeps. */
int main(int argc, char **argv)
{
    if (argc == 3)
    {
        Shard = (unsigned)atoi(argv[1]);
        Shards = (unsigned)atoi(argv[2]);
        if (Shards < 1 || Shard >= Shards) { printf("trade_link: no such share\n"); return 1; }
    }
    if (Shard == 0)
    {
        TestConnect();
        TestPartiesArrive();
        TestEverySlot();
        TestTwoTrades();
        TestMewAndCelebi();
        TestLateApproval();
        TestCancels();
        TestOtherListener();
        TestDeafAfterYes();
        TestWrongRoom();
        TestBadOffer();
        TestGameGone();
        TestOffAtOnce();
        TestFrozenAtLinkCheck();
    }
    TestResetAnywhere();
    TestOffAnywhere();
    TestLostMessage();
    TestGameGoneAnywhere();
    TestUnevenTimes();
    TestManyLost();
    TestFrozenAnywhere();
    TestFrozenAfterAnswer();
    TestResetInBlocks();
    if (Failures) { printf("trade_link: %d failures\n", Failures); return 1; }
    printf("trade_link: all checks passed\n");
    return 0;
}
