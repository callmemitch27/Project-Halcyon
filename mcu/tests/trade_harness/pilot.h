/* pilot.h: plays the parts of Pokemon Crystal that lead to a trade, by reading
 * the game's memory and pressing its buttons. Every step has a time limit.
 * Released under the GNU General Public License v3.0. */
#pragma once
#include "emu.h"

/* Upstairs in any Pokemon Center, and the Trade Center. */
enum { kMap_Upstairs = 1, kMap_TradeCenter = 2, kMapGroup_CableClub = 20 };

typedef enum { kSaveAsk_Yes, kSaveAsk_No } SaveAsk_t;
typedef enum { kVisit_InRoom, kVisit_Refused, kVisit_Stuck } Visit_t;
typedef enum { kConsole_Menu, kConsole_NoLink, kConsole_Stuck } Console_t;

bool Pilot_Continue(Emu_t *e);                          /* from power-on to walking */
bool Pilot_ToAttendant(Emu_t *e);
Visit_t Pilot_Talk(Emu_t *e, SaveAsk_t save);           /* through to the room, or back to walking */
bool Pilot_ToConsole(Emu_t *e);                         /* sits down and starts it */
Console_t Pilot_UseConsole(Emu_t *e);                   /* and waits for the menu */
bool Pilot_Pick(Emu_t *e, int slot);                    /* up to "TRADE" being chosen */
bool Pilot_LastQuestion(Emu_t *e, bool yes);
bool Pilot_BackAtMenu(Emu_t *e, unsigned limit_ms);
bool Pilot_Cancel(Emu_t *e);                            /* and back to walking in the room */
bool Pilot_LeaveRoom(Emu_t *e);
bool Pilot_Walking(const Emu_t *e);                     /* the player can move */

/* The game's party in memory, or in a save (main copy or backup). */
bool Game_Party(const Emu_t *e, TradeParty_t *out);
/* Takes the held item away. */
void Game_TakeItem(Emu_t *e, int slot);
bool Save_Party(const uint8_t save[kEmu_SaveLen], bool backup, TradeParty_t *out);
void Save_Letters(const uint8_t save[kEmu_SaveLen], bool backup, TradeParty_t *p);
/* NULL if the save can be used, else what is wrong with it. */
const char *Save_Problem(const uint8_t save[kEmu_SaveLen]);

/* Where the game is, for a report. show_text adds the text on screen, which
 * can hold the player's and Pokemon's names. */
void Pilot_Describe(const Emu_t *e, char *out, size_t len, bool show_text);
