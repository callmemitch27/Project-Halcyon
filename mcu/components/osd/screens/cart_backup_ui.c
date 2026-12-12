#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif
#include "cart_backup_ui.h"

#include "freertos/FreeRTOS.h"
#include "menu_theme.h"
#include "pc_backup_mode.h"
#include "wifi_files_ui.h"

#include <stdio.h>
#include <string.h>

typedef struct {
    enum { kBackupIdle, kBackupRunning, kBackupDone, kBackupFailed } State;
    uint8_t Percent;
    char Detail[64];
} Backup_t;
static Backup_t B;
static CartBackupStartCallback_t StartBackup;
static portMUX_TYPE BackupLock = portMUX_INITIALIZER_UNLOCKED;

static void Set(int State, uint8_t Percent, const char *Detail)
{
    portENTER_CRITICAL(&BackupLock);
    B.State = State;
    B.Percent = Percent > 100 ? 100 : Percent;
    snprintf(B.Detail, sizeof(B.Detail), "%s", Detail ? Detail : "");
    portEXIT_CRITICAL(&BackupLock);
}
static Backup_t Read(void)
{
    portENTER_CRITICAL(&BackupLock);
    const Backup_t Copy = B;
    portEXIT_CRITICAL(&BackupLock);
    return Copy;
}
void CartBackupUI_RegisterStartCallback(CartBackupStartCallback_t Callback) { StartBackup = Callback; }
void CartBackupUI_SetProgress(uint8_t Percent, const char *pStage) { Set(kBackupRunning, Percent, pStage); }
void CartBackupUI_SetComplete(const char *pPath)
{
    const char *Name = pPath ? strrchr(pPath, '/') : NULL;
    Set(kBackupDone, 100, Name ? Name + 1 : pPath);
}
void CartBackupUI_SetError(const char *pError) { Set(kBackupFailed, 0, pError); }
bool CartBackupUI_IsRunning(void) { return Read().State == kBackupRunning; }

static const char *Blocked(void)
{
#ifdef CONFIG_CHROMAGIC_WIFI_FILES
    if (WifiFilesUI_IsBusy()) return "Wi-Fi is on.\nTurn it off to back up.";
#endif
    return PCBackupMode_GetState() == kPCBackupModeState_On ? "USB transfers are on.\nTurn them off in Settings." : NULL;
}
static void BackupPaint(UiPaint_t *P)
{
    const Backup_t Now = Read();
    const char *Why = Now.State == kBackupRunning ? NULL : Blocked();
    const UiHint_t Wait = {NULL, "Please wait"}, Back = {"B", "Back"};
    const UiHint_t Hints[] = {{"A", Now.State == kBackupIdle ? "Start" : Now.State == kBackupDone ? "Back up again" : "Try again"}, Back};
    UiPaint_Title(P, "Cart backup", false);
    if (Why) UiPaint_Note(P, 30, Why);
    else if (Now.State == kBackupIdle) UiPaint_Note(P, 30, "Copies the cartridge's game\nand its save to the SD card.");
    else if (Now.State == kBackupRunning) {
        UiPaint_Note(P, 44, Now.Detail);
        UiPaint_Progress(P, 62, Now.Percent);
    } else {
        UiPaint_Note(P, 30, Now.State == kBackupDone ? "Saved to the SD card:" : "The backup did not work.");
        if (Now.State == kBackupDone) UiPaint_Scroll(P, 8, 44, 144, Now.Detail, true, P->Text, P->OpenedMs);
        else UiPaint_Note(P, 44, Now.Detail);
    }
    if (Now.State == kBackupRunning) UiPaint_Hints(P, &Wait, 1);
    else if (Why) UiPaint_Hints(P, &Back, 1);
    else UiPaint_Hints(P, Hints, 2);
}
static bool BackupButton(Button_t Button)
{
    if (CartBackupUI_IsRunning()) return true;
    if (Button != kButton_A) return Button != kButton_B;
    if (Blocked() || !StartBackup) return true;
    CartBackupUI_SetProgress(0, "Starting");
    const esp_err_t Error = StartBackup();
    if (Error != ESP_OK) CartBackupUI_SetError(esp_err_to_name(Error));
    return true;
}
const UiScreen_t CartBackupUI = {.StockAccent = kMenuAccent_System, .Paint = BackupPaint, .Button = BackupButton};
