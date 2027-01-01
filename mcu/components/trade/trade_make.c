// trade_make.c: see trade_make.h. Released under the GNU General Public License v3.0.
#include "trade_make.h"
#include "trade_data.h"

#include <string.h>

enum { kForms = 3, kHatchLevel = 5, kLevelMax = 100 };

// ---------------------------------------------------------------- the family

typedef struct {
    uint8_t form[kForms];               // from the one it begins as to the one wanted
    uint8_t kind[kForms], level[kForms];    // how form i comes from form i - 1
    int count;
    uint8_t start_level, start[4];
} Path_t;

static const uint8_t *Life(uint8_t species) { return &TradeData_Life[TradeData_Species[species - 1].life]; }
static const uint8_t *LevelMoves(uint8_t species)
{
    const uint8_t *at = Life(species);
    while (*at) at += 3;
    return at + 1;
}
static bool Valid(uint8_t species) { return species >= 1 && species <= kTrade_Species; }

// Nothing evolves into two things from two: the one before is unique.
static uint8_t Before(uint8_t species, uint8_t *kind, uint8_t *level)
{
    for (unsigned s = 1; s <= kTrade_Species; s++)
        for (const uint8_t *at = Life((uint8_t)s); *at; at += 3)
            if (at[2] == species)
            {
                *kind = at[0];
                *level = at[0] == kEvolve_Level ? at[1] : 0;
                return (uint8_t)s;
            }
    return 0;
}

// The game keeps the last four, and does not learn what it knows.
static void Learn(uint8_t moves[4], uint8_t move)
{
    if (memchr(moves, move, 4)) return;
    for (int i = 0; i < 4; i++) if (!moves[i]) { moves[i] = move; return; }
    memmove(moves, moves + 1, 3);
    moves[3] = move;
}
static void LearnAt(uint8_t moves[4], uint8_t species, unsigned level)
{
    for (const uint8_t *at = LevelMoves(species); *at; at += 2)
        if (at[0] == level) Learn(moves, at[1]);
}

static void GetPath(uint8_t species, Path_t *p)
{
    memset(p, 0, sizeof(*p));
    uint8_t back[kForms], kind[kForms] = {0}, level[kForms] = {0};
    int n = 0;
    for (uint8_t s = species; s && n < kForms; n++)
    {
        back[n] = s;
        s = Before(s, &kind[n], &level[n]);
    }
    p->count = n;
    for (int i = 0; i < n; i++) { p->form[i] = back[n - 1 - i]; p->kind[i] = kind[n - 1 - i]; p->level[i] = level[n - 1 - i]; }
    for (unsigned i = 0; i < TradeData_StartCount; i++)
    {
        if (TradeData_Starts[i].species != p->form[0]) continue;
        p->start_level = TradeData_Starts[i].level;
        memcpy(p->start, TradeData_Starts[i].moves, 4);
        return;
    }
    p->start_level = kHatchLevel;
    for (unsigned l = 1; l <= kHatchLevel; l++) LearnAt(p->start, p->form[0], l);
}

static bool NeedsLevelUp(uint8_t kind) { return kind == kEvolve_Level || kind == kEvolve_Happy; }

// ---------------------------------------------------------------- which moves fit together

static int MachineOf(uint8_t move)
{
    const uint8_t *at = memchr(TradeData_Machines, move, kTradeData_MachineCount);
    return at ? (int)(at - TradeData_Machines) : -1;
}
static bool Machine(const Path_t *p, uint8_t move)
{
    const int m = MachineOf(move);
    for (int i = 0; m >= 0 && i < p->count; i++)
        if (TradeData_Species[p->form[i] - 1].machines >> m & 1) return true;
    return false;
}

// Which of the wanted moves (bits) the form learns at this level.
static unsigned Gets(uint8_t form, unsigned level, const uint8_t want[4])
{
    unsigned got = 0;
    for (const uint8_t *at = LevelMoves(form); *at; at += 2)
        for (int i = 0; at[0] == level && i < 4; i++)
            if (at[1] == want[i]) got |= 1u << i;
    return got;
}
// Every set of moves it may have (bit n: the set n), after learning more.
static uint16_t With(uint16_t sets, unsigned got)
{
    uint16_t out = 0;
    for (unsigned s = 0; s < 16; s++) if (sets >> s & 1) out |= (uint16_t)(1u << (s | got));
    return out;
}

