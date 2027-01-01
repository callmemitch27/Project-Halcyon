/* Settings: every setting of the old menu, through its new row, saves the same key and value. */
#undef NDEBUG
#include "ui_host.h"
#include "button.h"
#include "battery.h"
#include "mutex.h"
#include "osd.h"
#include "settings.h"
#include "brightness.h"
#include "fw.h"
#include "serial_num.h"
#include "custom_palettes.h"
#include "gbc_color_temp.h"
#include "info_ui.h"
#include "cart_backup_ui.h"
#include "native_state_ui.h"
#include "palette_ui.h"
#include "link_mode.h"
#include "trade_choice.h"
#include "trade_make.h"
#include "trade_mode.h"
#include "trade_ui.h"
#include "pc_backup_mode.h"
#include "settings_ui.h"
#include "style.h"

#include "../../components/osd/screens/info_ui.c"

static uint8_t ShortcutSlot;
static bool Visible, Playing, WifiOn, ShortcutsOn = true, SerialThere = true;
static int SavedKey = -1;
static uint32_t Saved;
static bool Touched[kNumSettingKeys];
static const char *NoUsb;
bool OSD_IsVisible(void) { return Visible; }
unsigned OSD_Openings(void) { return 0; }
static uint16_t HeldBits;
static int64_t Clock_us;
uint16_t Button_GetHeldBits(void) { return HeldBits; }
int64_t esp_timer_get_time(void) { return Clock_us; }
MutexResult_t Mutex_Take(MutexKey_t Key) { (void)Key; return kMutexResult_Ok; }
MutexResult_t Mutex_Give(MutexKey_t Key) { (void)Key; return kMutexResult_Ok; }
OSD_Result_t Settings_Update(const SettingKey_t Key, const uint32_t Value) { SavedKey = Key; Saved = Value; Touched[Key] = true; return kOSD_Result_Ok; }
OSD_Result_t Settings_Commit(void) { return kOSD_Result_Ok; }
bool WifiFilesUI_IsBusy(void) { return WifiOn; }
void NativeStateUI_ReadView(NativeStateView *View) { *View = (NativeStateView){.Available = true, .Shortcuts = ShortcutsOn, .Slot = ShortcutSlot}; }
void NativeStateUI_SetShortcuts(bool On) { ShortcutsOn = On; }
static const UiScreen_t OldStub = {.StockAccent = kMenuAccent_System};
static void PaintStub(UiPaint_t *P) { UiPaint_Title(P, "Old", false); }
const UiScreen_t WifiUI = {.StockAccent = kMenuAccent_System, .Paint = PaintStub}, CartBackupUI = {.StockAccent = kMenuAccent_System, .Paint = PaintStub};
static bool Running(void) { return Playing; }
static const char *NoUsbText(void) { return NoUsb; }

static OSD_Widget_t Nav, Battery;
static lv_obj_t *Screen;
static void Tick(void) { lv_tick_inc(20); Clock_us += 20000; assert(Nav.fnDraw(Screen) == kOSD_Result_Ok); Battery.fnDraw(Screen); lv_refr_now(NULL); }
static void Press(Button_t B) { assert(Nav.fnOnButton(B, kButtonState_Pressed, NULL) == kOSD_Result_Ok); Tick(); }
static void Reopen(void) { Visible = false; Tick(); Visible = true; Tick(); }
static void Picture(const char *Name) { char All[64]; snprintf(All, sizeof(All), "%u-%s", MenuTheme_Get(), Name); HostPicture(All); }

/* Opens a page by name and returns it. */
static const SettingPage_t *OpenPage(const char *Name)
{
    Reopen();
    for (unsigned I = 0; I < SettingPageCount; ++I, Press(kButton_Down))
        if (!strcmp(SettingPages[I].Name, Name)) { Press(kButton_A); return &SettingPages[I]; }
    assert(!"no such page");
    return NULL;
}
static const SettingItem_t *GoTo(const SettingPage_t *Page, const char *Name)
{
    for (unsigned I = 0; I < Page->Count; ++I, Press(kButton_Down)) if (!strcmp(Page->Items[I].Name, Name)) return &Page->Items[I];
    assert(!"no such setting");
    return NULL;
}

