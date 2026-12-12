#include "wifi_files_ui.h"
#include "native_state_ui.h"
#include "osd_default.h"

#include "battery.h"
#include "menu_mgr.h"
#include "tab_shared.h"
#include "tab_list.h"
#include "tab_dots.h"
#include "tab_table.h"
#include "status/fw.h"
#include "status/brightness.h"
#include "controls/dpad_ctl.h"
#include "controls/hotkeys.h"
#include "palette/style.h"
#include "display/color_correct_lcd.h"
#include "display/color_correct_usb.h"
#include "display/frameblend.h"
#include "palette/gbc_color_temp.h"
#include "display/low_batt_icon_ctl.h"
#include "display/screen_transit_ctl.h"
#include "display/lynx_stretch.h"
#include "palette/custom_palettes.h"
#include "system/startup_mode.h"
#include "system/game_list_mode.h"
#include "display/menu_theme_ctl.h"
#include "menu_theme.h"
#include "menu_theme_images.h"
#include "system/silent.h"
#include "system/player_num.h"
#include "system/serial_num.h"
#include "system/cart_backup_ui.h"
#include "system/pc_backup_mode.h"
#include "system/rom_browser_ui.h"
#include "osd.h"
#include "osd_shared.h"
#include "esp_log.h"

static const char *TAG = "OSDDef";

LV_IMG_DECLARE(menu_status);
LV_IMG_DECLARE(menu_display);
LV_IMG_DECLARE(menu_controls);
LV_IMG_DECLARE(menu_palette);
LV_IMG_DECLARE(menu_palette_gbc);
LV_IMG_DECLARE(menu_system);

static void CreateMenuStatus(lv_obj_t *const pScreen);
static void CreateMenuDisplay(lv_obj_t *const pScreen);
static void CreateMenuControls(lv_obj_t *const pScreen);
static void CreateMenuPalette(lv_obj_t *const pScreen);
static void CreateMenuColorTemp(lv_obj_t *const pScreen);
static bool IsPaletteTabActive(void);
static bool IsColorTempTabActive(void);
static void CreateMenuSystem(lv_obj_t *const pScreen);
static void CreateMenuBackups(void);

void OSD_Default_Init(lv_obj_t *const pScreen)
{
    static OSD_Widget_t MenuMgr = {
        .Name = "MenuMgr",
    };

    MenuThemeImages_Register();
    OSD_Result_t eResult = MenuMgr_Initialize(&MenuMgr, pScreen);

    if (eResult != kOSD_Result_Ok)
    {
        ESP_LOGE(TAG, "Menu manager init failed: %d", eResult);
        return;
    }

    static OSD_Widget_t Battery = {
        .Name = "Battery",
    };

    if ((eResult = Battery_Init(&Battery)) != kOSD_Result_Ok)
    {
        ESP_LOGE(TAG, "Battery widget init failed %d", eResult);
        return;
    }

    CreateMenuStatus(pScreen);
    CreateMenuDisplay(pScreen);
    CreateMenuControls(pScreen);
    CreateMenuPalette(pScreen);
    CreateMenuColorTemp(pScreen);
    CreateMenuSystem(pScreen);
    CreateMenuBackups();

    OSD_AddWidget(&MenuMgr);
    OSD_AddWidget(&Battery);

    ESP_LOGI(TAG, "Default OSD init OK");
}

