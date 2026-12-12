/* The old Games, Wi-Fi and cartridge backup screens inside the new menu. */
#undef NDEBUG
#include "ui_host.h"
#include "battery.h"
#include "button.h"
#include "cart_backup_ui.h"
#include "game_list_mode.h"
#include "legacy_ui.h"
#include "mutex.h"
#include "osd.h"
#include "osd_shared.h"
#include "pc_backup_mode.h"
#include "rom_browser_ui.h"
#include "wifi_files_ui.h"

static bool Visible;
static uint64_t ClockMs;
int64_t esp_timer_get_time(void) { return (int64_t)ClockMs * 1000; }
bool OSD_IsVisible(void) { return Visible; }
unsigned OSD_Openings(void) { return 0; }
uint16_t Button_GetHeldBits(void) { return 0; }
MutexResult_t Mutex_Take(MutexKey_t Key) { (void)Key; return kMutexResult_Ok; }
MutexResult_t Mutex_Give(MutexKey_t Key) { (void)Key; return kMutexResult_Ok; }
PCBackupModeState_t PCBackupMode_GetState(void) { return kPCBackupModeState_Off; }
bool GameList_IsListOnly(void) { return true; }

/* ---- A card with two systems, each a folder of games ---- */
static const char *const kGames[] = {"Alpha.gb", "Apple.gb", "Boat.gb", "Castle.gb"};
static bool Deep, Playing, CanStop = true;
static size_t Folder, Remembered;
static unsigned Opens, Closes, Starts, Continues, Stops, CheatCloses;
static esp_err_t StopError;
static esp_err_t Open(size_t *Count) { ++Opens; Deep = false; *Count = 2; return ESP_OK; }
static const char *NameAt(size_t I) { return Deep ? kGames[I] : I ? "GBC" : "GB"; }
static void Close(void) { ++Closes; Deep = false; }
static esp_err_t Start(const char *Name) { (void)Name; ++Starts; return ESP_OK; }
static bool IsDirectory(size_t I) { (void)I; return !Deep; }
static esp_err_t Enter(size_t I, size_t *Count) { Folder = I; Deep = true; *Count = 4; return ESP_OK; }
static esp_err_t Parent(size_t *Count, size_t *Selected) { Deep = false; *Count = 2; *Selected = Folder; return ESP_OK; }
static bool AtRoot(void) { return !Deep; }
static void Remember(size_t I) { Remembered = I; }
static RomPlatform_t Platform(size_t I) { return Deep ? kRomPlatformUnknown : I ? kRomPlatformGBC : kRomPlatformGB; }
static bool LastGame(char *Title, size_t Size, bool *Running, bool *Auto)
{
    snprintf(Title, Size, "Castle");
    if (Running) *Running = Playing;
    if (Auto) *Auto = false;
    return true;
}
static esp_err_t Continue(void) { ++Continues; return ESP_OK; }
static esp_err_t StopGame(void) { ++Stops; if (StopError == ESP_OK) Playing = false; return StopError; }
static bool MayStop(void) { return CanStop; }
static unsigned MenuClosed;
static void Resume(void) { ++MenuClosed; }
static esp_err_t ActiveCheats(CheatView_t *View)
{
    *View = (CheatView_t){.Count = 2};
    strcpy(View->Rows[0].Name, "Disable all"); strcpy(View->Rows[1].Name, "Infinite lives");
    return ESP_OK;
}
static esp_err_t Cheats(CheatAction_t Action, size_t I, CheatView_t *View) { (void)Action; (void)I; return ActiveCheats(View); }
static void CloseCheats(void) { ++CheatCloses; }
static bool IsPlaying(void) { return Playing; }
static const RomBrowserDataSource_t Source = {
    .Open = Open, .NameAt = NameAt, .Close = Close, .Start = Start, .IsDirectory = IsDirectory, .Enter = Enter, .Parent = Parent,
    .AtRoot = AtRoot, .Remember = Remember, .FolderPlatform = Platform, .LastGame = LastGame, .Continue = Continue, .StopGame = StopGame, .CanStop = MayStop,
    .Resume = Resume, .ActiveCheats = ActiveCheats, .Cheats = Cheats, .CloseCheats = CloseCheats, .Running = IsPlaying,
};

/* ---- Wi-Fi ---- */
static bool WifiOn;
static void WifiToggle(bool On) { WifiOn = On; }
static void WifiStatus(WifiFilesStatus *S) { *S = (WifiFilesStatus){.Busy = WifiOn, .Ready = WifiOn}; snprintf(S->Message, sizeof(S->Message), "Turn it on"); }
static void WifiScan(WifiScanStatus *S) { *S = (WifiScanStatus){0}; }
static bool WifiBegin(void) { return true; }
static bool WifiJoin(const char *Name, const char *Password) { (void)Name; (void)Password; return true; }

