/* Games, Favourites, Find, cheats and loading, over a made-up library. */
#undef NDEBUG
#include "ui_host.h"
#include "ui_seen.h"
#include "battery.h"
#include "button.h"
#include "game_list_mode.h"
#include "mutex.h"
#include "osd.h"
#include "pc_backup_mode.h"
#include "rom_browser_ui.h"
#include "ui_nav.h"
#include "wifi_files_ui.h"

#include "../../components/osd/screens/loading_ui.c"
#include "../../components/osd/screens/cheats_ui.c"

/* ---- The rest of the menu ---- */
static bool Visible, Usb, Wifi, Playing, ListOnly;
static uint16_t HeldBits;
static uint64_t ClockMs;
static unsigned Opened;
bool OSD_IsVisible(void) { return Visible; }
unsigned OSD_Openings(void) { return Opened; }
uint16_t Button_GetHeldBits(void) { return HeldBits; }
int64_t esp_timer_get_time(void) { return (int64_t)ClockMs * 1000; }
MutexResult_t Mutex_Take(MutexKey_t Key) { (void)Key; return kMutexResult_Ok; }
MutexResult_t Mutex_Give(MutexKey_t Key) { (void)Key; return kMutexResult_Ok; }
PCBackupModeState_t PCBackupMode_GetState(void) { return Usb ? kPCBackupModeState_On : kPCBackupModeState_Off; }
bool WifiFilesUI_IsBusy(void) { return Wifi; }
bool GameList_IsListOnly(void) { return ListOnly; }

/* ---- The worker: a test answers each job itself ---- */
static struct { RomBrowserAction_t Action; size_t Index; bool Waiting; unsigned Begins, Cancels; } Job;
static bool Ready;
static RomBrowserJobResult_t Result;
static esp_err_t BeginError;
static esp_err_t Begin(RomBrowserAction_t Action, size_t Index)
{
    if (BeginError != ESP_OK) return BeginError;
    Job.Action = Action; Job.Index = Index; Job.Waiting = true; ++Job.Begins; Ready = false;
    return ESP_OK;
}
static bool Poll(RomBrowserJobResult_t *Out) { const bool Was = Ready; if (Was) *Out = Result; Ready = false; return Was; }
static void Cancel(void) { ++Job.Cancels; Job.Waiting = Ready = false; }
static bool IsPlaying(void) { return Playing; }
static const RomBrowserAsync_t Async = {.Begin = Begin, .Poll = Poll, .Cancel = Cancel};
static const RomBrowserDataSource_t Source = {.Running = IsPlaying};

/* ---- The first menu, which the tests start from ---- */
static void StubPaint(UiPaint_t *P) { UiPaint_Title(P, Playing ? "Quick" : "Home", true); }
static const UiScreen_t Home = {.Paint = StubPaint}, Quick = {.Paint = StubPaint};
static const UiScreen_t *PickFirst(void) { return Playing ? &Quick : &Home; }

static OSD_Widget_t Nav, BatteryWidget;
static lv_obj_t *Screen;
static void Tick(void)
{
    ClockMs += 20; lv_tick_inc(20);
    assert(Nav.fnDraw(Screen) == kOSD_Result_Ok); BatteryWidget.fnDraw(Screen); lv_refr_now(NULL);
}
static void Wait(unsigned Ms) { for (; Ms >= 20; Ms -= 20) Tick(); }
static void Press(Button_t B) { assert(Nav.fnOnButton(B, kButtonState_Pressed, NULL) == kOSD_Result_Ok); Tick(); }
static void Reopen(void) { Visible = false; Tick(); Visible = true; ++Opened; Tick(); }
static void Hold(uint16_t Bits, unsigned Ms) { HeldBits = Bits; Wait(Ms); HeldBits = 0; Tick(); }
static void Answer(esp_err_t Error) { assert(Job.Waiting); Job.Waiting = false; Result = (RomBrowserJobResult_t){.Action = Job.Action, .Error = Error}; Ready = true; Tick(); }
static void Picture(const char *Name) { char All[64]; snprintf(All, sizeof(All), "%u-%s", MenuTheme_Get(), Name); HostPicture(All); }
static const UiScreen_t *Here(void) { return UiNav_Current(); }

