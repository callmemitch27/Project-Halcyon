/* Home and the menu shown while a cartridge plays. */
#undef NDEBUG
#include "ui_host.h"
#include "ui_seen.h"
#include "battery.h"
#include "button.h"
#include "home_ui.h"
#include "cart_backup_ui.h"
#include "mutex.h"
#include "osd.h"
#include "pc_backup_mode.h"
#include "rom_browser_ui.h"
#include "ui_nav.h"

#include "../../components/osd/screens/home_ui.c"

static bool Visible, WifiBusy;
static PCBackupModeState_t Usb;
bool OSD_IsVisible(void) { return Visible; }
unsigned OSD_Openings(void) { return 0; }
uint16_t Button_GetHeldBits(void) { return 0; }
MutexResult_t Mutex_Take(MutexKey_t Key) { (void)Key; return kMutexResult_Ok; }
MutexResult_t Mutex_Give(MutexKey_t Key) { (void)Key; return kMutexResult_Ok; }
bool WifiFilesUI_IsBusy(void) { return WifiBusy; }
PCBackupModeState_t PCBackupMode_GetState(void) { return Usb; }

/* ---- The games library behind the screens ---- */
static bool Playing, CartPlaying, HasLast = true, HasAuto, HasArt = true;
static const char *LastTitle = "Castle Quest";
static RomPlatform_t Platform = kRomPlatformGB;
static bool LastGame(char *Title, size_t Size, bool *Running, bool *Auto)
{
    if (Running) *Running = Playing;
    if (Auto) *Auto = HasAuto;
    if (!HasLast) return false;
    snprintf(Title, Size, "%s", LastTitle);
    return true;
}
static bool LastGameArt(char *Path, size_t Size, RomPlatform_t *P) { *P = Platform; snprintf(Path, Size, "/art/%s.cma", LastTitle); return HasArt; }
static bool IsPlaying(void) { return Playing; }
static bool IsCartPlaying(void) { return CartPlaying; }
static bool CartWaits;
static bool IsCartWaiting(void) { return CartWaits; }
static bool CartTitle(char *Title, size_t Size) { snprintf(Title, Size, "Tetris"); return true; }
static unsigned Resumes;
static void Resume(void) { ++Resumes; }
static const RomBrowserDataSource_t Source = {.Resume = Resume, .LastGame = LastGame, .LastGameArt = LastGameArt, .Running = IsPlaying, .CartridgePlaying = IsCartPlaying,
    .CartridgeWaiting = IsCartWaiting, .CartridgeTitle = CartTitle};

static char Asked[320];
static unsigned Requests, Cancels;
static uint32_t Token;
static enum { kCoverLate, kCoverHere, kCoverBad } Cover;
static void RequestArt(const char *Path, uint32_t T) { if (Path) { ++Requests; snprintf(Asked, sizeof(Asked), "%s", Path); Token = T; } else Asked[0] = '\0'; }
static bool CopyArtHalf(uint32_t T, uint16_t *Pixels, bool *Valid)
{
    if (!Asked[0] || T != Token || Cover == kCoverLate) return false;
    *Valid = Cover == kCoverHere;
    if (*Valid) for (unsigned I = 0; I < 64 * 46; ++I) Pixels[I] = 0x07E0;
    Asked[0] = '\0';
    return true;
}
static void Cancel(void) { ++Cancels; }
static RomCounts_t Numbers;
static unsigned NumbersAsked;
static bool NumbersReady;
static void RequestCounts(void) { ++NumbersAsked; }
static bool CopyCounts(RomCounts_t *Out) { if (NumbersReady) *Out = Numbers; return NumbersReady; }
static const RomBrowserAsync_t Async = {.RequestArt = RequestArt, .CopyArtHalf = CopyArtHalf, .Cancel = Cancel, .RequestCounts = RequestCounts, .CopyCounts = CopyCounts};
static int Continue = -1;
static void PaintLoading(UiPaint_t *P) { UiPaint_Title(P, "Loading", false); }
static const UiScreen_t Loading = {.Paint = PaintLoading};
void LoadingUI_Continue(bool Auto, const char *Title) { assert(!strcmp(Title, LastTitle)); Continue = Auto; UiNav_Push(&Loading); }

