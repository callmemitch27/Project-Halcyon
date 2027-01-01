/* emu.h: a Game Boy Color (SameBoy's core) with the trade partner on its link
 * port, through a copy of the FPGA bridge's behaviour (link.v). Part of the
 * desktop trade harness; nothing here runs on a Chromatic.
 * Released under the GNU General Public License v3.0. */
#pragma once
#include <stddef.h>
#include "trade_deal.h"

enum { kEmu_SaveLen = 0x8000, kEmu_W = 160, kEmu_H = 144 };

/* Same order as SameBoy's GB_key_t. */
enum { kKey_Right, kKey_Left, kKey_Up, kKey_Down, kKey_A, kKey_B, kKey_Select, kKey_Start, kKey_Count };

typedef struct Emu Emu_t;

/* What the partner does. Set before Emu_Run; may be changed at any time. */
typedef struct {
    TradeParty_t offer;
    uint8_t slot;                       /* which Pokemon it gives */
    bool yes;                           /* its answer at the last question */
    bool use_deal;                      /* decide as the Chromatic does (trade_deal.c), from `want` */
    TradeChoice_t want, then;           /* `then` takes its place when it has been given */
    bool safety;                        /* keep a copy of what is given away */
    TradeDeal_t deal;
    TradeMon_t copy;                    /* the safety copy */
    int copies;
    /* What it saw. */
    int asked, traded;
    bool game_party_ok;                 /* the game's party arrived and passed its check */
    TradeParty_t game_party;
} Partner_t;

/* The ROM is copied. The save is only read: 32 KB, a clock after it is ignored. */
Emu_t *Emu_New(const uint8_t *rom, size_t rom_len, const uint8_t *save, size_t save_len);
void Emu_Free(Emu_t *e);
Partner_t *Emu_Partner(Emu_t *e);
void Emu_PartnerOn(Emu_t *e, bool on);
TradeLinkState_t Emu_PartnerState(const Emu_t *e);
void Emu_Latency(Emu_t *e, unsigned ms);    /* each way between FPGA and ESP32 */

void Emu_Run(Emu_t *e, unsigned ms);
uint32_t Emu_Ms(const Emu_t *e);
void Emu_Key(Emu_t *e, int key, bool down);
/* A byte of the game's memory: C000 to CFFF, D000 to DFFF in bank 1, or FF80 up. */
uint8_t Emu_Peek(const Emu_t *e, uint16_t at);
void Emu_Poke(Emu_t *e, uint16_t at, uint8_t v);      /* C000 to DFFF */
void Emu_Save(Emu_t *e, uint8_t out[kEmu_SaveLen]);
const uint32_t *Emu_Screen(Emu_t *e);   /* kEmu_W x kEmu_H, bytes R G B 255 */

/* Called about 15 times a second of game time, for showing the screen. */
extern void (*Emu_OnFrame)(Emu_t *e);