static void CreateMenuStatus(lv_obj_t *const pScreen)
{
    static TabCollection_t StatusList;
    TabCollection_t *pList = &StatusList;
    OSD_Result_t eResult;

    sys_dlist_init(&StatusList.WidgetList);

    static MenuTab_t Tab_Status = {
        .Widget = {
            .Name = "MenuStatus",
            .fnDraw = TabList_Draw,
            .fnOnButton = Tab_OnButton,
            .fnOnTransition =  TabList_OnTransition,
        },
        .pImageDesc = &menu_status,
        .Menu = &StatusList
    };
    Tab_Status.Accent = lv_color_hex(kMenuAccent_Status);

    if ((eResult = MenuMgr_AddTab(kTabID_Status, &Tab_Status)) != kOSD_Result_Ok)
    {
        ESP_LOGE(TAG, "%s widget init failed %d", Tab_Status.Widget.Name, eResult);
        return;
    }

    static TabItem_t Brightness = {
        .Widget = {
            .Name = "BRIGHTNESS",
            .fnDraw = Brightness_Draw,
            .fnOnTransition = Brightness_OnTransition,
            .fnOnButton = Brightness_OnButton,
        },
    };

    if ((eResult = Tab_AddItem(pList, &Brightness, pScreen)) != kOSD_Result_Ok)
    {
        ESP_LOGE(TAG, "%s tab item init failed %d", Tab_Status.Widget.Name, eResult);
        return;
    }

    static TabItem_t SilentMode = {
        .Widget = {
            .Name = "SILENT MODE",
            .fnDraw = SilentMode_Draw,
            .fnOnButton = SilentMode_OnButton,
            .fnOnTransition = SilentMode_OnTransition,
        },
    };

    if ((eResult = Tab_AddItem(pList, &SilentMode, pScreen)) != kOSD_Result_Ok)
    {
        ESP_LOGE(TAG, "%s tab item init failed %d", SilentMode.Widget.Name, eResult);
        return;
    }

}

static void CreateMenuDisplay(lv_obj_t *const pScreen)
{
    static TabCollection_t DisplayList;
    TabCollection_t *pList = &DisplayList;
    OSD_Result_t eResult;

    sys_dlist_init(&DisplayList.WidgetList);

    static MenuTab_t Tab_Display = {
        .Widget = {
            .Name = "MenuDisplay",
            .fnDraw = TabList_Draw,
            .fnOnButton = Tab_OnButton,
            .fnOnTransition =  TabList_OnTransition,
        },
        .pImageDesc = &menu_display,
        .Menu = &DisplayList,
    };
    Tab_Display.Accent = lv_color_hex(kMenuAccent_Display);

    if ((eResult = MenuMgr_AddTab(kTabID_Display, &Tab_Display)) != kOSD_Result_Ok)
    {
        ESP_LOGE(TAG, "%s widget init failed %d", Tab_Display.Widget.Name, eResult);
        return;
    }

    static TabItem_t FrameBlending = {
        .Widget = {
            .Name = "FRAME BLEND",
            .fnDraw = FrameBlend_Draw,
            .fnOnButton = FrameBlend_OnButton,
            .fnOnTransition = FrameBlend_OnTransition,
        },
    };

    if ((eResult = Tab_AddItem(pList, &FrameBlending, pScreen)) != kOSD_Result_Ok)
    {
        ESP_LOGE(TAG, "%s tab item init failed %d", FrameBlending.Widget.Name, eResult);
        return;
    }

    #ifdef ENABLE_COLOR_CORRECTION
    static TabItem_t ColorCorrection_LCD = {
        .Widget = {
            .Name = "LCD COLOR CORR.",
            .fnDraw = ColorCorrectLCD_Draw,
            .fnOnButton = ColorCorrectLCD_OnButton,
            .fnOnTransition = ColorCorrectLCD_OnTransition,
        },
    };

    if ((eResult = Tab_AddItem(pList, &ColorCorrection_LCD, pScreen)) != kOSD_Result_Ok)
    {
        ESP_LOGE(TAG, "%s tab item init failed %d", ColorCorrection_LCD.Widget.Name, eResult);
        return;
    }
    #endif

    static TabItem_t ColorCorrection_USB = {
        .Widget = {
            .Name = "STREAMING",
            .fnDraw = ColorCorrectUSB_Draw,
            .fnOnButton = ColorCorrectUSB_OnButton,
            .fnOnTransition = ColorCorrectUSB_OnTransition,
        },
    };

    if ((eResult = Tab_AddItem(pList, &ColorCorrection_USB, pScreen)) != kOSD_Result_Ok)
    {
        ESP_LOGE(TAG, "%s tab item init failed %d", ColorCorrection_USB.Widget.Name, eResult);
        return;
    }

    static TabItem_t ScreenTransitCtl = {
        .Widget = {
            .Name = "TRANSITIONS",
            .fnDraw = ScreenTransitCtl_Draw,
            .fnOnButton = ScreenTransitCtl_OnButton,
            .fnOnTransition = ScreenTransitCtl_OnTransition,
        },
    };

    if ((eResult = Tab_AddItem(pList, &ScreenTransitCtl, pScreen)) != kOSD_Result_Ok)
    {
        ESP_LOGE(TAG, "%s tab item init failed %d", ScreenTransitCtl.Widget.Name, eResult);
        return;
    }

    static TabItem_t LynxStretch = {
        .Widget = {
            .Name = "LYNX/SMS SCREEN",
            .fnDraw = LynxStretch_Draw,
            .fnOnButton = LynxStretch_OnButton,
            .fnOnTransition = LynxStretch_OnTransition,
        },
    };

    if ((eResult = Tab_AddItem(pList, &LynxStretch, pScreen)) != kOSD_Result_Ok)
    {
        ESP_LOGE(TAG, "%s tab item init failed %d", LynxStretch.Widget.Name, eResult);
        return;
    }

    static TabItem_t LowBattIconCtl = {
        .Widget = {
            .Name = "LOW BATTERY",
            .fnDraw = LowBattIconCtl_Draw,
            .fnOnButton = LowBattIconCtl_OnButton,
            .fnOnTransition = LowBattIconCtl_OnTransition,
        },
    };

    if ((eResult = Tab_AddItem(pList, &LowBattIconCtl, pScreen)) != kOSD_Result_Ok)
    {
        ESP_LOGE(TAG, "%s tab item init failed %d", LowBattIconCtl.Widget.Name, eResult);
        return;
    }

    /* GAME LIST is here, not in System: a ninth System item ran past the menu frame. */
    static TabItem_t GameList = {
        .Widget = {
            .Name = "GAME LIST",
            .fnDraw = GameList_Draw,
            .fnOnButton = GameList_OnButton,
            .fnOnTransition = GameList_OnTransition,
        },
    };
    if (Tab_AddItem(pList, &GameList, pScreen) != kOSD_Result_Ok) return;

    static TabItem_t MenuThemeItem = {
        .Widget = {
            .Name = "MENU THEME",
            .fnDraw = MenuThemeCtl_Draw,
            .fnOnButton = MenuThemeCtl_OnButton,
            .fnOnTransition = MenuThemeCtl_OnTransition,
        },
    };
    if (Tab_AddItem(pList, &MenuThemeItem, pScreen) != kOSD_Result_Ok) return;
}

