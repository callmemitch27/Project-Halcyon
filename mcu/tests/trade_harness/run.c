/* run.c: see run.h. Released under the GNU General Public License v3.0. */
#include <stdio.h>
#include <string.h>
#include "pilot.h"
#include "run.h"
#include "trade_data.h"
#include "trade_make.h"

typedef struct {
    const uint8_t *rom;
    size_t rom_len;
    const uint8_t *save;
    Emu_t *e;
    Say_t say;
    bool evolves;                       /* the real game; the stand-in does not evolve anything */
    int give;                           /* the slot the player trades away */
    TradeParty_t before;                /* the player's party, letters included */
} Run_t;

/* ------------------------------------------------------------ what the partner offers */

static void Name(uint8_t *out, const char *capitals)
{
    memset(out, kTrade_NameEnd, kTrade_NameLen);
    for (int i = 0; capitals[i]; i++) out[i] = (uint8_t)(0x80 + (capitals[i] - 'A'));
}

/* Three made-up Ditto, each hard to send in its own way: one plain, one full of
 * the byte FE that the cable can not carry as it is, one with a letter. */
void Run_Offer(TradeParty_t *p)
{
    TradeParty_Placeholder(p);
    p->count = 3;
    p->mon[1] = p->mon[2] = p->mon[0];
    TradeMon_t *patched = &p->mon[1], *letter = &p->mon[2];
    memset(&patched->data[kTradeData_StatExp], kTradeByte_NoData, 10);
    patched->data[kTradeData_Id] = patched->data[kTradeData_Id + 1] = kTradeByte_NoData;
    Name(patched->nick, "PATCHED");
    letter->data[kTradeData_Item] = 0xB5;
    memset(letter->mail, kTrade_NameEnd, kTrade_MailTextLen);
    for (int i = 0; i < 12; i++) letter->mail[i] = (uint8_t)(0xA0 + i);
    memset(&letter->mail[kTrade_MailTextLen], 0, kTrade_MailInfoLen);
    memcpy(&letter->mail[kTrade_MailTextLen], letter->ot, 8);
    letter->mail[45] = letter->data[kTradeData_Species];
    letter->mail[46] = 0xB5;
    Name(letter->nick, "LETTER");
}

/* ------------------------------------------------------------ checks */

static bool Fail(Run_t *r, const char *what)
{
    static char text[1200];
    snprintf(text, sizeof(text), "  FAILED: %s", what);
    r->say(text);
    if (r->e)
    {
        Pilot_Describe(r->e, text, sizeof(text), true);
        r->say(text);
    }
    return false;
}
#define NEED(ok, what) do { if (!(ok)) return Fail(r, what); } while (0)

static bool SameMon(const TradeMon_t *a, const TradeMon_t *b, bool letters)
{
    TradeMon_t x = *a, y = *b;
    x.data[kTradeData_Happiness] = y.data[kTradeData_Happiness] = 0;    /* the game changes it */
    x.data[kTradeData_Pokerus] &= 0xF0; y.data[kTradeData_Pokerus] &= 0xF0;         /* days left */
    if (x.listed != y.listed || memcmp(x.data, y.data, sizeof(x.data)) != 0) return false;
    for (int i = 0; i < kTrade_NameLen; i++) { if (x.ot[i] != y.ot[i]) return false; if (x.ot[i] == kTrade_NameEnd) break; }
    for (int i = 0; i < kTrade_NameLen; i++) { if (x.nick[i] != y.nick[i]) return false; if (x.nick[i] == kTrade_NameEnd) break; }
    return !letters || !TradeMon_HoldsMail(a) || memcmp(a->mail, b->mail, kTrade_MailLen) == 0;
}
static bool SameParty(const TradeParty_t *a, const TradeParty_t *b, bool letters)
{
    if (a->count != b->count) return false;
    for (int i = 0; i < a->count; i++) if (!SameMon(&a->mon[i], &b->mon[i], letters)) return false;
    return true;
}
/* The player's party after giving one Pokemon and getting another. */
static void Swap(TradeParty_t *p, int give, const TradeMon_t *get)
{
    for (int i = give; i + 1 < p->count; i++) p->mon[i] = p->mon[i + 1];
    p->mon[p->count - 1] = *get;
}

/* The party in memory and in both copies in the save, then the save loaded in a
 * console that has just been switched on. */
