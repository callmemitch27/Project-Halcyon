/* Wi-Fi and cartridge backup. */
#undef NDEBUG
#include "ui_host.h"
#include "ui_seen.h"
#include "battery.h"
#include "button.h"
#include "mutex.h"
#include "osd.h"
#include "pc_backup_mode.h"
#include "ui_nav.h"

#include "../../components/osd/screens/wifi_files_ui.c"
#include "../../components/osd/screens/cart_backup_ui.c"

static bool Visible, Usb;
bool OSD_IsVisible(void) { return Visible; }
unsigned OSD_Openings(void) { return 0; }
uint16_t Button_GetHeldBits(void) { return 0; }
MutexResult_t Mutex_Take(MutexKey_t Key) { (void)Key; return kMutexResult_Ok; }
MutexResult_t Mutex_Give(MutexKey_t Key) { (void)Key; return kMutexResult_Ok; }
PCBackupModeState_t PCBackupMode_GetState(void) { return Usb ? kPCBackupModeState_On : kPCBackupModeState_Off; }

static WifiFilesStatus Status;
static WifiScanStatus Found;
static unsigned Scans, Joins;
static bool ScanWorks = true, JoinWorks = true;
static char JoinedName[40], JoinedPassword[80];
static void TurnWifi(bool On) { Status.Busy = On; if (!On) Status = (WifiFilesStatus){0}; }
static void Get(WifiFilesStatus *Out) { *Out = Status; }
static bool BeginScan(void) { ++Scans; Found.Busy = ScanWorks; return ScanWorks; }
static void ReadScan(WifiScanStatus *Out) { *Out = Found; }
static bool JoinNetwork(const char *Name, const char *Password)
{
    const size_t N = strlen(Password);
    if (!JoinWorks || (N && N < 8)) return false;
    ++Joins; snprintf(JoinedName, sizeof(JoinedName), "%s", Name); snprintf(JoinedPassword, sizeof(JoinedPassword), "%s", Password);
    Status.Network.Configured = true; snprintf(Status.Network.SSID, sizeof(Status.Network.SSID), "%s", Name);
    return true;
}
static unsigned Backups;
static esp_err_t BackupResult;
static esp_err_t Backup(void) { ++Backups; return BackupResult; }

static void PaintStub(UiPaint_t *P) { UiPaint_Title(P, "Below", false); }
static const UiScreen_t Below = {.Paint = PaintStub};
static const UiScreen_t *PickFirst(void) { return &Below; }
static OSD_Widget_t Nav, Battery;
static lv_obj_t *Screen;
static void Tick(void) { lv_tick_inc(20); assert(Nav.fnDraw(Screen) == kOSD_Result_Ok); Battery.fnDraw(Screen); lv_refr_now(NULL); }
static void Press(Button_t B) { assert(Nav.fnOnButton(B, kButtonState_Pressed, NULL) == kOSD_Result_Ok); Tick(); }
static void Open(const UiScreen_t *S) { Visible = false; Tick(); Visible = true; Tick(); UiNav_Push(S); Tick(); Tick(); }
static const UiScreen_t *Here(void) { return UiNav_Current(); }
static void Picture(const char *Name) { char All[64]; snprintf(All, sizeof(All), "%u-%s", MenuTheme_Get(), Name); HostPicture(All); }
static void Network(const char *Name, bool Secure, bool Supported)
{
    WifiScanEntry *E = &Found.Entries[Found.Count++];
    snprintf(E->SSID, sizeof(E->SSID), "%s", Name); E->Secure = Secure; E->Supported = Supported;
}
static void TypeText(const char *Text)
{
    for (; *Text; ++Text) {
        for (unsigned I = 0; !strchr(kBanks[W.Bank], *Text); ++I) { assert(I < 3); Press(kButton_Select); }
        while (kBanks[W.Bank][W.Key] != *Text) Press(kButton_Right);
        Press(kButton_A);
    }
}

