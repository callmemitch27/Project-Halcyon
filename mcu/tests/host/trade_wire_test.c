/* Party data and wire format (components/trade/trade_wire.c). Build alone with:
 * gcc -std=c99 -Wall -Wextra -I../../components/trade trade_wire_test.c ../../components/trade/trade_wire.c */
#include "trade_wire.h"
#include "trade_test_mon.h"

#include <stdio.h>

static int Failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); Failures++; } } while (0)

static bool Same(const TradeParty_t *a, const TradeParty_t *b)
{
    if (memcmp(a->name, b->name, kTrade_NameLen) || memcmp(a->id, b->id, 2) || a->count != b->count) return false;
    return memcmp(a->mon, b->mon, a->count * sizeof(a->mon[0])) == 0;
}

static bool RoundTrip(const TradeParty_t *p)
{
    TradeWire_t w;
    TradeParty_t back;
    return TradeWire_Encode(p, &w) && TradeWire_Decode(&w, &back) && Same(p, &back);
}

static void TestRoundTrip(void)
{
    for (uint8_t n = 1; n <= kTrade_PartyMax; n++)
    {
        TradeParty_t p = TestParty("GOLD", 10, n);
        CHECK(RoundTrip(&p));
    }
    TradeParty_t egg = TestParty("GOLD", 10, 2);
    egg.mon[1].listed = kTrade_Egg;
    Test16(&egg.mon[1].data[kTradeData_Hp], 0);
    CHECK(RoundTrip(&egg));
}

static void TestLayout(void)
{
    TradeParty_t p = TestParty("GOLD", 10, 2);
    TradeWire_t w;
    CHECK(TradeWire_Encode(&p, &w));
    for (int i = 0; i < 6; i++) CHECK(w.party[i] == 0xFD);
    CHECK(w.party[6] == 0x86);                          /* G */
    CHECK(w.party[17] == 2 && w.party[18] == 10 && w.party[19] == 11 && w.party[20] == 0xFF);
    CHECK(w.party[25] == 0xD4 && w.party[26] == 0x31);  /* 54321 */
    CHECK(w.party[27] == 10 && w.party[75] == 11);
    CHECK(w.party[315] == 0x8A);                        /* the first trainer, K */
    CHECK(w.party[381] == 0x80 && w.party[392] == 0x81);/* the nicknames, A and B */
    CHECK(w.party[447] == 0 && w.party[449] == 0);
    CHECK(w.patch[0] == 0xFD && w.patch[2] == 0xFD && w.patch[3] == 0 && w.patch[9] == 0);
    CHECK(w.patch[10] == 0xFF && w.patch[11] == 0xFF && w.patch[12] == 0);
    CHECK(w.mail[0] == 0x20 && w.mail[4] == 0x20 && w.mail[5] == 0 && w.mail[287] == 0xFF);
}

/* FE may not travel as data: it is sent as FF and listed. Both ends of both parts. */
static void TestPatchEnds(void)
{
    TradeParty_t p = TestParty("GOLD", 10, 6);
    p.id[0] = 0xFE;                                     /* part 1, offset 1 */
    p.mon[5].data[9] = 0xFE;                            /* 2 + 5*48 + 9 = 251: part 1, offset 252 */
    p.mon[5].data[10] = 0xFE;                           /* 252: part 2, offset 1 */
    p.mon[5].data[47] = 0xFE;                           /* 289: part 2, offset 38 */
    TradeWire_t w;
    CHECK(TradeWire_Encode(&p, &w));
    static const uint8_t want[] = {1, 252, 0xFF, 1, 38, 0xFF, 0};
    CHECK(memcmp(&w.patch[10], want, sizeof(want)) == 0);
    CHECK(w.party[25] == 0xFF && w.party[25 + 251] == 0xFF && w.party[25 + 252] == 0xFF && w.party[25 + 289] == 0xFF);
    for (int i = 0; i < kTradeWire_PartyLen; i++) CHECK(w.party[i] != 0xFE);
    CHECK(RoundTrip(&p));
}

static void TestTooManyPatches(void)
{
    TradeParty_t p = TestParty("GOLD", 10, 6);
    for (int i = 0; i < 6; i++)
    {
        memset(&p.mon[i].data[kTradeData_Id], 0xFE, 25);
        memset(&p.mon[i].data[kTradeData_Stats], 0xFE, 10);
    }
    TradeWire_t w;
    CHECK(TradeParty_Check(&p) == kTradeCheck_Ok);
    CHECK(!TradeWire_Encode(&p, &w));                   /* 210 entries do not fit */
    for (int i = 0; i < 6; i++) memset(&p.mon[i].data[kTradeData_Id], 0, 15);
    CHECK(RoundTrip(&p));                               /* 120 do */
}

/* The game may store one or two extra preamble bytes, and an FE where the other
 * side had no byte ready. Both are dropped when it reads the block. */