static void PaintStub(UiPaint_t *P) { UiPaint_Title(P, "Old", false); }
static const UiScreen_t Games = {.Paint = PaintStub}, Favourites = {.Paint = PaintStub}, Settings = {.Paint = PaintStub}, Quick = {.Paint = PaintStub};
const UiScreen_t CartBackupUI = {.Paint = PaintStub};
static const UiScreen_t *PickFirst(void) { return Playing ? &Quick : HomeUI_Pick(); }
static const UiScreen_t *PickGames(void) { return &Games; }
static const UiScreen_t *PickFavourites(void) { return &Favourites; }
static const UiScreen_t *PickSettings(void) { return &Settings; }

static OSD_Widget_t Nav, Battery;
static lv_obj_t *Screen;
static void Tick(void) { lv_tick_inc(20); assert(Nav.fnDraw(Screen) == kOSD_Result_Ok); Battery.fnDraw(Screen); lv_refr_now(NULL); }
static void Press(Button_t B) { assert(Nav.fnOnButton(B, kButtonState_Pressed, NULL) == kOSD_Result_Ok); Tick(); }
static void Reopen(void) { Visible = false; Tick(); Visible = true; Tick(); Tick(); }
static void Picture(const char *Name) { char All[64]; snprintf(All, sizeof(All), "%u-%s", MenuTheme_Get(), Name); HostPicture(All); }
static const UiScreen_t *Here(void) { return UiNav_Current(); }
static unsigned CountOf(uint16_t Color) { unsigned N = 0; for (int Y = 0; Y < kHostH; ++Y) for (int X = 0; X < kHostW; ++X) N += HostPixel(X, Y) == Color; return N; }
static uint16_t Bar(void) { return MenuTheme_Selected(MenuTheme_AccentHex(kMenuAccent_Games)).full; }
static bool CardSelected(void) { return HostPixel(5, 40) == Bar(); }

static void TestHome(void)
{
    Cover = kCoverHere; Requests = 0;
    Reopen();
    assert(Here() == &HomeUI && CardSelected() && !UiNav_Current()->Glass);
    assert(Requests == 1 && CountOf(0x07E0) == 64 * 46 && !CountOf(kSeeThrough));
    for (unsigned I = 0; I < 20; ++I) Tick();
    assert(Requests == 1);
    Picture("home");
    /* A continues from the game save; Start needs a state in slot A. */
    Press(kButton_Start); assert(Continue == -1 && Here() == &HomeUI);
    const unsigned Before = Cancels;
    Press(kButton_A);
    assert(Continue == 0 && Here() == &Loading && Cancels == Before + 1 && !H.Pixels);
    /* It failed and B: Home again, with the cover. */
    Continue = -1; Press(kButton_B); Tick(); assert(Here() == &HomeUI && CountOf(0x07E0) == 64 * 46);
    HasAuto = true; Continue = -1; Reopen(); Picture("home-slot-a");
    Press(kButton_Start); assert(Continue == 1 && Here() == &Loading);
    /* Down to the rows, and round. */
    Continue = -1; Reopen();
    Press(kButton_Down); assert(!CardSelected() && HostPixel(5, 80) == Bar()); Picture("home-games");
    Press(kButton_Start); assert(Continue == -1 && Here() == &HomeUI);
    Press(kButton_A); assert(Here() == &Games && Continue == -1);
    Press(kButton_B); assert(Here() == &HomeUI && CardSelected());
    Press(kButton_Down); Press(kButton_Down); Press(kButton_A); assert(Here() == &Favourites);
    Press(kButton_B); Press(kButton_Up); Press(kButton_A); assert(Here() == &Settings);
    /* A long title and the widest system name stay in the card, beside the cover. */
    LastTitle = "The Extraordinary Adventures of a Very Long Title Indeed II"; Platform = kRomPlatformGBC; Reopen();
    for (int Y = 17; Y < 71; ++Y) assert(HostPixel(154, Y) == Bar());
    Picture("home-long"); Press(kButton_Down); Picture("home-long-games");
    LastTitle = "Supercalifragilistic"; Reopen(); for (int Y = 17; Y < 71; ++Y) assert(HostPixel(154, Y) == Bar());
    LastTitle = "Castle Quest"; Platform = kRomPlatformGB; HasAuto = false;
}

