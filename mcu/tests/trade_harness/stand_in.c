/* stand_in.c: see stand_in.h. Released under the GNU General Public License v3.0. */
#include <string.h>
#include "stand_in.h"
#include "../host/trade_test_mon.h"

void StandIn_Save(uint8_t save[kEmu_SaveLen], uint8_t fault)
{
    TradeParty_t p = TestParty("PLAYER", 10, 4);
    TestGiveMail(&p.mon[1]);
    p.mon[0].data[kTradeData_Status] = 8;       /* poisoned */
    p.mon[2].data[kTradeData_Pokerus] = 0x13;   /* active */
    p.mon[3].data[kTradeData_StatExp] = kTradeByte_NoData;
    memset(save, 0, kEmu_SaveLen);
    save[0x0300] = fault;
    save[0x2008] = 99; save[0x2D0F] = 127;
    save[0x2843] = 20; save[0x2844] = 1; save[0x2845] = 6; save[0x2846] = 4;
    memset(save + 0x0600, 0x81, 3 * kTrade_MailLen);  /* letters moved, and then not saved */
    static const int kPlayer[2] = {0x2009, 0x1209}, kParty[2] = {0x2865, 0x1A65};
    for (int c = 0; c < 2; c++)
    {
        uint8_t *at = save + kParty[c];
        memcpy(save + kPlayer[c], p.id, 2);
        memcpy(save + kPlayer[c] + 2, p.name, kTrade_NameLen);
        at[0] = p.count;
        at[1 + p.count] = 0xFF;
        for (int i = 0; i < p.count; i++)
        {
            at[1 + i] = p.mon[i].listed;
            memcpy(at + 8 + i * kTrade_DataLen, p.mon[i].data, kTrade_DataLen);
            memcpy(at + 296 + i * kTrade_NameLen, p.mon[i].ot, kTrade_NameLen);
            memcpy(at + 362 + i * kTrade_NameLen, p.mon[i].nick, kTrade_NameLen);
            if (TradeMon_HoldsMail(&p.mon[i])) memcpy(save + 0x071A + i * kTrade_MailLen, p.mon[i].mail, kTrade_MailLen);
        }
    }
}