static void TestShifted(void)
{
    TradeParty_t p = TestParty("GOLD", 10, 6), back;
    TestGiveMail(&p.mon[3]);
    p.mon[2].data[21] = 0xFE;
    TradeWire_t w;
    CHECK(TradeWire_Encode(&p, &w));
    memmove(&w.party[2], &w.party[0], kTradeWire_PartyLen - 2);
    memmove(&w.patch[1], &w.patch[0], kTradeWire_PatchLen - 1);
    memmove(&w.mail[2], &w.mail[0], kTradeWire_MailLen - 2);
    w.mail[0] = w.mail[1] = 0;
    CHECK(TradeWire_Decode(&w, &back) && Same(&p, &back));

    CHECK(TradeWire_Encode(&p, &w));
    memmove(&w.party[101], &w.party[100], kTradeWire_PartyLen - 101);
    w.party[100] = 0xFE;
    CHECK(TradeWire_Decode(&w, &back) && Same(&p, &back));

    CHECK(TradeWire_Encode(&p, &w));                    /* too far: the end is missing */
    memmove(&w.party[10], &w.party[0], kTradeWire_PartyLen - 10);
    CHECK(!TradeWire_Decode(&w, &back));
}

static void TestNameLeftovers(void)
{
    TradeParty_t p = TestParty("GOLD", 10, 2), back;
    const TradeParty_t clean = p;
    p.name[8] = 0xFE; p.mon[0].ot[9] = 0xFE; p.mon[0].nick[7] = 0xFD; p.mon[1].nick[10] = 0xFE;
    TradeWire_t w;
    CHECK(TradeWire_Encode(&p, &w));
    for (int i = 0; i < kTradeWire_PartyLen; i++) CHECK(w.party[i] != 0xFE);
    CHECK(TradeWire_Decode(&w, &back) && Same(&clean, &back));
}

static void TestMail(void)
{
    TradeParty_t p = TestParty("GOLD", 10, 3);
    TestGiveMail(&p.mon[1]);
    p.mon[1].mail[4] = 0xFE;                            /* the digit 8 in a letter */
    p.mon[1].mail[43] = 0xFE;                           /* and in the author's ID */
    TradeWire_t w;
    CHECK(TradeWire_Encode(&p, &w));
    CHECK(w.mail[5 + 33 + 4] == 0x21);
    CHECK(w.mail[5 + 198 + 14 + 10] == 0xFF);
    CHECK(w.mail[287] == 14 + 10 + 1 && w.mail[288] == 0xFF);
    CHECK(RoundTrip(&p));

    TestGiveMail(&p.mon[0]);                            /* leftovers of a letter no longer held */
    p.mon[0].data[kTradeData_Item] = 0;
    TradeParty_t back;
    CHECK(TradeWire_Encode(&p, &w) && TradeWire_Decode(&w, &back));
    for (int i = 0; i < kTrade_MailLen; i++) CHECK(back.mon[0].mail[i] == 0);
    CHECK(memcmp(back.mon[1].mail, p.mon[1].mail, kTrade_MailLen) == 0);
}

static void TestBadBlocks(void)
{
    const TradeParty_t p = TestParty("GOLD", 10, 6);
    TradeParty_t back;
    TradeWire_t w;
    CHECK(TradeWire_Encode(&p, &w));
    w.patch[11] = 39; w.patch[12] = 0xFF;               /* past the last Pokemon */
    CHECK(!TradeWire_Decode(&w, &back));
    CHECK(TradeWire_Encode(&p, &w));
    memset(&w.patch[11], 0, sizeof(w.patch) - 11);      /* the second list never ends */
    CHECK(!TradeWire_Decode(&w, &back));
    CHECK(TradeWire_Encode(&p, &w));
    memset(w.mail, 0, sizeof(w.mail));
    CHECK(!TradeWire_Decode(&w, &back));
    CHECK(TradeWire_Encode(&p, &w));
    memset(w.mail, 0x20, sizeof(w.mail));
    CHECK(!TradeWire_Decode(&w, &back));
    CHECK(TradeWire_Encode(&p, &w));
    w.mail[287] = 85; w.mail[288] = 0xFF;               /* past the last letter's details */
    CHECK(!TradeWire_Decode(&w, &back));
    CHECK(TradeWire_Encode(&p, &w));
    w.party[17] = 7;
    CHECK(!TradeWire_Decode(&w, &back));
    CHECK(TradeWire_Encode(&p, &w));
    w.party[17] = 5;                                    /* the list's end is not where the count says */
    CHECK(!TradeWire_Decode(&w, &back));
    memset(&w, 0, sizeof(w));
    CHECK(!TradeWire_Decode(&w, &back));
    memset(&w, 0xFF, sizeof(w));
    CHECK(!TradeWire_Decode(&w, &back));
}