/* Name and values as shown, in the order A goes through them, and what each saves. */
static const struct { const char *Page, *Name; int Key; const char *Shown[14]; uint8_t Values[14]; } All[] = {
    {"Screen", "Frame blend", kSettingKey_FrameBlend, {"Off", "On"}, {0, 1}},
    {"Screen", "Streaming colour", kSettingKey_ColorCorrectUSB, {"Raw", "Corrected"}, {0, 1}},
    {"Screen", "Transitions", kSettingKey_ScreenTransitCtl, {"Classic", "Smooth"}, {0, 1}},
    {"Screen", "Lynx/SMS screen", kSettingKey_LynxStretch, {"Original", "Stretch"}, {0, 1}},
    {"Screen", "Low battery icon", kSettingKey_LowBattIconCtl, {"Always", "Blink", "Hide"}, {0, 1, 2}},
    {"Brightness & sound", "Silent mode", kSettingKey_SilentMode, {"Off", "On"}, {0, 1}},
    {"Brightness & sound", "AA batteries", kSettingKey_AAType, {"Rechargeable", "Alkaline"}, {0, 1}},
    {"Controls", "Diagonals", kSettingKey_DPadCtl, {"Allow", "Ignore"}, {0, 1}},
    {"Colours & theme", "Menu theme", kSettingKey_MenuTheme, {"Classic", "Soft Tabs", "Kingfisher", "Mono", "Amber", "Pocket LCD", "Grape", "Sakura", "Midnight", "Mint", "Sunset", "Crimson", "Slate", "Forest"}, {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13}},
    {"Colours & theme", "Colour temperature", kSettingKey_GBCColorTemp, {"Neutral", "Classic 1", "Classic 2", "Classic 3", "Classic 4", "Classic 5", "5500K", "5000K", "4500K", "4000K", "3500K", "3000K", "2700K"}, {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12}},
    {"Game library", "Game list", kSettingKey_GameList, {"Covers", "List only"}, {0, 1}},
    {"Game library", "Start-up", kSettingKey_StartUp, {"Last game", "Home"}, {0, 1}},
    {"Wi-Fi & USB", "USB transfers", kSettingKey_PCBackupMode, {"Off", "On"}, {0, 1}},
    {"Wi-Fi & USB", "Player number", kSettingKey_PlayerNum, {"1", "2", "3", "4", "5", "6", "7", "8"}, {1, 2, 3, 4, 5, 6, 7, 8}},
};

/* A and Right go forwards, Left back, and every one goes round at the end. */
static void TestEverySetting(void)
{
    Style_SetGBCMode(true);
    for (unsigned T = 0; T < sizeof(All) / sizeof(All[0]); ++T) {
        const SettingItem_t *Item = GoTo(OpenPage(All[T].Page), All[T].Name);
        unsigned Count = 0;
        while (Count < 14 && All[T].Shown[Count]) ++Count;
        assert(!strcmp(Item->Value(), All[T].Shown[0]));
        for (unsigned I = 1; I <= Count; ++I) {
            SavedKey = -1;
            Press(I & 1 ? kButton_A : kButton_Right);
            assert(SavedKey == All[T].Key && Saved == All[T].Values[I % Count]);
            assert(!strcmp(Item->Value(), All[T].Shown[I % Count]));
        }
        for (unsigned I = Count; I-- > 0;) {
            SavedKey = -1;
            Press(kButton_Left);
            assert(SavedKey == All[T].Key && Saved == All[T].Values[I]);
            assert(!strcmp(Item->Value(), All[T].Shown[I]));
        }
        SavedKey = -1; Press(kButton_B);             /* back, not "previous value" */
        assert(SavedKey == -1 && UiNav_Current() == &SettingsUI_Main);
    }
    Style_SetGBCMode(false);
}

/* With the pack in, the AA batteries row is greyed and names the pack. */
static void TestPack(void)
{
    const SettingItem_t *Item = GoTo(OpenPage("Brightness & sound"), "AA batteries");
    assert(!Item->Blocked() && !strcmp(Item->Value(), "Rechargeable"));
    Battery_UpdateVoltage(3.6f, kBatteryKind_LiPo);
    assert(!strcmp(Item->Value(), "ModRetro pack") && strstr(Item->Blocked(), "pack"));
    SavedKey = -1; Press(kButton_A); assert(SavedKey == -1); Picture("settings-aa-pack");
    Battery_UpdateVoltage(3.8f, kBatteryKind_AA);
    assert(!Item->Blocked() && !strcmp(Item->Value(), "Rechargeable"));
    Press(kButton_B);
}

static void TestBrightness(void)
{
    SettingValue_t V = {.eType = kSettingDataType_U8, .U8 = 8};
    Brightness_ApplySetting(&V);
    const SettingItem_t *Item = GoTo(OpenPage("Brightness & sound"), "Brightness");
    unsigned Max = 0;
    assert(Item->Level(&Max) == 8 && Max >= 10);
    Press(kButton_Right); assert(SavedKey == kSettingKey_Brightness && Saved == 9 && Item->Level(&Max) == 9);
    Press(kButton_Left); Press(kButton_Left); assert(Saved == 7);
    for (unsigned I = 0; I < 40; ++I) Press(kButton_Left);
    assert(Item->Level(&Max) == 1);
    for (unsigned I = 0; I < 40; ++I) Press(kButton_Right);
    assert(Item->Level(&Max) == Max);
    Brightness_SetLowPowerOverride(true); SavedKey = -1;
    assert(strstr(Item->Blocked(), "ower save")); Press(kButton_Left); assert(SavedKey == -1);
    Brightness_SetLowPowerOverride(false); assert(!Item->Blocked());
}

