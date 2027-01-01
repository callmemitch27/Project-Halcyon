/* pilot.c: see pilot.h. The addresses are the same in English Crystal 1.0 and
 * 1.1. They were taken from the symbol files of pret/pokecrystal, as facts.
 * Released under the GNU General Public License v3.0. */
#include <stdio.h>
#include <string.h>
#include "pilot.h"

enum {
    wTilemap = 0xC4A0, kCols = 20, kRows = 18,
    wMonType = 0xCF5F, wMenuCursorY = 0xCFA9,
    wMapStatus = 0xD432, wScriptRunning = 0xD438,
    wPlayerDirection = 0xD4DE, wPlayerID = 0xD47B, wPlayerName = 0xD47D,
    wMapGroup = 0xDCB5, wMapNumber = 0xDCB6, wYCoord = 0xDCB7, wXCoord = 0xDCB8,
    wPartyCount = 0xDCD7,
    hSerialConnectionStatus = 0xFFCB,

    /* In the save file. */
    sMail = 0x0600, sBackupMail = 0x071A, sBackupPlayer = 0x1209, sBackupParty = 0x1A65,
    sCheck1 = 0x2008, sPlayer = 0x2009, sMapGroup = 0x2843, sParty = 0x2865, sCheck2 = 0x2D0F,

    kMapStatus_Handle = 2,
    kFace_Down = 0, kFace_Up = 4, kFace_Left = 8, kFace_Right = 12,
    kTile_Cursor = 0xED,
};

/* ------------------------------------------------------------ the screen */

static char Letter(uint8_t t)
{
    if (t >= 0x80 && t <= 0x99) return (char)('A' + t - 0x80);
    if (t >= 0xA0 && t <= 0xB9) return (char)('a' + t - 0xA0);
    if (t >= 0xF6) return (char)('0' + t - 0xF6);
    switch (t)
    {
        case 0x7F: return ' ';
        case 0xE6: return '?';
        case 0xE7: return '!';
        case 0xE8: return '.';
        case 0xEA: return 'e';
        case 0xED: return '>';
        case 0xEE: return 'v';
        case 0xF4: return ',';
        default: return '~';
    }
}
static uint8_t Tile(const Emu_t *e, int x, int y) { return Emu_Peek(e, (uint16_t)(wTilemap + y * kCols + x)); }
static void Row(const Emu_t *e, int y, char out[kCols + 1])
{
    for (int x = 0; x < kCols; x++) out[x] = Letter(Tile(e, x, y));
    out[kCols] = '\0';
}
static bool RowHas(const Emu_t *e, int y, const char *what)
{
    char row[kCols + 1];
    Row(e, y, row);
    return strstr(row, what) != NULL;
}
static bool Shown(const Emu_t *e, const char *what)
{
    for (int y = 0; y < kRows; y++) if (RowHas(e, y, what)) return true;
    return false;
}
static bool YesNoShown(const Emu_t *e)
{
    for (int y = 0; y + 2 < kRows; y++)
    {
        char a[kCols + 1], b[kCols + 1];
        Row(e, y, a); Row(e, y + 2, b);
        const char *yes = strstr(a, "YES");
        if (yes && strncmp(b + (yes - a), "NO", 2) == 0) return true;
    }
    return false;
}

/* ------------------------------------------------------------ buttons */

static void Tap(Emu_t *e, int key)
{
    Emu_Key(e, key, true);
    Emu_Run(e, 70);
    Emu_Key(e, key, false);
    Emu_Run(e, 130);
}

static bool OnMap(const Emu_t *e, int map)
{
    return Emu_Peek(e, wMapGroup) == kMapGroup_CableClub && Emu_Peek(e, wMapNumber) == map;
}
static bool Free(const Emu_t *e)
{
    return Emu_Peek(e, wMapStatus) == kMapStatus_Handle && Emu_Peek(e, wScriptRunning) == 0;
}
bool Pilot_Walking(const Emu_t *e) { return Free(e); }

