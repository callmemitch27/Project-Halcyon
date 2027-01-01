/* The creator's rules (components/trade/trade_make.c), against a second way to
 * work them out: here every pair of evolution levels is tried. */
#include "trade_data.h"
#include "trade_make.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int Failures;
#define CHECK(c) do { if (!(c)) { if (Failures++ < 20) printf("FAIL %d: %s\n", __LINE__, #c); } } while (0)
#define CHECKS(c) do { if (!(c)) { if (Failures++ < 20) printf("FAIL %d: %s (species %d level %d: %d %d %d %d)\n", __LINE__, #c, S, L, M[0], M[1], M[2], M[3]); } } while (0)
static int S, L; static uint8_t M[4];

/* ---- the slow way */
static int Parent[252], Kind[252], At[252];
static const uint8_t *Moves(int s) { const uint8_t *p = &TradeData_Life[TradeData_Species[s - 1].life]; while (*p) p += 3; return p + 1; }
static void Family(void)
{
    for (int s = 1; s <= 251; s++)
        for (const uint8_t *p = &TradeData_Life[TradeData_Species[s - 1].life]; *p; p += 3) { CHECK(!Parent[p[2]]); Parent[p[2]] = s; Kind[p[2]] = p[0]; At[p[2]] = p[1]; }
}
static int StartOf(int s, uint8_t m[4])
{
    for (unsigned i = 0; i < TradeData_StartCount; i++) if (TradeData_Starts[i].species == s) { memcpy(m, TradeData_Starts[i].moves, 4); return TradeData_Starts[i].level; }
    uint8_t all[32]; int n = 0;
    for (int l = 1; l <= 5; l++) for (const uint8_t *p = Moves(s); *p; p += 2) if (p[0] == l) { bool have = false; for (int i = n > 4 ? n - 4 : 0; i < n; i++) have |= all[i] == p[1]; if (!have) all[n++] = p[1]; }
    memset(m, 0, 4);
    for (int i = 0; i < 4 && i < n; i++) m[i] = all[(n > 4 ? n - 4 : 0) + i];
    return 5;
}
static bool Listed(int s, int move, int from, int to) { for (const uint8_t *p = Moves(s); *p; p += 2) if (p[1] == move && p[0] >= from && p[0] <= to) return true; return false; }
static bool Teach(int s, int move) { for (int i = 0; i < 60; i++) if (TradeData_Machines[i] == move) return TradeData_Species[s - 1].machines >> i & 1; return false; }
static bool Slow(int species, int level, const uint8_t want[4])
{
    int form[3], n = 0; for (int s = species; s; s = Parent[s]) n++;
    for (int s = species, i = n - 1; s; s = Parent[s]) form[i--] = s;
    uint8_t start[4]; const int begin = StartOf(form[0], start);
    if (level < begin) return false;
    int e1 = begin, e1_to = level, e2 = begin, e2_to = level;
    if (n < 2) e1 = e1_to = level + 1;
    if (n < 3) e2 = e2_to = level + 1;
    for (int a = e1; a <= e1_to; a++)
    {
        if (n >= 2 && Kind[form[1]] == kEvolve_Level && (a < At[form[1]] || a == begin)) continue;
        if (n >= 2 && Kind[form[1]] == kEvolve_Happy && a == begin) continue;
        for (int b = e2; b <= e2_to; b++)
        {
            if (n >= 3) { const bool up = Kind[form[2]] == kEvolve_Level || Kind[form[2]] == kEvolve_Happy; if (b < a || (up && (b == a || b < At[form[2]]))) continue; }
            bool all = true;
            for (int i = 0; i < 4 && all; i++)
            {
                if (!want[i]) continue;
                bool ok = memchr(start, want[i], 4) != NULL;
                for (int f = 0; f < n; f++) ok |= Teach(form[f], want[i]);
                ok |= Listed(form[0], want[i], begin + 1, n >= 2 ? a : level);
                if (n >= 2) ok |= Listed(form[1], want[i], a, n >= 3 ? b : level);
                if (n >= 3) ok |= Listed(form[2], want[i], b, level);
                all = ok;
            }
            if (all) return true;
        }
    }
    return false;
}

static unsigned Rnd(void) { static uint32_t x = 2463534242u; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return x; }