static void TestBlocked(void)
{
    const SettingPage_t *Page = OpenPage("Wi-Fi & USB");
    const SettingItem_t *Item = GoTo(Page, "USB transfers");
    SavedKey = -1; WifiOn = true; Tick();
    assert(Item->Blocked()); Press(kButton_A); assert(SavedKey == -1); Picture("settings-usb-blocked");
    WifiOn = false; NoUsb = "No USB transfers while\na Lynx game is loaded"; PCBackupMode_RegisterUnavailable(NoUsbText);
    assert(!strcmp(Item->Blocked(), NoUsb)); Press(kButton_A); assert(SavedKey == -1);
    NoUsb = NULL; assert(!Item->Blocked()); Press(kButton_A); assert(SavedKey == kSettingKey_PCBackupMode); Press(kButton_A);
    Press(kButton_Up); Press(kButton_Up); Press(kButton_Up); Press(kButton_A); assert(UiNav_Current() == &WifiUI);   /* past Link cable and Trade partner */
    Press(kButton_B); Press(kButton_B);
    (void)OpenPage("Cartridge backup"); assert(UiNav_Current() == &CartBackupUI);

    const SettingItem_t *Keys = GoTo(OpenPage("Controls"), "Save state shortcuts");
    assert(!strcmp(Keys->Value(), "On")); Press(kButton_A); assert(!ShortcutsOn && !strcmp(Keys->Value(), "Off")); Press(kButton_A);
}

/* The wireless link cable: off unless main registers it; its row's text for each state. */
static void TestLinkCable(void)
{
    /* Link cable opens its own page: the link, then Players and Connect, each explained for its value. */
    {
        const SettingItem_t *Row = GoTo(OpenPage("Wi-Fi & USB"), "Link cable");
        assert(Row->Opens == &SettingsUI_LinkCable && !strcmp(Row->Value(), "Off"));
        Press(kButton_A); assert(UiNav_Current() == &SettingsUI_LinkCable); Tick();
        const SettingItem_t *L = LinkCablePage.Items;
        assert(LinkCablePage.Count == 3 && !strcmp(L[0].Name, "Link") && !strcmp(L[1].Name, "Players") && !strcmp(L[2].Name, "Connect"));
        Press(kButton_Down); assert(!strcmp(L[1].Value(), "2") && strstr(L[1].HelpNow(), "like a\nlink cable")); Tick(); Picture("settings-link-players");
        SavedKey = -1; Press(kButton_A); assert(SavedKey == kSettingKey_LinkMode && Saved == 1 && !strcmp(L[1].Value(), "4: host") && strstr(L[1].HelpNow(), "Only one"));
        Press(kButton_A); assert(Saved == 2 && !strcmp(L[1].Value(), "4: join") && strstr(L[1].HelpNow(), "join the one hosting"));
        Press(kButton_Left); assert(Saved == 1); Press(kButton_Right); Press(kButton_A); assert(Saved == 0 && !strcmp(L[1].Value(), "2"));
        Press(kButton_Down); assert(!strcmp(L[2].Value(), "Direct") && strstr(L[2].HelpNow(), "no\nrouter"));
        Press(kButton_A); assert(Saved == 4 && !strcmp(L[2].Value(), "Wi-Fi") && strstr(L[2].HelpNow(), "Wi-Fi network")); Tick(); Picture("settings-link-connect");
        Press(kButton_A); assert(Saved == 0 && !strcmp(L[2].Value(), "Direct"));
        /* Every note fits: two lines of 26 at most, ending in a full stop. */
        for (unsigned R = 0; R < LinkCablePage.Count; ++R)
            for (unsigned I = 0; I < 3; ++I) {
                const char *Help = L[R].HelpNow ? L[R].HelpNow() : L[R].Help;
                char Copy[80]; snprintf(Copy, sizeof(Copy), "%s", Help); unsigned Lines = 0;
                for (char *Ln = strtok(Copy, "\n"); Ln; Ln = strtok(NULL, "\n"), ++Lines) assert(strlen(Ln) <= 26);
                assert(Lines <= 2 && Help[strlen(Help) - 1] == '.');
                if (R) L[R].Step(1);
            }
        Press(kButton_B); assert(UiNav_Current() != &SettingsUI_LinkCable); Tick();
        Press(kButton_B);
    }

    const SettingItem_t *Item = &LinkCablePage.Items[0];
    assert(!strcmp(Item->Value(), "Off") && Item->Blocked());
    char Buf[16];
    LinkStatus_t S = {0};
    assert(!strcmp(LinkMode_StatusText(&S, kLinkPlayers_Two, Buf, sizeof(Buf)), "Off"));
    strcpy(S.Message, "No network"); assert(!strcmp(LinkMode_StatusText(&S, kLinkPlayers_Two, Buf, sizeof(Buf)), "No network"));
    S.On = true; assert(!strcmp(LinkMode_StatusText(&S, kLinkPlayers_Two, Buf, sizeof(Buf)), "Starting"));
    S.Ready = true; assert(!strcmp(LinkMode_StatusText(&S, kLinkPlayers_Two, Buf, sizeof(Buf)), "Looking"));
    S.Linked = true; assert(!strcmp(LinkMode_StatusText(&S, kLinkPlayers_Two, Buf, sizeof(Buf)), "Linked"));
    S.Units = 1; assert(!strcmp(LinkMode_StatusText(&S, kLinkPlayers_FourHost, Buf, sizeof(Buf)), "Waiting"));
    S.Units = 3; assert(!strcmp(LinkMode_StatusText(&S, kLinkPlayers_FourHost, Buf, sizeof(Buf)), "3 players"));
    assert(!strcmp(LinkMode_StatusText(&S, kLinkPlayers_FourJoin, Buf, sizeof(Buf)), "Looking"));
    S.Player = 4; assert(!strcmp(LinkMode_StatusText(&S, kLinkPlayers_FourJoin, Buf, sizeof(Buf)), "Player 4"));
}