static void CheckLoading(void)
{
    Playing = false; Reopen(); assert(Here() == &Home);
    LoadingUI_Start(7, "Castle Quest"); Tick();
    assert(Here() == &LoadingUI && Job.Action == kRomActionStart && Job.Index == 7);
    MUST_SHOW("= Loading"); MUST_SHOW("Castle Quest"); MUST_SHOW("0%"); MUST_HIDE("[B");
    Answer(ESP_OK);   /* handed over; the load goes on */
    RomBrowserUI_SetProgress(1, 4); Tick(); MUST_SHOW("25%"); Picture("loading");
    const unsigned Begins = Job.Begins;
    Press(kButton_B); Press(kButton_A); Press(kButton_Left); assert(Here() == &LoadingUI && Job.Begins == Begins);
    /* The new game runs before the load reports it: no change of menu. */
    Playing = true; Tick(); assert(Here() == &LoadingUI); Playing = false;
    RomBrowserUI_SetProgress(9, 4); Tick(); MUST_SHOW("100%"); MUST_SHOW("Starting");
    assert(RomBrowserUI_SetComplete() && !RomBrowserUI_SetComplete());
    Reopen(); assert(Here() == &Home);

    /* Closing the menu drops the job, and late reports land nowhere. */
    LoadingUI_Continue(true, "Castle Quest"); Tick(); assert(Job.Action == kRomActionContinueAuto);
    const unsigned Cancels = Job.Cancels;
    Visible = false; Tick(); assert(Job.Cancels == Cancels + 1);
    RomBrowserUI_SetProgress(1, 2); RomBrowserUI_SetErrorText("Late"); assert(!RomBrowserUI_SetComplete());
    Reopen(); assert(Here() == &Home);
    LoadingUI_Continue(false, "Moon Patrol DX"); Tick(); assert(Job.Action == kRomActionContinue); MUST_SHOW("0%"); MUST_HIDE("Late");
    RomBrowserUI_SetComplete();
    Reopen();
}

static void CheckLoadErrors(void)
{
    static const struct { esp_err_t Error; const char *Text; } kErrors[] = {
        {ESP_ERR_NOT_FOUND, "This game is not\non the SD card."}, {ESP_ERR_NO_MEM, "Not enough memory."}, {ESP_ERR_TIMEOUT, "The SD card does not answer."},
        {ESP_ERR_NOT_SUPPORTED, "This game does not work\non the Chromatic yet."}, {ESP_FAIL, "Something went wrong.\nESP_FAIL"},
    };
    for (unsigned I = 0; I < sizeof(kErrors) / sizeof(kErrors[0]); ++I) {
        LoadingUI_Start(I, "Castle Quest"); Tick();
        Answer(kErrors[I].Error);
        MUST_SHOW("= Could not load"); MUST_SHOW("Castle Quest"); MUST_SHOW(kErrors[I].Text); MUST_SHOW("[A Try again]"); MUST_SHOW("[B Back]");
        MUST_HIDE("%");
        /* The same game again. */
        Press(kButton_A); assert(Job.Waiting && Job.Action == kRomActionStart && Job.Index == I); MUST_SHOW("= Loading");
        Answer(ESP_OK); RomBrowserUI_SetProgress(1, 2);
        RomBrowserUI_SetErrorText("This game is 8 MB.\nThe limit is 4 MB."); Tick(); MUST_SHOW("The limit is 4 MB."); Picture("loading-error");
        RomBrowserUI_SetProgress(1, 1); Tick(); MUST_SHOW("The limit is 4 MB.");
        assert(!RomBrowserUI_SetComplete());
        Press(kButton_B); assert(Here() == &Home);
    }
    /* Refused at once, and not even asked for while files are in use. */
    BeginError = ESP_ERR_NO_MEM; LoadingUI_Start(1, "Castle Quest"); Tick(); MUST_SHOW("Not enough memory."); BeginError = ESP_OK; Press(kButton_B);
    const unsigned Begins = Job.Begins;
    Wifi = true; LoadingUI_Start(1, "Castle Quest"); Tick(); MUST_SHOW("Wi-Fi is on.\nTurn it off to play."); assert(Job.Begins == Begins);
    Wifi = false; Usb = true; Press(kButton_A); MUST_SHOW("USB transfers are on.\nTurn them off in Settings."); assert(Job.Begins == Begins);
    Usb = false; Press(kButton_A); assert(Job.Begins == Begins + 1); MUST_SHOW("= Loading");
    RomBrowserUI_SetError(ESP_ERR_TIMEOUT); Tick(); MUST_SHOW("does not answer"); Press(kButton_B);
}