/* Waits until the player has been free to move for a while. B closes whatever
 * text is open, and answers "no". */
static bool Settle(Emu_t *e, unsigned limit_ms)
{
    const uint32_t start = Emu_Ms(e);
    unsigned quiet = 0;
    while (Emu_Ms(e) - start < limit_ms)
    {
        if (Free(e)) { Emu_Run(e, 50); quiet += 50; if (quiet >= 700) return true; continue; }
        quiet = 0;
        Tap(e, kKey_B);
    }
    return false;
}

bool Pilot_Continue(Emu_t *e)
{
    /* START and A skip the opening. A takes CONTINUE, which is first in the
     * menu, and then the box about the save. After that nothing is pressed, so
     * that no button reaches the room, unless the game seems to wait for one. */
    bool menu = false;
    unsigned idle = 0;
    Emu_Run(e, 1500);
    for (int i = 0; !Free(e) && Emu_Ms(e) < 120000; i++)
    {
        const bool shown = Shown(e, "CONTINUE") || Shown(e, "BADGES");
        menu |= shown;
        idle = shown ? 0 : idle + 1;
        if (!menu) Tap(e, i % 4 == 0 ? kKey_Start : kKey_A);
        else if (shown || idle > 25) Tap(e, kKey_A);
        else Emu_Run(e, 200);
        Emu_Run(e, 200);
    }
    return Settle(e, 20000);
}

/* ------------------------------------------------------------ walking
 * The shortest way over tiles not yet found to be blocked. A step that does not
 * move the player marks that side of the tile, and the way is worked out again. */

enum { kSide = 32 };
typedef struct { bool blocked[kSide][kSide][4]; } Walls_t;
static const int kDx[4] = {0, 0, -1, 1}, kDy[4] = {1, -1, 0, 0};
static const int kDirKey[4] = {kKey_Down, kKey_Up, kKey_Left, kKey_Right};
static const uint8_t kDirFace[4] = {kFace_Down, kFace_Up, kFace_Left, kFace_Right};

static bool Inside(int x, int y) { return x >= 0 && y >= 0 && x < kSide && y < kSide; }
/* Doors of the upstairs room: stepping on one leaves it. */
static bool Door(int map, int x, int y)
{
    return map == kMap_Upstairs && ((x == 0 && y == 7) || y <= 2);
}

static int NextStep(const Walls_t *w, int map, int x, int y, int tx, int ty)
{
    static uint8_t first[kSide][kSide];
    int queue[kSide * kSide], head = 0, tail = 0;
    memset(first, 0, sizeof(first));
    first[y][x] = 9;
    queue[tail++] = y * kSide + x;
    while (head < tail)
    {
        const int cx = queue[head] % kSide, cy = queue[head] / kSide;
        head++;
        if (cx == tx && cy == ty) return first[cy][cx] - 1;
        for (int d = 0; d < 4; d++)
        {
            const int nx = cx + kDx[d], ny = cy + kDy[d];
            if (!Inside(nx, ny) || nx > 15 || ny > 7 || first[ny][nx] || w->blocked[cy][cx][d] || Door(map, nx, ny)) continue;
            first[ny][nx] = cx == x && cy == y ? (uint8_t)(d + 1) : first[cy][cx];
            queue[tail++] = ny * kSide + nx;
        }
    }
    return -1;
}

static bool WalkTo(Emu_t *e, int map, int tx, int ty)
{
    static Walls_t w;
    memset(&w, 0, sizeof(w));
    for (int steps = 0; steps < 300; steps++)
    {
        if (!Free(e) && !Settle(e, 15000)) return false;
        if (!OnMap(e, map)) return false;
        const int x = Emu_Peek(e, wXCoord), y = Emu_Peek(e, wYCoord);
        if (x == tx && y == ty) return true;
        if (!Inside(x, y)) return false;
        const int d = NextStep(&w, map, x, y, tx, ty);
        if (d < 0) return false;
        Emu_Key(e, kDirKey[d], true);
        bool moved = false;
        for (int ms = 0; ms < 800 && !moved; ms += 20)
        {
            Emu_Run(e, 20);
            moved = Emu_Peek(e, wXCoord) != x || Emu_Peek(e, wYCoord) != y;
        }
        Emu_Key(e, kDirKey[d], false);
        Emu_Run(e, 350);
        if (!moved && Free(e)) w.blocked[y][x][d] = true;
    }
    return false;
}