/* The trade partner: its page, and what the row says at each step. */
static TradeStatus_t Partner;
static const char *PartnerWhy;
static int Toggles;
static void PartnerStatus(TradeStatus_t *S) { *S = Partner; }
static void PartnerToggle(bool On) { Toggles++; if (On) Partner.On = true; else Partner.Stopping = true; }
static const char *PartnerBlocked(void) { return PartnerWhy; }
static void CheckNote(const char *Help)
{
    char Copy[80]; snprintf(Copy, sizeof(Copy), "%s", Help);
    unsigned Lines = 0;
    for (char *Ln = strtok(Copy, "\n"); Ln; Ln = strtok(NULL, "\n"), ++Lines) assert(UiPaint_Width(Ln, false) <= 144);
    assert(Lines >= 1 && Lines <= 2 && Help[strlen(Help) - 1] == '.');
}
/* What you receive: the rows, the creator and the list of files. */
static TradeFilesView_t FileView;
static int FileOpens, FileCloses, FilePicked;
static TradeFile_t FileList[20];
static void FilesOpened(void) { FileOpens++; }
static void FilesClosed(void) { FileCloses++; }
static void FilesView(TradeFilesView_t *V) { *V = FileView; }
static void FilesPick(unsigned I)
{
    TradeParty_t P; TradeParty_Placeholder(&P);
    FilePicked = (int)I; FileView.Picks++;
    TradeChoice_Set(kTradeGet_File, &P.mon[0], false, "DITTO");
}
static void Note(const SettingItem_t *I) { const char *T = I->Blocked && I->Blocked() ? I->Blocked() : I->HelpNow ? I->HelpNow() : I->Help; CheckNote(T); }
static void Hold(uint16_t Bits, unsigned Ticks) { HeldBits = Bits; while (Ticks--) Tick(); HeldBits = 0; Tick(); }
static void TestTradeChoice(void)
{
    const SettingItem_t *I = TradePartnerPage.Items;
    TradeChoice_t C;
    TradeTrainer_t Who = {.known = true};
    GoTo(OpenPage("Wi-Fi & USB"), "Trade partner"); Press(kButton_A);
    Press(kButton_Down);
    assert(!strcmp(I[1].Name, "You receive") && !strcmp(I[1].Value(), "My own")); Note(&I[1]); Picture("trade-own");
    TradeChoice_Get(&C); assert(C.own);
    for (int K = 2; K < 4; K++) { assert(I[K].Blocked()); Note(&I[K]); }
    assert(!strcmp(I[2].Value(), "In the game") && !strcmp(I[3].Value(), "Not needed"));
    Press(kButton_Down); Press(kButton_A); assert(UiNav_Current() == &SettingsUI_TradePartner); Press(kButton_Up);

    Press(kButton_A); assert(!strcmp(I[1].Value(), "Created") && SavedKey == kSettingKey_TradeGet && Saved == 1); Note(&I[1]);
    TradeChoice_Get(&C); assert(!C.own && !C.ready && TradeChoice_Safety());
    Press(kButton_Down); assert(!strcmp(I[2].Value(), "Choose")); Note(&I[2]); Picture("trade-created");
    Press(kButton_A); assert(UiNav_Current() == &TradeUI_Pokemon); Picture("trade-create-empty");
    Press(kButton_Down); Press(kButton_Right); Press(kButton_Up);                       /* nothing to change yet */
    Press(kButton_B); TradeChoice_Get(&C); assert(!C.ready);                            /* and nothing chosen */
    Press(kButton_A); Press(kButton_A); assert(UiNav_Current() == &TradeUI_Species); Picture("trade-species");
    for (int K = 0; K < 11; K++) Press(kButton_Right);
    for (int K = 0; K < 4; K++) Press(kButton_Down);
    Picture("trade-species-haunter");
    Press(kButton_A); assert(UiNav_Current() == &TradeUI_Pokemon); Picture("trade-create");     /* 1 + 11 x 8 + 4 = 93 */
    Press(kButton_Down); Press(kButton_Left); Press(kButton_Left);                      /* 25 is the lowest */
    Hold(kButtonBits_Right, 300); Press(kButton_Left); Press(kButton_Right); Picture("trade-create-level");
    Press(kButton_Down); Picture("trade-create-evolves"); Press(kButton_A); Picture("trade-create-item");   /* Everstone */
    Press(kButton_Down); Press(kButton_A);                                              /* shiny */
    Press(kButton_Down); Press(kButton_A); Press(kButton_A); Press(kButton_A); Picture("trade-create-stats");   /* never best */
    Press(kButton_Down); Press(kButton_A); Picture("trade-create-trainer");             /* not known yet */
    TradeChoice_SetTrainer(&Who); Press(kButton_A); Picture("trade-create-you");
    Press(kButton_Down); Picture("trade-create-moves"); Press(kButton_A); assert(UiNav_Current() == &TradeUI_Moves); Picture("trade-moves");
    Press(kButton_A); assert(UiNav_Current() == &TradeUI_Move); Picture("trade-move");
    Press(kButton_Up); Press(kButton_Up); Hold(kButtonBits_Up, 150); Press(kButton_Left); Press(kButton_A);
    assert(UiNav_Current() == &TradeUI_Moves); Picture("trade-moves-none");
    Press(kButton_B); assert(UiNav_Current() == &TradeUI_Pokemon);
    for (int K = 0; K < 5; K++) Press(kButton_Up);
    Press(kButton_Right);                                                               /* no level above 100: the moves stay */
    TradeChoice_Get(&C); assert(!C.ready);                                              /* not before the page is left */
    Press(kButton_B); assert(UiNav_Current() == &SettingsUI_TradePartner && !strcmp(I[2].Value(), "Haunter")); Note(&I[2]); Picture("trade-chosen");
    TradeChoice_Get(&C);
    assert(C.ready && C.as_player && C.mon.listed == 93 && C.mon.data[kTradeData_Item] == 0x70 && C.mon.data[kTradeData_Level] == 100);
    assert(C.mon.data[kTradeData_Moves + 2] && !C.mon.data[kTradeData_Moves + 3] && C.mon.data[kTradeData_Dvs + 1] == 0xAA);

    /* Given once. What is chosen while the trade runs is not lost. */
    TradeChoice_Given(); TradeChoice_Get(&C); assert(!C.ready && !strcmp(I[2].Value(), "Given")); Note(&I[2]);
    Press(kButton_A); Press(kButton_B); TradeChoice_Get(&C); assert(C.ready);           /* looking in and leaving chooses it again */
    Press(kButton_A); Press(kButton_B); TradeChoice_Given(); TradeChoice_Get(&C); assert(C.ready);
    /* Closing the whole menu counts as leaving. */
    TradeChoice_Given(); TradeChoice_Get(&C); assert(!C.ready);
    Press(kButton_A); Visible = false; Tick(); Visible = true; Tick(); TradeChoice_Get(&C); assert(C.ready);

    GoTo(OpenPage("Wi-Fi & USB"), "Trade partner"); Press(kButton_A); Press(kButton_Down); Press(kButton_Down); Press(kButton_Down);
    assert(!strcmp(I[3].Value(), "On")); Note(&I[3]); Press(kButton_A); assert(!strcmp(I[3].Value(), "Off") && Saved == 5); assert(!TradeChoice_Safety());
    Press(kButton_A); Press(kButton_Up); Press(kButton_Up); Press(kButton_A);
    assert(!strcmp(I[1].Value(), "From file") && Saved == 2); Note(&I[1]); TradeChoice_Get(&C); assert(!C.own && !C.ready && TradeChoice_Safety());

    for (unsigned K = 0; K < 20; K++) { FileList[K] = (TradeFile_t){.Species = (uint8_t)(K * 12 + 3), .Level = 25, .Egg = K == 1, .Nick = {0x87, 0x80, 0x94, 0x8D, 0x93, 0x84, 0x91, K & 1 ? 0xEF : 0x50, 0x50, 0x50}}; }
    memset(FileList[2].Nick, 0x96, sizeof(FileList[2].Nick)); FileList[2].Level = 100;
    Press(kButton_Down);
    FileView.Busy = true; Press(kButton_A); assert(UiNav_Current() == &TradeUI_Pokemon); Picture("trade-files-busy");
    Press(kButton_B); assert(UiNav_Current() == &SettingsUI_TradePartner);
    assert(FileOpens == 0); static const TradeFilesOps_t FileOps = {FilesOpened, FilesClosed, FilesView, FilesPick}; TradeUI_RegisterFiles(&FileOps);
    Press(kButton_A); assert(FileOpens == 1); Picture("trade-files-reading"); Press(kButton_A); assert(!FilePicked); Press(kButton_B); assert(FileCloses == 1);
    FileView = (TradeFilesView_t){0}; Press(kButton_A); Picture("trade-files-none"); Press(kButton_A); Press(kButton_B);
    FileView = (TradeFilesView_t){.Error = "No SD card."}; Press(kButton_A); Picture("trade-files-error"); Press(kButton_A); Press(kButton_B);
    FileView = (TradeFilesView_t){.Files = FileList, .Count = 20, .Skipped = 3}; Press(kButton_A); Picture("trade-files");
    Hold(kButtonBits_Down, 30); Press(kButton_Up); Press(kButton_Right); Press(kButton_Right); Press(kButton_Right); Press(kButton_Up); FileView.Skipped = 0; Tick(); Picture("trade-files-end");
    Press(kButton_A); Tick(); assert(FilePicked == 18 && UiNav_Current() == &SettingsUI_TradePartner && !strcmp(I[2].Value(), "DITTO") && FileCloses == FileOpens);
    TradeChoice_Get(&C); assert(C.ready && !C.as_player);
    /* One chosen for the other way while a trade runs does not save the one just given. */
    TradeChoice_Get(&C); assert(C.ready);
    TradeChoice_Set(kTradeGet_Created, &C.mon, false, "Ditto"); TradeChoice_Given();
    TradeChoice_Get(&C); assert(!C.ready && !strcmp(I[2].Value(), "Given"));
    Press(kButton_Up); Press(kButton_A); assert(Saved == 0);
    /* The help speaks of what is on the game's screen, not of a change made since. */
    Partner = (TradeStatus_t){.On = true, .Ready = true, .State = kTradeLink_Choosing, .Own = false};
    assert(strstr(I[0].HelpNow(), "give")); Partner.Own = true; assert(strstr(I[0].HelpNow(), "same")); Partner = (TradeStatus_t){0};
    assert(TradeChoice_Safety());                                                       /* and a copy is kept to be sure */
    Press(kButton_B); Press(kButton_B);

    /* Why it says no. */
    Partner = (TradeStatus_t){.On = true, .Ready = true, .State = kTradeLink_InRoom};
    GoTo(OpenPage("Wi-Fi & USB"), "Trade partner"); Press(kButton_A);
    bool Wide = false;
    for (int N = 1; N <= kTradeNote_NoCopy; N++)
    {
        Partner.Note = (TradeNote_t)N; Note(&I[0]); assert(strcmp(I[0].Value(), "In the room"));
        if (UiPaint_Width("Partner", true) + UiPaint_Width(I[0].Value(), true) >= kUiListW - 8) printf("too wide: %s\n", I[0].Value()), Wide = true;
        char Name[24]; snprintf(Name, sizeof(Name), "trade-note-%d", N); Tick(); Picture(Name);
    }
    assert(!Wide);
    Partner.State = kTradeLink_Exchanging; assert(!strcmp(I[0].Value(), "Exchanging"));
    Partner = (TradeStatus_t){0};
}
static void TestTradePartner(void)
{
    const SettingItem_t *Row = GoTo(OpenPage("Wi-Fi & USB"), "Trade partner");
    assert(Row->Opens == &SettingsUI_TradePartner && !strcmp(Row->Value(), "Off"));
    Press(kButton_A); assert(UiNav_Current() == &SettingsUI_TradePartner);
    const SettingItem_t *I = TradePartnerPage.Items;
    assert(TradePartnerPage.Count == 4 && !strcmp(I->Name, "Partner") && I->Blocked());     /* not registered */
    static const TradeModeOps_t Ops = {.Toggle = PartnerToggle, .GetStatus = PartnerStatus, .Blocked = PartnerBlocked};
    TradeMode_Register(&Ops);
    assert(!I->Blocked() && !strcmp(I->Value(), "Off") && strstr(I->HelpNow(), "Back up your save first"));
    CheckNote(I->HelpNow()); Tick(); Picture("settings-trade-off");

    PartnerWhy = "Wi-Fi is on.\nTurn it off first."; Press(kButton_A); assert(Toggles == 0 && !strcmp(I->Blocked(), PartnerWhy));
    PartnerWhy = NULL;
    SavedKey = -1; Press(kButton_A); assert(Toggles == 1 && Partner.On && SavedKey == -1);      /* never saved */
    assert(!strcmp(I->Value(), "Starting")); CheckNote(I->HelpNow());
    PartnerWhy = "x"; assert(!I->Blocked()); PartnerWhy = NULL;                                 /* it can always be turned off */
    Partner.Ready = true;
    static const struct { TradeLinkState_t State; const char *Value, *Help; } Steps[] = {
        {kTradeLink_Waiting, "Waiting", "Pokemon Center"}, {kTradeLink_Connected, "Connected", "save"}, {kTradeLink_Attendant, "Connected", ""},
        {kTradeLink_InRoom, "In the room", "trade machine"}, {kTradeLink_LinkCheck, "Exchanging", ""}, {kTradeLink_Exchanging, "Exchanging", ""},
        {kTradeLink_Choosing, "Choosing", "give"}, {kTradeLink_Confirming, "Choosing", "give"}, {kTradeLink_Finishing, "Finishing", "switch off"},
        {kTradeLink_Lost, "Restart game", "save is safe"},
    };
    for (unsigned S = 0; S < sizeof(Steps) / sizeof(Steps[0]); ++S) {
        Partner.State = Steps[S].State;
        assert(!strcmp(I->Value(), Steps[S].Value) && strstr(I->HelpNow(), Steps[S].Help)); CheckNote(I->HelpNow());
        char Name[32]; snprintf(Name, sizeof(Name), "settings-trade-%u", S); Tick(); Picture(Name);
    }
    /* Turned off in the middle: it says what it waits for, and a second press does nothing. */
    Partner.State = kTradeLink_Choosing; Press(kButton_A);
    assert(Toggles == 2 && !strcmp(I->Value(), "Turning off") && strstr(I->Blocked(), "Cancel")); CheckNote(I->Blocked());
    Press(kButton_A); assert(Toggles == 2); Tick(); Picture("settings-trade-stopping");
    Partner.State = kTradeLink_Finishing; assert(!strcmp(I->Value(), "Finishing") && strstr(I->Blocked(), "switch off")); CheckNote(I->Blocked());
    Partner = (TradeStatus_t){.Message = "No link in core"}; assert(!strcmp(I->Value(), "No link in core") && strstr(I->HelpNow(), "Halcyon Installer")); CheckNote(I->HelpNow());
    Tick(); Picture("settings-trade-nolink");
    Partner = (TradeStatus_t){.Message = "No memory"}; assert(!strcmp(I->Value(), "No memory") && !strstr(I->HelpNow(), "Installer")); CheckNote(I->HelpNow());
    Partner = (TradeStatus_t){0};
    Press(kButton_B); assert(UiNav_Current() != &SettingsUI_TradePartner); Press(kButton_B);
    /* The Link cable page is still its own. */
    GoTo(OpenPage("Wi-Fi & USB"), "Link cable"); Press(kButton_A); assert(UiNav_Current() == &SettingsUI_LinkCable);
    Press(kButton_Down); SavedKey = -1; Press(kButton_A); assert(SavedKey == kSettingKey_LinkMode); Press(kButton_Left); assert((Saved & 3) == 0);
    Press(kButton_B); Press(kButton_B);
}