static unsigned Backups;
static esp_err_t StartBackup(void) { ++Backups; return ESP_OK; }

static void PaintStub(UiPaint_t *P) { UiPaint_Title(P, "New", false); }
static const UiScreen_t Home = {.Paint = PaintStub}, Quick = {.Paint = PaintStub}, Settings = {.Paint = PaintStub};
static const UiScreen_t *PickFirst(void) { return Playing ? &Quick : &Home; }
static const UiScreen_t *PickGames(void) { return &LegacyUI_Games; }
static const UiScreen_t *PickSettings(void) { return &Settings; }
static bool GameRunning(void) { return Playing; }

static OSD_Widget_t Nav, Battery;
static lv_obj_t *Screen;
static void Tick(void) { ClockMs += 20; lv_tick_inc(20); assert(Nav.fnDraw(Screen) == kOSD_Result_Ok); Battery.fnDraw(Screen); lv_refr_now(NULL); }
static void Press(Button_t B) { assert(Nav.fnOnButton(B, kButtonState_Pressed, NULL) == kOSD_Result_Ok); Tick(); Tick(); }
static void Reopen(void) { Visible = false; Tick(); Visible = true; Tick(); Tick(); }
static void Picture(const char *Name) { char All[64]; snprintf(All, sizeof(All), "%u-old-%s", MenuTheme_Get(), Name); HostPicture(All); }
static const UiScreen_t *Here(void) { return UiNav_Current(); }
static bool ShowsIn(lv_obj_t *O, const char *Text)
{
    if (lv_obj_has_flag(O, LV_OBJ_FLAG_HIDDEN)) return false;
    if (lv_obj_check_type(O, &lv_label_class) && strstr(lv_label_get_text(O), Text)) return true;
    for (unsigned I = 0; I < lv_obj_get_child_cnt(O); ++I) if (ShowsIn(lv_obj_get_child(O, (int32_t)I), Text)) return true;
    return false;
}
static bool Shows(const char *Text) { return ShowsIn(Screen, Text); }
static unsigned Objects(lv_obj_t *O) { unsigned N = 1; for (unsigned I = 0; I < lv_obj_get_child_cnt(O); ++I) N += Objects(lv_obj_get_child(O, (int32_t)I)); return N; }
/* No part of an old screen shows the running game or leaves the background open. */
static void Solid(void) { for (int Y = 0; Y < kHostH; ++Y) for (int X = 0; X < kHostW; ++X) assert(HostPixel(X, Y) != kSeeThrough); }