static void CreateMenuControls(lv_obj_t *const pScreen)
{
    static TabCollection_t ControlsList;
    TabCollection_t *pList = &ControlsList;

    sys_dlist_init(&ControlsList.WidgetList);
    static MenuTab_t Tab_Controls = {
        .Widget = {
            .Name = "MenuControls",
            .fnDraw = TabDot_Draw,
            .fnOnButton = Tab_OnButton,
            .fnOnTransition =  TabDot_OnTransition,
        },
        .Menu = &ControlsList,
        .pImageDesc = &menu_controls,
    };
    Tab_Controls.Accent = lv_color_hex(kMenuAccent_Controls);

    OSD_Result_t eResult;

    static TabItem_t DPad = {
        .Widget = {
            .Name = "D-PAD",
            .fnDraw = DPadCtl_Draw,
            .fnOnTransition = DPadCtl_OnTransition,
            .fnOnButton = DPadCtl_OnButton,
        },
    };

    if ((eResult = Tab_AddItem(pList, &DPad, pScreen)) != kOSD_Result_Ok)
    {
        ESP_LOGE(TAG, "%s tab item init failed %d", DPad.Widget.Name, eResult);
        return;
    }

    static TabItem_t HotKeyPages[] = {
        { .Widget = { .Name = "HK: BRIGHTNESS",     .fnDraw = HotKeys_DrawBrightness,     .fnOnTransition = HotKeys_OnTransition } },
        { .Widget = { .Name = "HK: PAL/COLOR TEMP", .fnDraw = HotKeys_DrawColorTemp,      .fnOnTransition = HotKeys_OnTransition } },
        { .Widget = { .Name = "HK: RESET EMU",      .fnDraw = HotKeys_DrawResetEmulation, .fnOnTransition = HotKeys_OnTransition } },
        { .Widget = { .Name = "HK: SAVE STATE",     .fnDraw = HotKeys_DrawSaveState,      .fnOnTransition = HotKeys_OnTransition } },
        { .Widget = { .Name = "HK: LOAD STATE",     .fnDraw = HotKeys_DrawLoadState,      .fnOnTransition = HotKeys_OnTransition } },
        { .Widget = { .Name = "HK: 2X SPEED",       .fnDraw = HotKeys_DrawSpeed,          .fnOnTransition = HotKeys_OnTransition } },
    };

    for (size_t i = 0; i < ARRAY_SIZE(HotKeyPages); i++)
    {
        if ((eResult = Tab_AddItem(pList, &HotKeyPages[i], pScreen)) != kOSD_Result_Ok)
        {
            ESP_LOGE(TAG, "%s tab item init failed %d", HotKeyPages[i].Widget.Name, eResult);
            return;
        }
    }

    if ((eResult = MenuMgr_AddTab(kTabID_Controls, &Tab_Controls)) != kOSD_Result_Ok)
    {
        ESP_LOGE(TAG, "%s widget init failed %d", Tab_Controls.Widget.Name, eResult);
        return;
    }

}