static bool CheckEverywhere(Run_t *r, const TradeParty_t *want)
{
    static uint8_t save[kEmu_SaveLen];
    TradeParty_t got;
    NEED(Game_Party(r->e, &got) && SameParty(&got, want, false), "the party in the game is not the expected one");
    Emu_Save(r->e, save);
    NEED(Save_Party(save, false, &got) && SameParty(&got, want, true), "the party in the save is not the expected one");
    NEED(Save_Party(save, true, &got) && SameParty(&got, want, true), "the party in the save's backup copy is not the expected one");
    Emu_Free(r->e);
    r->e = Emu_New(r->rom, r->rom_len, save, sizeof(save));
    NEED(Pilot_Continue(r->e), "the save does not load again");
    NEED(Game_Party(r->e, &got) && SameParty(&got, want, false), "the party is different after loading the save again");
    return true;
}

/* ------------------------------------------------------------ steps shared by the scenarios */

static bool Begin(Run_t *r)
{
    r->e = Emu_New(r->rom, r->rom_len, r->save, kEmu_SaveLen);
    if (!r->e) return Fail(r, "not enough memory");
    Run_Offer(&Emu_Partner(r->e)->offer);
    Emu_Partner(r->e)->yes = true;
    NEED(Pilot_Continue(r->e), "the game does not get from the title screen to walking");
    TradeParty_t now;
    NEED(Save_Party(r->save, false, &r->before) && Game_Party(r->e, &now), "the party can not be read");
    NEED(SameParty(&now, &r->before, false), "the party in the game is not the one in the save");
    NEED(Pilot_ToAttendant(r->e), "the player does not get to the trade attendant (the left one)");
    /* What the trades are compared with: the party as it is here, since poison
     * and eggs count steps, with the letters the game brought back. */
    static uint8_t live[kEmu_SaveLen];
    Emu_Save(r->e, live);
    NEED(Game_Party(r->e, &r->before), "the party can not be read");
    Save_Letters(live, false, &r->before);
    now = r->before;
    /* Give the last Pokemon that leaves an able one behind. */
    int able = 0;
    r->give = -1;
    for (int i = 0; i < now.count; i++)
        if (now.mon[i].listed != kTrade_Egg && (now.mon[i].data[kTradeData_Hp] | now.mon[i].data[kTradeData_Hp + 1])) { able++; r->give = i; }
    NEED(able >= 2, "the party needs two able Pokemon");
    return true;
}
static bool ToRoom(Run_t *r)
{
    NEED(Pilot_ToAttendant(r->e), "the player does not get to the trade attendant");
    NEED(Pilot_Talk(r->e, kSaveAsk_Yes) == kVisit_InRoom, "the attendant does not let the player into the trade room (has Professor Elm been given the Mystery Egg?)");
    return true;
}
static bool ToMenu(Run_t *r)
{
    if (!ToRoom(r)) return false;
    NEED(Pilot_UseConsole(r->e) == kConsole_Menu, "the trade menu does not appear");
    const Partner_t *p = Emu_Partner(r->e);
    NEED(p->game_party_ok, "the partner did not get a valid party from the game");
    NEED(SameParty(&p->game_party, &r->before, true), "the partner got a party that is not the player's");
    return true;
}
static bool TradeOnce(Run_t *r, TradeParty_t *want, int partner_slot)
{
    Partner_t *p = Emu_Partner(r->e);
    const int traded = p->traded;
    p->slot = (uint8_t)partner_slot;
    NEED(Pilot_Pick(r->e, r->give), "the player can not pick a Pokemon");
    NEED(Pilot_LastQuestion(r->e, true), "the last question does not appear");
    NEED(Pilot_BackAtMenu(r->e, 240000), "the game does not come back to the menu after the trade");
    NEED(p->traded == traded + 1, "the partner did not see the trade finish");
    Swap(want, r->give, &p->offer.mon[partner_slot]);
    return true;
}
static bool LeaveRoom(Run_t *r)
{
    NEED(Pilot_LeaveRoom(r->e), "the player can not leave the trade room");
    return true;
}
static bool Leave(Run_t *r)
{
    NEED(Pilot_Cancel(r->e), "Cancel does not bring the player back to the room");
    return LeaveRoom(r);
}

/* ------------------------------------------------------------ the scenarios */

static bool TradeWith(Run_t *r, int partner_slot, unsigned latency)
{
    if (!Begin(r)) return false;
    TradeParty_t want = r->before;
    Emu_Latency(r->e, latency);
    Emu_PartnerOn(r->e, true);
    return ToMenu(r) && TradeOnce(r, &want, partner_slot) && Leave(r) && CheckEverywhere(r, &want);
}
static bool OneTrade(Run_t *r) { return TradeWith(r, 0, 2); }
static bool SlowTrade(Run_t *r) { return TradeWith(r, 1, 12); }