static void TestPalette(void)
{
    SettingValue_t V = {.eType = kSettingDataType_U8, .U8 = kPalette_Blue};
    Style_ApplySetting(&V); Style_Initialize();
    const SettingPage_t *Page = OpenPage("Colours & theme");
    const SettingItem_t *Item = GoTo(Page, "Game Boy palette");
    assert(!Item->Blocked() && !strcmp(Item->Value(), "Blue"));
    Press(kButton_A); assert(UiNav_Current() == &PaletteUI);
    SavedKey = -1;
    Press(kButton_Down); assert(Style_GetCurrID() == kPalette_Pastel && SavedKey == -1);     /* tried, not saved */
    Press(kButton_A); assert(SavedKey == kSettingKey_PaletteStyleID && Saved == kPalette_Pastel && UiNav_Current() != &PaletteUI);
    assert(Style_GetCurrID() == kPalette_Pastel);
    SavedKey = -1;
    Press(kButton_A); Press(kButton_Down); Press(kButton_Down); Press(kButton_B);
    assert(Style_GetCurrID() == kPalette_Pastel && SavedKey == -1);
    Press(kButton_A); Press(kButton_Up); assert(Style_GetCurrID() == kPalette_Blue);
    Visible = false; Tick(); assert(Style_GetCurrID() == kPalette_Pastel && SavedKey == -1);   /* menu closed */

    /* See-through only while a game runs. */
    GoTo(OpenPage("Colours & theme"), "Game Boy palette");
    assert(HostPixel(80, 130) != kSeeThrough); Playing = true; Tick(); assert(HostPixel(80, 130) == kSeeThrough); Picture("settings-colours-glass");
    Press(kButton_A); assert(HostPixel(80, 130) == kSeeThrough); Picture("palette-glass"); Playing = false; Tick(); assert(HostPixel(80, 130) != kSeeThrough);
    Press(kButton_B);
    /* Palette is for Game Boy games only; colour temperature is for every game. */
    const SettingItem_t *Temp = Item + 1;
    assert(!strcmp(Temp->Name, "Colour temperature") && !Temp->Blocked);
    Style_SetGBCMode(true); assert(Item->Blocked());
    Press(kButton_A); assert(UiNav_Current() != &PaletteUI); Style_SetGBCMode(false);
}

