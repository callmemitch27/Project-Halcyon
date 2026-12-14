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
#include "../../components/osd/screens/cover.c"
#include "../../components/osd/screens/library_counts.c"
#include "../../components/osd/screens/games_ui.c"
#include "../../components/osd/screens/find_ui.c"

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
static bool Ready, Reading;
static RomBrowserJobResult_t Result;
static esp_err_t BeginError;
static esp_err_t Begin(RomBrowserAction_t Action, size_t Index)
{
    if (BeginError != ESP_OK) return BeginError;
    Job.Action = Action; Job.Index = Index; Job.Waiting = true; ++Job.Begins; Ready = false;
    if (Action <= kRomActionParent || Action == kRomActionView || Action == kRomActionOpenTop || Action == kRomActionOpenFavorites) Reading = true;
    return ESP_OK;
}
static bool Poll(RomBrowserJobResult_t *Out) { const bool Was = Ready; if (Was) *Out = Result; Ready = false; return Was; }
static const struct Folder *At;
static void Cancel(void) { ++Job.Cancels; Reading = true; Job.Waiting = Ready = false; }
static bool IsPlaying(void) { return Playing; }
bool HomeUI_GameRunning(void) { return Playing; }

static void Tick(void);

/* ---- A made-up library ---- */
typedef struct Folder { const char *Name; RomPlatform_t Platform; unsigned Count; struct Entry { const char *Name; const struct Folder *Into; } Entry[12]; } Folder_t;
static const Folder_t Sub = {"Puzzle", kRomPlatformGB, 1, {{"Block Drop.gb", NULL}}};
static const Folder_t GameBoy = {"", kRomPlatformGB, 9, {{"Puzzle", &Sub}, {"Balloon Kid.gb", NULL}, {"Bubble Quest.gb", NULL}, {"Castle Quest.gb", NULL},
    {"Dragon Dash.gb", NULL}, {"Garden Golf.gb", NULL}, {"Moon Patrol DX - The Return of the Very Long Name.gb", NULL}, {"Star Sailor.gb", NULL}, {"Zoo Keeper.gb", NULL}}};
static const Folder_t Gear = {"", kRomPlatformGG, 1, {{"Comet Run.gg", NULL}}}, Empty = {"", kRomPlatformNES, 0, {{0}}}, Mine = {"Mine", kRomPlatformUnknown, 1, {{"Rocket.gbc", NULL}}};
static const Folder_t Cart = {"", kRomPlatformCart, 2, {{"Cart One.gb", NULL}, {"Cart Two.gb", NULL}}};
/* In the order the card gives them, with the player's own folder and two loose games. */
static const Folder_t Root = {"", kRomPlatformUnknown, 7, {{"Cartridge", &Cart}, {"GB", &GameBoy}, {"GG", &Gear}, {"Mine", &Mine}, {"NES", &Empty}, {"Apple Game.gb", NULL}, {"Loose One.nes", NULL}}};
static const Folder_t Loose = {"", kRomPlatformUnknown, 2, {{"Apple Game.gb", NULL}, {"Loose One.nes", NULL}}};
static const Folder_t Stars = {"", kRomPlatformUnknown, 3, {{"Castle Quest.gb", NULL}, {"Comet Run.gg", NULL}, {"Loose One.nes", NULL}}};
static const Folder_t *Top = &Root, *Up[4];
static unsigned Depth, Kept, Stars3 = 7;   /* Kept: what was remembered; Stars3: a bit per starred game */
static bool NoNames;   /* Reading: the worker has the folder: the menu must not look at it */
static unsigned Shown[12], ShownCount;     /* the view: entries of the folder */
static RomFilter_t AskedFilter; static RomSort_t AskedSort; static char AskedQuery[kRomQuerySize];
static const struct Entry *EntryAt(size_t I) { assert(!Reading && At && I < ShownCount); return &At->Entry[Shown[I]]; }
static bool NamesHere(size_t I) { return !NoNames || EntryAt(I)->Into || I < 4; }
static const char *NameAt(size_t I) { return NamesHere(I) ? EntryAt(I)->Name : NULL; }
static bool IsDirectory(size_t I) { return EntryAt(I)->Into != NULL; }
static bool AtRoot(void) { assert(!Reading); return At == Top; }
static RomPlatform_t FolderPlatform(size_t I) { return At == &Root ? EntryAt(I)->Into->Platform : At->Platform; }
static RomPlatform_t GamePlatform(size_t I) { const char *N = EntryAt(I)->Name; return At->Platform ? At->Platform : strstr(N, ".nes") ? kRomPlatformNES : strstr(N, ".gg") ? kRomPlatformGG : strstr(N, ".gbc") ? kRomPlatformGBC : kRomPlatformGB; }
static RomPlatform_t Place(char *Name, size_t Size) { assert(!Reading); snprintf(Name, Size, "%s", At->Name); return At->Platform; }
static void Remember(size_t I) { (void)EntryAt(I); Kept = (unsigned)I; }
static bool PathOf(const char *Kind, size_t I, char *Path, size_t Size) { if (IsDirectory(I)) return false; snprintf(Path, Size, "%s:%s", Kind, EntryAt(I)->Name); return true; }
static bool RomPath(size_t I, char *Path, size_t Size) { return PathOf("rom", I, Path, Size); }
static bool ArtPath(size_t I, char *Path, size_t Size) { return PathOf("art", I, Path, Size); }
static bool VideoPath(size_t I, char *Path, size_t Size) { return PathOf("clip", I, Path, Size); }
static int StarBit(size_t I) { const char *N = EntryAt(I)->Name; for (unsigned J = 0; J < 3; ++J) if (!strcmp(N, Stars.Entry[J].Name)) return (int)J; return 3; }
static bool IsFavorite(size_t I) { return Stars3 >> StarBit(I) & 1; }
static esp_err_t NoOpen(size_t *C) { (void)C; abort(); }          /* only the worker may call these */
static esp_err_t NoToggle(size_t I) { (void)I; abort(); }
static esp_err_t NoView(RomFilter_t F, RomSort_t O, const char *Q, size_t I, size_t *C, size_t *N) { (void)F; (void)O; (void)Q; (void)I; (void)C; (void)N; abort(); }
static esp_err_t NoCheats(CheatAction_t A, size_t I, CheatView_t *V) { (void)A; (void)I; (void)V; abort(); }
static bool NamesWanted(size_t I) { return NoNames && I >= 4 - 2; }
static unsigned NameAsks; static bool NamesCome;
static void NoLoadNames(size_t I) { (void)I; abort(); }
static void RequestNames(size_t I) { (void)I; ++NameAsks; }
static esp_err_t NamesError;
static esp_err_t TakeNames(bool *Taken) { *Taken = NamesCome; if (NamesCome) NoNames = NamesCome = false; const esp_err_t E = NamesError; NamesError = ESP_OK; return E; }

