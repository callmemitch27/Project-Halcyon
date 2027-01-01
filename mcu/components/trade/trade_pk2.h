// trade_pk2.h: one Pokemon as a .pk2 file, the form other tools use for Gen 2
// (international, 73 bytes: count, species, end mark, data, trainer, nickname).
// Portable C, host-tested (tests/host/trade_pk2_test.c).
// Released under the GNU General Public License v3.0.
#pragma once

#include "trade_wire.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { kTradePk2_Len = 1 + 1 + 1 + kTrade_DataLen + 2 * kTrade_NameLen, kTradePk2_TextSize = 2 * kTrade_NameLen };

typedef enum {
    kTradePk2_Ok = 0,
    kTradePk2_Size,
    kTradePk2_Form,                     // not one Pokemon
    kTradePk2_NoStats,
    kTradePk2_Mail,                     // a file has no room for the letter
    kTradePk2_Bad,                      // a value the game would not have
} TradePk2_t;

TradePk2_t TradePk2_Read(const uint8_t *file, unsigned len, TradeMon_t *out);
// A name of the game in plain ASCII; what ASCII does not have becomes "?".
void TradePk2_Text(const uint8_t name[kTrade_NameLen], char out[kTradePk2_TextSize]);
void TradePk2_Write(const TradeMon_t *m, uint8_t out[kTradePk2_Len]);

#ifdef __cplusplus
}
#endif
