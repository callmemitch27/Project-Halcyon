#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif
#include "settings_table.h"
#include "settings_ui.h"

#include "brightness.h"
#include "color_correct_usb.h"
#include "dpad_ctl.h"
#include "frameblend.h"
#include "game_list_mode.h"
#include "gbc_color_temp.h"
#include "info_ui.h"
#include "cart_backup_ui.h"
#include "aa_type.h"
#include "battery.h"
#include "low_batt_icon_ctl.h"
#include "link_mode.h"
#include "lynx_stretch.h"
#include "menu_theme.h"
#include "menu_theme_ctl.h"
#include "native_state_ui.h"
#include "palette_ui.h"
#include "pc_backup_mode.h"
#include "player_num.h"
#include "screen_transit_ctl.h"
#include "silent.h"
#include "startup_mode.h"
#include "trade_choice.h"
#include "trade_mode.h"
#include "trade_ui.h"
#include "style.h"
#include "wifi_files_ui.h"

#include <stddef.h>

#define COUNT(Array) (sizeof(Array) / sizeof((Array)[0]))

/* The setting files take A for the next value and B for the previous one, and save it. */
#define STEP(Module) \
    static void Module##_Step(int Direction) { (void)Module##_OnButton(Direction < 0 ? kButton_B : kButton_A, kButtonState_Pressed, NULL); }
#define CHOICE(Module, Get, ...) \
    STEP(Module) \
    static const char *Module##_Value(void) { static const char *const Names[] = {__VA_ARGS__}; return Names[(unsigned)(Get) % COUNT(Names)]; }

CHOICE(FrameBlend, FrameBlend_GetState(), "Off", "On")
CHOICE(ColorCorrectUSB, ColorCorrectUSB_GetState(), "Raw", "Corrected")
CHOICE(ScreenTransitCtl, ScreenTransitCtl_GetState(), "Classic", "Smooth")
CHOICE(LynxStretch, LynxStretch_GetState(), "Original", "Stretch")
CHOICE(LowBattIconCtl, LowBattIconCtl_GetState(), "Always", "Blink", "Hide")
CHOICE(AAType, AAType_GetState(), "Rechargeable", "Alkaline")
CHOICE(SilentMode, SilentMode_GetState(), "Off", "On")
CHOICE(DPadCtl, DPadCtl_GetState(), "Allow", "Ignore")
CHOICE(MenuThemeCtl, MenuTheme_Get(), "Classic", "Soft Tabs", "Kingfisher", "Mono", "Amber", "Pocket LCD", "Grape", "Sakura", "Midnight", "Mint", "Sunset", "Crimson", "Slate", "Forest")
CHOICE(GBCColorTemp, GBCColorTemp_GetLevel(), "Neutral", "Classic 1", "Classic 2", "Classic 3", "Classic 4", "Classic 5",
       "5500K", "5000K", "4500K", "4000K", "3500K", "3000K", "2700K")
CHOICE(GameList, GameList_IsListOnly(), "Covers", "List only")
CHOICE(StartUp, StartUp_GetMode(), "Last game", "Home")
CHOICE(PCBackupMode, PCBackupMode_GetState(), "Off", "On")
CHOICE(PlayerNum, PlayerNum_GetNum(), "", "1", "2", "3", "4", "5", "6", "7", "8")
STEP(Brightness)

/* Rows leave out the fields they do not use. */
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"

static unsigned BrightnessLevel(unsigned *Max)
{
    uint8_t Most;
    const unsigned Level = Brightness_GetChosen(&Most);
    *Max = Most;
    return Level;
}
static const char *BrightnessBlocked(void) { return Brightness_IsOverridden() ? "Power save mode is on.\nReplace the batteries." : NULL; }
/* With ModRetro's pack in, the AA setting does nothing: grey it and name the pack. */
static bool PackIn(void) { return Battery_ShownPercent() >= 0; }
static const char *AABatteriesValue(void) { return PackIn() ? "ModRetro pack" : AAType_Value(); }
static const char *AABatteriesBlocked(void) { return PackIn() ? "The ModRetro pack is in.\nIt shows a percentage." : NULL; }
static const char *PaletteBlocked(void) { return Style_IsGBCMode() ? "Only for Game Boy games." : NULL; }

static bool ShortcutsOn(void)
{
    NativeStateView View;
    NativeStateUI_ReadView(&View);
    return View.Shortcuts;
}
static const char *ShortcutsValue(void) { return ShortcutsOn() ? "On" : "Off"; }
static void ShortcutsStep(int Direction) { (void)Direction; NativeStateUI_SetShortcuts(!ShortcutsOn()); }