static void TestNumbers(void)
{
    Reopen(); MUST_SHOW("  Games\n  Favourites\n  Settings\n");
    Numbers.Listed[kRomPlatformGB] = Numbers.Listed[kRomPlatformNES] = Numbers.Known[kRomPlatformGB] = true;
    Numbers.Games[kRomPlatformGB] = 1640; Numbers.Games[kRomPlatformNES] = 495; Numbers.Favorites = 12; NumbersReady = true;
    /* The total waits for every system. */
    Tick(); MUST_SHOW("  Games\n  Favourites  12\n");
    Numbers.Known[kRomPlatformNES] = true; Reopen(); MUST_SHOW("  Games  2,135\n  Favourites  12\n  Settings\n"); Picture("home-numbers");
    /* Known ones show at once, and no card is read while Wi-Fi Files uses it. */
    NumbersReady = false; WifiBusy = true; NumbersAsked = 0; Reopen(); MUST_SHOW("Games  2,135"); assert(!NumbersAsked); WifiBusy = false; NumbersReady = true; Tick(); assert(NumbersAsked == 1);
    Numbers.Favorites = 0; Reopen(); MUST_SHOW("Favourites\n"); Numbers.Favorites = 12;
}

static void TestCover(void)
{
    /* Late: the plain tile first, then the cover without any press. */
    Cover = kCoverLate; Reopen();
    assert(Here() == &HomeUI && CardSelected() && !CountOf(0x07E0)); Picture("home-no-cover");
    const unsigned Tile = CountOf(Bar());
    Cover = kCoverHere; Tick(); assert(CountOf(0x07E0) == 64 * 46);
    /* Never there, or none: the tile stays and nothing asks again. */
    Cover = kCoverBad; Requests = 0; Reopen(); for (unsigned I = 0; I < 10; ++I) Tick();
    assert(Requests == 1 && !CountOf(0x07E0) && CountOf(Bar()) == Tile);
    HasArt = false; Requests = 0; Reopen(); assert(!Requests && CountOf(Bar()) == Tile); HasArt = true;
    /* Not read while Wi-Fi Files or USB use the card; read once they stop. */
    Cover = kCoverHere; WifiBusy = true; Requests = 0; Reopen(); assert(!Requests);
    WifiBusy = false; Tick(); Tick(); assert(Requests == 1 && CountOf(0x07E0));
    Cover = kCoverLate; Requests = 0; Reopen(); assert(Requests == 1 && Asked[0]);
    Usb = kPCBackupModeState_On; Tick(); assert(!Asked[0]);
    Usb = kPCBackupModeState_Off; Cover = kCoverHere; Tick(); Tick(); assert(Requests == 2 && CountOf(0x07E0));
}

static void TestNoLastGame(void)
{
    HasLast = false; Requests = 0; Reopen();
    assert(Here() == &HomeUI && !Requests && HostPixel(5, 22) == Bar()); Picture("home-empty");
    Press(kButton_Start); assert(Here() == &HomeUI && Continue == -1);
    Press(kButton_A); assert(Here() == &Games && Continue == -1);
    Reopen(); Press(kButton_Down); Press(kButton_A); assert(Here() == &Favourites);
    Reopen(); Press(kButton_Up); Press(kButton_A); assert(Here() == &Settings);
    HasLast = true;
}