static void CheckHome(void)
{
    Status = (WifiFilesStatus){0}; Found = (WifiScanStatus){0};
    Open(&WifiUI); MUST_SHOW("= Wi-Fi\nWi-Fi is off.\n> Turn Wi-Fi on\n  Choose a network\n"); Picture("wifi-off");
    Press(kButton_Left); Press(kButton_Right); assert(Here() == &WifiUI);
    strcpy(Status.Message, "Start a Game Boy game first."); Tick(); MUST_SHOW("Wi-Fi is off.\nStart a Game Boy game first."); Picture("wifi-refused"); Status.Message[0] = '\0';
    Press(kButton_A); assert(Status.Busy); MUST_SHOW("Starting..."); MUST_SHOW("> Turn Wi-Fi off");
    Status.Ready = true; Tick(); MUST_SHOW("No network chosen yet."); MUST_SHOW("  Choose a network");
    Status.Network.Configured = true; strcpy(Status.Network.SSID, "Harbour House"); Tick(); MUST_SHOW("Connecting to\nHarbour House"); MUST_SHOW("  Change network"); Picture("wifi-connecting");
    assert(!WifiFilesUI_IsConnected() && WifiFilesUI_IsBusy());
    Status.Network.Connected = true; strcpy(Status.Network.Address, "192.168.123.123"); strcpy(Status.AccessCode, "012345"); Tick();
    MUST_SHOW("Connected to"); MUST_SHOW("Harbour House"); MUST_SHOW("Address\n192.168.123.123"); MUST_SHOW("Code\n012345"); assert(WifiFilesUI_IsConnected()); Picture("wifi-connected");
    /* It goes on when the screen or the menu closes. */
    Press(kButton_B); assert(Here() == &Below && Status.Busy); Open(&WifiUI); MUST_SHOW("> Turn Wi-Fi off"); Press(kButton_A); assert(!Status.Busy); MUST_SHOW("Wi-Fi is off."); Press(kButton_B);
}

static void CheckList(void)
{
    Status = (WifiFilesStatus){0}; Found = (WifiScanStatus){0}; Scans = 0;
    /* Off: choosing turns it on first, and scans when it is ready. */
    Open(&WifiUI); Press(kButton_Down); Press(kButton_A); assert(Status.Busy && !Scans); MUST_SHOW("= Networks\nLooking for networks..."); MUST_HIDE("[A Choose]"); Press(kButton_A); Press(kButton_Select); assert(!Scans);
    Status.Ready = true; Tick(); assert(Scans == 1); MUST_SHOW("Looking for networks..."); Picture("wifi-scanning");
    Found.Busy = false; Network("Harbour House", true, true); Network("Guest", false, true); Network("Office", true, false); Tick();
    MUST_SHOW("= Networks\n> Harbour House\n  Guest\n  (Office)\n  Other network...\n"); MUST_SHOW("[Se Scan]"); Picture("wifi-networks");
    Press(kButton_Down); Press(kButton_Down); MUST_SHOW("Its security is not supported."); MUST_HIDE("[A Choose]"); Picture("wifi-unsupported"); Press(kButton_A); MUST_SHOW("= Networks");
    /* An open one joins at once. */
    Press(kButton_Up); Press(kButton_A); assert(Joins == 1 && !strcmp(JoinedName, "Guest") && !JoinedPassword[0]); MUST_SHOW("= Wi-Fi\nConnecting to\nGuest");
    /* Change network scans again; a full list scrolls. */
    Press(kButton_Down); Press(kButton_A); assert(Scans == 2); Found.Busy = false; while (Found.Count < WIFI_SCAN_MAX) Network("A rather long network name here 2", true, true); Tick();
    Press(kButton_Up); MUST_SHOW("> Other network..."); Picture("wifi-many"); Press(kButton_Select); assert(Scans == 3); Found.Busy = false;
    /* Failures, in the list's place. */
    strcpy(Found.Error, "Could not scan. Wait a moment and try again."); Tick(); MUST_SHOW("Could not scan."); MUST_HIDE("Harbour"); Picture("wifi-scan-error"); Press(kButton_A); MUST_SHOW("= Networks"); Found.Error[0] = '\0';
    ScanWorks = false; Press(kButton_Select); MUST_SHOW("Could not scan.\nTry again in a moment."); ScanWorks = true; Press(kButton_Select); Found.Busy = false; Tick(); MUST_SHOW("> Harbour House");
    /* Off while it is open. */
    Status = (WifiFilesStatus){0}; strcpy(Status.Message, "It was not used for 10 minutes."); Tick(); MUST_SHOW("Wi-Fi is off.\nIt was not used for 10 minutes."); MUST_HIDE("Harbour"); Picture("wifi-idle");
    Press(kButton_B); MUST_SHOW("= Wi-Fi"); Press(kButton_B); assert(Here() == &Below);
}

