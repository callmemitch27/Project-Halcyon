/* The quick menu and the save state screens. */
#undef NDEBUG
#include "ui_host.h"
#include "battery.h"
#include "button.h"
#include "mutex.h"
#include "osd.h"
#include "rom_browser_ui.h"
#include "ui_paint.h"

/* The words the screens paint, read back by the checks. */
static char Note[128], Title[128];
static void TestNote(UiPaint_t *P, int Y, const char *Text) { snprintf(Note, sizeof(Note), "%s", Text ? Text : ""); UiPaint_Note(P, Y, Text); }
static void TestTitle(UiPaint_t *P, const char *Text, bool Main) { snprintf(Title, sizeof(Title), "%s", Text); UiPaint_Title(P, Text, Main); }
static void TestText(UiPaint_t *P, int X, int Y, int W, const char *Text, bool Bold, lv_color_t C)
{
    const size_t Used = strlen(Note);
    if (!P->Ctx) snprintf(Note + Used, sizeof(Note) - Used, "%s%s", Used ? "\n" : "", Text);
    UiPaint_Text(P, X, Y, W, Text, Bold, C);
}
#define UiPaint_Note TestNote
#define UiPaint_Text TestText
#define UiPaint_Title TestTitle
#include "../../components/osd/screens/states_ui.c"
#include "../../components/osd/screens/quick_menu_ui.c"
#undef UiPaint_Note
#undef UiPaint_Text
#undef UiPaint_Title

static SpeedMode_t Speed;
static bool Visible, Playing = true, CanQuit = true, FastCore = true, KeepWorks = true, OpenRequest;
static char GameTitle[64] = "Castle Quest";
static NativeStateView View = {.Supported = true, .Available = true, .Slot = 1};
static int Asked = -1; static unsigned AskedSlot, Asks, Resumes, Quits, CheatOpens;
bool OSD_IsVisible(void) { return Visible; }
unsigned OSD_Openings(void) { return 0; }
static uint16_t HeldBits;
uint16_t Button_GetHeldBits(void) { return HeldBits; }
MutexResult_t Mutex_Take(MutexKey_t Key) { (void)Key; return kMutexResult_Ok; }
MutexResult_t Mutex_Give(MutexKey_t Key) { (void)Key; return kMutexResult_Ok; }
void NativeStateUI_ReadView(NativeStateView *V) { *V = View; }
bool NativeStateUI_Request(bool Load, unsigned Slot)
{
    ++Asks; Asked = Load; AskedSlot = Slot;
    View.Phase = Load ? kStateUILoading : kStateUISaving; View.OpSlot = (uint8_t)Slot;
    if (Slot != kNativeStateAutoSlot) View.Slot = (uint8_t)Slot;
    return true;
}
static unsigned ListAsks;
void NativeStateUI_AskAutos(void) { ++ListAsks; View.AutosState = kNativeAutosReading; View.AutoCount = 0; }
bool NativeStateUI_TakeOpenRequest(void) { const bool Was = OpenRequest; OpenRequest = false; return Was; }
static bool IsPlaying(void) { return Playing; }
static const RomBrowserDataSource_t Source = {.Running = IsPlaying};
const RomBrowserDataSource_t *RomBrowserUI_GetSource(void) { return &Source; }
bool RomBrowserUI_RunningGame(char *Text, size_t Size) { snprintf(Text, Size, "%s", GameTitle); return Playing; }
bool RomBrowserUI_CanQuit(void) { return CanQuit; }
void RomBrowserUI_Resume(void) { ++Resumes; }
bool FastForwardUI_Available(void) { return FastCore; }
SpeedMode_t FastForwardUI_Mode(void) { return Speed; }
bool FastForwardUI_SetMode(SpeedMode_t Mode) { assert(FastCore); if (Mode == kSpeedAlways && !KeepWorks) { Speed = kSpeedOff; return false; } Speed = Mode; return true; }

static void PaintStub(UiPaint_t *P) { UiPaint_Title(P, "Old", false); }
static const UiScreen_t Games = {.Paint = PaintStub}, Settings = {.Paint = PaintStub}, Cheats = {.Paint = PaintStub}, LoadingStub = {.Paint = PaintStub}, Home = {.Paint = PaintStub};
void LoadingUI_Quit(const char *Text) { assert(!strcmp(Text, GameTitle)); ++Quits; UiNav_Push(&LoadingStub); }
void CheatsUI_OpenRunning(void) { ++CheatOpens; UiNav_Push(&Cheats); }
const UiScreen_t *HomeUI_Pick(void) { return &Home; }
static const UiScreen_t *PickGames(void) { return &Games; }
static const UiScreen_t *PickSettings(void) { return &Settings; }

