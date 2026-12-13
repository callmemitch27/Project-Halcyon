/* Halcyon: the colour temperature setting applied to the menu. The maths follows the
 * cores' (fpga/cores/gb-gbc/src/rtl/BSP/vid_system_top.v) so the menu warms like
 * the game under it:
 * - Classic 1 to 5: bright pixels (all three channels in the upper half) get red
 *   +level, green +level/2, blue -level; pixels with two channels in the upper
 *   half get half that; others none (5-bit channels, saturating).
 * - Night 6 to 12 (5500K to 2700K): red kept, green and blue scaled,
 *   out = (in * gain + 128) >> 8.
 * The overlay shows green's top 5 bits (vid_system_top.v overlayColor), so Classic
 * works on those and keeps green's lowest bit; night scales all 6. */
#include "menu_warmth.h"

#define WARMTH_MAX_LEVEL 12u
#define CLASSIC_MAX_LEVEL 5u

/* Night levels 1 to 7: the cores' green and blue gains (vid_system_top.v nt_gain_g/nt_gain_b). */
static const uint8_t kNightGainG[7] = { 236, 228, 219, 209, 196, 180, 169 };
static const uint8_t kNightGainB[7] = { 224, 206, 186, 163, 137, 107, 87 };

void MenuWarmth_Build(MenuWarmth_t *Warmth, unsigned Level)
{
    Warmth->Level = (uint8_t)(Level > WARMTH_MAX_LEVEL ? WARMTH_MAX_LEVEL : Level);
    const unsigned Night = Warmth->Level > CLASSIC_MAX_LEVEL ? Warmth->Level - CLASSIC_MAX_LEVEL : 0;
    for (unsigned I = 0; I < 64; ++I)
        Warmth->G[I] = (uint8_t)(Night ? (I * kNightGainG[Night - 1] + 128u) >> 8 : I);
    for (unsigned I = 0; I < 32; ++I)
        Warmth->B[I] = (uint8_t)(Night ? (I * kNightGainB[Night - 1] + 128u) >> 8 : I);
}

static unsigned AddSat5(unsigned V, unsigned D) { return V + D > 31u ? 31u : V + D; }
static unsigned SubSat5(unsigned V, unsigned D) { return V < D ? 0u : V - D; }

uint16_t MenuWarmth_Pixel(const MenuWarmth_t *Warmth, uint16_t Px)
{
    if (Warmth->Level == 0 || Px == kMenuWarmth_SeeThrough) return Px;
    const unsigned R = Px >> 11, G6 = (Px >> 5) & 63u, B = Px & 31u;
    if (Warmth->Level > CLASSIC_MAX_LEVEL)
        return (uint16_t)((R << 11) | ((unsigned)Warmth->G[G6] << 5) | Warmth->B[B]);
    const unsigned G = G6 >> 1;
    const unsigned Hi = (R >> 4) & (G >> 4) & (B >> 4);
    const unsigned Mid = ((R >> 4) & (G >> 4)) | ((R >> 4) & (B >> 4)) | ((G >> 4) & (B >> 4));
    const unsigned Delta = Hi ? Warmth->Level : Mid ? Warmth->Level >> 1 : 0u;
    if (!Delta) return Px;
    const unsigned G5 = AddSat5(G, Delta >> 1);
    return (uint16_t)((AddSat5(R, Delta) << 11) | (G5 << 6) | ((G6 & 1u) << 5) | SubSat5(B, Delta));
}

void MenuWarmth_Apply(const MenuWarmth_t *Warmth, uint16_t *Pixels, size_t Count)
{
    if (Warmth->Level == 0) return;
    for (size_t I = 0; I < Count; ++I) Pixels[I] = MenuWarmth_Pixel(Warmth, Pixels[I]);
}