static void CreateMenuPalette(lv_obj_t *const pScreen)
{
    static TabCollection_t PaletteList;
    TabCollection_t *pList = &PaletteList;
    OSD_Result_t eResult;

    sys_dlist_init(&PaletteList.WidgetList);

    static MenuTab_t Tab_Palette = {
        .Widget = {
            .Name = "MenuPalette",
            .fnDraw = TabTable_Draw,
            .fnOnButton = Tab_OnButton, 
            .fnOnTransition =  TabList_OnTransition,  // TabTable has same object lifetime behavior as TabList
        },
        .pImageDesc = &menu_palette,
        .fnIsActive = IsPaletteTabActive,
        .Menu = &PaletteList,
    };
    Tab_Palette.Accent = lv_color_hex(kMenuAccent_Palette);  // Unused in actual selection

    static TabItem_t PaletteOpts[kStyle_MaxPalettes];
    const char *PaletteStyleNames[kStyle_MaxPalettes] = {
        [kPalette_Default]   = "DEFAULT",
        [kPalette_Brown]     = "BROWN",          // Up
        [kPalette_Blue]      = "BLUE",           // Left
        [kPalette_Pastel]    = "PASTEL",         // Down
        [kPalette_Green]     = "GREEN",          // Right
        [kPalette_Red]       = "RED",            // Up + A
        [kPalette_DarkBlue]  = "DARK BLUE",      // Left + A 
        [kPalette_Orange]    = "ORANGE",         // Down + A
        [kPalette_DarkGreen] = "DARK GREEN",     // Right + A
        [kPalette_DarkBrown] = "DARK BROWN",     // Up + B
        [kPalette_Grayscale] = "GRAYSCALE",      // Left + B
        [kPalette_Yellow]    = "YELLOW",         // Down + B
        [kPalette_Negative]  = "NEGATIVE",       // Right + B
        [kPalette_DMG1]      = "DMG1: GAMEBOY",  // Right + A + B
        [kPalette_DMG2]      = "DMG2: GAMEBOY"   // Left + A + B
    };

    /* Custom palettes from CHROMAGIC/PALETTES (read at power-on) follow the built-in ones. */
    for (unsigned Custom = 0; Custom < CustomPal_Count() && kNumPalettes + Custom < kStyle_MaxPalettes; ++Custom)
        PaletteStyleNames[kNumPalettes + Custom] = CustomPal_Name(Custom);

    for (StyleID_t ID = 0; ID < Style_Count(); ID++)
    {
        PaletteOpts[ID] = (TabItem_t){
            .Widget = {
                .Name = PaletteStyleNames[ID],
                .fnDraw = Style_Draw,
                .fnOnButton = Style_OnButton,
                .fnOnTransition = Style_OnTransition,
            },
        };

        if ((eResult = Tab_AddItem(pList, &PaletteOpts[ID], pScreen)) != kOSD_Result_Ok)
        {
            ESP_LOGE(TAG, "%s tab item init failed %d", PaletteOpts[ID].Widget.Name, eResult);
            return;
        }
    }

    if ((eResult = MenuMgr_AddTab(kTabID_Palette, &Tab_Palette)) != kOSD_Result_Ok)
    {
        ESP_LOGE(TAG, "%s widget init failed %d", Tab_Palette.Widget.Name, eResult);
        return;
    }
}

