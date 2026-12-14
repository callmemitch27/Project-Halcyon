#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif
#include "osd_default.h"

#include "battery.h"
#include "games_ui.h"
#include "home_ui.h"
#include "osd.h"
#include "quick_menu_ui.h"
#include "rom_browser_ui.h"
#include "settings_ui.h"
#include "states_ui.h"
#include "ui_nav.h"
#include "wifi_files_ui.h"

#include "esp_log.h"

static const char *TAG = "OSDDef";

static const UiScreen_t *PickGames(void) { return &GamesUI; }
static const UiScreen_t *PickFavourites(void) { return &FavouritesUI; }

void OSD_Default_Init(lv_obj_t *const pScreen)
{
    (void)pScreen;
    static OSD_Widget_t Menu = {.Name = "Menu"}, Battery = {.Name = "Battery"};
    OSD_Result_t eResult;

    if ((eResult = UiNav_Initialize(&Menu)) != kOSD_Result_Ok || (eResult = Battery_Init(&Battery)) != kOSD_Result_Ok)
    {
        ESP_LOGE(TAG, "Menu init failed: %d", eResult);
        return;
    }

    UiNav_SetMain(kUiMain_First, QuickMenuUI_Pick);   /* Home, or the running game's menu */
    UiNav_SetMain(kUiMain_Games, PickGames);
    UiNav_SetMain(kUiMain_Favourites, PickFavourites);
    UiNav_SetMain(kUiMain_Settings, SettingsUI_Pick);
    UiNav_RegisterResume(HomeUI_GameRunning, RomBrowserUI_Resume);
    UiNav_RegisterShortcut(StatesUI_TakeShortcut);
    SettingsUI_RegisterGameRunning(HomeUI_GameRunning);
#ifdef CONFIG_CHROMAGIC_WIFI_FILES
    UiNav_RegisterWifi(WifiFilesUI_IsConnected);
#endif

    /* The battery is drawn over the menu's title bar. */
    OSD_AddWidget(&Menu);
    OSD_AddWidget(&Battery);

    ESP_LOGI(TAG, "Default OSD init OK");
}