static void TestCartridge(void)
{
    CartPlaying = true; Resumes = 0; Requests = 0; Reopen();
    assert(Here() == &CartridgeUI && HostPixel(5, 25) == Bar() && !Requests && HomeUI_GameRunning());
    assert(CountOf(kSeeThrough) > 8000 && HostPixel(5, 0) != kSeeThrough && HostPixel(5, 140) != kSeeThrough);
    Picture("cartridge");
    Press(kButton_A); assert(Resumes == 1 && Continue == -1);   /* one press never replaces the cartridge's game */
    Press(kButton_Down); Press(kButton_A); assert(Continue == 0 && Here() == &Loading); Press(kButton_B); assert(Here() == &CartridgeUI);
    Continue = -1; Reopen(); Press(kButton_Up); Press(kButton_A); assert(Here() == &CartBackupUI);
    Press(kButton_B); assert(Here() == &CartridgeUI && HostPixel(5, 25 + 2 * 17) == Bar());
    HasLast = false; Reopen(); Picture("cartridge-no-last"); Press(kButton_Down); Press(kButton_A);
    assert(Continue == -1 && Here() == &CartridgeUI); HasLast = true;
    /* A game from the SD card has its own menu, and afterwards there is Home. */
    Reopen(); Playing = true; CartPlaying = false; Tick(); assert(Here() == &Quick && HomeUI_GameRunning());
    Playing = false; Tick(); assert(Here() == &HomeUI && !HomeUI_GameRunning());
}

/* Power-on with Start-up Home and a cartridge in: Home, Continue is the last game
 * played, and the cartridge is a row by its title. Once played, its own menu. */
static void TestCartridgeAtPowerOn(void)
{
    CartPlaying = CartWaits = true; Resumes = 0; Continue = -1; Reopen();
    assert(Here() == &HomeUI && CardSelected() && HomeUI_GameRunning());
    MUST_SHOW("Continue\nCastle Quest\nGame Boy\n  Play cartridge  Tetris\n  Games"); Picture("home-cartridge");
    Press(kButton_A); assert(Continue == 0 && Here() == &Loading && !Resumes);
    Continue = -1; Reopen(); Press(kButton_Down); Picture("home-cartridge-row");
    assert(HostPixel(5, 80) == Bar()); Press(kButton_A); assert(Resumes == 1 && Continue == -1);
    /* The other rows keep their places below it, and the list wraps over four. */
    Reopen(); Press(kButton_Down); Press(kButton_Down); Press(kButton_A); assert(Here() == &Games);
    Reopen(); Press(kButton_Up); Press(kButton_A); assert(Here() == &Settings);
    Reopen(); Press(kButton_Up); Press(kButton_Up); Press(kButton_A); assert(Here() == &Favourites);
    /* No last game: the row is first and selected. */
    HasLast = false; Resumes = 0; Reopen(); assert(Here() == &HomeUI && HostPixel(5, 22) == Bar());
    Press(kButton_A); assert(Resumes == 1 && Continue == -1); HasLast = true;
    /* Played: the cartridge's menu, Resume first. */
    CartWaits = false; Reopen(); assert(Here() == &CartridgeUI);
    CartPlaying = false; Reopen(); assert(Here() == &HomeUI); MUST_SHOW("Game Boy\n  Games");
}

int main(void)
{
    Screen = HostScreen();
    assert(UiNav_Initialize(&Nav) == kOSD_Result_Ok && Battery_Init(&Battery) == kOSD_Result_Ok);
    Battery_UpdateVoltage(3.8f, kBatteryKind_AA);
    UiNav_SetMain(kUiMain_First, PickFirst);
    UiNav_SetMain(kUiMain_Games, PickGames);
    UiNav_SetMain(kUiMain_Favourites, PickFavourites);
    UiNav_SetMain(kUiMain_Settings, PickSettings);
    RomBrowserUI_RegisterDataSource(&Source); RomBrowserUI_RegisterAsync(&Async);
    TestHome();
    TestNumbers();
    TestCover();
    TestNoLastGame();
    TestCartridge();
    TestCartridgeAtPowerOn();
    for (unsigned T = 0; T < kNumMenuThemes; ++T) {
        MenuTheme_Set((MenuTheme_t)T);
        HasAuto = true; Reopen(); assert(CardSelected()); Picture("home");
        Press(kButton_Down); Picture("home-games");
        CartPlaying = true; Reopen(); Picture("cartridge");
        CartWaits = true; Reopen(); Picture("home-cartridge"); CartWaits = CartPlaying = false;
    }
    puts("ui home: ok");
    return 0;
}
