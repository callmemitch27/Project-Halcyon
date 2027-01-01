/* .pk2 files (components/trade/trade_pk2.c). */
#include "trade_pk2.h"
#include <stdio.h>
#include <string.h>

static int Failures;
#define CHECK(c) do { if (!(c)) { printf("FAIL %d: %s\n", __LINE__, #c); Failures++; } } while (0)

int main(void)
{
    TradeParty_t p; TradeParty_Placeholder(&p);
    uint8_t f[kTradePk2_Len + 1] = {0}, g[kTradePk2_Len];
    TradeMon_t m;
    CHECK(kTradePk2_Len == 73);
    TradePk2_Write(&p.mon[0], f);
    CHECK(f[0] == 1 && f[1] == 132 && f[2] == 0xFF && f[3] == 132 && f[51] == p.mon[0].ot[0] && f[62] == p.mon[0].nick[0]);
    CHECK(TradePk2_Read(f, 73, &m) == kTradePk2_Ok && !memcmp(&m, &p.mon[0], sizeof(m)));
    CHECK(TradePk2_Read(f, 72, &m) == kTradePk2_Size && TradePk2_Read(f, 74, &m) == kTradePk2_Size && TradePk2_Read(f, 0, &m) == kTradePk2_Size);
#define BROKEN(at, v, want) do { memcpy(g, f, 73); g[at] = (v); CHECK(TradePk2_Read(g, 73, &m) == (want)); } while (0)
    BROKEN(0, 2, kTradePk2_Form); BROKEN(0, 0, kTradePk2_Form); BROKEN(2, 0, kTradePk2_Form);
    BROKEN(1, 133, kTradePk2_Bad); BROKEN(1, 0xFD, kTradePk2_Ok);     /* an egg */
    BROKEN(3 + kTradeData_Item, 0xB5, kTradePk2_Mail);
    BROKEN(3 + kTradeData_Item, 0x19, kTradePk2_Bad);
    BROKEN(3 + kTradeData_Moves + 1, 144, kTradePk2_Bad);
    BROKEN(3 + kTradeData_Hp + 1, 99, kTradePk2_Bad);
    BROKEN(3 + kTradeData_Level, 6, kTradePk2_Bad);                 /* not this much experience */
    BROKEN(51, 0x50, kTradePk2_Bad);
    memcpy(g, f, 73); memset(&g[3 + kTradeData_Hp], 0, 14);
    CHECK(TradePk2_Read(g, 73, &m) == kTradePk2_NoStats);
    /* No gap before a move, no more PP than it can have, no stat over 999. */
    enum { kMoves = 3 + kTradeData_Moves, kPp = 3 + kTradeData_Pp, kStat = 3 + kTradeData_Stats };
    BROKEN(kPp, 10 | 1 << 6, kTradePk2_Ok); BROKEN(kPp, 12 | 1 << 6, kTradePk2_Ok); BROKEN(kPp, 13 | 1 << 6, kTradePk2_Bad); BROKEN(kPp, 11, kTradePk2_Bad);
    memcpy(g, f, 73); g[kMoves + 1] = g[kMoves]; g[kMoves] = 0; g[kPp + 1] = g[kPp]; CHECK(TradePk2_Read(g, 73, &m) == kTradePk2_Bad);
    memcpy(g, f, 73); g[kMoves + 2] = 33; g[kPp + 2] = 1; CHECK(TradePk2_Read(g, 73, &m) == kTradePk2_Bad);
    memcpy(g, f, 73); g[kStat] = 999 >> 8; g[kStat + 1] = 999 & 255; CHECK(TradePk2_Read(g, 73, &m) == kTradePk2_Ok);
    g[kStat + 1]++; CHECK(TradePk2_Read(g, 73, &m) == kTradePk2_Bad);
    memcpy(g, f, 73); g[3 + kTradeData_MaxHp] = 4; CHECK(TradePk2_Read(g, 73, &m) == kTradePk2_Bad);
    {
        char t[kTradePk2_TextSize];
        static const uint8_t a[11] = {0x85, 0xA0, 0xB1, 0xD0, 0x7F, 0xE3, 0xE8, 0xF6, 0xFC, 0xEF, 0x50}, b[11] = {0xE1, 0xE1, 0xE1, 0xE1, 0xE1, 0xE1, 0xE1, 0xE1, 0xE1, 0xE2, 0x50}, c[11] = {0x50};
        TradePk2_Text(a, t); CHECK(!strcmp(t, "Far'd -.06m"));
        TradePk2_Text(b, t); CHECK(strlen(t) == 20 && !strcmp(t + 18, "MN"));
        TradePk2_Text(c, t); CHECK(!t[0]);
    }
    /* No byte anywhere makes it accept something the cable check refuses. */
    for (int at = 0; at < 73; at++) for (int v = 0; v < 256; v++) {
        memcpy(g, f, 73); g[at] = (uint8_t)v;
        if (TradePk2_Read(g, 73, &m) == kTradePk2_Ok) CHECK(TradeMon_Check(&m) == kTradeCheck_Ok && !TradeMon_HoldsMail(&m));
    }
    if (!Failures) puts("trade pk2: ok");
    return Failures != 0;
}
