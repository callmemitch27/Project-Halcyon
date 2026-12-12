#include "menu_theme.h"

#include <stddef.h>

typedef struct {
    const char *pName;
    uint32_t Accent;        /* every tab; 0 = one colour per tab */
    uint32_t Selected;      /* 0 = the tab's colour */
    uint32_t Panel, Text;
} Theme_t;

static const Theme_t Themes[kNumMenuThemes] = {
    [kMenuTheme_Classic]    = {"CLASSIC",    0,        0,        0x000000, 0xFFFFFF},
    [kMenuTheme_SoftTabs]   = {"SOFT TABS",  0,        0,        0x000000, 0xFFFFFF},
    [kMenuTheme_Kingfisher] = {"KINGFISHER", 0x35B6C4, 0xFFA34D, 0x06151A, 0xFFFFFF},
    [kMenuTheme_Mono]       = {"MONO",       0xE4E4E4, 0xFFFFFF, 0x0C0C0C, 0xFFFFFF},
    [kMenuTheme_Amber]      = {"AMBER",      0xFFB02E, 0xFFB02E, 0x140D02, 0xFFE2AD},
    [kMenuTheme_PocketLCD]  = {"POCKET LCD", 0x9DB06A, 0xC9D99A, 0x151C10, 0xDCE8B8},
    [kMenuTheme_Grape]      = {"GRAPE",      0xA98BF0, 0x8FF0C4, 0x100A1D, 0xFFFFFF},
};

static const struct { uint32_t Stock, Soft; } SoftAccents[] = {
    {kMenuAccent_Status,   0xD98880},
    {kMenuAccent_Display,  0xE3C878},
    {kMenuAccent_Controls, 0x86B9D6},
    {kMenuAccent_Palette,  0xAF93CF},
    {kMenuAccent_System,   0xD58FAE},
    {kMenuAccent_Games,    0x8FC79A},
};

static MenuTheme_t eCurrent;
static lv_color_t TabAccent;

void MenuTheme_Set(MenuTheme_t eTheme)
{
    eCurrent = (unsigned)eTheme < kNumMenuThemes ? eTheme : kMenuTheme_Classic;
}

MenuTheme_t MenuTheme_Get(void) { return eCurrent; }

const char *MenuTheme_Name(MenuTheme_t eTheme)
{
    return (unsigned)eTheme < kNumMenuThemes ? Themes[eTheme].pName : "";
}

lv_color_t MenuTheme_Accent(lv_color_t Stock)
{
    if (Themes[eCurrent].Accent) return lv_color_hex(Themes[eCurrent].Accent);
    if (eCurrent == kMenuTheme_SoftTabs)
    {
        for (size_t i = 0; i < sizeof(SoftAccents) / sizeof(SoftAccents[0]); i++)
        {
            if (lv_color_hex(SoftAccents[i].Stock).full == Stock.full) return lv_color_hex(SoftAccents[i].Soft);
        }
    }
    return Stock;
}

lv_color_t MenuTheme_AccentHex(uint32_t Stock) { return MenuTheme_Accent(lv_color_hex(Stock)); }

lv_color_t MenuTheme_Selected(lv_color_t Accent)
{
    return Themes[eCurrent].Selected ? lv_color_hex(Themes[eCurrent].Selected) : Accent;
}

lv_color_t MenuTheme_Panel(void) { return lv_color_hex(Themes[eCurrent].Panel); }
lv_color_t MenuTheme_Text(void) { return lv_color_hex(Themes[eCurrent].Text); }

lv_color_t MenuTheme_Grey(uint8_t Level)
{
    const uint32_t Text = Themes[eCurrent].Text;
    return lv_color_make((Text >> 16 & 0xFF) * Level / 255, (Text >> 8 & 0xFF) * Level / 255, (Text & 0xFF) * Level / 255);
}

void MenuTheme_SetTabAccent(lv_color_t Accent) { TabAccent = Accent; }
lv_color_t MenuTheme_TabAccent(void) { return TabAccent; }