static bool ThreeTrades(Run_t *r)
{
    if (!Begin(r)) return false;
    TradeParty_t want = r->before;
    Emu_PartnerOn(r->e, true);
    if (!ToMenu(r)) return false;
    for (int i = 0; i < 3; i++) if (!TradeOnce(r, &want, i)) return false;
    return Leave(r) && CheckEverywhere(r, &want);
}

static bool Refusal(Run_t *r)
{
    if (!Begin(r)) return false;
    Partner_t *p = Emu_Partner(r->e);
    p->yes = false;
    Emu_PartnerOn(r->e, true);
    if (!ToMenu(r)) return false;
    NEED(Pilot_Pick(r->e, r->give) && Pilot_LastQuestion(r->e, true), "the last question does not appear");
    NEED(Pilot_BackAtMenu(r->e, 60000), "the game does not come back to the menu after the partner's refusal");
    NEED(p->asked == 1 && p->traded == 0, "the trade was not refused");
    return Leave(r) && CheckEverywhere(r, &r->before);
}

static bool PlayerSaysNo(Run_t *r)
{
    if (!Begin(r)) return false;
    Partner_t *p = Emu_Partner(r->e);
    TradeParty_t want = r->before;
    Emu_PartnerOn(r->e, true);
    if (!ToMenu(r)) return false;
    NEED(Pilot_Pick(r->e, r->give) && Pilot_LastQuestion(r->e, false), "the last question does not appear");
    NEED(Pilot_BackAtMenu(r->e, 60000), "the game does not come back to the menu after No");
    NEED(p->asked == 0 && p->traded == 0, "a trade happened although the player said No");
    return TradeOnce(r, &want, 2) && Leave(r) && CheckEverywhere(r, &want);
}

static bool CancelAndReturn(Run_t *r)
{
    if (!Begin(r)) return false;
    TradeParty_t want = r->before;
    Emu_PartnerOn(r->e, true);
    if (!ToMenu(r) || !Leave(r)) return false;
    Emu_Run(r->e, 3000);
    return ToMenu(r) && TradeOnce(r, &want, 0) && Leave(r) && CheckEverywhere(r, &want);
}

static bool NoToSaving(Run_t *r)
{
    if (!Begin(r)) return false;
    TradeParty_t want = r->before;
    Emu_PartnerOn(r->e, true);
    NEED(Pilot_Talk(r->e, kSaveAsk_No) == kVisit_Refused, "the attendant does not accept No to saving");
    Emu_Run(r->e, 5000);
    return ToMenu(r) && TradeOnce(r, &want, 0) && Leave(r) && CheckEverywhere(r, &want);
}

static bool PartnerOff(Run_t *r)
{
    if (!Begin(r)) return false;
    NEED(Pilot_Talk(r->e, kSaveAsk_Yes) == kVisit_Refused, "with the partner off, the attendant does not give up");
    Emu_PartnerOn(r->e, true);
    return ToMenu(r) && Leave(r) && CheckEverywhere(r, &r->before);
}

static bool OffInRoom(Run_t *r)
{
    if (!Begin(r)) return false;
    Emu_PartnerOn(r->e, true);
    if (!ToRoom(r)) return false;
    Emu_PartnerOn(r->e, false);
    Emu_Run(r->e, 1000);
    NEED(Emu_PartnerState(r->e) == kTradeLink_Off, "the partner did not turn off");
    NEED(Pilot_UseConsole(r->e) == kConsole_NoLink, "with the partner gone, the console does not give up");
    return LeaveRoom(r) && CheckEverywhere(r, &r->before);
}

/* Switched off at three moments: parties on the way, menu, and the animation,
 * when the game has not saved yet. */
