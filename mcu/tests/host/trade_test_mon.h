/* Made-up Pokemon for the trade partner tests. No real save data. */
#pragma once
#include "trade_wire.h"
#include <string.h>

static void TestName(uint8_t out[kTrade_NameLen], const char *s)
{
    memset(out, kTrade_NameEnd, kTrade_NameLen);
    for (int i = 0; s[i] && i < kTrade_NameLen - 1; i++) out[i] = (uint8_t)(0x80 + (s[i] - 'A'));
}

static void Test16(uint8_t *at, unsigned v) { at[0] = (uint8_t)(v >> 8); at[1] = (uint8_t)v; }

static TradeMon_t TestMon(uint8_t species, const char *nick, uint8_t level)
{
    TradeMon_t m;
    memset(&m, 0, sizeof(m));
    m.listed = m.data[kTradeData_Species] = species;
    m.data[kTradeData_Moves] = 33;
    m.data[kTradeData_Moves + 1] = 45;
    Test16(&m.data[kTradeData_Id], 12345);
    m.data[kTradeData_Exp + 2] = 99;
    m.data[kTradeData_Dvs] = 0x9A;
    m.data[kTradeData_Dvs + 1] = 0xBC;
    m.data[kTradeData_Pp] = 35;
    m.data[kTradeData_Pp + 1] = 40;
    m.data[kTradeData_Happiness] = 70;
    m.data[kTradeData_Level] = level;
    Test16(&m.data[kTradeData_Hp], 30);
    Test16(&m.data[kTradeData_MaxHp], 31);
    for (int i = 0; i < 5; i++) Test16(&m.data[kTradeData_Stats + 2 * i], 20u + (unsigned)i);
    TestName(m.ot, "KRIS");
    TestName(m.nick, nick);
    return m;
}

static TradeParty_t TestParty(const char *trainer, uint8_t first_species, uint8_t count)
{
    static const char *const nick[kTrade_PartyMax] = {"ALPHA", "BRAVO", "CHARLIE", "DELTA", "ECHO", "FOXTROT"};
    TradeParty_t p;
    memset(&p, 0, sizeof(p));
    TestName(p.name, trainer);
    Test16(p.id, 54321);
    p.count = count;
    for (uint8_t i = 0; i < count; i++) p.mon[i] = TestMon((uint8_t)(first_species + i), nick[i], (uint8_t)(10 + i));
    return p;
}

static void TestGiveMail(TradeMon_t *m)
{
    m->data[kTradeData_Item] = 0xB5;
    memset(m->mail, kTrade_NameEnd, kTrade_MailTextLen);
    for (int i = 0; i < 9; i++) m->mail[i] = (uint8_t)(0xA0 + i);
    memset(m->mail + kTrade_MailTextLen, 0, kTrade_MailInfoLen);
    m->mail[33] = 0x8A; m->mail[34] = kTrade_NameEnd;
    m->mail[45] = m->data[kTradeData_Species];
    m->mail[46] = 0xB5;
}
