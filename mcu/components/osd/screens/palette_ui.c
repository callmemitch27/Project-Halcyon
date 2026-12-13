#include "palette_ui.h"

#include "custom_palettes.h"
#include "menu_theme.h"
#include "palette.h"
#include "settings_ui.h"
#include "style.h"

static UiList_t List;
static StyleID_t Previous;

static const char *Name(unsigned ID)
{
    static const char *const Names[kNumPalettes] = {
        [kPalette_Default] = "Default", [kPalette_Brown] = "Brown", [kPalette_Blue] = "Blue", [kPalette_Pastel] = "Pastel",
        [kPalette_Green] = "Green", [kPalette_Red] = "Red", [kPalette_DarkBlue] = "Dark blue", [kPalette_Orange] = "Orange",
        [kPalette_DarkGreen] = "Dark green", [kPalette_DarkBrown] = "Dark brown", [kPalette_Grayscale] = "Greyscale",
        [kPalette_Yellow] = "Yellow", [kPalette_Negative] = "Negative", [kPalette_DMG1] = "Game Boy 1", [kPalette_DMG2] = "Game Boy 2",
    };
    return ID < kNumPalettes ? Names[ID] : CustomPal_Name(ID - kNumPalettes);
}
const char *PaletteUI_CurrentName(void) { return Style_GetCurrID() < Style_Count() ? Name(Style_GetCurrID()) : ""; }

static void GetRow(unsigned ID, UiRow_t *Row)
{
    static lv_color_t Colours[4];
    *Row = (UiRow_t){.Name = Name(ID)};
    if (ID == kPalette_Default) { Row->Value = "Game's own"; return; }
    /* Background colours, lightest first: BGR555, the darkest in the top 16 bits. */
    const uint64_t Pal = Pal_GetColor(ID, kPalette_Bg);
    for (unsigned I = 0; I < 4; ++I) {
        const unsigned C = (unsigned)(Pal >> (I * 16)) & 0x7FFF;
        Colours[I] = lv_color_make((C & 31) << 3, (C >> 5 & 31) << 3, (C >> 10 & 31) << 3);
        if (Colours[I].full == lv_color_hex(0xFF00FF).full) Colours[I] = lv_color_hex(0xFF00F0);   /* that one is see-through */
    }
    Row->Swatch = Colours;
}
static void Open(void)
{
    Previous = Style_GetCurrID();
    UiList_Select(&List, Previous < Style_Count() ? Previous : 0);
}
static void Paint(UiPaint_t *P)
{
    const UiHint_t Hints[] = {{"A", "Keep"}, {"B", "Put back"}};
    UiPaint_Title(P, "Palette", false);
    UiPaint_List(P, kUiListY + 2, kUiRowH, kUiRows, Style_Count(), List.Selected, List.SinceMs, GetRow);
    UiPaint_Hints(P, Hints, 2);
}
static bool Button(Button_t B)
{
    const unsigned Before = List.Selected;
    if (UiList_Move(&List, B, Style_Count())) {
        if (List.Selected != Before) Style_Update((StyleID_t)List.Selected);
        return true;
    }
    if (B != kButton_A) return false;
    Style_Save();
    Previous = Style_GetCurrID();
    UiNav_Back();
    return true;
}
static void Close(void) { if (Style_GetCurrID() != Previous) Style_Update(Previous); }

const UiScreen_t PaletteUI = {.StockAccent = kMenuAccent_Palette, .Open = Open, .Paint = Paint, .Button = Button, .Close = Close, .Glass = SettingsUI_GameRunning};