static void TestChecks(void)
{
    const TradeMon_t good = TestMon(93, "HAUNT", 25);
    TradeMon_t m;
    CHECK(TradeMon_Check(&good) == kTradeCheck_Ok);
#define BAD(change, result) do { m = good; change; CHECK(TradeMon_Check(&m) == (result)); } while (0)
    BAD(m.listed = m.data[0] = 0, kTradeCheck_Species);
    BAD(m.listed = m.data[0] = 252, kTradeCheck_Species);
    BAD(m.listed = 94, kTradeCheck_Species);
    BAD((m.listed = kTrade_Egg, m.data[0] = 0), kTradeCheck_Species);
    BAD(m.data[kTradeData_Item] = 0x19, kTradeCheck_Item);      /* no such item */
    BAD(m.data[kTradeData_Item] = 0xFA, kTradeCheck_Item);
    BAD(m.data[kTradeData_Item] = 0xFF, kTradeCheck_Item);
    BAD(m.data[kTradeData_Moves] = m.data[kTradeData_Moves + 1] = 0, kTradeCheck_Moves);
    BAD(m.data[kTradeData_Moves + 1] = 33, kTradeCheck_Moves);
    BAD(m.data[kTradeData_Moves + 3] = 252, kTradeCheck_Moves);
    BAD(m.data[kTradeData_Level] = 0, kTradeCheck_Level);
    BAD(m.data[kTradeData_Level] = 101, kTradeCheck_Level);
    BAD(Test16(&m.data[kTradeData_Hp], 32), kTradeCheck_Hp);
    BAD((Test16(&m.data[kTradeData_Hp], 0), Test16(&m.data[kTradeData_MaxHp], 0)), kTradeCheck_Stats);
    BAD(Test16(&m.data[kTradeData_Stats + 8], 0), kTradeCheck_Stats);
    BAD(memset(m.nick, 0x80, kTrade_NameLen), kTradeCheck_Name);
    BAD(m.nick[0] = kTrade_NameEnd, kTradeCheck_Name);
    BAD(m.ot[1] = 0x52, kTradeCheck_Name);                      /* a control code */
    BAD(m.nick[1] = 0xFE, kTradeCheck_Name);
    BAD((TestGiveMail(&m), m.mail[0] = 0x20), kTradeCheck_Mail);/* would be taken for the preamble */
    BAD((TestGiveMail(&m), m.mail[46] = 0xB6), kTradeCheck_Mail);
    BAD((TestGiveMail(&m), memset(m.mail, 0x80, kTrade_MailTextLen)), kTradeCheck_Mail);
#undef BAD
    static const uint8_t items[] = {0x01, 0x52, 0x70, 0x8F, 0x97, 0xAC, 0xBF, 0xF2};
    for (unsigned i = 0; i < sizeof(items); i++)
    {
        m = good;
        m.data[kTradeData_Item] = items[i];
        CHECK(TradeMon_Check(&m) == kTradeCheck_Ok);
    }
    m = good;
    m.nick[5] = 0xF8;                                           /* the 2 in PORYGON2 */
    CHECK(TradeMon_Check(&m) == kTradeCheck_Ok);
    CHECK(!TradeMon_HoldsMail(&good));
    TestGiveMail(&m);
    CHECK(TradeMon_HoldsMail(&m) && TradeMon_Check(&m) == kTradeCheck_Ok);

    TradeParty_t p = TestParty("GOLD", 10, 6);
    TradeWire_t w;
    CHECK(TradeParty_Check(&p) == kTradeCheck_Ok);
    p.count = 0; CHECK(TradeParty_Check(&p) == kTradeCheck_Count);
    p.count = 7; CHECK(TradeParty_Check(&p) == kTradeCheck_Count);
    p.count = 6; p.name[0] = 0; CHECK(TradeParty_Check(&p) == kTradeCheck_Name);
    p = TestParty("GOLD", 10, 6);
    p.mon[5].data[kTradeData_Level] = 0;
    CHECK(TradeParty_Check(&p) == kTradeCheck_Level);
    CHECK(!TradeWire_Encode(&p, &w));
    p.count = 5;                                                /* not part of the party */
    CHECK(TradeParty_Check(&p) == kTradeCheck_Ok);
}

static void TestPlaceholder(void)
{
    TradeParty_t p;
    memset(&p, 0xEE, sizeof(p));
    TradeParty_Placeholder(&p);
    CHECK(p.count == 1 && p.mon[0].listed == 132);
    CHECK(TradeParty_Check(&p) == kTradeCheck_Ok);
    CHECK(RoundTrip(&p));
}

int main(void)
{
    TestRoundTrip();
    TestLayout();
    TestPatchEnds();
    TestTooManyPatches();
    TestShifted();
    TestNameLeftovers();
    TestMail();
    TestBadBlocks();
    TestChecks();
    TestPlaceholder();
    if (Failures) { printf("trade_wire: %d failures\n", Failures); return 1; }
    printf("trade_wire: all checks passed\n");
    return 0;
}
