#include "legacy_ui.h"

#include "cart_backup_ui.h"
#include "menu_theme.h"
#include "tab_shared.h"
#include "wifi_files_ui.h"

/* The old texts take their colours from shared styles. */
static void Themed(void) { OSD_ApplyTheme(); }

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