static OSD_Widget_t Nav, Battery;
static lv_obj_t *Screen;
static void Tick(void) { Note[0] = Title[0] = '\0'; lv_tick_inc(20); assert(Nav.fnDraw(Screen) == kOSD_Result_Ok); Battery.fnDraw(Screen); lv_refr_now(NULL); }
static void Press(Button_t B) { assert(Nav.fnOnButton(B, kButtonState_Pressed, NULL) == kOSD_Result_Ok); Tick(); }
static void Reopen(void) { Visible = false; Tick(); Visible = true; Tick(); }
static void Picture(const char *Name) { char All[64]; snprintf(All, sizeof(All), "%u-%s", MenuTheme_Get(), Name); HostPicture(All); }
static const UiScreen_t *Here(void) { return UiNav_Current(); }
static bool IsGlass(void)
{
    unsigned N = 0;
    for (int Y = 0; Y < kHostH; ++Y) for (int X = 0; X < kHostW; ++X) N += HostPixel(X, Y) == kSeeThrough;
    for (int X = 0; X < kHostW; ++X) assert(HostPixel(X, 1) != kSeeThrough && HostPixel(X, 140) != kSeeThrough);
    return N > 6000;
}
static void GoTo(unsigned Row) { Reopen(); assert(Here() == &QuickMenuUI); for (unsigned I = 0; I < Row; ++I) Press(kButton_Down); }
enum { kResume, kSpeed, kSave, kLoad, kCheats, kQuit };
static UiRow_t RowOf(const UiScreen_t *S, unsigned I) { UiRow_t R; (S == &QuickMenuUI ? GetRow : GetSlot)(I, &R); return R; }
static const char *Says(const char *Text) { assert(strstr(Note, Text)); return Note; }

static void TestMenu(void)
{
    static const char *const Names[] = {"Resume", "2" UI_TIMES " speed", "Save state", "Load state", "Cheats", "Quit game"};
    Reopen();
    assert(Here() == &QuickMenuUI && !strcmp(Title, "Castle Quest") && IsGlass()); Picture("quick");
    for (unsigned I = 0; I < 6; ++I) assert(!strcmp(RowOf(&QuickMenuUI, I).Name, Names[I]) && !RowOf(&QuickMenuUI, I).Disabled);
    assert(kRows == 6);
    Press(kButton_A); assert(Resumes == 1);
    Press(kButton_B); assert(Resumes == 2);
    Press(kButton_Right); assert(Here() == &Games); Press(kButton_Left); assert(Here() == &QuickMenuUI);
    Press(kButton_Left); assert(Here() == &Settings);
    GoTo(kCheats); Says("next starts"); Press(kButton_A); assert(CheatOpens == 1 && Here() == &Cheats); Press(kButton_B); assert(Here() == &QuickMenuUI);
    /* Speed: Off, On, Always and round again; nothing else in the menu changes it. */
    GoTo(kSpeed); assert(!strcmp(RowOf(&QuickMenuUI, kSpeed).Value, "Off"));
    Press(kButton_A); assert(Speed == kSpeedOn && !strcmp(RowOf(&QuickMenuUI, kSpeed).Value, "On")); Says("On until you quit"); Picture("quick-speed");
    Press(kButton_A); assert(Speed == kSpeedAlways && !strcmp(RowOf(&QuickMenuUI, kSpeed).Value, "Always")); Says("Always on"); Picture("quick-speed-always");
    Press(kButton_Up); Press(kButton_A); Reopen(); Press(kButton_Right); Press(kButton_Left); Reopen(); Press(kButton_Left); GoTo(kSave); Press(kButton_A); assert(Speed == kSpeedAlways);
    GoTo(kSpeed); Press(kButton_A); assert(Speed == kSpeedOff);
    KeepWorks = false; Press(kButton_A); Press(kButton_A); assert(!strcmp(RowOf(&QuickMenuUI, kSpeed).Value, "Off")); Says("Couldn't save this setting."); Picture("quick-speed-failed");
    Press(kButton_Down); Press(kButton_Up); assert(!strstr(Note, "Could not")); KeepWorks = true; Speed = kSpeedOff;
    FastCore = false; GoTo(kSpeed); assert(RowOf(&QuickMenuUI, kSpeed).Disabled); Says("Game Boy"); Press(kButton_A); assert(Speed == kSpeedOff && Here() == &QuickMenuUI); FastCore = true;
    /* Quit asks once, and moving away forgets it. */
    GoTo(kQuit); Says("auto save first"); Press(kButton_A); assert(!Quits && !strcmp(RowOf(&QuickMenuUI, kQuit).Name, "Quit game?")); Says("again"); Picture("quick-quit");
    Press(kButton_Up); Press(kButton_Down); Press(kButton_A); assert(!Quits); Reopen();
    assert(!strcmp(RowOf(&QuickMenuUI, kQuit).Name, "Quit game"));
    Press(kButton_Up); Press(kButton_A); Press(kButton_A); assert(Quits == 1 && Here() == &LoadingStub);
    /* It could not be closed: back here, asking afresh. */
    Press(kButton_B); assert(Here() == &QuickMenuUI && !strcmp(RowOf(&QuickMenuUI, kQuit).Name, "Quit game"));
    CanQuit = false; GoTo(kQuit); assert(RowOf(&QuickMenuUI, kQuit).Disabled); Says("Use Games to switch"); Picture("quick-no-quit"); Press(kButton_A); Press(kButton_A); assert(Quits == 1); CanQuit = true;
    /* No save states here. */
    View.Supported = false; GoTo(kSave); assert(RowOf(&QuickMenuUI, kSave).Disabled && RowOf(&QuickMenuUI, kLoad).Disabled); Says("this game"); Press(kButton_A); assert(Here() == &QuickMenuUI);
    View.Supported = true; View.Available = false; GoTo(kLoad); Says("right now"); Press(kButton_A); assert(Here() == &QuickMenuUI); View.Available = true;
    /* Another game ended it. */
    Playing = false; Tick(); assert(Here() == &Home); Playing = true; Tick(); assert(Here() == &QuickMenuUI);
}