static void InPassword(void)
{
    TurnWifi(false); Open(&WifiUI); TurnWifi(true); Status.Ready = true; Found = (WifiScanStatus){0}; Joins = 0;
    Open(&WifiUI); Press(kButton_Select); Found.Busy = false; Network("Harbour House", true, true); Tick(); Press(kButton_A); MUST_SHOW("= Password"); MUST_SHOW("For Harbour House"); MUST_SHOW("key a"); 
}
static void CheckTyping(void)
{
    InPassword(); Picture("wifi-password");
    Press(kButton_Start); assert(!Joins); MUST_SHOW("8 or more"); Picture("wifi-short");
    TypeText("Ab3 "); MUST_SHOW("*** _"); TypeText("x"); MUST_SHOW("****x_"); Press(kButton_B); MUST_SHOW("*** _"); TypeText("~!zz"); Picture("wifi-typing");
    /* Still there after the menu was closed. */
    Open(&WifiUI); MUST_SHOW("= Password"); MUST_SHOW("*******z_"); MUST_SHOW("For Harbour House");
    Press(kButton_Start); assert(Joins == 1 && !strcmp(JoinedName, "Harbour House") && !strcmp(JoinedPassword, "Ab3 ~!zz")); MUST_SHOW("= Wi-Fi");
    for (unsigned I = 0; I < sizeof(W.Typed); ++I) assert(!W.Typed[I]);
    /* Wiped after going back, and when Wi-Fi goes off, also with the menu closed. */
    InPassword(); TypeText("secret"); for (unsigned I = 0; I < 6; ++I) Press(kButton_B); MUST_SHOW("= Password"); Press(kButton_B); MUST_SHOW("= Networks"); for (unsigned I = 0; I < sizeof(W.Typed); ++I) assert(!W.Typed[I]);
    InPassword(); TypeText("secret"); TurnWifi(false); Tick(); MUST_SHOW("= Wi-Fi\n"); for (unsigned I = 0; I < sizeof(W.Typed); ++I) assert(!W.Typed[I]);
    InPassword(); TypeText("secret"); Visible = false; Tick(); TurnWifi(false); Open(&WifiUI); MUST_SHOW("= Wi-Fi\n"); for (unsigned I = 0; I < sizeof(W.Typed); ++I) assert(!W.Typed[I]);
    /* 64 characters and no more; the last one shows at the end of the box. */
    InPassword(); for (unsigned I = 0; I < 64; ++I) Press(kButton_A); MUST_HIDE("longest"); Press(kButton_A); MUST_SHOW("That is the longest it can be."); assert(strlen(W.Typed) == 64); Picture("wifi-longest");
    /* Every printable character can be typed, and Up and Down go round in each bank. */
    bool Can[127] = {0};
    for (unsigned B = 0; B < 3; ++B) for (unsigned I = 0; kBanks[B][I]; ++I) Can[(unsigned char)kBanks[B][I]] = true;
    for (unsigned C = 32; C < 127; ++C) assert(Can[C]);
    for (unsigned B = 0; B < 3; ++B) {
        InPassword(); while (W.Bank != B) Press(kButton_Select);
        for (unsigned K = 0; kBanks[B][K]; ++K) {
            W.Key = K; unsigned Steps = 0; do { Press(kButton_Down); assert(W.Key < strlen(kBanks[B]) && W.Key % 10 == K % 10); } while (W.Key != K && ++Steps < 9); assert(W.Key == K);
            Press(kButton_Up); Press(kButton_Down); assert(W.Key == K);
        }
        Picture(B == 1 ? "wifi-capitals" : B == 2 ? "wifi-symbols" : "wifi-letters");
    }
    /* Another network: its name, then its password. */
    InPassword(); Press(kButton_B); Press(kButton_Up); Press(kButton_A); MUST_SHOW("= Network name"); MUST_SHOW("[St Next]"); Press(kButton_Start); MUST_SHOW("Type the network's name first.");
    TypeText("Attic"); MUST_SHOW("Attic_"); Picture("wifi-name"); Press(kButton_Start); MUST_SHOW("= Password"); MUST_SHOW("For Attic"); MUST_SHOW("[St Join]"); TypeText("12345678"); Press(kButton_Start); assert(Joins == 1 && !strcmp(JoinedName, "Attic"));
    InPassword(); Press(kButton_B); Press(kButton_Up); Press(kButton_A); for (unsigned I = 0; I < 33; ++I) Press(kButton_A); assert(strlen(W.Typed) == 32); MUST_SHOW("longest");
    TurnWifi(false); Tick(); Press(kButton_B);
}