// Raises it from where it begins, one level at a time, and keeps every state it
// can be in: each form, with each set of the wanted moves. Returns the lowest
// level up to `level` at which it is the last form with all of them, or 0.
// With `only`, one of the moves has to come from that one lesson.
typedef struct { int move, form; unsigned level; } Lesson_t;
static unsigned Reach(const Path_t *p, unsigned level, const uint8_t want[4], const Lesson_t *only)
{
    unsigned easy = 0;      // none wanted, known from the start, or from a machine
    for (int i = 0; i < 4; i++)
        if (!want[i] || memchr(p->start, want[i], 4) || Machine(p, want[i])) easy |= 1u << i;
    if (only) easy &= ~(1u << only->move);
    uint16_t may[kForms] = {(uint16_t)(1u << easy)};
    for (unsigned l = p->start_level; l <= level; l++)
    {
        unsigned gets[kForms];
        for (int f = 0; f < p->count; f++)
        {
            gets[f] = Gets(p->form[f], l, want);
            if (only && (f != only->form || l != only->level)) gets[f] &= ~(1u << only->move);
        }
        if (l > p->start_level)
        {
            for (int f = 0; f < p->count; f++) may[f] = With(may[f], gets[f]);
            for (int f = p->count - 1; f > 0; f--)      // one of these for each level gained
                if (NeedsLevelUp(p->kind[f]) && l >= p->level[f]) may[f] |= With(may[f - 1], gets[f]);
        }
        for (int f = 1; f < p->count; f++)
            if (!NeedsLevelUp(p->kind[f])) may[f] |= With(may[f - 1], gets[f]);
        if (may[p->count - 1] >> 15 & 1) return l;
    }
    return 0;
}

unsigned TradeMake_MinLevel(uint8_t species)
{
    static const uint8_t none[4];
    Path_t p;
    if (!Valid(species)) return 0;
    GetPath(species, &p);
    return Reach(&p, kLevelMax, none, NULL);
}

static bool Distinct(const uint8_t moves[4])
{
    bool any = false;
    for (int i = 0; i < 4; i++)
    {
        if (!moves[i]) continue;
        any = true;
        for (int j = 0; j < i; j++) if (moves[j] == moves[i]) return false;
    }
    return any;
}

bool TradeMake_MovesFit(uint8_t species, unsigned level, const uint8_t moves[4])
{
    Path_t p;
    if (!Valid(species) || level > kLevelMax || !Distinct(moves)) return false;
    GetPath(species, &p);
    return Reach(&p, level, moves, NULL) != 0;
}

unsigned TradeMake_Choices(uint8_t species, unsigned level, const uint8_t moves[4], unsigned slot,
                           TradeMove_t out[kTradeMake_MaxChoices])
{
    Path_t p;
    unsigned n = 0;
    if (!Valid(species) || slot > 3) return 0;
    GetPath(species, &p);
    uint8_t want[4];
    uint8_t seen[kTrade_Moves / 8 + 1] = {0};
    memcpy(want, moves, 4);
    want[slot] = 0;
    if (!Reach(&p, level, want, NULL)) return 0;
    for (int i = 0; i < 4; i++) seen[want[i] / 8] |= (uint8_t)(1u << want[i] % 8);
    for (unsigned l = 0; l <= level; l++)       // 0: what it begins with
        for (int f = 0; f < p.count; f++)
            for (const uint8_t *at = l ? LevelMoves(p.form[f]) : p.start; l ? *at != 0 : at < p.start + 4; at += l ? 2 : 1)
            {
                const uint8_t move = l ? at[1] : at[0];
                if (l ? at[0] != l : f || !move) continue;
                if (seen[move / 8] >> move % 8 & 1) continue;
                want[slot] = move;
                const Lesson_t here = {(int)slot, f, l};
                if (!Reach(&p, level, want, l ? &here : NULL) || n == kTradeMake_MaxChoices) continue;
                seen[move / 8] |= (uint8_t)(1u << move % 8);
                out[n++] = (TradeMove_t){move, (uint8_t)(l ? l : kTradeFrom_Start)};
            }
    for (unsigned m = 0; m < kTradeData_MachineCount && n < kTradeMake_MaxChoices; m++)
    {
        const uint8_t move = TradeData_Machines[m];
        if (seen[move / 8] >> move % 8 & 1 || !Machine(&p, move)) continue;
        out[n++] = (TradeMove_t){move, m < 50 ? kTradeFrom_Tm : m < 57 ? kTradeFrom_Hm : kTradeFrom_Tutor};
    }
    return n;
}