/* ModRetro v4.6: in color games the Palette tab is replaced by a Color
 * Temp tab. Magic Trick also treats Game Gear games as color games
 * (Style_SetGBCMode is set for them in fpga_rx.c). */
static void CreateMenuColorTemp(lv_obj_t *const pScreen)
{
    static TabCollection_t ColorTempList;
    static TabItem_t ColorTempItem;
    static MenuTab_t Tab_ColorTemp = {
        .Widget = {
            .Name = "MenuColorTemp",
            .fnDraw = TabList_Draw,
            .fnOnButton = Tab_OnButton,
            .fnOnTransition = TabList_OnTransition,
        },
        .pImageDesc = &menu_palette_gbc,
        .Menu = &ColorTempList,
        .fnIsActive = IsColorTempTabActive,
    };

    OSD_Result_t eResult;

    sys_dlist_init(&ColorTempList.WidgetList);

    Tab_ColorTemp.Accent = lv_color_hex(kMenuAccent_Palette);

    ColorTempItem = (TabItem_t){
        .Widget = {
            .Name = "COLOR TEMP",
            .fnDraw = GBCColorTemp_Draw,
            .fnOnButton = GBCColorTemp_OnButton,
            .fnOnTransition = GBCColorTemp_OnTransition,
        },
    };

    if ((eResult = Tab_AddItem(&ColorTempList, &ColorTempItem, pScreen)) != kOSD_Result_Ok)
    {
        ESP_LOGE(TAG, "%s tab item init failed %d", ColorTempItem.Widget.Name, eResult);
        return;
    }

    if ((eResult = MenuMgr_AddTab(kTabID_ColorTemp, &Tab_ColorTemp)) != kOSD_Result_Ok)
    {
        ESP_LOGE(TAG, "%s widget init failed %d", Tab_ColorTemp.Widget.Name, eResult);
        return;
    }
}

static bool IsPaletteTabActive(void)
{
    return !Style_IsGBCMode();
}

static bool IsColorTempTabActive(void)
{
    return Style_IsGBCMode();
}