/* ---- Covers, clips, details, numbers ---- */
static char ArtAsked[128], ClipAsked[128], DetailsAsked[128];
static uint32_t ArtToken, ClipToken, DetailsToken;
static unsigned ArtAsks, ClipAsks, DetailAsks, CountAsks;
static bool ArtCame, ArtGood, ClipCame, ClipGood, DetailsCame, CountsCame;
static uint16_t ArtColour;
static RomDetails_t DetailsSent; static RomCounts_t CountsSent;
static void AskedFor(char Out[128], const char *Path, unsigned *Asks) { snprintf(Out, 128, "%s", Path ? Path : ""); *Asks += Path != NULL; }
static void RequestArt(const char *Path, uint32_t Token) { AskedFor(ArtAsked, Path, &ArtAsks); ArtToken = Token; ArtCame = false; ClipAsked[0] = '\0'; }
static void RequestVideo(const char *Path, uint32_t Token) { AskedFor(ClipAsked, Path, &ClipAsks); ClipToken = Token; ClipCame = false; }
static void RequestDetails(const char *Path, uint32_t Token) { AskedFor(DetailsAsked, Path, &DetailAsks); DetailsToken = Token; DetailsCame = false; }
static void Fill(uint16_t *Pixels) { for (unsigned I = 0; I < 64 * 46; ++I) Pixels[I] = ArtColour; }
static bool CopyArtHalf(uint32_t Token, uint16_t *Pixels, bool *Valid) { if (!ArtCame || Token != ArtToken) return false; ArtCame = false; *Valid = ArtGood; if (ArtGood) Fill(Pixels); return true; }
static bool CopyVideoHalf(uint32_t Token, uint16_t *Pixels, bool *Valid) { if (!ClipCame || Token != ClipToken) return false; ClipCame = false; *Valid = ClipGood; if (ClipGood) Fill(Pixels); return true; }
static bool CopyDetails(uint32_t Token, RomDetails_t *Out) { if (!DetailsCame || Token != DetailsToken) return false; DetailsCame = false; *Out = DetailsSent; return true; }
static void RequestCounts(void) { ++CountAsks; }
static bool CopyCounts(RomCounts_t *Out) { if (!CountsCame) return false; CountsCame = false; *Out = CountsSent; return true; }
static esp_err_t BeginView(RomFilter_t Filter, RomSort_t Sort, const char *Query, size_t Selected)
{
    AskedFilter = Filter; AskedSort = Sort; snprintf(AskedQuery, sizeof(AskedQuery), "%s", Query);
    return Begin(kRomActionView, Selected);
}
static void NoRead(size_t I) { (void)I; abort(); }
static const RomBrowserAsync_t Async = {.Begin = Begin, .Poll = Poll, .Cancel = Cancel, .RequestArt = RequestArt, .CopyArtHalf = CopyArtHalf, .RequestVideo = RequestVideo,
    .CopyVideoHalf = CopyVideoHalf, .RequestDetails = RequestDetails, .CopyDetails = CopyDetails, .RequestCounts = RequestCounts, .CopyCounts = CopyCounts, .BeginView = BeginView, .RequestNames = RequestNames};
static const RomBrowserDataSource_t Source = {.Running = IsPlaying, .Open = NoOpen, .OpenTop = NoOpen, .OpenFavorites = NoOpen, .NameAt = NameAt, .IsDirectory = IsDirectory, .AtRoot = AtRoot,
    .FolderPlatform = FolderPlatform, .GamePlatform = GamePlatform, .Place = Place, .Remember = Remember, .RomPath = RomPath, .ArtPath = ArtPath, .VideoPath = VideoPath, .IsFavorite = IsFavorite,
    .ToggleFavorite = NoToggle, .SetView = NoView, .Cheats = NoCheats, .NamesWanted = NamesWanted, .LoadNames = NoRead, .TakeNames = TakeNames};

/* Does what the worker would with the waiting job. */
static void ShowAll(void) { ShownCount = At->Count; for (unsigned I = 0; I < ShownCount; ++I) Shown[I] = I; }
static void Work(void)
{
    size_t Selected = 0;
    Reading = false;
    switch (Job.Action) {
        case kRomActionOpenTop: At = Top; Depth = 0; ShowAll(); Selected = Kept < ShownCount ? Kept : 0; break;
        case kRomActionOpen: if (!At || At == &Stars) { At = Top; Depth = 0; } ShowAll(); Selected = Kept < ShownCount ? Kept : 0; break;
        case kRomActionOpenFavorites: At = &Stars; ShownCount = 0; for (unsigned I = 0; I < 3; ++I) if (Stars3 >> I & 1) Shown[ShownCount++] = I; break;
        case kRomActionEnter: Up[Depth++] = At; At = EntryAt(Job.Index)->Into; ShowAll(); break;
        case kRomActionParent: { const Folder_t *Was = At; At = Up[--Depth]; ShowAll(); for (unsigned I = 0; I < ShownCount; ++I) if (At->Entry[I].Into == Was) Selected = I; break; }
        case kRomActionFavorite: Stars3 ^= 1u << StarBit(Job.Index); Selected = Job.Index; break;
        case kRomActionView: {
            const unsigned Was = ShownCount ? Shown[Job.Index] : 0;
            const bool All = AskedFilter == kRomFilterAll && AskedSort == kRomSortName && !AskedQuery[0];
            ShownCount = 0;
            for (unsigned I = 0; I < At->Count; ++I) {
                if (!All && (At->Entry[I].Into || !RomView_Matches(At->Entry[I].Name, AskedQuery))) continue;
                Shown[ShownCount] = I;
                if (AskedFilter == kRomFilterFavorites && !IsFavorite(ShownCount++)) --ShownCount;
                else if (AskedFilter != kRomFilterFavorites) ++ShownCount;
            }
            for (unsigned I = 0; I < ShownCount; ++I) if (Shown[I] == Was) Selected = I;
            break;
        }
        default: abort();
    }
    Job.Waiting = false; Ready = true;
    Result = (RomBrowserJobResult_t){.Action = Job.Action, .Count = ShownCount, .Selected = Selected};
    Tick();
}

