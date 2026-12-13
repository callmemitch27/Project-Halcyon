/* The menu's colour temperature (components/osd/palette/menu_warmth.c): every RGB565
 * pixel at every level, against a model of the cores' maths written from
 * fpga/cores/gb-gbc/src/rtl/BSP/vid_system_top.v, whose night gains are read from that
 * file so the two can't drift apart. */
#include "menu_warmth.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int Failures;
#define CHECK(c, ...) do { if (!(c)) { if (Failures++ < 20) { printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } } while (0)

static unsigned GainG[8], GainB[8];   /* night levels 1 to 7, from the FPGA source */

static void ReadFpgaGains(const char *Path)
{
    FILE *F = fopen(Path, "r");
    if (!F) { printf("FAIL cannot open %s\n", Path); exit(1); }
    char Line[256];
    unsigned Found = 0;
    while (fgets(Line, sizeof Line, F)) {
        unsigned L, G, B;
        if (sscanf(Line, " 3'd%u: begin nt_gain_g = 8'd%u; nt_gain_b = 8'd%u;", &L, &G, &B) == 3 && L >= 1 && L <= 7) {
            GainG[L] = G; GainB[L] = B; ++Found;
        }
    }
    fclose(F);
    if (Found != 7) { printf("FAIL found %u night gains in %s, expected 7\n", Found, Path); exit(1); }
}

static unsigned Sat(int V) { return V < 0 ? 0u : V > 31 ? 31u : (unsigned)V; }

/* The cores' Classic step on 5-bit channels (sat_add5/sat_sub5, ct_delta). */
static void Classic(unsigned Level, unsigned *R, unsigned *G, unsigned *B)
{
    const int Hi = *R >= 16 && *G >= 16 && *B >= 16;
    const int Mid = (*R >= 16) + (*G >= 16) + (*B >= 16) >= 2;
    const unsigned D = Hi ? Level : Mid ? Level / 2 : 0;
    *R = Sat((int)(*R + D)); *G = Sat((int)(*G + D / 2)); *B = Sat((int)*B - (int)D);
}

int main(int argc, char **argv)
{
    ReadFpgaGains(argc > 1 ? argv[1] : "../../../fpga/cores/gb-gbc/src/rtl/BSP/vid_system_top.v");
    static uint16_t All[65536], Warmed[65536];
    for (unsigned P = 0; P < 65536; ++P) All[P] = (uint16_t)P;

    for (unsigned Level = 0; Level <= 13; ++Level) {
        MenuWarmth_t W;
        MenuWarmth_Build(&W, Level);
        CHECK(W.Level == (Level > 12 ? 12 : Level), "level %u stored as %u", Level, W.Level);
        const unsigned L = W.Level;
        for (unsigned P = 0; P < 65536; ++P) {
            const uint16_t Out = MenuWarmth_Pixel(&W, (uint16_t)P);
            const unsigned R = P >> 11, G6 = (P >> 5) & 63, B = P & 31;
            const unsigned oR = Out >> 11, oG6 = (Out >> 5) & 63, oB = Out & 31;
            if (P == kMenuWarmth_SeeThrough) { CHECK(Out == P, "see-through changed at level %u", L); continue; }
            CHECK(Out != kMenuWarmth_SeeThrough, "level %u turns %04x into the see-through colour", L, P);
            if (L == 0) { CHECK(Out == P, "level 0 changed %04x", P); continue; }
            if (L > 5) {
                const unsigned N = L - 5;
                CHECK(oR == R, "night %u changed red of %04x", N, P);
                CHECK(oG6 == (G6 * GainG[N] + 128) >> 8, "night %u green of %04x: %u", N, P, oG6);
                CHECK(oB == (B * GainB[N] + 128) >> 8, "night %u blue of %04x: %u", N, P, oB);
                CHECK(oG6 <= G6 && oB <= B, "night %u brightened %04x", N, P);
                if (N > 1) {   /* each night level at least as warm as the one before */
                    MenuWarmth_t Prev; MenuWarmth_Build(&Prev, L - 1);
                    const uint16_t Q = MenuWarmth_Pixel(&Prev, (uint16_t)P);
                    CHECK(oG6 <= ((Q >> 5) & 63u) && oB <= (Q & 31u), "night %u cooler than %u at %04x", N, N - 1, P);
                }
            } else {
                unsigned eR = R, eG = G6 >> 1, eB = B;
                Classic(L, &eR, &eG, &eB);
                CHECK(oR == eR && (oG6 >> 1) == eG && oB == eB, "classic %u of %04x: %04x", L, P, Out);
                CHECK((oG6 & 1) == (G6 & 1), "classic %u lost green's low bit of %04x", L, P);
            }
        }
        /* Apply is the same pixel by pixel. */
        memcpy(Warmed, All, sizeof All);
        MenuWarmth_Apply(&W, Warmed, 65536);
        for (unsigned P = 0; P < 65536; ++P)
            CHECK(Warmed[P] == MenuWarmth_Pixel(&W, (uint16_t)P), "Apply differs at %04x, level %u", P, L);
    }
    /* Black stays black and white warms at the warmest night level. */
    MenuWarmth_t W;
    MenuWarmth_Build(&W, 12);
    CHECK(MenuWarmth_Pixel(&W, 0x0000) == 0x0000, "black changed");
    CHECK(MenuWarmth_Pixel(&W, 0xFFFF) != 0xFFFF, "white not warmed at 2700K");

    if (Failures) { printf("%d failures\n", Failures); return 1; }
    printf("PASS menu warmth: 65536 pixels x 14 levels match the cores' maths\n");
    return 0;
}