static UiRow_t AutoRow(unsigned I) { UiRow_t R; GetAuto(I, &R); return R; }
static void ListIs(void)
{
    static const NativeStateAuto Five[] = {{3, true, 45642}, {6, true, 39905}, {7, true, 3600}, {4, true, 2520}, {5, false, 0}};
    memcpy(View.Autos, Five, sizeof(Five)); View.AutoCount = 5; View.AutosState = kNativeAutosReady; Tick();
}
/* From the automatic one in Load state. */
static void TestAutos(void)
{
    Asks = ListAsks = 0; Press(kButton_A);
    assert(Here() == &StatesUI_Autos && IsGlass() && !strcmp(Title, "Auto saves") && ListAsks == 1 && !Asks); Says("Looking for"); Picture("autos-reading");
    Press(kButton_A); Press(kButton_Down); assert(!Asks);
    ListIs(); Says("backed up first"); Picture("autos");
    static const char *const Names[] = {"Latest", "2", "3", "4", "5"}, *const Times[] = {"12h 40m", "11h 05m", "1h 00m", "42m", ""};
    for (unsigned I = 0; I < 5; ++I) assert(!strcmp(AutoRow(I).Name, Names[I]) && !strcmp(AutoRow(I).Value, Times[I]) && !AutoRow(I).Disabled);
    Press(kButton_Down); Press(kButton_A); assert(Asks == 1 && Asked == 1 && AskedSlot == 6); Says("Loading auto save");
    Press(kButton_B); Press(kButton_Down); Press(kButton_A); assert(Here() == &StatesUI_Autos && Asks == 1);
    View.Phase = kStateUIError; strcpy(View.Message, "The save state\nis damaged."); Tick(); Says("is damaged");
    Press(kButton_Down); Says("backed up first"); View.Phase = kStateUIIdle;
    /* USB takes the card while the list is open. */
    View.Available = false; Tick(); Says("right now"); Press(kButton_A); assert(Asks == 1); View.Available = true;
    /* The list got shorter: the selection is still on it. */
    for (unsigned I = 0; I < 4; ++I) Press(kButton_Down);
    View.AutoCount = 1; Tick(); Press(kButton_A); assert(Asks == 2 && AskedSlot == 3); View.Phase = kStateUIIdle; Picture("autos-one");
    /* The latest is damaged: the others keep their numbers. */
    View.Autos[0].Slot = 5; Tick(); assert(!strcmp(AutoRow(0).Name, "2")); View.Autos[0].Slot = 3;
    View.AutoCount = 0; Tick(); Says("No auto saves"); Press(kButton_A); assert(Asks == 2);
    View.AutosState = kNativeAutosFailed; Tick(); Says("Couldn't read"); Press(kButton_A); assert(Asks == 2); Picture("autos-failed");
    Press(kButton_B); assert(Here() == &StatesUI_Load);
    /* Read again each time. */
    Press(kButton_A); assert(ListAsks == 2); Press(kButton_B);
}