/* Any four moves from anywhere in the family, at levels where things change. */
static void TestAgainstSlow(int share, int shares)
{
    int yes = 0, no = 0;
    for (S = 1; S <= 251; S++)
    {
        if (S % shares != share) continue;
        uint8_t pool[400]; int n = 0;
        for (int s = S; s; s = Parent[s]) for (const uint8_t *p = Moves(s); *p; p += 2) pool[n++] = p[1];
        for (int i = 0; i < 6; i++) pool[n++] = TradeData_Machines[Rnd() % 60];
        pool[n++] = (uint8_t)(1 + Rnd() % 251);
        for (int k = 0; k < 400; k++)
        {
            L = 1 + (int)(Rnd() % 100);
            memset(M, 0, 4);
            const int count = 1 + (int)(Rnd() % 4);
            for (int i = 0; i < count; i++) { const uint8_t m = pool[Rnd() % (unsigned)n]; if (!memchr(M, m, 4)) M[i] = m; }
            const bool slow = Slow(S, L, M);
            CHECKS(TradeMake_MovesFit((uint8_t)S, (unsigned)L, M) == slow);
            if (slow) yes++; else no++;
        }
        /* Every single move the slow way finds is in the list, and no other. */
        static const int levels[] = {5, 20, 36, 55, 100};
        for (unsigned q = 0; q < 5; q++)
        {
            L = levels[q]; memset(M, 0, 4);
            if (L < (int)TradeMake_MinLevel((uint8_t)S)) continue;
            TradeMove_t out[kTradeMake_MaxChoices]; const uint8_t none[4] = {0};
            const unsigned count = TradeMake_Choices((uint8_t)S, (unsigned)L, none, 0, out);
            CHECKS(count > 0 && count < kTradeMake_MaxChoices);
            for (int m = 1; m <= 251; m++)
            {
                M[0] = (uint8_t)m; unsigned times = 0;
                for (unsigned i = 0; i < count; i++) times += out[i].move == m;
                CHECKS(times == (Slow(S, L, M) ? 1u : 0u));
            }
        }
    }
    CHECK(yes > 1000 / shares && no > 1000 / shares);
}

static void TestDefaults(void)
{
    for (S = 1; S <= 251; S++)
    {
        const unsigned min = TradeMake_MinLevel((uint8_t)S);
        uint8_t none[4] = {0}; M[0] = 0; L = (int)min;
        CHECKS(min >= 5 && min <= 70 && Slow(S, L, none) && !Slow(S, L - 1, none));
        for (L = (int)min; L <= 100; L++)
        {
            TradeMake_DefaultMoves((uint8_t)S, (unsigned)L, M);
            CHECKS(M[0] && Slow(S, L, M) && TradeMake_MovesFit((uint8_t)S, (unsigned)L, M));
            TradeRecipe_t r = {.species = (uint8_t)S, .level = (uint8_t)L, .stats = (TradeStats_t)(L % 3), .shiny = L % 3 != kTradeStats_Best && L % 2};
            memcpy(r.moves, M, 4);
            TradeMon_t m;
            CHECKS(TradeMake_Build(&r, Rnd(), &m) && TradeMon_Check(&m) == kTradeCheck_Ok && TradeMake_ExpFits(&m));
            const uint8_t *d = m.data;
            const bool shiny = (d[21] & 0x0F) == 10 && d[22] == 0xAA && (d[21] & 0x20);
            CHECKS(!r.shiny || shiny);
            r.level = (uint8_t)(min - 1); CHECKS(!TradeMake_Build(&r, 0, &m));
        }
    }
}

