/* The shared parts of the menu: fonts, painter (ui_paint.c) and navigator (ui_nav.c). */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ui_font.h"
#include "ui_host.h"
#include "ui_paint.h"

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

/* ---- Painter ---- */
static void (*PaintNow)(UiPaint_t *P);
static bool GlassNow;
static uint32_t ClockNow;
static uint32_t LastHash;
static void PaintEvent(lv_event_t *Event)
{
    UiPaint_t P;
    UiPaint_Begin(&P, lv_event_get_draw_ctx(Event), kMenuAccent_Games, GlassNow, ClockNow);
    PaintNow(&P);
}
static void Paint(void (*Fn)(UiPaint_t *P), bool Glass)
{
    PaintNow = Fn; GlassNow = Glass;
    UiPaint_t P;
    UiPaint_Begin(&P, NULL, kMenuAccent_Games, Glass, ClockNow);
    Fn(&P);
    LastHash = P.Hash;
    lv_obj_invalidate(lv_scr_act());
    lv_refr_now(NULL);
}
/* Pixels of Color in a box, and the first and last column holding one. */
static unsigned Ink(int X, int Y, int W, int H, lv_color_t Color, int *First, int *Last)
{
    unsigned Count = 0;
    for (int I = X; I < X + W; ++I)
        for (int J = Y; J < Y + H; ++J)
            if (HostPixel(I, J) == Color.full) {
                if (!Count++ && First) *First = I;
                if (Last) *Last = I;
            }
    return Count;
}

#define LONG_NAME "An Extra Long Game Name That Keeps Going Well Past The Screen"
static UiRow_t Rows[12];
static unsigned RowCount, RowSelected, RowsShown = kUiRows;
static void GetRow(unsigned I, UiRow_t *Out) { assert(I < RowCount); *Out = Rows[I]; }
static void PaintRows(UiPaint_t *P) { UiPaint_List(P, kUiListY, kUiRowH, RowsShown, RowCount, RowSelected, 0, GetRow); }
static void PaintAll(UiPaint_t *P)
{
    const UiHint_t Hints[] = {{"A", "Select"}, {"B", "Back to game"}};
    UiPaint_Title(P, "Castle Quest", true);
    PaintRows(P);
    UiPaint_Hints(P, Hints, 2);
}
static void PaintLongTitle(UiPaint_t *P) { UiPaint_Title(P, LONG_NAME, true); }
static void PaintOddBytes(UiPaint_t *P) { UiPaint_Text(P, 8, 40, 60, "Pok\xC3\xA9mon \xFF\xFE Red And Some More", false, P->Text); }

static void TestRows(void)
{
    const lv_color_t Accent = MenuTheme_AccentHex(kMenuAccent_Games);
    int First, Last, NameEnd;
    RowCount = 2; RowSelected = 1;
    Rows[0] = (UiRow_t){.Name = LONG_NAME, .Value = "Stretch"};
    Rows[1] = (UiRow_t){.Name = "Short", .Value = "Off"};
    Paint(PaintRows, false);
    assert(Ink(0, 16, 160, 14, Accent, &First, &Last) && Last <= 152);
    assert(Ink(0, 16, 160, 14, MenuTheme_Text(), NULL, &NameEnd));
    assert(First - NameEnd > 4);                        /* the name never reaches its value */
    assert(Ink(0, 16, 8, 14, MenuTheme_Text(), NULL, NULL) == 0);

    /* Selected: a filled bar with clipped corners, and bold text in the panel colour. */
    assert(HostPixel(4, 30) == MenuTheme_Panel().full && HostPixel(5, 30) == MenuTheme_Selected(Accent).full);
    assert(HostPixel(155, 43) == MenuTheme_Panel().full && HostPixel(155, 42) == MenuTheme_Selected(Accent).full);
    assert(Ink(8, 31, 60, 12, MenuTheme_Panel(), &First, &Last) && Last - First + 1 == UiPaint_Width("Short", true));

    /* Too wide for bold: normal weight, both ends still on screen. */
    Rows[1] = (UiRow_t){.Name = "Lynx/SMS screen setting", .Value = "Original"};
    assert(UiPaint_Width("Lynx/SMS screen setting", true) + UiPaint_Width("Original", true) + 6 > 144);
    Paint(PaintRows, false);
    assert(Ink(8, 31, 100, 12, MenuTheme_Panel(), &First, &Last) && Last < 8 + UiPaint_Width("Lynx/SMS screen setting", false) + 2);

    /* A long selected name scrolls, inside its own space. */
    Rows[1] = (UiRow_t){.Name = LONG_NAME, .Value = "Off"};
    ClockNow = 0; Paint(PaintRows, false);
    const uint32_t Start = LastHash;
    ClockNow = 500; Paint(PaintRows, false); assert(LastHash == Start);      /* waits first */
    ClockNow = 4000; Paint(PaintRows, false); assert(LastHash != Start);
    assert(Ink(0, 31, 8, 12, MenuTheme_Selected(Accent), NULL, NULL) == 4 * 12);   /* nothing left of the text */
    const int Value = 152 - UiPaint_Width("Off", false);
    assert(Ink(Value - 5, 31, 4, 12, MenuTheme_Selected(Accent), NULL, NULL) == 4 * 12);
    ClockNow = 0;

    Rows[0] = (UiRow_t){.Name = "Load state", .Value = "Empty", .Disabled = true};
    Paint(PaintRows, false);
    assert(Ink(0, 16, 160, 14, MenuTheme_Text(), NULL, NULL) == 0 && Ink(0, 16, 160, 14, Accent, NULL, NULL) == 0);
    assert(Ink(0, 16, 160, 14, MenuTheme_Grey(0x80), NULL, NULL) > 20);
}