static bool PowerCut(Run_t *r)
{
    static uint8_t save[kEmu_SaveLen];
    for (int at = 0; at < 3; at++)
    {
        Emu_Free(r->e);
        r->e = NULL;
        if (!Begin(r)) return false;
        Emu_PartnerOn(r->e, true);
        if (at == 0)
        {
            if (!ToRoom(r)) return false;
            NEED(Pilot_ToConsole(r->e), "the console does not start");
            unsigned ms = 0;
            while (Emu_PartnerState(r->e) != kTradeLink_Exchanging && ms < 30000) { Emu_Run(r->e, 50); ms += 50; }
            NEED(ms < 30000, "the parties are not exchanged");
            Emu_Run(r->e, 1500);
        }
        else
        {
            if (!ToMenu(r)) return false;
            if (at == 2)
            {
                NEED(Pilot_Pick(r->e, r->give) && Pilot_LastQuestion(r->e, true), "the last question does not appear");
                Emu_Run(r->e, 8000);
            }
        }
        Emu_Save(r->e, save);
        Emu_Free(r->e);
        r->e = Emu_New(r->rom, r->rom_len, save, sizeof(save));
        TradeParty_t got;
        NEED(Pilot_Continue(r->e), "the save does not load after the power was cut");
        NEED(Game_Party(r->e, &got) && SameParty(&got, &r->before, false), "the party changed although the power was cut");
        Run_Offer(&Emu_Partner(r->e)->offer);
        Emu_Partner(r->e)->yes = true;
    }
    return true;
}

/* ---- deciding as the Chromatic does */

static bool PickAndTrade(Run_t *r, int give)
{
    Partner_t *p = Emu_Partner(r->e);
    const int traded = p->traded;
    NEED(Pilot_Pick(r->e, give) && Pilot_LastQuestion(r->e, true), "the last question does not appear");
    NEED(Pilot_BackAtMenu(r->e, 240000), "the game does not come back to the menu after the trade");
    NEED(p->traded == traded + 1, "the partner did not trade");
    return true;
}
/* Goes in, and the partner refuses whatever is offered the first time. */
static bool FirstVisit(Run_t *r, TradeNote_t why)
{
    Partner_t *p = Emu_Partner(r->e);
    const int traded = p->traded;
    if (!ToRoom(r)) return false;
    NEED(Pilot_UseConsole(r->e) == kConsole_Menu, "the trade menu does not appear");
    NEED(p->deal.note == why, "the partner does not say why it has nothing to give yet");
    NEED(Pilot_Pick(r->e, r->give), "the player can not pick a Pokemon");
    NEED(Pilot_BackAtMenu(r->e, 60000), "the game does not come back to the menu after the partner's refusal");
    NEED(p->traded == traded, "the partner traded although it should not");
    NEED(Pilot_Cancel(r->e), "Cancel does not bring the player back to the room");
    NEED(Pilot_UseConsole(r->e) == kConsole_Menu, "the trade menu does not appear the second time");
    return true;
}

static bool OwnParty(Run_t *r)
{
    if (!Begin(r)) return false;
    TradeParty_t want = r->before;
    Partner_t *p = Emu_Partner(r->e);
    p->use_deal = true;
    p->want = (TradeChoice_t){.own = true};
    Emu_PartnerOn(r->e, true);
    if (!FirstVisit(r, kTradeNote_Copied)) return false;
    for (int i = 0; i < 2; i++)         /* the second time, the one that just came back */
    {
        const int give = i ? want.count - 1 : r->give;
        const TradeMon_t m = want.mon[give];
        if (r->evolves && TradeMake_BecomesOnTrade(m.data[kTradeData_Species], m.data[kTradeData_Item]))
        {
            r->say("  (that Pokemon evolves when traded: this scenario needs one that does not)");
            return false;
        }
        if (!PickAndTrade(r, give)) return false;
        Swap(&want, give, &m);
    }
    return Leave(r) && CheckEverywhere(r, &want);
}

/* A level at which the evolved form learns nothing, which would ask a question. */
static uint8_t QuietLevel(uint8_t species, uint8_t becomes, unsigned level)
{
    const unsigned least = TradeMake_MinLevel(species);
    if (level < least) level = least;
    for (;; level++)
    {
        const uint8_t *at = &TradeData_Life[TradeData_Species[becomes - 1].life];
        while (*at) at += 3;
        for (at++; *at && *at != level; at += 2) { }
        if (!*at) return (uint8_t)level;
    }
}

/* What is sent, and what the player must have afterwards: made by the same
 * rules, so that the game's own sums on evolving are the judge of ours. */