/* ---- The first menu, which the tests start from ---- */
static void StubPaint(UiPaint_t *P) { UiPaint_Title(P, Playing ? "Quick" : "Home", true); }
static const UiScreen_t Home = {.Paint = StubPaint}, Quick = {.Paint = StubPaint};
static const UiScreen_t *PickFirst(void) { return Playing ? &Quick : &Home; }
static const UiScreen_t *PickGames(void) { return &GamesUI; }
static const UiScreen_t *PickFavourites(void) { return &FavouritesUI; }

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
static void Answer(esp_err_t Error) { assert(Job.Waiting); Job.Waiting = Reading = false; Result = (RomBrowserJobResult_t){.Action = Job.Action, .Error = Error}; Ready = true; Tick(); }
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
        {ESP_ERR_NOT_FOUND, "This game isn't on\nthe SD card."}, {ESP_ERR_NO_MEM, "Not enough memory."}, {ESP_ERR_TIMEOUT, "The SD card isn't responding."},
        {ESP_ERR_NOT_SUPPORTED, "This game isn't\nsupported yet."}, {ESP_FAIL, "Something went wrong.\nESP_FAIL"}, {ESP_ERR_INVALID_STATE, "Another game is still loading.\nTry again in a moment."},
    };
    for (unsigned I = 0; I < sizeof(kErrors) / sizeof(kErrors[0]); ++I) {
        LoadingUI_Start(I, "Castle Quest"); Tick();
        Answer(kErrors[I].Error);
        MUST_SHOW("= Couldn't load"); MUST_SHOW("Castle Quest"); MUST_SHOW(kErrors[I].Text); MUST_SHOW("[A Try again]"); MUST_SHOW("[B Back]");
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
    RomBrowserUI_SetError(ESP_ERR_TIMEOUT); Tick(); MUST_SHOW("isn't responding"); Press(kButton_B);
}