static void TestGames(void)
{
    Reopen(); Tick();
    const unsigned Plain = Objects(Screen);
    Press(kButton_Right); assert(Here() == &LegacyUI_Games && RomBrowserUI_HasPickerFocus()); Solid(); Picture("systems");
    /* The systems are up and down; left and right change menu, at the first one too. */
    Press(kButton_Right); assert(Here() == &Settings && Objects(Screen) == Plain && Closes);
    Press(kButton_Left); assert(Here() == &LegacyUI_Games);
    Press(kButton_Down); Press(kButton_Left); assert(Here() == &Home && Objects(Screen) == Plain);
    /* Up from the top stays in the screen. */
    Press(kButton_Right); for (unsigned I = 0; I < 4; ++I) { Press(kButton_Up); assert(RomBrowserUI_HasPickerFocus()); }
    Press(kButton_Right); assert(Here() == &Settings); Press(kButton_Left);
    /* In a folder left and right go by letter, and B goes up one at a time. */
    Press(kButton_A); assert(Deep && Remembered == 0); Solid(); Picture("folder");
    Press(kButton_Right); assert(Here() == &LegacyUI_Games && Remembered == 2); Press(kButton_Left); assert(Remembered < 2);
    Press(kButton_B); assert(!Deep && Here() == &LegacyUI_Games);
    Press(kButton_B); assert(Here() == &Home);
    /* A starts the game. */
    Press(kButton_Right); Press(kButton_A); Press(kButton_A); assert(Starts == 1 && Shows("LOADING")); Picture("loading");
    Press(kButton_B); assert(Here() == &LegacyUI_Games);
    Reopen(); assert(Here() == &Home && Objects(Screen) == Plain);
    /* Home's Continue card. */
    UiNav_GoMain(kUiMain_Games); RomBrowserUI_RequestContinue(false); Tick(); assert(Continues == 1 && Shows("LOADING"));
    Reopen();
}
static void TestRunning(void)
{
    Playing = true; Reopen(); assert(Here() == &Quick);
    /* Cheats from the quick menu, and back to it. */
    LegacyUI_GameCheats(); Tick(); Tick(); assert(Here() == &LegacyUI_Games && Shows("CHEATS") && Shows("INFINITE LIVES")); Picture("cheats");
    Press(kButton_Right); assert(Here() == &LegacyUI_Games);
    const unsigned Closed = CheatCloses; Press(kButton_B); assert(Here() == &Quick && CheatCloses == Closed + 1);
    /* Cheats of a game in the list go back to the list. */
    Press(kButton_Right); Press(kButton_A); Press(kButton_Select); assert(Shows("INFINITE LIVES"));
    Press(kButton_B); assert(Here() == &LegacyUI_Games && Deep); Press(kButton_B);
    MenuClosed = 0; Press(kButton_B); assert(MenuClosed == 1);
    /* Quit, then Home. A failure says so and stays. */
    Reopen(); StopError = ESP_FAIL; LegacyUI_QuitGame(); Tick(); Tick(); assert(Stops == 1 && Playing && Here() == &LegacyUI_Games && Shows("COULD NOT CLOSE") && !Shows("LOAD")); Picture("quit-failed");
    Press(kButton_B); Reopen(); StopError = ESP_OK; LegacyUI_QuitGame(); Tick(); Tick();
    assert(Stops == 2 && !Playing && Here() == &Home);
}
static void TestWifi(void)
{
    Reopen(); Tick(); const unsigned Plain = Objects(Screen);
    UiNav_Push(&LegacyUI_Wifi); Tick(); Tick();
    assert(Here() == &LegacyUI_Wifi && WifiFilesUI_IsOpen() && Shows("Turn Wi-Fi on")); Solid(); Picture("wifi");
    Press(kButton_Left); Press(kButton_Right); assert(Here() == &LegacyUI_Wifi);
    Press(kButton_A); assert(WifiOn && Shows("Scan networks"));
    Press(kButton_A); assert(Shows("CHOOSE WI-FI"));
    Press(kButton_A); assert(Shows("NETWORK")); Picture("wifi-keyboard");
    Press(kButton_A); Press(kButton_Right); Press(kButton_A); Press(kButton_B); Press(kButton_B); assert(Here() == &LegacyUI_Wifi && Shows("NETWORK"));
    Press(kButton_B); assert(Shows("CHOOSE WI-FI"));
    Press(kButton_B); assert(Here() == &LegacyUI_Wifi && Shows("Turn Wi-Fi off"));
    Press(kButton_B); assert(Here() == &Home && Objects(Screen) == Plain && WifiOn);
    /* Files in use: Games says why, and B still leaves. */
    Press(kButton_Right); assert(Shows("WI-FI ACTIVE")); Picture("blocked");
    Press(kButton_B); assert(Here() == &Home);
    WifiOn = false;
}
static void TestBackup(void)
{
    Reopen(); Tick(); const unsigned Plain = Objects(Screen);
    UiNav_Push(&LegacyUI_CartBackup); Tick(); Tick(); assert(Shows("BACK UP") || Shows("FAILED")); Solid(); Picture("backup");
    Press(kButton_B); assert(Here() == &Home && Objects(Screen) == Plain);
    UiNav_Push(&LegacyUI_CartBackup); Tick(); Press(kButton_A); assert(Backups == 1);
    CartBackupUI_SetProgress(40, "READING ROM"); Tick(); assert(Shows("40%")); Picture("backup-busy");
    Press(kButton_B); Press(kButton_Left); Press(kButton_A); assert(Here() == &LegacyUI_CartBackup && Backups == 1);
    CartBackupUI_SetComplete("/sd/Castle.gb"); Tick(); assert(Shows("Castle.gb")); Picture("backup-done");
    Press(kButton_B); assert(Here() == &Home && Objects(Screen) == Plain);
}

int main(void)
{
    Screen = HostScreen();
    assert(OSD_Common_Init() == kOSD_Result_Ok);
    assert(Battery_Init(&Battery) == kOSD_Result_Ok); Battery_UpdateVoltage(3.8f, kBatteryKind_LiPo);
    RomBrowserUI_RegisterDataSource(&Source);
    WifiFilesUI_Register(WifiToggle, WifiStatus); WifiFilesUI_RegisterNetwork(WifiBegin, WifiScan, WifiJoin);
    CartBackupUI_RegisterStartCallback(StartBackup);
    assert(UiNav_Initialize(&Nav) == kOSD_Result_Ok);
    UiNav_SetMain(kUiMain_First, PickFirst); UiNav_SetMain(kUiMain_Games, PickGames); UiNav_SetMain(kUiMain_Settings, PickSettings);
    UiNav_RegisterResume(GameRunning, RomBrowserUI_Resume);
    for (unsigned T = 0; T < kNumMenuThemes; ++T) { MenuTheme_Set((MenuTheme_t)T); TestGames(); Starts = Continues = 0; TestRunning(); Stops = 0; TestWifi(); TestBackup(); Backups = 0; CartBackupUI_SetProgress(0, ""); CartBackupUI_SetError("TEST"); }
    puts("ui legacy: ok");
    return 0;
}