static bool Made(Run_t *r, int n, TradeMon_t *send, TradeMon_t *get)
{
    static const uint8_t which[10][2] = {{64, 0}, {67, 0}, {75, 0}, {93, 0}, {61, 0x52}, {79, 0x52}, {95, 0x8F}, {123, 0x8F}, {117, 0x97}, {137, 0xAC}};
    TradeRecipe_t x = {.species = which[n][0], .item = which[n][1], .stats = n % 3 == 1 ? kTradeStats_Best : kTradeStats_Random, .shiny = n % 3 == 2};
    const uint8_t becomes = TradeMake_BecomesOnTrade(x.species, x.item);
    const uint32_t random = 0x9E3779B9u * (uint32_t)(n + 3);
    NEED(becomes, "the species does not evolve by trade");
    x.level = QuietLevel(x.species, becomes, 12u + 9u * (unsigned)n);
    TradeMake_DefaultMoves(x.species, x.level, x.moves);
    NEED(TradeMake_Build(&x, random, send), "the Pokemon can not be made");
    *get = *send;
    if (!r->evolves) return true;
    x.species = becomes;
    x.item = 0;
    NEED(TradeMake_Build(&x, random, get), "the evolved Pokemon can not be made");
    return true;
}

static bool Evolutions(Run_t *r)
{
    TradeMon_t send, get, next, next_get;
    if (!Begin(r)) return false;
    TradeParty_t want = r->before, got;
    Partner_t *p = Emu_Partner(r->e);
    p->use_deal = true;
    if (!Made(r, 0, &send, &get)) return false;
    p->want = (TradeChoice_t){.ready = true, .safety = !TradeMon_HoldsMail(&want.mon[r->give]), .mon = send};
    Emu_PartnerOn(r->e, true);
    if (!ToMenu(r)) return false;
    for (int n = 0; n < 10; n++)
    {
        memset(&p->then, 0, sizeof(p->then));
        if (n < 9)
        {
            if (!Made(r, n + 1, &next, &next_get)) return false;
            p->then = (TradeChoice_t){.ready = true, .safety = !TradeMon_HoldsMail(&want.mon[n + 1 < 10 && r->give + 1 < want.count ? r->give + 1 : r->give]), .mon = next};
        }
        const TradeMon_t gone = want.mon[r->give];
        const int copies = p->copies;
        const bool safe = p->want.safety;
        if (!PickAndTrade(r, r->give)) return false;
        NEED(p->copies == copies + safe && (!safe || SameMon(&p->copy, &gone, false)), "the safety copy is not the Pokemon that was given away");
        Swap(&want, r->give, &get);
        if (!Game_Party(r->e, &got) || !SameParty(&got, &want, false))
        {
            static char text[200];
            char name[kTradeMake_NameSize];
            TradeMake_Name(get.listed, name);
            const TradeMon_t *m = &got.mon[want.count - 1];
            int at = snprintf(text, sizeof(text), "  expected %s (%d), species %d now; bytes that differ:", name, get.listed, m->listed);
            for (int i = 0; i < kTrade_DataLen && at < 180; i++)
                if (m->data[i] != get.data[i]) at += snprintf(text + at, sizeof(text) - (size_t)at, " %d:%d/%d", i, m->data[i], get.data[i]);
            r->say(text);
            return Fail(r, "the received Pokemon is not as the rules say");
        }
        send = next; get = next_get;
    }
    return Leave(r) && CheckEverywhere(r, &want);
}

/* The Everstone keeps it as it is. Without it, trading it with oneself does it. */
static bool Everstone(Run_t *r)
{
    TradeMon_t send, get;
    if (!Begin(r) || !Made(r, 1, &send, &get)) return false;
    TradeParty_t want = r->before;
    Partner_t *p = Emu_Partner(r->e);
    send.data[kTradeData_Item] = 0x70;
    p->use_deal = true;
    p->want = (TradeChoice_t){.ready = true, .mon = send};
    Emu_PartnerOn(r->e, true);
    if (!ToMenu(r) || !PickAndTrade(r, r->give)) return false;
    Swap(&want, r->give, &send);
    if (!Leave(r) || !CheckEverywhere(r, &want)) return false;

    /* A new console: the partner starts afresh as well. */
    p = Emu_Partner(r->e);
    p->use_deal = true;
    p->want = (TradeChoice_t){.own = true};
    const int last = want.count - 1;
    Game_TakeItem(r->e, last);
    want.mon[last].data[kTradeData_Item] = 0;
    r->give = last;
    Emu_PartnerOn(r->e, true);
    if (!FirstVisit(r, kTradeNote_Copied) || !PickAndTrade(r, last)) return false;
    Swap(&want, last, &get);
    return Leave(r) && CheckEverywhere(r, &want);
}

