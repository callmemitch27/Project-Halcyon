#include "info_ui.h"

#include "fw.h"
#include "menu_theme.h"
#include "serial_num.h"

LV_IMG_DECLARE(img_halcyon_emblem);

/* Rows leave out the fields they do not use. */
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"

static const UiHint_t Back[] = {{"B", "Back"}};

static void GetShortcut(unsigned Index, UiRow_t *Row)
{
    static const UiRow_t Rows[] = {
        {"Brightness", "Menu + Left/Right"}, {"Colours", "Menu + Up/Down"}, {"Save state", "Menu + Select"},
        {"Load state", "Menu + Start"}, {"2\xC3\x97 speed", "Hold Menu + B"},
    };
    *Row = Rows[Index];
}
static void ShortcutsPaint(UiPaint_t *P)
{
    UiPaint_Title(P, "Shortcuts", false);
    UiPaint_List(P, kUiListY, kUiRowH, 5, 5, UINT16_MAX, 0, GetShortcut);
    UiPaint_Text(P, 8, kUiListY + 5 * kUiRowH + 3, 144, "Reset the game", false, P->Text);
    UiPaint_Text(P, 8, kUiListY + 6 * kUiRowH + 1, 144, "Menu + A + B + Start + Select", false, P->Accent);
    UiPaint_Hints(P, Back, 1);
}
const UiScreen_t InfoUI_Shortcuts = {.StockAccent = kMenuAccent_Controls, .Paint = ShortcutsPaint};

static void GetVersion(unsigned Index, UiRow_t *Row)
{
    const UiRow_t Rows[] = {
        {"MCU", Firmware_MCUVersion()}, {"FPGA", Firmware_FPGAVersion()}, {"CM", Firmware_ChromaticVersion()}, {"Serial number", SerialNum_Get()},
    };
    *Row = Rows[Index];
}
static void AboutPaint(UiPaint_t *P)
{
    UiPaint_Title(P, "About", false);
    UiPaint_List(P, kUiListY, kUiRowH, 4, SerialNum_IsPresent() ? 4 : 3, UINT16_MAX, 0, GetVersion);
    UiPaint_Sprite(P, (kUiWidth - img_halcyon_emblem.header.w) / 2, 80, &img_halcyon_emblem);
    UiPaint_Hints(P, Back, 1);
}
const UiScreen_t InfoUI_About = {.StockAccent = kMenuAccent_System, .Paint = AboutPaint};
