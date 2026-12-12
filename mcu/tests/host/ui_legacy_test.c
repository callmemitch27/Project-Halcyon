/* The old Wi-Fi and cartridge backup screens inside the new menu. */
#undef NDEBUG
#include "ui_host.h"
#include "battery.h"
#include "button.h"
#include "cart_backup_ui.h"
#include "legacy_ui.h"
#include "mutex.h"
#include "osd.h"
#include "osd_shared.h"
#include "pc_backup_mode.h"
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
static const UiScreen_t Home = {.Paint = PaintStub};
static const UiScreen_t *PickFirst(void) { return &Home; }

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
    WifiFilesUI_Register(WifiToggle, WifiStatus); WifiFilesUI_RegisterNetwork(WifiBegin, WifiScan, WifiJoin);
    CartBackupUI_RegisterStartCallback(StartBackup);
    assert(UiNav_Initialize(&Nav) == kOSD_Result_Ok);
    UiNav_SetMain(kUiMain_First, PickFirst);
    for (unsigned T = 0; T < kNumMenuThemes; ++T) { MenuTheme_Set((MenuTheme_t)T); TestWifi(); TestBackup(); Backups = 0; CartBackupUI_SetProgress(0, ""); CartBackupUI_SetError("TEST"); }
    puts("ui legacy: ok");
    return 0;
}