static void TestEverythingIsThere(void)
{
    for (unsigned I = 0; I < kNumSettingKeys; ++I) assert(Touched[I] || I == kSettingKey_ColorCorrectLCD);
    GoTo(OpenPage("Controls"), "Button shortcuts"); Press(kButton_A); assert(UiNav_Current() == &InfoUI_Shortcuts); UiRow_t Keys; GetShortcut(2, &Keys); assert(!strcmp(Keys.Name, "Save slot 1")); ShortcutSlot = 2; GetShortcut(2, &Keys); assert(!strcmp(Keys.Name, "Save slot 2")); GetShortcut(3, &Keys); assert(!strcmp(Keys.Name, "Load slot 2")); Picture("shortcuts");
    Press(kButton_B); (void)OpenPage("About"); assert(UiNav_Current() == &InfoUI_About); Picture("about");
    /* All eight pages fit one screen, and each page's rows and note stay above the hint bar. */
    assert(SettingPageCount == 8);
    for (unsigned I = 0; I < SettingPageCount; ++I) {
        assert(SettingPages[I].Count <= 5);
        for (unsigned J = 0; J < SettingPages[I].Count; ++J) {
            const SettingItem_t *Item = &SettingPages[I].Items[J];
            assert(Item->Help && !!Item->Step != !!Item->Opens && Item->Help[strlen(Item->Help) - 1] == '.');
            char Line[2][64] = {"", ""};
            sscanf(Item->Help, "%63[^\n]\n%63[^\n]", Line[0], Line[1]);
            assert(UiPaint_Width(Line[0], false) <= 144 && UiPaint_Width(Line[1], false) <= 144 && !strchr(Line[1], '\n'));
        }
    }
}