static void CheckQuit(void)
{
    Playing = true; Reopen(); assert(Here() == &Quick);
    LoadingUI_Quit("Castle Quest"); Tick(); assert(Here() == &LoadingUI && Job.Action == kRomActionStop);
    MUST_SHOW("= Quit game"); MUST_SHOW("Saving and closing"); MUST_HIDE("%"); Picture("quitting");
    Press(kButton_B); assert(Here() == &LoadingUI);
    Answer(ESP_FAIL); MUST_SHOW("Couldn't close the game."); MUST_SHOW("[B Back]");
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
    AnswerCheats(); MUST_SHOW("Disable all"); MUST_SHOW("Cheat 1"); MUST_SHOW("0 on. Applies at next start."); MUST_SHOW("12 cheats");
    Press(kButton_Down); assert(Job.Action == kRomActionCheatsView && Job.Index == 1); MUST_SHOW("Disable all");
    AnswerCheats(); MUST_SHOW("Cheat 1 of 12");
    Press(kButton_A); assert(Job.Action == kRomActionCheatsToggle && Job.Index == 1);
    const unsigned Begins = Job.Begins;
    Press(kButton_A); assert(Job.Begins == Begins);
    AnswerCheats(); assert(CheatOn[1]); MUST_SHOW("1 on. Applies at next start."); MUST_SHOW("On\n"); Picture("cheats");
    Press(kButton_Down); AnswerCheats(); MUST_SHOW("all of the doors open"); Picture("cheats-long");
    /* A toggle that can't be done says why; B goes back to the list. */
    Press(kButton_A); Answer(ESP_ERR_INVALID_STATE); MUST_SHOW("This clashes with another\ncheat. Turn that off first."); MUST_HIDE("[A");
    Press(kButton_A); Press(kButton_B); assert(Here() == &CheatsUI); MUST_SHOW("1 on. Applies at next start.");
    /* Round, on a fresh press; a held button goes on once each step is read. */
    Press(kButton_Up); AnswerCheats(); Press(kButton_Up); AnswerCheats(); Press(kButton_Up); assert(Job.Index == 12); AnswerCheats(); MUST_SHOW("Cheat 12 of 12");
    Press(kButton_Down); assert(Job.Index == 0); AnswerCheats();
    HeldBits = kButtonBits_Down; Press(kButton_Down); AnswerCheats(); Wait(600); assert(Job.Waiting && Job.Action == kRomActionCheatsView && Job.Index == 2);
    AnswerCheats(); HeldBits = 0; Tick();
    if (Job.Waiting) AnswerCheats();
    while (!Shows("12 cheats")) { Press(kButton_Up); AnswerCheats(); }
    Press(kButton_A); assert(Job.Action == kRomActionCheatsDisableAll); AnswerCheats(); MUST_SHOW("0 on. Applies at next start.");
    const unsigned Cancels = Job.Cancels;
    Press(kButton_B); assert(Here() == &Home && Job.Cancels == Cancels);

    static const struct { esp_err_t Error; const char *Text; } kErrors[] = {
        {ESP_ERR_NOT_FOUND, "No cheats for this game."}, {ESP_ERR_INVALID_CRC, "These cheats are for\nanother version of the game."},
        {ESP_ERR_INVALID_SIZE, "Too many cheats are on, or\nthe cheat file is damaged."}, {ESP_FAIL, "Couldn't read or save\nthe cheats."},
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

static void SendArt(uint16_t Colour) { ArtColour = Colour; ArtGood = Colour != 0; ArtCame = true; Tick(); }
static void SendDetails(uint32_t Plays, bool Save, bool Cheats, bool On) { DetailsSent = (RomDetails_t){.Plays = Plays, .Save = Save, .Cheats = {Cheats, On}}; DetailsCame = true; Tick(); }
static uint16_t CoverPixel(void) { return HostPixel(30, 30); }
static void Games(void) { Top = &Root; At = NULL; Kept = 1; Stars3 = 7; NoNames = false; Playing = false; Reopen(); Press(kButton_Right); assert(Here() == &GamesUI); }
static void InGameBoy(void) { Games(); Work(); Press(kButton_A); Work(); MUST_SHOW("= Game Boy\n"); }

static void CheckSystems(void)
{
    memset(&Counts, 0, sizeof(Counts)); CountsCame = false;
    Games();
    MUST_SHOW("= Games <>"); assert(Job.Action == kRomActionOpenTop); Wait(400); MUST_SHOW("Reading games...");
    Work();
    /* Systems in their own order, then the rest; on the one Games was in. */
    MUST_SHOW("> Game Boy\n  Game Gear\n  NES\n  Cartridge\n  Mine >>\n  Apple Game\n  *Loose One\n"); MUST_SHOW("[A Open]"); MUST_SHOW("[B Home]");
    assert(CountAsks); CountsSent = (RomCounts_t){0};
    CountsSent.Listed[kRomPlatformGB] = CountsSent.Known[kRomPlatformGB] = CountsSent.Listed[kRomPlatformGG] = CountsSent.Known[kRomPlatformGG] = CountsSent.Listed[kRomPlatformNES] = true;
    CountsSent.Games[kRomPlatformGB] = 1640; CountsSent.Games[kRomPlatformGG] = 1;
    CountsCame = true; Tick(); MUST_SHOW("> Game Boy  1,640\n  Game Gear  1\n  NES\n"); Picture("systems");
    char Total[16]; LibraryCounts_Total(Total); assert(!Total[0]);
    CountsSent.Known[kRomPlatformNES] = true; CountsSent.Games[kRomPlatformNES] = 858; LibraryCounts_Want(); Tick(); CountsCame = true; Tick();
    LibraryCounts_Total(Total); assert(!strcmp(Total, "2,499"));
    const unsigned Arts = ArtAsks;
    Press(kButton_Up); MUST_SHOW("> *Loose One"); MUST_SHOW("[A Play]"); MUST_SHOW("[Se Cheats]"); MUST_HIDE("[St");
    assert(Kept == 6 && ArtAsks == Arts);
    Press(kButton_Start); assert(Here() == &GamesUI);
    Press(kButton_A); assert(Here() == &GamesUI);   /* no details at the top: A asks for them first */
    DetailsSent = (RomDetails_t){0}; DetailsCame = true; Tick(); assert(Here() == &LoadingUI && Job.Action == kRomActionStart && Job.Index == 6); MUST_SHOW("Loose One");
    Answer(ESP_FAIL); Press(kButton_B); assert(Here() == &GamesUI); MUST_SHOW("> *Loose One");
    Press(kButton_Down); MUST_SHOW("> Game Boy  1,640");
    /* Left and Right change menu here; B goes home. */
    const unsigned Cancels = Job.Cancels;
    Press(kButton_Right); assert(Here() == &FavouritesUI && Job.Cancels == Cancels + 1);
    Press(kButton_Left); assert(Here() == &GamesUI); MUST_HIDE("Reading"); Press(kButton_Right); Press(kButton_Right); assert(Here() == &Home);
    Press(kButton_Left); Press(kButton_Left); Press(kButton_B); assert(Here() == &Home);
    Playing = true; Reopen(); Press(kButton_Right); Work(); MUST_SHOW("[B Back to game]"); Playing = false;
    /* More rows than fit: the list scrolls. */
    Games(); Work(); for (unsigned I = 0; I < 6; ++I) Press(kButton_Down); MUST_SHOW("> *Loose One");
}

static void CheckFolder(void)
{
    InGameBoy();
    MUST_SHOW("[A Open]"); MUST_SHOW("[B Back]"); MUST_SHOW("[St Find]"); MUST_SHOW("> Puzzle >>\n  Balloon Kid\n  Bubble Quest\n  *Castle Quest\n  Dragon Dash\n"); MUST_HIDE("Garden");
    MUST_SHOW("1 of 9"); MUST_SHOW("Puzzle\n"); assert(!ArtAsked[0] && !DetailsAsked[0]); Picture("folder");
    Press(kButton_Down); MUST_SHOW("> Balloon Kid"); MUST_SHOW("2 of 9"); MUST_SHOW("[A Play]\n[Se Cheats]\n[St Find]");
    assert(!strcmp(ArtAsked, "art:Balloon Kid.gb") && !strcmp(DetailsAsked, "rom:Balloon Kid.gb"));
    MUST_HIDE("(picture)"); MUST_HIDE("Played");
    SendArt(0xF800); MUST_SHOW("(picture)"); assert(CoverPixel() == 0xF800);
    SendDetails(12, true, true, false); MUST_SHOW("2 of 9\nPlayed 12 times\nSave file\nCheats\n"); Picture("games");
    /* The next one: its details at once or not at all; its cover once it is there. */
    Press(kButton_Down); MUST_SHOW("> Bubble Quest"); MUST_HIDE("Played"); MUST_HIDE("Save file"); MUST_SHOW("(picture)");
    SendDetails(1, false, true, true); MUST_SHOW("Played once\nCheats on\n"); MUST_HIDE("Save file");
    SendArt(0); MUST_HIDE("(picture)"); MUST_SHOW("Game Boy\n"); Picture("no-cover");   /* a tile with the system's name */
    Press(kButton_Down); SendDetails(0, false, false, false); MUST_HIDE("Played"); MUST_HIDE("Cheats\n"); MUST_SHOW("> *Castle Quest");
    /* A late answer for an earlier game is ignored. */
    const uint32_t Old = ArtToken; Press(kButton_Down); ArtToken = Old; ArtGood = ArtCame = true; Tick(); MUST_HIDE("(picture)"); ArtCame = false;
    /* A plays once its details are in (no auto save); the cover's memory is free then, and it is asked for again after. */
    Press(kButton_A); assert(Here() == &GamesUI); DetailsSent = (RomDetails_t){0}; DetailsCame = true; Tick(); assert(Here() == &LoadingUI && Job.Action == kRomActionStart && Job.Index == 4 && !G.Pixels && !ArtAsked[0]); MUST_SHOW("Dragon Dash");
    const unsigned Asks = ArtAsks;
    Answer(ESP_FAIL); Press(kButton_B); Tick(); assert(Here() == &GamesUI && ArtAsks == Asks + 1 && !strcmp(ArtAsked, "art:Dragon Dash.gb")); MUST_SHOW("> Dragon Dash");
    Press(kButton_Select); assert(Here() == &CheatsUI && Job.Action == kRomActionCheatsOpen && Job.Index == 4 && !G.Pixels);
    AnswerCheats(); Press(kButton_B); Tick(); assert(Here() == &GamesUI && !strcmp(ArtAsked, "art:Dragon Dash.gb"));
    /* With an auto save, A asks how to start: the auto save first, then the game's own save. */
    const RomDetails_t Timed = {.Auto = true, .AutoTimed = true, .AutoSeconds = 12 * 3600 + 40 * 60};
    DetailsSent = Timed; DetailsCame = true; Tick();
    Press(kButton_A); assert(Here() == &StartGameUI); MUST_SHOW("= Dragon Dash"); MUST_SHOW("> Auto save  12h 40m\n  Game save");
    MUST_SHOW("Where you left off."); MUST_SHOW("[A Play]"); MUST_SHOW("[B Back]"); Picture("start-game");
    Press(kButton_B); Tick(); assert(Here() == &GamesUI); MUST_SHOW("> Dragon Dash");
    DetailsSent = Timed; DetailsCame = true; Tick();
    Press(kButton_A); Press(kButton_A); assert(Here() == &LoadingUI && Job.Action == kRomActionStartAuto && Job.Index == 4); MUST_SHOW("Dragon Dash");
    Answer(ESP_FAIL); Press(kButton_B); Tick(); assert(Here() == &StartGameUI);   /* back to the choice */
    Press(kButton_B); Tick(); assert(Here() == &GamesUI);
    DetailsSent = Timed; DetailsCame = true; Tick();
    Press(kButton_A); Press(kButton_Down); MUST_SHOW("> Game save"); MUST_SHOW("Starts the game with its\nown save.");
    Press(kButton_A); assert(Here() == &LoadingUI && Job.Action == kRomActionStart && Job.Index == 4);
    Answer(ESP_FAIL); Press(kButton_B); Tick(); assert(Here() == &StartGameUI);   /* back to the choice */
    Press(kButton_B); Tick(); assert(Here() == &GamesUI);
    /* No play time in an older auto save: the row has none. */
    DetailsSent = (RomDetails_t){.Auto = true}; DetailsCame = true; Tick();
    Press(kButton_A); assert(Here() == &StartGameUI); MUST_SHOW("> Auto save\n"); MUST_HIDE("12h"); Press(kButton_B); Tick();
    /* A before the details came: it waits for them, then asks. */
    Press(kButton_Down); Press(kButton_Up); MUST_SHOW("> Dragon Dash");
    unsigned Begun = Job.Begins;
    Press(kButton_A); assert(Here() == &GamesUI && Job.Begins == Begun && !strcmp(DetailsAsked, "rom:Dragon Dash.gb"));
    DetailsSent = Timed; DetailsCame = true; Tick(); assert(Here() == &StartGameUI);
    Press(kButton_B); Tick();
    /* No answer within a second: it starts as before. */
    Press(kButton_Down); Press(kButton_Up); Begun = Job.Begins;
    Press(kButton_A); Wait(900); assert(Here() == &GamesUI && Job.Begins == Begun);
    Wait(200); assert(Here() == &LoadingUI && Job.Action == kRomActionStart && Job.Index == 4);
    Answer(ESP_FAIL); Press(kButton_B); Tick(); assert(Here() == &GamesUI);
    /* Another button forgets the early A. */
    Press(kButton_Down); Press(kButton_Up); Begun = Job.Begins;
    Press(kButton_A); Press(kButton_Down); Wait(1200); assert(Here() == &GamesUI && Job.Begins == Begun);
    Press(kButton_Up);
    /* Left and Right go by letter, past folders, and round. */
    Press(kButton_Right); MUST_SHOW("> Garden Golf"); Press(kButton_Left); Press(kButton_Left); Press(kButton_Left); MUST_SHOW("> Balloon Kid"); Press(kButton_Left); MUST_SHOW("> Zoo Keeper");
    Press(kButton_Right); MUST_SHOW("> Balloon Kid"); assert(Here() == &GamesUI);
    /* Into the folder and back, on the same row; then to the systems. */
    Press(kButton_Up); Press(kButton_Select); assert(Here() == &GamesUI); Press(kButton_A); assert(Job.Action == kRomActionEnter && Job.Index == 0); Work(); MUST_SHOW("= Puzzle\n"); MUST_SHOW("> Block Drop");
    Press(kButton_B); assert(Job.Action == kRomActionParent); Press(kButton_B); Press(kButton_A); assert(Job.Waiting); Work(); MUST_SHOW("> Puzzle >>");
    Press(kButton_B); Work(); MUST_SHOW("= Games <>"); MUST_SHOW("> Game Boy  ");
    /* A folder of the player's own, an empty one, the cartridge. */
    for (unsigned I = 0; I < 4; ++I) Press(kButton_Down);
    Press(kButton_A); Work(); MUST_SHOW("= Mine\n"); MUST_SHOW("> Rocket"); MUST_SHOW("Game Boy\nColor"); Press(kButton_B); Work();
    Press(kButton_Up); Press(kButton_A); Work(); MUST_SHOW("= Cartridge\n"); Press(kButton_B); Work();
    Press(kButton_Up); Press(kButton_A); Work(); MUST_SHOW("= NES\n"); MUST_SHOW("No games in this folder."); MUST_SHOW("[B Back]"); Picture("empty"); Press(kButton_Right); assert(Here() == &GamesUI);
    Press(kButton_B); Work(); MUST_SHOW("> NES  858");
}

static void CheckClip(void)
{
    InGameBoy(); Press(kButton_Down); SendArt(0x07E0);
    Wait(1300); assert(!ClipAsked[0]); Wait(300); assert(!strcmp(ClipAsked, "clip:Balloon Kid.gb"));
    ClipGood = ClipCame = true; ArtColour = 0x001F; HostFlushed = 0; Tick();  assert(CoverPixel() == 0x001F && HostFlushed < 5000);   /* only the picture is redrawn */
    ArtColour = 0xFFE0; ClipCame = true; Tick(); assert(CoverPixel() == 0xFFE0);
    /* A clip that breaks off: the cover comes back, and it isn't tried again. */
    const unsigned Arts = ArtAsks, Clips = ClipAsks;
    ClipGood = false; ClipCame = true; Tick(); assert(ArtAsks == Arts + 1); SendArt(0x07E0); assert(CoverPixel() == 0x07E0); Wait(3000); assert(ClipAsks == Clips);
    Press(kButton_Down); assert(!ClipAsked[0]);
    SendArt(0); Wait(1600); assert(ClipAsks == Clips + 1);   /* a clip without a cover */
    ClipGood = ClipCame = true; Tick(); MUST_SHOW("(picture)");
    Press(kButton_Start); assert(Here() == &FindUI && !ClipAsked[0] && !G.Pixels); Press(kButton_B); assert(Here() == &GamesUI);
}

static void CheckHold(void)
{
    /* A held button goes faster and faster, and stops at the end; covers wait for a rest. */
    InGameBoy(); const unsigned Asks = ArtAsks;
    HeldBits = kButtonBits_Down; Press(kButton_Down); MUST_SHOW("> Balloon Kid");
    Wait(900); assert(ArtAsks <= Asks + 4); Wait(2500); MUST_SHOW("> Zoo Keeper"); HeldBits = 0; Tick(); Tick();
    assert(!strcmp(ArtAsked, "art:Zoo Keeper.gb"));
    Press(kButton_Down); MUST_SHOW("> Puzzle"); Press(kButton_Up); MUST_SHOW("> Zoo Keeper");
}

static void CheckNames(void)
{
    /* A big folder: names not read yet. Nothing can be done with such a game. */
    InGameBoy(); NoNames = true; NamesCome = false; NameAsks = 0; G.NamesAsked = false;
    const unsigned Begins = Job.Begins;
    for (unsigned I = 0; I < 5; ++I) Press(kButton_Down);
    assert(NameAsks == 1); MUST_SHOW("> ...\n"); assert(strcmp(ArtAsked, "art:Garden Golf.gb"));
    Press(kButton_A); Press(kButton_Select); Press(kButton_Start); assert(Job.Begins == Begins && Here() == &GamesUI);
    NamesCome = true; Tick(); Tick(); MUST_SHOW("> Garden Golf"); assert(!strcmp(ArtAsked, "art:Garden Golf.gb") && Kept == 5);
    NamesError = ESP_FAIL; Tick(); MUST_SHOW("Couldn't read the SD card."); Press(kButton_A); assert(Job.Action == kRomActionOpen); Work(); MUST_SHOW("> Garden Golf");
}

static void CheckTrouble(void)
{
    static const struct { esp_err_t Error; const char *Text; } kErrors[] = {
        {ESP_ERR_NOT_FOUND, "No SD card."}, {ESP_ERR_TIMEOUT, "The SD card isn't responding."}, {ESP_ERR_NO_MEM, "Too many games here.\nSplit them into folders."}, {ESP_FAIL, "Couldn't read the SD card."}};
    for (unsigned I = 0; I < 4; ++I) {
        Games(); Answer(kErrors[I].Error); MUST_SHOW(kErrors[I].Text); MUST_SHOW("[A Try again]"); if (!I) Picture("no-card");
        Press(kButton_A); assert(Job.Waiting && Job.Action == kRomActionOpen); Work(); MUST_SHOW("> Game Boy");
    }
    BeginError = ESP_ERR_NO_MEM; Games(); Tick(); MUST_SHOW("Too many games here."); BeginError = ESP_OK;
    /* An error inside a folder: B goes up. */
    Games(); Work(); Press(kButton_A); At = &GameBoy; Up[0] = &Root; Depth = 1; Answer(ESP_FAIL); MUST_SHOW("Couldn't read"); MUST_SHOW("[B Back]"); Press(kButton_B); assert(Job.Action == kRomActionParent); Work(); MUST_SHOW("= Games <>");
    /* Going up fails as well: now at the systems, so B and Left and Right leave. */
    InGameBoy(); Press(kButton_B); At = &Root; Depth = 0; Answer(ESP_ERR_NOT_FOUND); MUST_SHOW("No SD card."); MUST_SHOW("[B Home]"); Press(kButton_Right); assert(Here() == &FavouritesUI); Press(kButton_Left); Answer(ESP_ERR_NOT_FOUND); Press(kButton_B); assert(Here() == &Home);
    /* Wi-Fi or USB transfers switched on meanwhile: the card is let go, and read again after. */
    InGameBoy(); unsigned Cancels = Job.Cancels;
    Wifi = true; Tick(); assert(Job.Cancels == Cancels + 1); MUST_SHOW("Wi-Fi is on.\nTurn it off to play."); MUST_SHOW("= Game Boy <>"); MUST_SHOW("[B Home]"); Picture("blocked"); Wait(200); assert(Job.Cancels == Cancels + 1);
    const unsigned Begins = Job.Begins; Press(kButton_A); Press(kButton_Start); Press(kButton_Select); assert(Job.Begins == Begins && Here() == &GamesUI);
    Wifi = false; At = &GameBoy; Tick(); assert(Job.Action == kRomActionOpen); Work(); MUST_SHOW("= Game Boy\n"); MUST_SHOW("[B Back]");
    Usb = true; Tick(); MUST_SHOW("USB transfers are on."); Press(kButton_Right); assert(Here() == &FavouritesUI); MUST_SHOW("USB transfers are on."); Usb = false; Tick(); assert(Job.Action == kRomActionOpenFavorites);
    /* The menu closed in the middle of a read, then opened: nothing old arrives. */
    Games(); Work(); Press(kButton_A); Cancels = Job.Cancels; Reopen(); assert(Job.Cancels == Cancels + 1 && Here() == &Home && !G.Pixels);
    Press(kButton_Right); assert(Job.Action == kRomActionOpenTop); Work(); MUST_SHOW("= Games <>");
}

static void CheckNoFolders(void)
{
    /* Only loose games, or only a Halcyon cartridge: straight to the games, still a main menu. */
    Games(); Top = &Loose; Kept = 0; Work(); MUST_SHOW("= Games <>"); MUST_SHOW("> Apple Game\n  *Loose One"); MUST_SHOW("1 of 2"); assert(!strcmp(ArtAsked, "art:Apple Game.gb")); MUST_HIDE("[St");
    Press(kButton_Right); assert(Here() == &FavouritesUI);
    Games(); Top = &Cart; Kept = 0; Work(); MUST_SHOW("= Cartridge <>"); MUST_SHOW("> Cart One");
    Games(); Top = &Empty; Work(); MUST_SHOW("No games on the SD card."); MUST_SHOW("[A Try again]"); Top = &Root;
}

static void CheckListOnly(void)
{
    ListOnly = true; InGameBoy(); Press(kButton_Down); const unsigned Arts = ArtAsks, Details = DetailAsks; Wait(2000);
    assert(ArtAsks == Arts && DetailAsks == Details && !ArtAsked[0] && !ClipAsked[0]);
    MUST_SHOW("  Puzzle >>\n> Balloon Kid\n"); MUST_SHOW("  Star Sailor"); MUST_HIDE("Zoo"); MUST_HIDE("of 9"); MUST_HIDE("(picture)"); Picture("list-only");
    /* No details while browsing; A asks for them, then starts or offers the auto save. */
    Press(kButton_A); assert(Here() == &GamesUI && DetailAsks == Details + 1);
    DetailsSent = (RomDetails_t){0}; DetailsCame = true; Tick(); assert(Here() == &LoadingUI && Job.Index == 1);
    Answer(ESP_FAIL); Press(kButton_B); Tick();
    Press(kButton_A); DetailsSent = (RomDetails_t){.Auto = true}; DetailsCame = true; Tick(); assert(Here() == &StartGameUI);
    Press(kButton_A); assert(Here() == &LoadingUI && Job.Action == kRomActionStartAuto && Job.Index == 1);
    Answer(ESP_FAIL); Press(kButton_B); Press(kButton_B); Tick();
    ListOnly = false;
}

static void CheckFavourites(void)
{
    Games(); Press(kButton_Right); assert(Here() == &FavouritesUI && Job.Action == kRomActionOpenFavorites); MUST_SHOW("= Favourites <>");
    Work(); MUST_SHOW("> *Castle Quest\n  *Comet Run\n  *Loose One\n"); MUST_SHOW("1 of 3\nGame Boy\n"); MUST_SHOW("[St Unstar]"); MUST_SHOW("[Se Cheats]");
    SendArt(0xFFFF); SendDetails(12, true, false, false); MUST_SHOW("1 of 3\nGame Boy\nSave file\n"); MUST_HIDE("Played"); Picture("favourites");
    Press(kButton_Down); MUST_SHOW("Game Gear"); SendArt(0xF800); SendDetails(0, true, false, false);
    /* Unstar: it stays until the list is left, and can be starred again. */
    Press(kButton_Start); assert(Job.Action == kRomActionFavorite && Job.Index == 1);
    const unsigned Begins = Job.Begins; Press(kButton_A); Press(kButton_Start); Press(kButton_Right); assert(Job.Begins == Begins && Here() == &FavouritesUI);
    CountAsks = 0; Work(); Tick(); MUST_SHOW("> Comet Run"); MUST_SHOW("[St Star]"); MUST_SHOW("(picture)"); assert(CountAsks == 1); Picture("unstarred");
    Press(kButton_Start); Work(); MUST_SHOW("> *Comet Run"); Press(kButton_Start); Answer(ESP_FAIL); MUST_SHOW("[Couldn't save the star]"); Press(kButton_Up); MUST_HIDE("Couldn't"); Press(kButton_Down);
    Press(kButton_Start); Work();
    Press(kButton_A); DetailsSent = (RomDetails_t){0}; DetailsCame = true; Tick(); assert(Here() == &LoadingUI && Job.Index == 1); Answer(ESP_FAIL); Press(kButton_B); Tick();
    /* Favourites asks too, for a game with an auto save. */
    Press(kButton_A); DetailsSent = (RomDetails_t){.Auto = true}; DetailsCame = true; Tick(); assert(Here() == &StartGameUI); Tick(); MUST_SHOW("= Comet Run");
    Press(kButton_A); assert(Here() == &LoadingUI && Job.Action == kRomActionStartAuto && Job.Index == 1); Answer(ESP_FAIL); Press(kButton_B); Press(kButton_B); Tick(); assert(Here() == &FavouritesUI);
    Press(kButton_Left); assert(Here() == &GamesUI); Press(kButton_Right); Work(); MUST_HIDE("Comet Run"); MUST_SHOW("1 of 2");
    /* A job cut short by leaving does not count as read. */
    Stars3 = 0; Reopen(); Press(kButton_Right); Press(kButton_Right); Work(); MUST_SHOW("No favourites yet."); MUST_SHOW("Press Start"); MUST_HIDE("[A"); Picture("no-favourites");
    Press(kButton_Start); Press(kButton_A); assert(!Job.Waiting); Press(kButton_B); assert(Here() == &Home);
    Press(kButton_Left); Answer(ESP_ERR_NO_MEM); MUST_SHOW("Too many favourites."); MUST_SHOW("[A Try again]"); Press(kButton_A); assert(Job.Action == kRomActionOpenFavorites); Stars3 = 7;
}

/* Moves to a key and presses A. */
static void Type(const char *Key)
{
    for (unsigned R = 0; R < 4; ++R)
        for (unsigned C = 0; C < 10; ++C) {
            if (strcmp(kKeys[R][C], Key)) continue;
            while (F.KeyRow != R) Press(kButton_Down);
            for (unsigned I = 0; strcmp(kKeys[F.KeyRow][F.KeyCol], Key) && I < 20; ++I) Press(kButton_Right);
            assert(!strcmp(kKeys[F.KeyRow][F.KeyCol], Key));
            Press(kButton_A);
            return;
        }
    abort();
}
static void CheckFind(void)
{
    InGameBoy(); for (unsigned I = 0; I < 3; ++I) Press(kButton_Down);
    Press(kButton_Start); assert(Here() == &FindUI); MUST_SHOW("= Find\n> Search  Type...\n  Show  All\n  Sort by  Name\n  Favourite  On\n  Clear all\n"); MUST_SHOW("9 games"); Picture("find");
    /* Filters and orders go round, both ways, with A or Left and Right. */
    Press(kButton_Down); Press(kButton_A); assert(AskedFilter == kRomFilterFavorites && Job.Action == kRomActionView && Job.Index == 3); MUST_SHOW("> Show  Favourites"); MUST_SHOW("Please wait");
    const unsigned Begins = Job.Begins; Press(kButton_A); Press(kButton_Down); assert(Job.Begins == Begins); MUST_SHOW("> Show"); MUST_SHOW("Favourite  On");
    Work(); MUST_SHOW("1 game\n"); Press(kButton_Left); Work(); Press(kButton_Left); Work(); MUST_SHOW("> Show  Unlicensed"); Press(kButton_Right); Work(); MUST_SHOW("> Show  All");
    Press(kButton_Down); Press(kButton_Right); Work(); MUST_SHOW("> Sort by  Last played"); Press(kButton_Right); Work(); MUST_SHOW("Most played"); Press(kButton_B);
    assert(Here() == &GamesUI); MUST_SHOW("= Most played"); MUST_SHOW("> *Castle Quest"); assert(!strcmp(ArtAsked, "art:Castle Quest.gb"));
    /* The star. */
    Press(kButton_Start); Press(kButton_Up); Press(kButton_Up); MUST_SHOW("> Favourite  On"); Press(kButton_A); assert(Job.Action == kRomActionFavorite); Press(kButton_A); Work(); MUST_SHOW("> Favourite  Off");
    Press(kButton_Right); Work(); MUST_SHOW("> Favourite  On"); Press(kButton_A); Answer(ESP_FAIL); MUST_SHOW("Couldn't save the star");
    /* Clear all closes Find. */
    Press(kButton_Down); MUST_SHOW("[A Clear]"); Press(kButton_A); assert(Here() == &GamesUI && AskedFilter == kRomFilterAll && AskedSort == kRomSortName && !AskedQuery[0]); Work(); MUST_SHOW("= Game Boy\n"); MUST_SHOW("> *Castle Quest");

    /* Typing. Each key finds at once, and a key pressed meanwhile counts. */
    Press(kButton_Start); Press(kButton_A); MUST_SHOW("= Search"); MUST_SHOW("[A Type]"); MUST_SHOW("[St Done]"); Picture("search");
    Type("_"); assert(!Job.Waiting); Type("Q"); Type("U"); assert(!strcmp(AskedQuery, "QU")); Work(); MUST_SHOW("QU_"); MUST_SHOW("2 games"); Picture("searching");
    Type("_"); Work(); Type("_"); assert(!strcmp(AskedQuery, "QU ") && !Job.Waiting); Press(kButton_B); assert(!strcmp(AskedQuery, "QU")); Work(); Type("<"); assert(!strcmp(AskedQuery, "Q")); Work(); Type("U"); Work();
    /* OK is one key, two wide. */
    while (F.KeyRow != 3) Press(kButton_Down);
    while (F.KeyCol != 8) Press(kButton_Right);
    Press(kButton_Right); assert(F.KeyCol == 0); Press(kButton_Left); assert(F.KeyCol == 8); Press(kButton_Up); assert(F.KeyRow == 2 && F.KeyCol == 8); Press(kButton_Right); Press(kButton_Down); assert(F.KeyCol == 8);
    Press(kButton_A); assert(Here() == &GamesUI); MUST_SHOW("= Find: QU\n"); MUST_SHOW("  Bubble Quest\n> *Castle Quest\n"); MUST_SHOW("2 of 2"); Picture("found");
    /* B goes up, and the next look at the folder is whole again. */
    Press(kButton_B); assert(Job.Action == kRomActionParent); Work(); Press(kButton_A); Work(); MUST_SHOW("= Game Boy\n"); MUST_SHOW("1 of 9");

    /* Nothing found: Start changes it, B clears it. */
    Press(kButton_Start); Press(kButton_A); Type("J"); Work(); MUST_SHOW("No games"); MUST_SHOW("J_"); Press(kButton_Start); assert(Here() == &GamesUI); MUST_SHOW("No games match."); MUST_SHOW("[St Find]\n[B Clear]"); Picture("no-match");
    Press(kButton_A); assert(!Job.Waiting); Press(kButton_Start); assert(Here() == &FindUI); MUST_SHOW("Search  J"); MUST_SHOW("(Favourite)"); for (unsigned I = 0; I < 3; ++I) Press(kButton_Down); Press(kButton_A); assert(!Job.Waiting); Press(kButton_B);
    Press(kButton_B); assert(Job.Action == kRomActionView && !AskedQuery[0]); Work(); MUST_SHOW("1 of 9");

    /* One that can't be done: the whole folder again, and the text stays to try once more. */
    Press(kButton_Start); Press(kButton_A); Type("Q"); Answer(ESP_ERR_NO_MEM); assert(Job.Waiting && !AskedQuery[0]); MUST_SHOW("Q_"); Work(); MUST_SHOW("Not enough memory."); MUST_SHOW("Q_");
    Type("U"); assert(!strcmp(AskedQuery, "QU")); Answer(ESP_FAIL); Work(); MUST_SHOW("Something went wrong."); Press(kButton_Start); MUST_SHOW("= Game Boy\n"); MUST_SHOW("1 of 9");
    Press(kButton_Start); MUST_SHOW("> Search  Type..."); Press(kButton_B);
    /* The same with Find closed before the answers. */
    Press(kButton_Start); Press(kButton_A); Type("Q"); Press(kButton_Start); assert(Here() == &GamesUI); Answer(ESP_FAIL); Work(); MUST_SHOW("= Game Boy\n"); assert(!Games_ViewActive());
    Press(kButton_Start); Press(kButton_A); Type("Q"); Press(kButton_Start); Work(); MUST_SHOW("= Find: Q\n");
    /* A long text stops at the end; B on no text leaves the keys. */
    Press(kButton_Start); Press(kButton_A); for (unsigned I = 0; I < 40; ++I) { Type("A"); if (Job.Waiting) Work(); } assert(strlen(G.Want.Query) == kRomQuerySize - 1); Picture("long-search");
    while (G.Want.Query[0]) { Press(kButton_B); if (Job.Waiting) Work(); } Press(kButton_B); MUST_SHOW("= Find"); assert(Here() == &FindUI);
    /* Wi-Fi or USB switched on: back to the list, which says so. The menu closed: gone. */
    Usb = true; Tick(); Tick(); assert(Here() == &GamesUI); MUST_SHOW("USB transfers are on."); Usb = false; At = &GameBoy; Tick(); Work();
    Press(kButton_Start); Press(kButton_A); Type("B"); const unsigned Cancels = Job.Cancels; Reopen(); assert(Here() == &Home && Job.Cancels == Cancels + 1); Kept = 1; Press(kButton_Right); Work(); Press(kButton_A); Work(); MUST_SHOW("= Game Boy\n"); assert(!Games_ViewActive());
    /* With a folder selected there is nothing to star. */
    Press(kButton_Start); MUST_SHOW("(Favourite)");
}

int main(void)
{
    Screen = HostScreen();
    Visible = true;
    assert(UiNav_Initialize(&Nav) == kOSD_Result_Ok && Battery_Init(&BatteryWidget) == kOSD_Result_Ok);
    Battery_UpdateVoltage(3.8f, kBatteryKind_AA);
    UiNav_SetMain(kUiMain_First, PickFirst); UiNav_SetMain(kUiMain_Games, PickGames); UiNav_SetMain(kUiMain_Favourites, PickFavourites);
    RomBrowserUI_RegisterDataSource(&Source); RomBrowserUI_RegisterAsync(&Async);
    Tick();
    for (unsigned T = 0; T < kNumMenuThemes; ++T) {
        MenuTheme_Set((MenuTheme_t)T);
        CheckLoading(); CheckLoadErrors(); CheckQuit(); CheckCheats();
        CheckSystems(); CheckFolder(); CheckClip(); CheckHold(); CheckNames(); CheckTrouble(); CheckNoFolders(); CheckListOnly(); CheckFavourites(); CheckFind();
    }
    printf("ui games: ok\n");
    return 0;
}
