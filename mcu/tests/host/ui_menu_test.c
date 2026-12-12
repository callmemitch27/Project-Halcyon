/* The whole menu as the Chromatic starts it: OSD_Default_Init, the real buttons, every screen. */
#undef NDEBUG
#include "ui_host.h"
#include "battery.h"
#include "button.h"
#include "fast_forward_ui.h"
#include "fw.h"
#include "home_ui.h"
#include "games_ui.h"
#include "mutex.h"
#include "native_state_ui.h"
#include "osd.h"
#include "osd_default.h"
#include "osd_shared.h"
#include "quick_menu_ui.h"
#include "rom_browser_ui.h"
#include "settings.h"
#include "settings_ui.h"
#include "states_ui.h"

static uint64_t ClockMs;
int64_t esp_timer_get_time(void) { return (int64_t)ClockMs * 1000; }
MutexResult_t Mutex_Take(MutexKey_t Key) { (void)Key; return kMutexResult_Ok; }
MutexResult_t Mutex_Give(MutexKey_t Key) { (void)Key; return kMutexResult_Ok; }
OSD_Result_t Settings_Update(const SettingKey_t Key, const uint32_t Value) { (void)Key; (void)Value; return kOSD_Result_Ok; }
OSD_Result_t Settings_Commit(void) { return kOSD_Result_Ok; }

static bool Playing;
static esp_err_t Open(size_t *Count) { *Count = 2; return ESP_OK; }
static const char *NameAt(size_t I) { return I ? "GBC" : "GB"; }
static void Close(void) {}
static esp_err_t Start(const char *Name) { (void)Name; return ESP_OK; }
static bool IsDirectory(size_t I) { (void)I; return true; }
static RomPlatform_t Platform(size_t I) { return I ? kRomPlatformGBC : kRomPlatformGB; }
static bool LastGame(char *Title, size_t Size, bool *Running, bool *Auto) { snprintf(Title, Size, "Castle Quest"); if (Running) *Running = Playing; if (Auto) *Auto = true; return true; }
static bool IsPlaying(void) { return Playing; }
static esp_err_t StopGame(void) { Playing = false; return ESP_OK; }
static void Resume(void) { OSD_SetVisiblityState(false); }
static const RomBrowserDataSource_t Source = {.Open = Open, .NameAt = NameAt, .Close = Close, .Start = Start, .IsDirectory = IsDirectory,
    .FolderPlatform = Platform, .LastGame = LastGame, .Running = IsPlaying, .StopGame = StopGame, .Resume = Resume};
/* The worker, done by the next look. */
static RomBrowserJobResult_t Done;
static bool IsDone;
static esp_err_t Begin(RomBrowserAction_t Action, size_t Index)
{
    (void)Index; Done = (RomBrowserJobResult_t){.Action = Action}; IsDone = true;
    if (Action == kRomActionStop) Done.Error = StopGame();
    else if (Action == kRomActionOpenTop || Action == kRomActionOpen) Done.Error = Open(&Done.Count);
    return ESP_OK;
}
static bool Poll(RomBrowserJobResult_t *Out) { if (!IsDone) return false; *Out = Done; IsDone = false; return true; }
static void Cancel(void) { IsDone = false; }
static const RomBrowserAsync_t Worker = {.Begin = Begin, .Poll = Poll, .Cancel = Cancel};
static void ReadState(NativeStateView *V) { *V = (NativeStateView){.Supported = true, .Available = true, .Slot = 1, .ValidMask = 5}; }
static bool AskState(bool Load, unsigned Slot) { (void)Load; (void)Slot; return true; }

static lv_obj_t *Screen;
static size_t LeastFree = SIZE_MAX;
static void Tick(uint16_t Held)
{
    ClockMs += 20; lv_tick_inc(20);
    Button_Update(Held);
    OSD_HandleInputs(); OSD_Draw(Screen); lv_refr_now(NULL);
    lv_mem_monitor_t Pool; lv_mem_monitor(&Pool);
    if (Pool.free_size < LeastFree) LeastFree = Pool.free_size;
}
static void Press(Button_t B) { Tick((uint16_t)(1u << B)); Tick(0); Tick(0); }
static void Reopen(void) { OSD_SetVisiblityState(false); Tick(0); OSD_SetVisiblityState(true); Tick(0); Tick(0); }
static const UiScreen_t *Here(void) { return UiNav_Current(); }

static void Walk(void)
{
    Playing = false; Reopen(); assert(Here() == &HomeUI);
    /* Four menus, and round. */
    Press(kButton_Right); assert(Here() == &GamesUI);
    Press(kButton_Right); assert(Here() == &FavouritesUI);
    Press(kButton_Right); assert(Here() == &SettingsUI_Main);
    Press(kButton_Right); assert(Here() == &HomeUI);
    Press(kButton_Left); assert(Here() == &SettingsUI_Main);
    /* Every settings page opens, and B comes back. */
    for (unsigned I = 0; I < SettingPageCount; ++I, Press(kButton_Down)) {
        Press(kButton_A); assert(!UiNav_AtMain());
        Press(kButton_B); assert(Here() == &SettingsUI_Main);
    }
    Press(kButton_B); assert(Here() == &HomeUI);
    /* In a game the first menu is the quick menu; B closes the menu. */
    Playing = true; Reopen(); assert(Here() == &QuickMenuUI);
    Press(kButton_Left); assert(Here() == &SettingsUI_Main && SettingsUI_GameRunning());
    Press(kButton_B); assert(!OSD_IsVisible());
    /* A save state button shows its result over the quick menu. */
    NativeStateUI_RequestOpen(); Tick(0); OSD_SetVisiblityState(true); Tick(0); assert(Here() == &StatesUI_Result);
    Press(kButton_B); assert(Here() == &QuickMenuUI);
    /* Quit. */
    Press(kButton_Up); Press(kButton_A); Press(kButton_A); assert(!Playing && Here() == &HomeUI);
}

int main(void)
{
    Screen = HostScreen();
    assert(OSD_Initialize() == kOSD_Result_Ok); Firmware_Initialize();
    RomBrowserUI_RegisterDataSource(&Source); RomBrowserUI_RegisterAsync(&Worker); NativeStateUI_Register(ReadState, AskState, NULL);
    OSD_Default_Init(Screen); Battery_UpdateVoltage(3.8f, kBatteryKind_AA);
    Tick(0); assert(!Here());
    for (unsigned T = 0; T < kNumMenuThemes; ++T) { MenuTheme_Set((MenuTheme_t)T); Walk(); }
    /* Nothing is left behind: more rounds need no more memory. */
    for (unsigned I = 0; I < 5; ++I) Walk();
    const size_t Settled = LeastFree;
    for (unsigned I = 0; I < 10; ++I) Walk();
    assert(LeastFree == Settled);
    printf("ui menu: ok, least free LVGL memory %u of 49152\n", (unsigned)LeastFree);
    return 0;
}