static void TestStates(void)
{
    /* A, A saves to the slot used last. */
    View.Slot = 2; View.ValidMask = 1 << 1; GoTo(kSave); Press(kButton_A);
    assert(Here() == &StatesUI_Save && IsGlass() && !strcmp(Title, "Save state")); Says("Overwrites"); Picture("save");
    assert(!strcmp(RowOf(Here(), 0).Value, "Empty") && !strcmp(RowOf(Here(), 1).Value, "Saved"));
    Press(kButton_Up); assert(!strstr(Note, "Overwrites")); 
    /* The automatic one is listed, but only quitting writes it. */
    Press(kButton_Up); assert(!strcmp(RowOf(Here(), 2).Name, "Auto save") && RowOf(Here(), 2).Disabled); Says("Made when you quit"); Picture("save-auto");
    Asks = 0; Press(kButton_A); assert(!Asks); Press(kButton_Up);
    Asks = 0; Press(kButton_A); assert(Asks == 1 && Asked == 0 && AskedSlot == 2); Says("Saving to slot 2"); Picture("save-busy");
    /* Nothing is taken until it is done. */
    static const NativeStatePhase Running[] = {kStateUIWaiting, kStateUISaving, kStateUILoading};
    for (unsigned I = 0; I < 3; ++I) {
        View.Phase = Running[I];
        static const Button_t All[] = {kButton_A, kButton_B, kButton_Left, kButton_Right, kButton_Up, kButton_Down, kButton_Start, kButton_Select};
        for (unsigned B = 0; B < 8; ++B) Press(All[B]);
        assert(Here() == &StatesUI_Save && Asks == 1);
    }
    View.Phase = kStateUIWaiting; Tick(); Says("Waiting");
    View.Phase = kStateUISaved; Tick(); Says("Saved to slot 2"); Picture("save-done");
    Press(kButton_Up); assert(!strstr(Note, "Saved to"));
    View.Phase = kStateUIError; strcpy(View.Message, "The save state\nis damaged.");
    Press(kButton_A); View.Phase = kStateUIError; Tick(); Says("The save state\nis damaged.");
    Press(kButton_B); assert(Here() == &QuickMenuUI);
    /* The same holds in the quick menu, while the automatic one loads after Continue. */
    View.Phase = kStateUILoading; View.OpSlot = 3; Tick(); Says("Loading auto save");
    const unsigned Before = Resumes; Press(kButton_B); Press(kButton_Right); assert(Here() == &QuickMenuUI && Resumes == Before);
    View.Phase = kStateUIIdle;
    /* Load starts on the automatic one when it holds a state, else on the one used last. */
    View.ValidMask = 5; GoTo(kLoad); Press(kButton_A); assert(Here() == &StatesUI_Load && IsGlass()); Says("The last five"); Picture("load");
    assert(!strcmp(RowOf(Here(), 2).Name, "Auto save") && !RowOf(Here(), 2).Disabled); assert(RowOf(Here(), 2).Arrow && !RowOf(Here(), 0).Arrow);
    TestAutos();
    View.Phase = kStateUIIdle; View.ValidMask = 1; View.Slot = 1; GoTo(kLoad); Press(kButton_A); Says("backed up");
    Press(kButton_Down); assert(RowOf(Here(), 1).Disabled); Says("empty"); Asks = 0; Press(kButton_A); assert(!Asks);
    Press(kButton_Up); Press(kButton_A); assert(Asks == 1 && AskedSlot == 1);
    View.Phase = kStateUILoaded; View.Closing = true; Tick(); Says("Loaded slot 1"); Picture("load-done");
    Asks = 0; Press(kButton_A); Press(kButton_Down); assert(!Asks && strstr(Note, "Loaded"));   /* about to close */
    View.OpSlot = 3; Tick(); Says("Loaded auto save."); View.OpSlot = 1;
    View.Phase = kStateUIIdle; View.Closing = false;
    /* A result from before is not shown again. */
    View.Phase = kStateUISaved; View.OpSlot = 1; GoTo(kSave); assert(!strstr(Note, "Saved to")); Press(kButton_A); assert(!strstr(Note, "Saved to"));
    View.Phase = kStateUIIdle;
    /* States become unavailable while a list is open (the USB setting): nothing is asked. */
    View.Available = false; Tick(); Asks = 0; Press(kButton_A); assert(!Asks); Says("right now"); View.Available = true;
}