// By the earliest path for forms that come by level, and evolving only now for
// the rest: that leaves it with the better moves of the form before.
void TradeMake_DefaultMoves(uint8_t species, unsigned level, uint8_t moves[4])
{
    Path_t p;
    memset(moves, 0, 4);
    if (!Valid(species)) return;
    GetPath(species, &p);
    memcpy(moves, p.start, 4);
    unsigned at[kForms] = {p.start_level};
    for (int f = 1; f < p.count; f++)
    {
        bool later = false;             // a form after this one needs levels of its own
        for (int g = f + 1; g < p.count; g++) later |= p.kind[g] == kEvolve_Level;
        const unsigned first = at[f - 1] + (NeedsLevelUp(p.kind[f]) ? 1 : 0);
        at[f] = p.kind[f] == kEvolve_Level || later ? (first > p.level[f] ? first : p.level[f]) : level;
    }
    for (int f = 0; f < p.count; f++)
    {
        const unsigned end = f + 1 < p.count ? at[f + 1] : level;
        for (unsigned l = at[f] + (f == 0 ? 1 : 0); l <= end; l++) LearnAt(moves, p.form[f], l);
    }
}

uint8_t TradeMake_BecomesOnTrade(uint8_t species, uint8_t item)
{
    if (!Valid(species) || item == 0x70) return 0;      // an Everstone stops it
    for (const uint8_t *at = Life(species); *at; at += 3)
        if (at[0] == kEvolve_Trade && (at[1] == 0 || at[1] == item)) return at[2];
    return 0;
}

// ---------------------------------------------------------------- the Pokemon

uint32_t TradeMake_ExpAt(uint8_t species, unsigned level)
{
    // a / b x n^3 + c x n^2 + d x n - e
    static const int16_t k[6][5] = {{1, 1, 0, 0, 0}, {3, 4, 10, 0, 30}, {3, 4, 20, 0, 70}, {6, 5, -15, 100, 140}, {4, 5, 0, 0, 0}, {5, 4, 0, 0, 0}};
    const int16_t *g = k[TradeData_Species[species - 1].growth];
    const int32_t n = (int32_t)level;
    if (n <= 1) return 0;
    return (uint32_t)(g[0] * n * n * n / g[1] + g[2] * n * n + g[3] * n - g[4]);
}

bool TradeMake_ExpFits(const TradeMon_t *m)
{
    const uint8_t *d = m->data;
    const uint32_t exp = (uint32_t)d[kTradeData_Exp] << 16 | (uint32_t)d[kTradeData_Exp + 1] << 8 | d[kTradeData_Exp + 2];
    const uint8_t species = d[kTradeData_Species], level = d[kTradeData_Level];
    if (!Valid(species) || level < 1 || level > kLevelMax) return false;
    if (exp < TradeMake_ExpAt(species, level)) return false;
    return level == kLevelMax ? exp == TradeMake_ExpAt(species, level) : exp < TradeMake_ExpAt(species, level + 1u);
}

static const char *Nth(const char *names, unsigned n)
{
    while (n--) names += strlen(names) + 1;
    return names;
}

static uint8_t GameChar(char c)
{
    switch (c)
    {
    case 'f': return 0xF5;
    case 'm': return 0xEF;
    case '\'': return 0xE0;
    case '-': return 0xE3;
    case '.': return 0xE8;
    case '2': return 0xF8;              // Porygon2
    default: return (uint8_t)(0x80 + (c - 'A'));
    }
}

static void Put16(uint8_t *at, unsigned v) { at[0] = (uint8_t)(v >> 8); at[1] = (uint8_t)v; }