static void CreateMenuSystem(lv_obj_t *const pScreen)
{
    static TabCollection_t SystemList;
    TabCollection_t *pList = &SystemList;
    OSD_Result_t eResult;

    sys_dlist_init(&SystemList.WidgetList);

    static MenuTab_t Tab_System = {
        .Widget = {
            .Name = "MenuSystem",
            .fnDraw = TabList_Draw,
            .fnOnButton = Tab_OnButton,
            .fnOnTransition = TabList_OnTransition,
        },
        .pImageDesc = &menu_system,
        .Menu = &SystemList,
    };
    Tab_System.Accent = lv_color_hex(kMenuAccent_System);

    static TabItem_t SaveStates = { .Widget = {
        .Name="SAVE STATES", .fnDraw=NativeStateUI_Draw,
        .fnOnButton=NativeStateUI_OnButton, .fnOnTransition=NativeStateUI_OnTransition,
    }};
    if(Tab_AddItem(pList,&SaveStates,pScreen)!=kOSD_Result_Ok)return;

    static TabItem_t Firmware = {
        .Widget = {
            .Name = "FIRMWARE",
            .fnDraw = Firmware_Draw,
            .fnOnTransition = Firmware_OnTransition,
            .fnOnButton = Firmware_OnButton,
        },
    };

    if ((eResult = Tab_AddItem(pList, &Firmware, pScreen)) != kOSD_Result_Ok)
    {
        ESP_LOGE(TAG, "%s tab item init failed %d", Firmware.Widget.Name, eResult);
        return;
    }

    static TabItem_t PlayerNum = {
        .Widget = {
            .Name = "PLAYER #",
            .fnDraw = PlayerNum_Draw,
            .fnOnButton = PlayerNum_OnButton,
            .fnOnTransition = PlayerNum_OnTransition,
        },
    };

    if ((eResult = Tab_AddItem(pList, &PlayerNum, pScreen)) != kOSD_Result_Ok)
    {
        ESP_LOGE(TAG, "%s tab item init failed %d", PlayerNum.Widget.Name, eResult);
        return;
    }

    static TabItem_t CartBackup = {
        .Widget = {
            .Name = "CART BACKUP",
            .fnDraw = CartBackupUI_Draw,
            .fnOnButton = CartBackupUI_OnButton,
            .fnOnTransition = CartBackupUI_OnTransition,
        },
    };

    if ((eResult = Tab_AddItem(pList, &CartBackup, pScreen)) != kOSD_Result_Ok)
    {
        ESP_LOGE(TAG, "%s tab item init failed %d", CartBackup.Widget.Name,
                 eResult);
        return;
    }

    static TabItem_t PCBackupMode = {
        .Widget = {
            .Name = "USB TRANSFERS",
            .fnDraw = PCBackupMode_Draw,
            .fnOnButton = PCBackupMode_OnButton,
            .fnOnTransition = PCBackupMode_OnTransition,
        },
    };

    if ((eResult = Tab_AddItem(pList, &PCBackupMode, pScreen)) !=
        kOSD_Result_Ok)
    {
        ESP_LOGE(TAG, "%s tab item init failed %d",
                 PCBackupMode.Widget.Name, eResult);
        return;
    }

#ifdef CONFIG_CHROMAGIC_WIFI_FILES
    static TabItem_t WifiFiles = {
        .Widget = {
            .Name = "WI-FI",
            .fnDraw = WifiFilesUI_Draw,
            .fnOnButton = WifiFilesUI_OnButton,
            .fnOnTransition = WifiFilesUI_OnTransition,
        },
    };
    if (Tab_AddItem(pList, &WifiFiles, pScreen) != kOSD_Result_Ok) return;
#endif

    static TabItem_t StartUp = {
        .Widget = {
            .Name = "START-UP",
            .fnDraw = StartUp_Draw,
            .fnOnButton = StartUp_OnButton,
            .fnOnTransition = StartUp_OnTransition,
        },
    };
    if (Tab_AddItem(pList, &StartUp, pScreen) != kOSD_Result_Ok) return;

    if (SerialNum_IsPresent())
    {
        static TabItem_t SerialNumber = {
            .Widget = {
                .Name = "SERIAL #",
                .fnDraw = SerialNum_Draw,
                .fnOnTransition = SerialNum_OnTransition,
            },
        };

        if ((eResult = Tab_AddItem(pList, &SerialNumber, pScreen)) != kOSD_Result_Ok)
        {
            ESP_LOGE(TAG, "%s tab item init failed %d", SerialNumber.Widget.Name, eResult);
            return;
        }
    }

    if ((eResult = MenuMgr_AddTab(kTabID_System, &Tab_System)) != kOSD_Result_Ok)
    {
        ESP_LOGE(TAG, "%s widget init failed %d", Tab_System.Widget.Name, eResult);
        return;
    }
}

static void CreateMenuBackups(void)
{
    static MenuTab_t Backups = {
        .Widget = {
            .Name = "GAMES",
            .fnDraw = RomBrowserUI_Draw,
            .fnOnButton = RomBrowserUI_OnButton,
            .fnOnTransition = RomBrowserUI_OnTransition,
        },
        .pImageDesc = &menu_system,
    };
    Backups.Accent = lv_color_hex(kMenuAccent_Games);
    const OSD_Result_t Result = MenuMgr_AddTab(kTabID_Backups, &Backups);
    if (Result != kOSD_Result_Ok)
    {
        ESP_LOGE(TAG, "BACKUPS menu init failed %d", Result);
    }
}