static const SettingItem_t Screen[] = {
    {"Frame blend", "Blends frames, like an\noriginal Game Boy screen.", FrameBlend_Value, FrameBlend_Step},
    {"Streaming colour", "Colours of the USB video.", ColorCorrectUSB_Value, ColorCorrectUSB_Step},
    {"Transitions", "How the menu opens\nand closes.", ScreenTransitCtl_Value, ScreenTransitCtl_Step},
    {"Lynx/SMS screen", "Original shape, or stretched\nto fill the screen.", LynxStretch_Value, LynxStretch_Step},
    {"Low battery icon", "Shown during games when\nthe battery is low.", LowBattIconCtl_Value, LowBattIconCtl_Step},
};
static const SettingItem_t Sound[] = {
    {"Brightness", "In a game, use\nMenu + Left/Right.", NULL, Brightness_Step, BrightnessLevel, BrightnessBlocked},
    {"Silent mode", "Turns the speaker off.", SilentMode_Value, SilentMode_Step},
    {"AA batteries", "Sets the battery bars.\nThe pack shows a percentage.", AABatteriesValue, AAType_Step, .Blocked = AABatteriesBlocked},
};
static const SettingItem_t Controls[] = {
    {"Diagonals", "Choose Ignore if a game picks\nup diagonals by accident.", DPadCtl_Value, DPadCtl_Step},
    {"Save state shortcuts", "Menu + Select saves.\nMenu + Start loads.", ShortcutsValue, ShortcutsStep},
    {"Button shortcuts", "All the Menu button shortcuts.", .Opens = &InfoUI_Shortcuts},
};
static const SettingItem_t Colours[] = {
    {"Menu theme", "Colours of the menu.", MenuThemeCtl_Value, MenuThemeCtl_Step},
    {"Game Boy palette", "Colours for Game Boy games.", PaletteUI_CurrentName, .Blocked = PaletteBlocked, .Opens = &PaletteUI},
    /* Every game: the GB/GBC core warms Game Boy games too (Shiny Relay FPGA 18.33). */
    {"Colour temperature", "Classic 1 to 5, or a night\nlight from 5500K to 2700K.", GBCColorTemp_Value, GBCColorTemp_Step},
};
static const SettingItem_t Library[] = {
    {"Game list", "Show covers, or just names.", GameList_Value, GameList_Step},
    {"Start-up", "What opens at power-on. Home\nopens even with a cartridge.", StartUp_Value, StartUp_Step},
};
static const SettingItem_t Connections[] = {
#ifdef CONFIG_CHROMAGIC_WIFI_FILES
    {"Wi-Fi", "Manage the SD card from a\nbrowser or Halcyon Installer.", .Opens = &WifiUI},
    {"Link cable", "Game Boy games with other\nChromatics, without a cable.", LinkMode_CableValue, .Opens = &SettingsUI_LinkCable},
    {"Trade partner", "Trade in Pokemon Crystal\nwithout a second console.", TradeMode_Value, .Opens = &SettingsUI_TradePartner},
#endif
    {"USB transfers", "Lets Halcyon Installer use\nthe SD card over USB.", PCBackupMode_Value, PCBackupMode_Step, .Blocked = PCBackupMode_Blocked},
    {"Player number", "Names this Chromatic's USB\nvideo if you stream several.", PlayerNum_Value, PlayerNum_Step},
};

static const SettingItem_t LinkItems[] = {
    {"Link", "On when every Chromatic is\nrunning the same game.", LinkMode_CableValue, LinkMode_CableStep, .Blocked = LinkMode_CableBlocked},
    {"Players", .HelpNow = LinkMode_PlayersHelp, .Value = LinkMode_PlayersValue, .Step = LinkMode_PlayersStep, .Blocked = LinkMode_ChoiceBlocked},
    {"Connect", .HelpNow = LinkMode_ByHelp, .Value = LinkMode_ByValue, .Step = LinkMode_ByStep, .Blocked = LinkMode_ChoiceBlocked},
};
const SettingPage_t LinkCablePage = {"Link cable", kMenuAccent_System, LinkItems, sizeof(LinkItems) / sizeof(LinkItems[0])};

static const SettingItem_t TradeItems[] = {
    {"Partner", .HelpNow = TradeMode_Help, .Value = TradeMode_Value, .Step = TradeMode_Step, .Blocked = TradeMode_Blocked},
    {"You receive", .HelpNow = TradeChoice_HowHelp, .Value = TradeChoice_HowValue, .Step = TradeChoice_HowStep},
    {"Pokemon", .HelpNow = TradeChoice_MonHelp, .Value = TradeChoice_MonValue, .Blocked = TradeChoice_MonBlocked, .Opens = &TradeUI_Pokemon},
    {"Safety copy", "Keeps what you give away as\na file on the SD card.", TradeChoice_SafetyValue, TradeChoice_SafetyStep, .Blocked = TradeChoice_SafetyBlocked},
};
const SettingPage_t TradePartnerPage = {"Trade partner", kMenuAccent_System, TradeItems, COUNT(TradeItems)};

#ifdef CONFIG_CHROMAGIC_WIFI_FILES
static const char *WifiValue(void) { return WifiFilesUI_IsBusy() ? "Wi-Fi on" : ""; }
#else
#define WifiValue NULL
#endif

const SettingPage_t SettingPages[] = {
    {"Screen", kMenuAccent_Display, Screen, COUNT(Screen)},
    {"Brightness & sound", kMenuAccent_Status, Sound, COUNT(Sound), .Title = "Brightness"},
    {"Controls", kMenuAccent_Controls, Controls, COUNT(Controls)},
    {"Colours & theme", kMenuAccent_Palette, Colours, COUNT(Colours), MenuThemeCtl_Value, .Glass = true, .Title = "Colours"},
    {"Game library", kMenuAccent_Display, Library, COUNT(Library)},
    {"Wi-Fi & USB", kMenuAccent_System, Connections, COUNT(Connections), WifiValue},
    {"Cartridge backup", kMenuAccent_System, .Opens = &CartBackupUI},
    {"About", kMenuAccent_System, .Opens = &InfoUI_About},
};
const unsigned SettingPageCount = COUNT(SettingPages);
