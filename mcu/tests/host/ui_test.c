/* The shared parts of the menu: fonts, painter (ui_paint.c) and navigator (ui_nav.c). */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ui_font.h"

static void TestFonts(void)
{
    const lv_font_t *Fonts[] = {&halcyon_ui, &halcyon_ui_bold};
    for (unsigned F = 0; F < 2; ++F) {
        assert(lv_font_get_line_height(Fonts[F]) == 9);
        for (uint32_t C = 0x20; C <= 0x80; ++C) {
            const uint32_t Letter = C == 0x7F ? 0xD7 : C == 0x80 ? 0x2026 : C;
            lv_font_glyph_dsc_t G;
            assert(Fonts[F]->get_glyph_dsc(Fonts[F], &G, Letter, 0));
            assert(G.adv_w >= 1 && G.adv_w <= 9 && G.box_w <= G.adv_w);
            assert(G.ofs_y >= -2 && G.ofs_y + G.box_h <= 7);
            if (Letter == ' ') continue;
            assert(G.ofs_x + G.box_w < G.adv_w);   /* letters never touch */
            const uint8_t *Bits = Fonts[F]->get_glyph_bitmap(Fonts[F], Letter);
            unsigned Ink = 0;
            for (unsigned B = 0; B < (G.box_w * G.box_h + 7u) / 8; ++B) Ink |= Bits[B];
            assert(Ink);
        }
        /* A letter it lacks comes from the old font instead of a box. */
        assert(Fonts[F]->fallback != NULL);
    }
    assert(lv_txt_get_width("Game Boy Color", 14, &halcyon_ui, 0, LV_TEXT_FLAG_NONE) <= 80);
}

int main(void)
{
    lv_init();
    TestFonts();
    puts("ui: ok");
    return 0;
}