static void CheckBackup(void)
{
    B = (Backup_t){0}; Backups = 0; TurnWifi(false);
    Open(&CartBackupUI); MUST_SHOW("= Cart backup\nCopies the cartridge's game\nand its save to the SD card.\n[A Start]\n[B Back]"); Picture("backup"); Press(kButton_B); assert(Here() == &Below && !Backups);
    Open(&CartBackupUI); Press(kButton_A); assert(Backups == 1); MUST_SHOW("Starting\n0%"); MUST_SHOW("[Please wait]");
    CartBackupUI_SetProgress(40, "Reading the game"); Tick(); MUST_SHOW("Reading the game\n40%"); Picture("backup-busy");
    Press(kButton_B); Press(kButton_Left); Press(kButton_Right); Press(kButton_A); assert(Here() == &CartBackupUI && Backups == 1 && CartBackupUI_IsRunning());
    /* It goes on with the menu closed. */
    Open(&CartBackupUI); MUST_SHOW("40%");
    CartBackupUI_SetComplete("/sdcard/Cartridge/CASTLE QUEST WITH A LONG NAME (2).gb"); Tick(); MUST_SHOW("Saved to the SD card:\nCASTLE QUEST WITH A LONG NAME (2).gb"); MUST_SHOW("[A Back up again]"); Picture("backup-done");
    Press(kButton_A); assert(Backups == 2); CartBackupUI_SetError("No SD card."); Tick(); MUST_SHOW("The backup did not work.\nNo SD card."); MUST_SHOW("[A Try again]"); Picture("backup-failed");
    BackupResult = ESP_ERR_INVALID_STATE; Press(kButton_A); assert(Backups == 3); MUST_SHOW("did not work"); BackupResult = ESP_OK;
    Usb = true; Tick(); MUST_SHOW("USB transfers are on."); Press(kButton_A); assert(Backups == 3); Usb = false;
    TurnWifi(true); Tick(); MUST_SHOW("Wi-Fi is on.\nTurn it off to back up."); MUST_HIDE("[A"); Picture("backup-blocked"); Press(kButton_A); assert(Backups == 3); TurnWifi(false); Press(kButton_B); assert(Here() == &Below);
}

int main(void)
{
    Screen = HostScreen();
    assert(Battery_Init(&Battery) == kOSD_Result_Ok && UiNav_Initialize(&Nav) == kOSD_Result_Ok); Battery_UpdateVoltage(3.8f, kBatteryKind_AA);
    UiNav_SetMain(kUiMain_First, PickFirst);
    WifiFilesUI_Register(TurnWifi, Get); WifiFilesUI_RegisterNetwork(BeginScan, ReadScan, JoinNetwork); CartBackupUI_RegisterStartCallback(Backup);
    for (unsigned T = 0; T < kNumMenuThemes; ++T) { MenuTheme_Set((MenuTheme_t)T); Joins = 0; CheckHome(); CheckList(); CheckTyping(); CheckBackup(); }
    puts("ui wifi: ok");
    return 0;
}