enum { GASTLY = 92, HAUNTER, GENGAR, KADABRA = 64, ALAKAZAM, ONIX = 95, STEELIX = 208, MUK = 89 };
static bool Fit(int s, int l, int a, int b, int c, int d) { const uint8_t m[4] = {(uint8_t)a, (uint8_t)b, (uint8_t)c, (uint8_t)d}; return TradeMake_MovesFit((uint8_t)s, (unsigned)l, m); }
static void TestByHand(void)
{
    /* Move numbers: Transform 144, Splash 150, Tackle 33, Peck 64, Ice Beam 58, Psychic 94, Shadow Ball 247, Hypnosis 95, Lick 122, Sketch 166. */
    CHECK(Fit(132, 10, 144, 0, 0, 0) && !Fit(132, 10, 33, 0, 0, 0) && !Fit(132, 9, 144, 0, 0, 0));
    CHECK(Fit(129, 5, 150, 0, 0, 0) && !Fit(129, 5, 33, 0, 0, 0) && Fit(129, 15, 33, 0, 0, 0));
    CHECK(!Fit(1, 5, 0, 0, 0, 0) && !Fit(1, 5, 33, 33, 0, 0) && !Fit(0, 5, 33, 0, 0, 0) && !Fit(252, 5, 33, 0, 0, 0) && !Fit(1, 101, 33, 0, 0, 0));
    CHECK(Fit(144, 50, 64, 58, 0, 0) && !Fit(144, 49, 64, 0, 0, 0) && Fit(151, 5, 1, 94, 247, 0) && Fit(251, 30, 215, 219, 246, 248));
    CHECK(Fit(HAUNTER, 25, 95, 122, 247, 94) && !Fit(HAUNTER, 24, 95, 0, 0, 0) && Fit(GENGAR, 25, 95, 0, 0, 0));
    CHECK(TradeMake_MinLevel(26) == 6 && TradeMake_MinLevel(3) == 32 && TradeMake_MinLevel(149) == 55 && TradeMake_MinLevel(169) == 23 && TradeMake_MinLevel(212) == 5);
    /* The ten that evolve when traded, and the Everstone. */
    static const uint8_t ten[][3] = {{64, 0, 65}, {67, 0, 68}, {75, 0, 76}, {93, 0, 94}, {61, 0x52, 186}, {79, 0x52, 199}, {95, 0x8F, 208}, {123, 0x8F, 212}, {117, 0x97, 230}, {137, 0xAC, 233}};
    int found = 0;
    for (int s = 1; s <= 251; s++) for (int i = 0; i < 256; i++) if (TradeMake_BecomesOnTrade((uint8_t)s, (uint8_t)i) && i == 0) found++;
    CHECK(found == 4);
    for (int i = 0; i < 10; i++) { CHECK(TradeMake_BecomesOnTrade(ten[i][0], ten[i][1]) == ten[i][2]); CHECK(!TradeMake_BecomesOnTrade(ten[i][0], 0x70)); }
    CHECK(!TradeMake_BecomesOnTrade(95, 0) && !TradeMake_BecomesOnTrade(95, 0x52));
    char n[kTradeMake_NameSize];
#define NAME(s, want) TradeMake_Name(s, n); CHECK(!strcmp(n, want))
    NAME(93, "Haunter"); NAME(29, "Nidoran (F)"); NAME(32, "Nidoran (M)"); NAME(83, "Farfetch'd"); NAME(122, "Mr.Mime"); NAME(250, "Ho-Oh"); NAME(233, "Porygon2"); NAME(251, "Celebi"); NAME(0, "");
    TradeMake_MoveName(1, n); CHECK(!strcmp(n, "Pound")); TradeMake_MoveName(251, n); CHECK(!strcmp(n, "Beat Up")); TradeMake_MoveName(38, n); CHECK(!strcmp(n, "Double-Edge"));
    /* Known values: level 100 with all 15s. Mewtwo: 322 (no stat experience), and the experience tables' ends. */
    TradeRecipe_t r = {.species = 150, .level = 100, .stats = kTradeStats_Best, .moves = {94}};
    TradeMon_t m;
    CHECK(TradeMake_Build(&r, 0, &m) && m.data[36] * 256 + m.data[37] == 352 && m.data[38] * 256 + m.data[39] == 255 && m.data[44] * 256 + m.data[45] == 343);
    CHECK(TradeMake_ExpAt(150, 100) == 1250000 && TradeMake_ExpAt(129, 100) == 1250000 && TradeMake_ExpAt(1, 100) == 1059860 && TradeMake_ExpAt(132, 100) == 1000000 && TradeMake_ExpAt(35, 100) == 800000 && TradeMake_ExpAt(1, 5) == 135);
    r.shiny = true; CHECK(!TradeMake_Build(&r, 0, &m));
    r.stats = kTradeStats_Average; r.moves[0] = 150; CHECK(!TradeMake_Build(&r, 0, &m));
    /* Gaps close up. */
    r.moves[0] = 0; r.moves[2] = 94; CHECK(TradeMake_Build(&r, 0, &m) && m.data[2] == 94 && m.data[3] == 0 && m.data[23] == 10);
}

int main(int argc, char **argv)
{
    Family();
    const int share = argc == 3 ? atoi(argv[1]) : 0, shares = argc == 3 ? atoi(argv[2]) : 1;
    if (share == 0) { TestByHand(); TestDefaults(); }
    TestAgainstSlow(share, shares);
    if (Failures) { printf("%d failed\n", Failures); return 1; }
    puts("trade make: ok");
    return 0;
}