static bool AsPlayer(Run_t *r)
{
    TradeMon_t send, get;
    if (!Begin(r) || !Made(r, 6, &send, &get)) return false;
    TradeParty_t want = r->before;
    Partner_t *p = Emu_Partner(r->e);
    p->use_deal = true;
    p->want = (TradeChoice_t){.ready = true, .as_player = true, .mon = send};
    Emu_PartnerOn(r->e, true);
    if (!FirstVisit(r, kTradeNote_Trainer) || !PickAndTrade(r, r->give)) return false;
    memcpy(get.ot, want.name, kTrade_NameLen);
    memcpy(&get.data[kTradeData_Id], want.id, 2);
    Swap(&want, r->give, &get);
    return Leave(r) && CheckEverywhere(r, &want);
}

static const struct { const char *name; bool (*run)(Run_t *r); } kScenarios[] = {
    {"one trade, then load the save again", OneTrade},
    {"three trades in a row", ThreeTrades},
    {"the partner refuses", Refusal},
    {"the player says no, then trades", PlayerSaysNo},
    {"cancel, leave, come back and trade", CancelAndReturn},
    {"no to saving, then trade", NoToSaving},
    {"partner off, then on", PartnerOff},
    {"partner turned off in the trade room", OffInRoom},
    {"power cut during the exchange, at the menu and in the animation", PowerCut},
    {"one trade over a slow link", SlowTrade},
    {"My own: the player's party, copied and traded back twice", OwnParty},
    {"Created: all ten that evolve when traded, against the game's own sums", Evolutions},
    {"Created with an Everstone, then evolved by trading it with oneself", Everstone},
    {"Created with the player as its trainer", AsPlayer},
};

int Run_Count(void) { return (int)(sizeof(kScenarios) / sizeof(kScenarios[0])); }
const char *Run_Name(int s) { return kScenarios[s].name; }

bool Run_Scenario(int s, const uint8_t *rom, size_t rom_len, const uint8_t save[kEmu_SaveLen], Say_t say)
{
    static Run_t r;
    memset(&r, 0, sizeof(r));
    r.evolves = rom_len < 0x150 || memcmp(&rom[0x134], "STANDIN", 7) != 0;
    r.rom = rom; r.rom_len = rom_len; r.save = save; r.say = say;
    const bool ok = kScenarios[s].run(&r);
    Emu_Free(r.e);
    return ok;
}

/* ------------------------------------------------------------ which game */

static uint32_t Rol(uint32_t v, int n) { return v << n | v >> (32 - n); }
static void Sha1(const uint8_t *d, size_t len, char hex[41])
{
    uint32_t h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
    const size_t total = (len + 9 + 63) / 64 * 64;
    for (size_t at = 0; at < total; at += 64)
    {
        uint32_t w[80];
        for (int i = 0; i < 16; i++)
        {
            w[i] = 0;
            for (int j = 0; j < 4; j++)
            {
                const size_t k = at + (size_t)(i * 4 + j);
                uint8_t b = k < len ? d[k] : k == len ? 0x80 : 0;
                if (k >= total - 8) b = (uint8_t)((uint64_t)len * 8 >> (8 * (total - 1 - k)));
                w[i] = w[i] << 8 | b;
            }
        }
        for (int i = 16; i < 80; i++) w[i] = Rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        uint32_t a = h[0], b = h[1], c = h[2], x = h[3], y = h[4];
        for (int i = 0; i < 80; i++)
        {
            const uint32_t f = i < 20 ? (b & c) | (~b & x) : i < 40 ? b ^ c ^ x : i < 60 ? (b & c) | (b & x) | (c & x) : b ^ c ^ x;
            const uint32_t k = i < 20 ? 0x5A827999 : i < 40 ? 0x6ED9EBA1 : i < 60 ? 0x8F1BBCDC : 0xCA62C1D6;
            const uint32_t t = Rol(a, 5) + f + y + k + w[i];
            y = x; x = c; c = Rol(b, 30); b = a; a = t;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += x; h[4] += y;
    }
    for (int i = 0; i < 5; i++) snprintf(hex + 8 * i, 9, "%08x", (unsigned)h[i]);
}

const char *Run_KnownRom(const uint8_t *rom, size_t len)
{
    char hex[41];
    Sha1(rom, len, hex);
    if (strcmp(hex, "f4cd194bdee0d04ca4eac29e09b8e4e9d818c133") == 0) return "Pokemon Crystal (English 1.0)";
    if (strcmp(hex, "f2f52230b536214ef7c9924f483392993e226cfb") == 0) return "Pokemon Crystal (English 1.1)";
    return NULL;
}