static bool Face(Emu_t *e, int dir)
{
    for (int i = 0; i < 5; i++)
    {
        if ((Emu_Peek(e, wPlayerDirection) & 0x0C) == kDirFace[dir]) return true;
        Tap(e, kDirKey[dir]);
        Emu_Run(e, 300);
    }
    return false;
}

/* ------------------------------------------------------------ the attendant and the room */

bool Pilot_ToAttendant(Emu_t *e) { return OnMap(e, kMap_Upstairs) && WalkTo(e, kMap_Upstairs, 5, 3) && Face(e, 1); }

Visit_t Pilot_Talk(Emu_t *e, SaveAsk_t save)
{
    const uint32_t start = Emu_Ms(e);
    for (int i = 0; Free(e); i++) { if (i == 5) return kVisit_Stuck; Tap(e, kKey_A); Emu_Run(e, 300); }
    while (Emu_Ms(e) - start < 180000)
    {
        if (OnMap(e, kMap_TradeCenter) && Free(e)) return Settle(e, 20000) ? kVisit_InRoom : kVisit_Stuck;
        if (OnMap(e, kMap_Upstairs) && Free(e))
        {
            Emu_Run(e, 1500);
            if (OnMap(e, kMap_Upstairs) && Free(e)) return kVisit_Refused;
            continue;
        }
        /* The first question, before there is a link, is whether to trade at all. */
        const bool linked = Emu_Peek(e, hSerialConnectionStatus) != 0xFF;
        if (YesNoShown(e) && linked && save == kSaveAsk_No)
        {
            Tap(e, kKey_B);
            return Settle(e, 40000) ? kVisit_Refused : kVisit_Stuck;
        }
        if (OnMap(e, kMap_Upstairs)) Tap(e, kKey_A);
        Emu_Run(e, 250);
    }
    return kVisit_Stuck;
}

static bool MenuShown(const Emu_t *e)
{
    return Emu_PartnerState(e) == kTradeLink_Choosing && Tile(e, 11, 8) != kTile_Cursor &&
        !RowHas(e, 16, "STATS") && (RowHas(e, 16, "CANCEL") || RowHas(e, 17, "CANCEL"));
}

bool Pilot_ToConsole(Emu_t *e)
{
    /* The game puts the friend in the seat it does not give the player. */
    const bool right = Emu_Peek(e, hSerialConnectionStatus) == 1;
    if (!WalkTo(e, kMap_TradeCenter, right ? 6 : 3, 4) || !Face(e, right ? 2 : 3)) return false;
    for (int i = 0; Free(e); i++) { if (i == 5) return false; Tap(e, kKey_A); Emu_Run(e, 300); }
    return true;
}

Console_t Pilot_UseConsole(Emu_t *e)
{
    if (!Pilot_ToConsole(e)) return kConsole_Stuck;
    const uint32_t start = Emu_Ms(e);
    while (Emu_Ms(e) - start < 90000)
    {
        if (Free(e)) return kConsole_NoLink;
        if (MenuShown(e)) { Emu_Run(e, 700); return kConsole_Menu; }
        Emu_Run(e, 100);
    }
    return kConsole_Stuck;
}

static bool CursorTo(Emu_t *e, int slot)
{
    for (int i = 0; i < 30; i++)
    {
        const int at = Emu_Peek(e, wMenuCursorY) - 1;
        if (Emu_Peek(e, wMonType) != 0) { Tap(e, kKey_Up); continue; }
        if (at == slot) return true;
        Tap(e, at < slot ? kKey_Down : kKey_Up);
        Emu_Run(e, 100);
    }
    return false;
}

