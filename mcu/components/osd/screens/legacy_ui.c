#include "legacy_ui.h"

#include "cart_backup_ui.h"
#include "menu_theme.h"
#include "rom_browser_ui.h"
#include "tab_shared.h"
#include "wifi_files_ui.h"

/* The old texts take their colours from shared styles. */
static void Themed(void) { OSD_ApplyTheme(); }

/* ---- Games ---- */
static bool Quitting;
static void GamesOpen(void)
{
    Themed();
    Quitting = false;
    RomBrowserUI_RequestBrowse();   /* the systems: Home has the last game */
}
static void GamesPaint(UiPaint_t *P) { UiPaint_Title(P, "Games", RomBrowserUI_AtTop()); }
static void GamesDraw(lv_obj_t *Screen)
{
    Tab_DrawCtx_t Draw = {.pScreen = Screen, .AccentColor = MenuTheme_AccentHex(kMenuAccent_Games)};
    (void)RomBrowserUI_Draw(&Draw);
    if (Quitting && !RomBrowserUI_IsStopping()) {
        Quitting = false;
        const RomBrowserDataSource_t *S = RomBrowserUI_GetSource();
        if (!S->Running || !S->Running()) UiNav_GoMain(kUiMain_First);
    }
}
static bool GamesButton(Button_t B)
{
    if (RomBrowserUI_IsStopping()) return true;
    const bool Systems = RomBrowserUI_HasPickerFocus();
    /* The systems are a column here: left and right change menu. */
    if (B == kButton_Left || B == kButton_Right) return !Systems && RomBrowserUI_HandleHorizontal(B, kButtonState_Pressed);
    if (B == kButton_B && RomBrowserUI_AtTop()) return false;
    const bool FromGame = RomBrowserUI_CheatsFromGame();
    (void)RomBrowserUI_OnButton(B, kButtonState_Pressed, NULL);
    if (FromGame && !RomBrowserUI_CheatsFromGame()) UiNav_GoMain(kUiMain_First);
    /* Up from the first one used to go to the icon tabs. */
    else if (Systems && B == kButton_Up && !RomBrowserUI_HasPickerFocus()) (void)RomBrowserUI_OnButton(kButton_Down, kButtonState_Pressed, NULL);
    return true;
}
static void GamesClose(void) { (void)RomBrowserUI_OnTransition(NULL); }
const UiScreen_t LegacyUI_Games = {.StockAccent = kMenuAccent_Games, .Open = GamesOpen, .Paint = GamesPaint, .Draw = GamesDraw, .Button = GamesButton, .Close = GamesClose};

/* Both after the change of screen, which drops older requests. */
void LegacyUI_QuitGame(void) { UiNav_GoMain(kUiMain_Games); RomBrowserUI_RequestQuit(); Quitting = true; }
void LegacyUI_GameCheats(void) { UiNav_GoMain(kUiMain_Games); RomBrowserUI_RequestActiveCheats(); }

/* ---- Wi-Fi ---- */
static void WifiOpen(void) { Themed(); (void)WifiFilesUI_OnButton(kButton_A, kButtonState_Pressed, NULL); }
static void WifiPaint(UiPaint_t *P) { UiPaint_Title(P, "Wi-Fi", false); }
static void WifiDraw(lv_obj_t *Screen) { (void)WifiFilesUI_Draw(Screen); }
static bool WifiButton(Button_t B)
{
    (void)WifiFilesUI_OnButton(B, kButtonState_Pressed, NULL);
    return WifiFilesUI_IsOpen();   /* B on its first page closes it */
}
static void WifiClose(void) { (void)WifiFilesUI_OnTransition(NULL); }
const UiScreen_t LegacyUI_Wifi = {.StockAccent = kMenuAccent_System, .Open = WifiOpen, .Paint = WifiPaint, .Draw = WifiDraw, .Button = WifiButton, .Close = WifiClose};

/* ---- Cartridge backup ---- */
static void BackupPaint(UiPaint_t *P)
{
    static const UiHint_t Back = {"B", "Back"}, Wait = {NULL, "Please wait"};
    UiPaint_Title(P, "Cart backup", false);
    UiPaint_Hints(P, CartBackupUI_IsRunning() ? &Wait : &Back, 1);
}
static void BackupDraw(lv_obj_t *Screen) { (void)CartBackupUI_Draw(Screen); }
static bool BackupButton(Button_t B)
{
    if (CartBackupUI_IsRunning()) return true;
    if (B == kButton_B) return false;
    (void)CartBackupUI_OnButton(B, kButtonState_Pressed, NULL);
    return true;
}
static void BackupClose(void) { (void)CartBackupUI_OnTransition(NULL); }
const UiScreen_t LegacyUI_CartBackup = {.StockAccent = kMenuAccent_System, .Open = Themed, .Paint = BackupPaint, .Draw = BackupDraw, .Button = BackupButton, .Close = BackupClose};
