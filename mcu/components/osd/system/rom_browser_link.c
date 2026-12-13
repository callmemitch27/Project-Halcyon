#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif
#include "rom_browser_ui.h"

#include "pc_backup_mode.h"
#include "wifi_files_ui.h"

/* What the game browser in main/ offers the menu's screens. */
static RomBrowserDataSource_t Source;
static RomBrowserAsync_t Async;

void RomBrowserUI_RegisterDataSource(const RomBrowserDataSource_t *pSource) { Source = pSource ? *pSource : (RomBrowserDataSource_t){0}; }
void RomBrowserUI_RegisterAsync(const RomBrowserAsync_t *Backend) { Async = Backend ? *Backend : (RomBrowserAsync_t){0}; }
const RomBrowserDataSource_t *RomBrowserUI_GetSource(void) { return &Source; }
const RomBrowserAsync_t *RomBrowserUI_GetAsync(void) { return &Async; }

void RomBrowserUI_Resume(void) { if (Source.Resume) Source.Resume(); }
bool RomBrowserUI_CanQuit(void) { return Source.StopGame && (!Source.CanStop || Source.CanStop()); }
bool RomBrowserUI_RunningGame(char *Title, size_t Size)
{
    bool Running = false;
    return Source.LastGame && Source.LastGame(Title, Size, &Running, NULL) && Running;
}
const char *RomBrowserUI_Blocked(void)
{
#ifdef CONFIG_CHROMAGIC_WIFI_FILES
    if (WifiFilesUI_IsBusy()) return "Wi-Fi is on.\nTurn it off to play.";
#endif
    return PCBackupMode_GetState() == kPCBackupModeState_On ? "USB transfers are on.\nTurn them off in Settings." : NULL;
}