static bool WaitTile(Emu_t *e, int x, int y, uint8_t tile, unsigned limit_ms)
{
    for (unsigned ms = 0; ms < limit_ms; ms += 20) { if (Tile(e, x, y) == tile) return true; Emu_Run(e, 20); }
    return false;
}

bool Pilot_Pick(Emu_t *e, int slot)
{
    if (!CursorTo(e, slot)) return false;
    Tap(e, kKey_A);
    if (!WaitTile(e, 1, 16, kTile_Cursor, 3000)) return false;
    Emu_Run(e, 200);
    Tap(e, kKey_Right);
    if (!WaitTile(e, 11, 16, kTile_Cursor, 3000)) return false;
    Emu_Run(e, 200);
    Tap(e, kKey_A);
    return true;
}

bool Pilot_LastQuestion(Emu_t *e, bool yes)
{
    for (unsigned ms = 0; ms < 20000; ms += 50)
    {
        if (RowHas(e, 8, "TRADE") && RowHas(e, 10, "CANCEL") && Tile(e, 11, 8) == kTile_Cursor)
        {
            Emu_Run(e, 300);
            Tap(e, yes ? kKey_A : kKey_B);
            Emu_Run(e, 500);
            return true;
        }
        Emu_Run(e, 50);
    }
    return false;
}

bool Pilot_BackAtMenu(Emu_t *e, unsigned limit_ms)
{
    const uint32_t start = Emu_Ms(e);
    while (Emu_Ms(e) - start < limit_ms)
    {
        Emu_Run(e, 200);
        if (MenuShown(e))
        {
            Emu_Run(e, 1200);
            if (MenuShown(e)) return true;
        }
        /* Moves on any text that waits for a button. The menu ignores B. */
        if (Emu_Ms(e) - start > 15000 && Emu_PartnerState(e) != kTradeLink_Exchanging) Tap(e, kKey_B);
    }
    return false;
}

bool Pilot_Cancel(Emu_t *e)
{
    if (!CursorTo(e, 0)) return false;
    Tap(e, kKey_Up);
    if (!WaitTile(e, 9, 17, kTile_Cursor, 3000)) return false;
    Emu_Run(e, 200);
    Tap(e, kKey_A);
    for (int ms = 0; ms < 20000 && !Free(e); ms += 100) Emu_Run(e, 100);
    return Settle(e, 20000) && OnMap(e, kMap_TradeCenter);
}

bool Pilot_LeaveRoom(Emu_t *e)
{
    if (!WalkTo(e, kMap_TradeCenter, 4, 7) && !WalkTo(e, kMap_TradeCenter, 5, 7)) return OnMap(e, kMap_Upstairs) && Settle(e, 30000);
    for (int i = 0; i < 10 && OnMap(e, kMap_TradeCenter); i++)
    {
        Emu_Key(e, kKey_Down, true);
        Emu_Run(e, 400);
        Emu_Key(e, kKey_Down, false);
        Emu_Run(e, 800);
    }
    return OnMap(e, kMap_Upstairs) && Settle(e, 30000);
}

/* ------------------------------------------------------------ the party */

typedef uint8_t (*Read_t)(const void *from, uint32_t at);