static void Pictures(void)
{
    Reopen(); Picture("settings");
    for (unsigned I = 0; I < SettingPageCount; ++I) {
        (void)OpenPage(SettingPages[I].Name);
        /* Solid while no game runs, and the whole title fits beside the icons. */
        for (int X = 0; X < 160 * 144; ++X) assert(HostFrame[X].full != kSeeThrough);
        const uint32_t Now = lv_tick_get();
        static lv_color_t Bar[160 * 13]; memcpy(Bar, HostFrame, sizeof(Bar));
        while (lv_tick_elaps(Now) < 3000) Tick();
        assert(!memcmp(Bar, HostFrame, sizeof(Bar)));
        char Name[32]; snprintf(Name, sizeof(Name), "settings-%u", I); Picture(Name);
    }
}

int main(void)
{
    (void)OldStub;
    Screen = HostScreen();
    assert(UiNav_Initialize(&Nav) == kOSD_Result_Ok && Battery_Init(&Battery) == kOSD_Result_Ok);
    Battery_UpdateVoltage(3.8f, kBatteryKind_AA);
    Firmware_Initialize(); SerialNum_Initialize();
    (void)SerialThere;
    UiNav_SetMain(kUiMain_First, SettingsUI_Pick);
    SettingsUI_RegisterGameRunning(Running);
    TestEverySetting(); TestPack(); TestBrightness(); TestBlocked(); TestLinkCable(); TestTradePartner(); TestTradeChoice(); TestPalette(); TestEverythingIsThere();
    for (unsigned T = 0; T < kNumMenuThemes; ++T) { MenuTheme_Set(T); Pictures(); }
    puts("ui settings: ok");
    return 0;
}
