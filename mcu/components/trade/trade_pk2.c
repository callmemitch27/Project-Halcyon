// trade_pk2.c: see trade_pk2.h. Released under the GNU General Public License v3.0.
#include "trade_pk2.h"
#ifdef TRADE_HAS_DATA
#include "trade_data.h"
#include "trade_make.h"
#endif

#include <string.h>

enum { kDataAt = 3, kOtAt = kDataAt + kTrade_DataLen, kNickAt = kOtAt + kTrade_NameLen };

static bool AllZero(const uint8_t *at, int n)
{
    while (n--) if (*at++) return false;
    return true;
}

// What the game can hold but never has: it stops at the first empty move, and
// draws no number over 999.
static bool Usual(const TradeMon_t *m)
{
    const uint8_t *d = m->data;
    for (int i = 0; i < 6; i++)
        if (d[kTradeData_MaxHp + 2 * i] * 256 + d[kTradeData_MaxHp + 2 * i + 1] > 999) return false;
    for (int i = 0; i < 4; i++)
    {
        const uint8_t move = d[kTradeData_Moves + i];
        if (!move && i < 3 && d[kTradeData_Moves + i + 1]) return false;
#ifdef TRADE_HAS_DATA
        if (!move) continue;
        const int full = TradeData_MovePp[move - 1], pp = d[kTradeData_Pp + i];
        if ((pp & 63) > full + full / 5 * (pp >> 6)) return false;      // each PP Up adds a fifth
#endif
    }
    return true;
}

TradePk2_t TradePk2_Read(const uint8_t *file, unsigned len, TradeMon_t *out)
{
    memset(out, 0, sizeof(*out));
    if (len != kTradePk2_Len) return kTradePk2_Size;
    if (file[0] != 1 || file[2] != 0xFF) return kTradePk2_Form;
    out->listed = file[1];
    memcpy(out->data, &file[kDataAt], kTrade_DataLen);
    memcpy(out->ot, &file[kOtAt], kTrade_NameLen);
    memcpy(out->nick, &file[kNickAt], kTrade_NameLen);
    if (AllZero(&out->data[kTradeData_MaxHp], 2 + 5 * 2)) return kTradePk2_NoStats;
    if (TradeMon_HoldsMail(out)) return kTradePk2_Mail;
    if (TradeMon_Check(out) != kTradeCheck_Ok || !Usual(out)) return kTradePk2_Bad;
#ifdef TRADE_HAS_DATA
    if (!TradeMake_ExpFits(out)) return kTradePk2_Bad;
#endif
    return kTradePk2_Ok;
}

void TradePk2_Write(const TradeMon_t *m, uint8_t out[kTradePk2_Len])
{
    out[0] = 1;
    out[1] = m->listed;
    out[2] = 0xFF;
    memcpy(&out[kDataAt], m->data, kTrade_DataLen);
    memcpy(&out[kOtAt], m->ot, kTrade_NameLen);
    memcpy(&out[kNickAt], m->nick, kTrade_NameLen);
}

void TradePk2_Text(const uint8_t name[kTrade_NameLen], char out[kTradePk2_TextSize])
{
    unsigned n = 0;
    for (int i = 0; i < kTrade_NameLen && name[i] != kTrade_NameEnd; i++)
    {
        const uint8_t c = name[i];
        if (c >= 0xD0 && c <= 0xD6) { out[n++] = '\''; out[n++] = "dlmrstv"[c - 0xD0]; }
        else if (c == 0xE1) { out[n++] = 'P'; out[n++] = 'K'; }
        else if (c == 0xE2) { out[n++] = 'M'; out[n++] = 'N'; }
        else if (c >= 0x80 && c <= 0x99) out[n++] = (char)('A' + (c - 0x80));
        else if (c >= 0xA0 && c <= 0xB9) out[n++] = (char)('a' + (c - 0xA0));
        else if (c >= 0x9A && c <= 0x9F) out[n++] = "():;[]"[c - 0x9A];
        else if (c >= 0xF6) out[n++] = (char)('0' + (c - 0xF6));
        else switch (c)
        {
        case 0x7F: out[n++] = ' '; break;
        case 0xE0: out[n++] = '\''; break;
        case 0xE3: out[n++] = '-'; break;
        case 0xE7: out[n++] = '!'; break;
        case 0xE8: case 0xF2: out[n++] = '.'; break;
        case 0xEA: out[n++] = 'e'; break;
        case 0xEF: out[n++] = 'm'; break;
        case 0xF3: out[n++] = '/'; break;
        case 0xF4: out[n++] = ','; break;
        case 0xF5: out[n++] = 'f'; break;
        default: out[n++] = '?'; break;
        }
    }
    out[n] = '\0';
}