static void TestLongList(void)
{
    static const char *const Names[] = {"a", "b", "c", "d", "e", "f", "g", "h", "i", "j", "k", "l"};
    RowCount = 12;
    for (unsigned I = 0; I < 12; ++I) Rows[I] = (UiRow_t){.Name = Names[I]};
    for (RowSelected = 0; RowSelected < 12; ++RowSelected) {
        Paint(PaintRows, false);
        unsigned Bars = 0;
        for (unsigned I = 0; I < kUiRows; ++I) Bars += HostPixel(80, 16 + I * 14 + 6) != MenuTheme_Panel().full;
        assert(Bars == 1);
        assert(Ink(0, 128, 160, 16, MenuTheme_Text(), NULL, NULL) == 0);
    }
    RowSelected = 0;
}

static void TestBarsAndGlass(void)
{
    const lv_color_t Accent = MenuTheme_AccentHex(kMenuAccent_Games);
    RowCount = 2; RowSelected = 0;
    Rows[0] = (UiRow_t){.Name = "Resume"}; Rows[1] = (UiRow_t){.Name = "Cheats", .Value = "2 on"};
    Paint(PaintAll, true);
    assert(HostPixel(159, 0) == Accent.full && HostPixel(0, 12) == Accent.full);
    assert(HostPixel(80, 14) == kSeeThrough && HostPixel(80, 100) == kSeeThrough && HostPixel(80, 131) == kSeeThrough);
    for (int X = 0; X < 160; ++X) for (int Y = 0; Y < 144; ++Y)
        if (Y < 13 || Y >= 132) assert(HostPixel(X, Y) != kSeeThrough);
    Paint(PaintAll, false);
    for (int I = 0; I < 160 * 144; ++I) assert(HostFrame[I].full != kSeeThrough);

    /* A long title stays left of the battery and Wi-Fi icons. */
    for (ClockNow = 0; ClockNow < 20000; ClockNow += 700) {
        Paint(PaintLongTitle, false);
        assert(Ink(127, 0, 33, 13, Accent, NULL, NULL) == 33 * 13);
    }
    ClockNow = 0;
    Paint(PaintOddBytes, false);
    assert(Ink(0, 30, 8, 30, MenuTheme_Text(), NULL, NULL) == 0 && Ink(68, 30, 92, 30, MenuTheme_Text(), NULL, NULL) == 0);
}

static void TestHash(void)
{
    Paint(PaintAll, false);
    const uint32_t Same = LastHash;
    Paint(PaintAll, false); assert(LastHash == Same);
    Rows[1].Value = "3 on"; Paint(PaintAll, false); assert(LastHash != Same); Rows[1].Value = "2 on";
    RowSelected = 1; Paint(PaintAll, false); assert(LastHash != Same); RowSelected = 0;
    Paint(PaintAll, true); assert(LastHash != Same);
    for (MenuTheme_t T = 1; T < kNumMenuThemes; ++T) { MenuTheme_Set(T); Paint(PaintAll, false); assert(LastHash != Same); }
    MenuTheme_Set(kMenuTheme_Classic);
    Paint(PaintAll, false); assert(LastHash == Same);
}

int main(void)
{
    lv_obj_t *Screen = HostScreen();
    lv_obj_add_event_cb(Screen, PaintEvent, LV_EVENT_DRAW_MAIN_END, NULL);
    TestFonts();
    for (MenuTheme_t T = 0; T < kNumMenuThemes; ++T) {
        MenuTheme_Set(T);
        TestRows(); TestLongList(); TestBarsAndGlass();
        char Name[32]; snprintf(Name, sizeof(Name), "paint-%u", T);
        Paint(PaintAll, true); HostPicture(Name);
    }
    MenuTheme_Set(kMenuTheme_Classic);
    TestHash();
    puts("ui: ok");
    return 0;
}