static bool ReadParty(Read_t read, const void *from, uint32_t player, uint32_t party, TradeParty_t *p)
{
    memset(p, 0, sizeof(*p));
    p->id[0] = read(from, player); p->id[1] = read(from, player + 1);
    for (uint32_t i = 0; i < kTrade_NameLen; i++) p->name[i] = read(from, player + 2 + i);
    p->count = read(from, party);
    if (p->count < 1 || p->count > kTrade_PartyMax || read(from, party + 1 + p->count) != 0xFF) return false;
    for (uint32_t m = 0; m < p->count; m++)
    {
        p->mon[m].listed = read(from, party + 1 + m);
        for (uint32_t i = 0; i < kTrade_DataLen; i++) p->mon[m].data[i] = read(from, party + 8 + m * kTrade_DataLen + i);
        for (uint32_t i = 0; i < kTrade_NameLen; i++)
        {
            p->mon[m].ot[i] = read(from, party + 296 + m * kTrade_NameLen + i);
            p->mon[m].nick[i] = read(from, party + 362 + m * kTrade_NameLen + i);
        }
    }
    return true;
}
static uint8_t FromGame(const void *from, uint32_t at) { return Emu_Peek(from, (uint16_t)at); }
static uint8_t FromSave(const void *from, uint32_t at) { return ((const uint8_t *)from)[at]; }

bool Game_Party(const Emu_t *e, TradeParty_t *out) { return ReadParty(FromGame, e, wPlayerID, wPartyCount, out); }
void Game_TakeItem(Emu_t *e, int slot) { Emu_Poke(e, (uint16_t)(wPartyCount + 8 + slot * kTrade_DataLen + kTradeData_Item), 0); }
void Save_Letters(const uint8_t save[kEmu_SaveLen], bool backup, TradeParty_t *p)
{
    for (int m = 0; m < p->count; m++)
        if (TradeMon_HoldsMail(&p->mon[m])) memcpy(p->mon[m].mail, save + (backup ? sBackupMail : sMail) + m * kTrade_MailLen, kTrade_MailLen);
}
bool Save_Party(const uint8_t save[kEmu_SaveLen], bool backup, TradeParty_t *out)
{
    if (!ReadParty(FromSave, save, backup ? sBackupPlayer : sPlayer, backup ? sBackupParty : sParty, out)) return false;
    Save_Letters(save, backup, out);
    return true;
}

const char *Save_Problem(const uint8_t save[kEmu_SaveLen])
{
    TradeParty_t p;
    if (save[sCheck1] != 99 || save[sCheck2] != 127 || !Save_Party(save, false, &p))
        return "This does not look like a save from English Pokemon Crystal.";
    if (save[sMapGroup] != kMapGroup_CableClub || save[sMapGroup + 1] != kMap_Upstairs)
        return "The save must be made upstairs in a Pokemon Center. Go there, save in the game, and use that save.";
    int able = 0;
    for (int m = 0; m < p.count; m++)
        if (p.mon[m].listed != kTrade_Egg && (p.mon[m].data[kTradeData_Hp] | p.mon[m].data[kTradeData_Hp + 1])) able++;
    if (able < 2) return "The party needs at least two Pokemon that are not eggs and have not fainted.";
    return NULL;
}

void Pilot_Describe(const Emu_t *e, char *out, size_t len, bool show_text)
{
    static const char *const kState[] = {"off", "waiting", "connected", "attendant", "in room", "link check",
        "exchanging", "choosing", "confirming", "finishing", "lost step"};
    int n = snprintf(out, len, "  at %u.%u s, partner %s, map %u/%u, x %u y %u, facing %u, map status %u, script %02X, link %02X, cursor %u\n",
        (unsigned)(Emu_Ms(e) / 1000), (unsigned)(Emu_Ms(e) / 100 % 10), kState[Emu_PartnerState(e)],
        Emu_Peek(e, wMapGroup), Emu_Peek(e, wMapNumber), Emu_Peek(e, wXCoord), Emu_Peek(e, wYCoord),
        Emu_Peek(e, wPlayerDirection), Emu_Peek(e, wMapStatus), Emu_Peek(e, wScriptRunning),
        Emu_Peek(e, hSerialConnectionStatus), Emu_Peek(e, wMenuCursorY));
    for (int y = 0; show_text && y < kRows && n > 0 && (size_t)n < len; y++)
    {
        char row[kCols + 1];
        Row(e, y, row);
        if (strspn(row, " ~") == kCols) continue;
        n += snprintf(out + n, len - (size_t)n, "  |%s|\n", row);
    }
}