bool TradeMake_Build(const TradeRecipe_t *r, uint32_t random, TradeMon_t *out)
{
    static const uint8_t shiny_attack[8] = {2, 3, 6, 7, 10, 11, 14, 15};
    if (!Valid(r->species) || r->level > kLevelMax || r->level < TradeMake_MinLevel(r->species)) return false;
    if (r->shiny && r->stats == kTradeStats_Best) return false;
    if (!TradeMake_MovesFit(r->species, r->level, r->moves)) return false;
    TradeParty_t base;
    TradeParty_Placeholder(&base);      // for its trainer
    memset(out, 0, sizeof(*out));
    memcpy(out->ot, base.mon[0].ot, kTrade_NameLen);

    uint8_t *d = out->data;
    out->listed = d[kTradeData_Species] = r->species;
    d[kTradeData_Item] = r->item;
    for (int i = 0, n = 0; i < 4; i++)  // no gaps: the game stops at the first
    {
        if (!r->moves[i]) continue;
        d[kTradeData_Moves + n] = r->moves[i];
        d[kTradeData_Pp + n++] = TradeData_MovePp[r->moves[i] - 1];
    }
    const uint32_t exp = TradeMake_ExpAt(r->species, r->level);
    d[kTradeData_Exp] = (uint8_t)(exp >> 16);
    Put16(&d[kTradeData_Exp + 1], exp & 0xFFFF);
    d[kTradeData_Happiness] = 70;
    d[kTradeData_Level] = r->level;

    uint8_t dv[4];                      // attack, defence, speed, special
    for (int i = 0; i < 4; i++)
        dv[i] = r->stats == kTradeStats_Best ? 15 : r->stats == kTradeStats_Average ? 8 : (uint8_t)(random >> (4 * i) & 15);
    if (r->shiny)
    {
        dv[0] = r->stats == kTradeStats_Average ? 10 : shiny_attack[random & 7];
        dv[1] = dv[2] = dv[3] = 10;
    }
    d[kTradeData_Dvs] = (uint8_t)(dv[0] << 4 | dv[1]);
    d[kTradeData_Dvs + 1] = (uint8_t)(dv[2] << 4 | dv[3]);
    const uint8_t *b = TradeData_Species[r->species - 1].base;
    const unsigned hp_dv = (unsigned)((dv[0] & 1) << 3 | (dv[1] & 1) << 2 | (dv[2] & 1) << 1 | (dv[3] & 1));
    const unsigned hp = (b[0] + hp_dv) * 2 * r->level / 100 + r->level + 10;
    Put16(&d[kTradeData_Hp], hp);
    Put16(&d[kTradeData_MaxHp], hp);
    for (int i = 0; i < 5; i++) Put16(&d[kTradeData_Stats + 2 * i], (b[1 + i] + dv[i < 3 ? i : 3]) * 2u * r->level / 100 + 5);

    memset(out->nick, kTrade_NameEnd, kTrade_NameLen);
    const char *name = Nth(TradeData_Names, r->species - 1u);
    for (int i = 0; name[i]; i++) out->nick[i] = GameChar(name[i]);
    return TradeMon_Check(out) == kTradeCheck_Ok;
}

// ---------------------------------------------------------------- names

static void Write(char *out, const char *name)
{
    bool first = true;
    unsigned n = 0;
    for (; *name && n < kTradeMake_NameSize - 1; name++)
    {
        const char c = *name;
        out[n++] = !first && c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
        first = c == ' ' || c == '-' || c == '.';
    }
    out[n] = '\0';
}
void TradeMake_Name(uint8_t species, char out[kTradeMake_NameSize])
{
    out[0] = '\0';
    if (!Valid(species)) return;
    Write(out, Nth(TradeData_Names, species - 1u));
    const size_t n = strlen(out);
    if (out[n - 1] == 'f' && species == 29) strcpy(&out[n - 1], " (F)");
    else if (out[n - 1] == 'm' && species == 32) strcpy(&out[n - 1], " (M)");
}
void TradeMake_MoveName(uint8_t move, char out[kTradeMake_NameSize])
{
    out[0] = '\0';
    if (move >= 1 && move <= kTrade_Moves) Write(out, Nth(TradeData_MoveNames, move - 1u));
}
