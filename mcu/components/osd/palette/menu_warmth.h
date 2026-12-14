/* Halcyon: the colour temperature setting applied to the menu as well as the game.
 * The cores warm only the game picture (fpga vid_system_top.v); the menu overlay is
 * mixed in after that, so the MCU warms the menu's pixels itself before sending them,
 * with the same maths per level. The boot intro is sent without this and stays neutral. */
#pragma once

#include <stddef.h>
#include <stdint.h>

enum { kMenuWarmth_SeeThrough = 0xF81F };   /* the overlay's see-through colour, never changed or produced */

typedef struct {
    uint8_t Level;      /* setting value, 0 (neutral) .. 12 */
    uint8_t G[64];      /* night style: 6-bit green in, out */
    uint8_t B[32];      /* night style: 5-bit blue in, out */
} MenuWarmth_t;

/* Level as stored by the Colour temperature setting: 0 neutral, 1 to 5 Classic,
 * 6 to 12 night (5500K to 2700K). Out-of-range values act as the nearest. */
void MenuWarmth_Build(MenuWarmth_t *Warmth, unsigned Level);

/* One RGB565 pixel (R in the high bits, as LVGL draws it). */
uint16_t MenuWarmth_Pixel(const MenuWarmth_t *Warmth, uint16_t Px);

/* Warm Count pixels in place. Does nothing at level 0. */
void MenuWarmth_Apply(const MenuWarmth_t *Warmth, uint16_t *Pixels, size_t Count);