static void TestShortcut(void)
{
    /* Menu + Select with the menu closed: the result, over the quick menu. */
    Visible = false; Tick(); OpenRequest = true; View.Phase = kStateUISaving; View.OpSlot = 1; Tick(); Visible = true; Tick();
    assert(Here() == &StatesUI_Result && IsGlass()); Says("Saving to slot 1"); Picture("shortcut-busy");
    Press(kButton_B); assert(Here() == &StatesUI_Result);
    View.Phase = kStateUISaved; View.Closing = true; Tick(); Says("Saved to slot 1"); Picture("shortcut-done");
    Visible = false; Tick(); View.Closing = false; Visible = true; Tick(); assert(Here() == &QuickMenuUI);
    /* Something to read: it stays until B. */
    Visible = false; Tick(); OpenRequest = true; View.Phase = kStateUIError; strcpy(View.Message, "Slot 2 is empty."); Visible = true; Tick();
    assert(Here() == &StatesUI_Result); Says("Slot 2 is empty."); Picture("shortcut-error");
    Press(kButton_Right); assert(Here() == &StatesUI_Result); Press(kButton_B); assert(Here() == &QuickMenuUI && !strstr(Note, "empty"));
    /* Also from another screen of the open menu. */
    Press(kButton_Right); assert(Here() == &Games); OpenRequest = true; View.Phase = kStateUILoading; Tick(); assert(Here() == &StatesUI_Result);
    View.Phase = kStateUIIdle; Press(kButton_B); assert(Here() == &QuickMenuUI);
}

/* Each note fits its lines. */
static void Fits(void)
{
    char Line[128]; snprintf(Line, sizeof(Line), "%s", Note);
    char *Second = strchr(Line, '\n');
    if (Second) { *Second++ = '\0'; assert(!strchr(Second, '\n') && UiPaint_Width(Second, false) <= 144); }
    assert(UiPaint_Width(Line, false) <= 144);
}
static void TestNotesFit(void)
{
    for (unsigned Case = 0; Case < 4; ++Case) {
        FastCore = CanQuit = !(Case & 1); View.Supported = !(Case & 2); View.ValidMask = Case & 1 ? 0 : 7; View.Phase = kStateUIIdle;
        for (unsigned Row = 0; Row < 6; ++Row) {
            GoTo(Row); Fits(); Press(kButton_A); Fits();
            if (Here() == &StatesUI_Autos) { ListIs(); Fits(); View.AutoCount = 0; Tick(); Fits(); View.AutosState = kNativeAutosFailed; Tick(); Fits(); }
            if (Here() == &StatesUI_Save || Here() == &StatesUI_Load) for (unsigned I = 0; I < 3; ++I) { Press(kButton_Down); Fits(); }
        }
    }
    FastCore = CanQuit = View.Supported = true; View.ValidMask = 7; View.OpSlot = 3;
    for (unsigned Ph = kStateUIWaiting; Ph <= kStateUILoaded; ++Ph) { View.Phase = (NativeStatePhase)Ph; Tick(); Fits(); }
    View.Phase = kStateUIIdle;
}

int main(void)
{
    Screen = HostScreen();
    assert(UiNav_Initialize(&Nav) == kOSD_Result_Ok && Battery_Init(&Battery) == kOSD_Result_Ok);
    Battery_UpdateVoltage(3.8f, kBatteryKind_AA);
    UiNav_SetMain(kUiMain_First, QuickMenuUI_Pick);
    UiNav_SetMain(kUiMain_Games, PickGames);
    UiNav_SetMain(kUiMain_Settings, PickSettings);
    UiNav_RegisterResume(IsPlaying, RomBrowserUI_Resume);
    UiNav_RegisterShortcut(StatesUI_TakeShortcut);
    TestMenu();
    TestStates();
    TestShortcut();
    TestNotesFit();
    strcpy(GameTitle, "The Legend of the Very Long Title DX"); Reopen(); Picture("quick-long");
    strcpy(GameTitle, "Castle Quest"); View.ValidMask = 5; View.Slot = 1;
    for (unsigned T = 0; T < kNumMenuThemes; ++T) {
        MenuTheme_Set((MenuTheme_t)T);
        GoTo(0); Picture("quick"); GoTo(kLoad); Press(kButton_A); Picture("load"); Press(kButton_A); assert(Here() == &StatesUI_Autos); ListIs(); Picture("autos"); GoTo(kSave); Press(kButton_A); Picture("save");
    }
    puts("ui quick: ok");
    return 0;
}
