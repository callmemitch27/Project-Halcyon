// trade_wire.h: a Pokemon Crystal party as data, the checks it must pass
// before it is sent, and the blocks the game exchanges in the Trade Center.
// Portable C, host-tested (tests/host/trade_wire_test.c). Sizes, order and
// reserved bytes were read from the pret/pokecrystal disassembly (cd787f9) and
// used as facts; this is an original implementation.
// See docs/superpowers/specs/2026-12-31-trade-partner-design.md.
// Released under the GNU General Public License v3.0.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    kTrade_PartyMax = 6,
    kTrade_NameLen = 11,                // 10 characters and the end mark
    kTrade_DataLen = 48,
    kTrade_MailTextLen = 33,
    kTrade_MailInfoLen = 14,
    kTrade_MailLen = kTrade_MailTextLen + kTrade_MailInfoLen,

    kTrade_NameEnd = 0x50,
    kTrade_Egg = 0xFD,                  // in the party's list, in place of the species
    kTrade_Species = 251,
    kTrade_Moves = 251,

    // Bytes with a meaning of their own on the cable.
    kTradeByte_Preamble = 0xFD,
    kTradeByte_NoData = 0xFE,
    kTradeByte_Patched = 0xFF,          // stands for a patched FE, and ends a patch list
    kTradeByte_MailPreamble = 0x20,
    kTradeByte_MailPatched = 0x21,      // stands for FE in a letter's text

    kTradeWire_SeedLen = 17,
    kTradeWire_SeedPreamble = 7,
    kTradeWire_PartyLen = 450,
    kTradeWire_PatchLen = 200,
    kTradeWire_MailLen = 390,
};

// Where things are in a Pokemon's 48 bytes. Two-byte values are big-endian.
enum {
    kTradeData_Species = 0,
    kTradeData_Item = 1,
    kTradeData_Moves = 2,               // 4
    kTradeData_Id = 6,                  // 2
    kTradeData_Exp = 8,                 // 3
    kTradeData_StatExp = 11,            // 5 x 2
    kTradeData_Dvs = 21,                // 2
    kTradeData_Pp = 23,                 // 4
    kTradeData_Happiness = 27,
    kTradeData_Pokerus = 28,
    kTradeData_Caught = 29,             // 2
    kTradeData_Level = 31,
    kTradeData_Status = 32,
    kTradeData_Hp = 34,
    kTradeData_MaxHp = 36,
    kTradeData_Stats = 38,              // attack, defence, speed, special attack, special defence
};

typedef struct {
    uint8_t listed;                     // the species, or kTrade_Egg
    uint8_t data[kTrade_DataLen];
    uint8_t ot[kTrade_NameLen];
    uint8_t nick[kTrade_NameLen];
    uint8_t mail[kTrade_MailLen];       // text, then author, language, author ID, species, kind
} TradeMon_t;

typedef struct {
    uint8_t name[kTrade_NameLen];       // the trainer
    uint8_t id[2];
    uint8_t count;
    TradeMon_t mon[kTrade_PartyMax];
} TradeParty_t;

typedef struct {
    uint8_t party[kTradeWire_PartyLen];
    uint8_t patch[kTradeWire_PatchLen];
    uint8_t mail[kTradeWire_MailLen];
} TradeWire_t;

typedef enum {
    kTradeCheck_Ok = 0,
    kTradeCheck_Count,
    kTradeCheck_Name,                   // a name that is empty, does not end or is not in the English set
    kTradeCheck_Species,
    kTradeCheck_Item,
    kTradeCheck_Moves,
    kTradeCheck_Level,
    kTradeCheck_Hp,
    kTradeCheck_Stats,
    kTradeCheck_Mail,
} TradeCheck_t;

// Not checked here: the level against the experience, which needs species data.
TradeCheck_t TradeMon_Check(const TradeMon_t *m);
TradeCheck_t TradeParty_Check(const TradeParty_t *p);
bool TradeMon_HoldsMail(const TradeMon_t *m);

// One level 5 Ditto, for when there is nothing to offer.
void TradeParty_Placeholder(TradeParty_t *p);

// The blocks as the game would send them for this party. False if the party
// fails its check or has too many FE bytes for the patch lists.
bool TradeWire_Encode(const TradeParty_t *p, TradeWire_t *w);
// A party from blocks the game sent, read by the game's own rules. False if
// they are not framed as they should be. The party itself is not checked.
bool TradeWire_Decode(const TradeWire_t *w, TradeParty_t *p);

#ifdef __cplusplus
}
#endif