static void CheckQuit(void)
{
    Playing = true; Reopen(); assert(Here() == &Quick);
    LoadingUI_Quit("Castle Quest"); Tick(); assert(Here() == &LoadingUI && Job.Action == kRomActionStop);
    MUST_SHOW("= Quit game"); MUST_SHOW("Saving and closing"); MUST_HIDE("%"); Picture("quitting");
    Press(kButton_B); assert(Here() == &LoadingUI);
    Answer(ESP_FAIL); MUST_SHOW("Could not close the game."); MUST_SHOW("[B Back]");
    Press(kButton_B); assert(Here() == &Quick);
    LoadingUI_Quit("Castle Quest"); Tick();
    Playing = false; Tick(); assert(Here() == &LoadingUI);
    Answer(ESP_OK); Tick(); assert(Here() == &Home);
}

/* A pack of 12 cheats plus "Disable all", as the real one answers. */
static bool CheatOn[13];
static void AnswerCheats(void)
{
    assert(Job.Waiting);
    Job.Waiting = false; Ready = true;
    Result = (RomBrowserJobResult_t){.Action = Job.Action};
    size_t At = Job.Index;
    if (Job.Action == kRomActionCheatsOpen || Job.Action == kRomActionActiveCheats) At = 0;
    if (Job.Action == kRomActionCheatsToggle) CheatOn[At] = !CheatOn[At];
    if (Job.Action == kRomActionCheatsDisableAll) memset(CheatOn, 0, sizeof(CheatOn));
    CheatView_t *V = &Result.Cheats;
    *V = (CheatView_t){.Count = 13, .Selected = (uint16_t)At, .First = (uint16_t)(At ? At - 1 : 0)};
    if (V->First > 10) V->First = 10;
    for (unsigned I = 0; I < 13; ++I) V->Enabled += CheatOn[I];
    for (unsigned I = 0; I < CHEAT_ROWS; ++I) {
        const unsigned J = V->First + I;
        if (!J) strcpy(V->Rows[I].Name, "Disable all");
        else snprintf(V->Rows[I].Name, CHEAT_NAME_SIZE, J == 2 ? "Start with every key in the castle and all of the doors open" : "Cheat %u", J);
        V->Rows[I].Enabled = CheatOn[J];
    }
    Tick();
}
static void CheckCheats(void)
{
    memset(CheatOn, 0, sizeof(CheatOn));
    Playing = false; Reopen();
    CheatsUI_Open(5); Tick();
    assert(Here() == &CheatsUI && Job.Action == kRomActionCheatsOpen && Job.Index == 5);
    MUST_SHOW("= Cheats"); MUST_SHOW("Reading cheats...");
    Press(kButton_B); assert(Here() == &CheatsUI);   /* not while the worker is at it */
    AnswerCheats(); MUST_SHOW("Disable all"); MUST_SHOW("Cheat 1"); MUST_SHOW("0 on, from the next start"); MUST_SHOW("12 cheats");
    Press(kButton_Down); assert(Job.Action == kRomActionCheatsView && Job.Index == 1); MUST_SHOW("Disable all");
    AnswerCheats(); MUST_SHOW("Cheat 1 of 12");
    Press(kButton_A); assert(Job.Action == kRomActionCheatsToggle && Job.Index == 1);
    const unsigned Begins = Job.Begins;
    Press(kButton_A); assert(Job.Begins == Begins);
    AnswerCheats(); assert(CheatOn[1]); MUST_SHOW("1 on, from the next start"); MUST_SHOW("On\n"); Picture("cheats");
    Press(kButton_Down); AnswerCheats(); MUST_SHOW("all of the doors open"); Picture("cheats-long");
    /* A toggle that can't be done says why; B goes back to the list. */
    Press(kButton_A); Answer(ESP_ERR_INVALID_STATE); MUST_SHOW("These cheats clash.\nTurn another one off first."); MUST_HIDE("[A");
    Press(kButton_A); Press(kButton_B); assert(Here() == &CheatsUI); MUST_SHOW("1 on, from the next start");
    /* Round, on a fresh press; a held button goes on once each step is read. */
    Press(kButton_Up); AnswerCheats(); Press(kButton_Up); AnswerCheats(); Press(kButton_Up); assert(Job.Index == 12); AnswerCheats(); MUST_SHOW("Cheat 12 of 12");
    Press(kButton_Down); assert(Job.Index == 0); AnswerCheats();
    HeldBits = kButtonBits_Down; Press(kButton_Down); AnswerCheats(); Wait(600); assert(Job.Waiting && Job.Action == kRomActionCheatsView && Job.Index == 2);
    AnswerCheats(); HeldBits = 0; Tick();
    if (Job.Waiting) AnswerCheats();
    while (!Shows("12 cheats")) { Press(kButton_Up); AnswerCheats(); }
    Press(kButton_A); assert(Job.Action == kRomActionCheatsDisableAll); AnswerCheats(); MUST_SHOW("0 on, from the next start");
    const unsigned Cancels = Job.Cancels;
    Press(kButton_B); assert(Here() == &Home && Job.Cancels == Cancels);

    static const struct { esp_err_t Error; const char *Text; } kErrors[] = {
        {ESP_ERR_NOT_FOUND, "No cheats for this game."}, {ESP_ERR_INVALID_CRC, "These cheats are for\nanother version of the game."},
        {ESP_ERR_INVALID_SIZE, "Too many cheats are on, or\nthe cheat file is damaged."}, {ESP_FAIL, "Could not read or save\nthe cheats."},
    };
    for (unsigned I = 0; I < sizeof(kErrors) / sizeof(kErrors[0]); ++I) {
        CheatsUI_Open(5); Tick(); Answer(kErrors[I].Error); MUST_SHOW(kErrors[I].Text); if (!I) Picture("cheats-none");
        Press(kButton_A); Press(kButton_Down); Tick(); assert(!Job.Waiting);
        Press(kButton_B); assert(Here() == &Home);
    }
    Usb = true; CheatsUI_Open(5); Tick(); MUST_SHOW("USB transfers are on."); assert(!Job.Waiting); Usb = false; Press(kButton_B);

    /* The running game's: B goes back to the quick menu, and what was open is let go. */
    Playing = true; Reopen();
    CheatsUI_OpenRunning(); Tick(); assert(Job.Action == kRomActionActiveCheats); AnswerCheats(); MUST_SHOW("12 cheats");
    const unsigned Before = Job.Cancels;
    Press(kButton_B); assert(Here() == &Quick && Job.Cancels == Before + 1);
    CheatsUI_OpenRunning(); Tick(); Reopen(); assert(Here() == &Quick && Job.Cancels == Before + 2);
    Playing = false;
}

int main(void)
{
    Screen = HostScreen();
    Visible = true;
    assert(UiNav_Initialize(&Nav) == kOSD_Result_Ok && Battery_Init(&BatteryWidget) == kOSD_Result_Ok);
    Battery_UpdateVoltage(3.8f, kBatteryKind_AA);
    UiNav_SetMain(kUiMain_First, PickFirst);
    RomBrowserUI_RegisterDataSource(&Source); RomBrowserUI_RegisterAsync(&Async);
    Tick();
    for (unsigned T = 0; T < kNumMenuThemes; ++T) {
        MenuTheme_Set((MenuTheme_t)T);
        CheckLoading(); CheckLoadErrors(); CheckQuit(); CheckCheats();
    }
    printf("ui games: ok\n");
    return 0;
}
