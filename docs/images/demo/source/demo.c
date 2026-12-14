/* Plays a scripted session in the real Halcyon menu (1.3.0 or later) (the firmware's own screens,
 * lists and buttons) over a made-up library and a made-up game.
 * demo <covers.rgb> <frames.rgb> <track.tsv>: 160x144 RGB frames at 50 per second. */
#undef NDEBUG
#include "ui_host.h"
#include "battery.h"
#include "button.h"
#include "cover.h"
#include "fast_forward_ui.h"
#include "fw.h"
#include "link_mode.h"
#include "gbc_color_temp.h"
#include "menu_warmth.h"
#include "mutex.h"
#include "native_state_ui.h"
#include "osd.h"
#include "osd_default.h"
#include "osd_shared.h"
#include "rom_browser_ui.h"
#include "rom_view.h"
#include "settings.h"
#include "ui_nav.h"

static uint64_t ClockMs;
int64_t esp_timer_get_time(void) { return (int64_t)ClockMs * 1000; }
MutexResult_t Mutex_Take(MutexKey_t Key) { (void)Key; return kMutexResult_Ok; }
MutexResult_t Mutex_Give(MutexKey_t Key) { (void)Key; return kMutexResult_Ok; }
OSD_Result_t Settings_Update(const SettingKey_t Key, const uint32_t Value) { (void)Key; (void)Value; return kOSD_Result_Ok; }
OSD_Result_t Settings_Commit(void) { return kOSD_Result_Ok; }

/* ---- The library ---- */
static const char *const kFirst[] = {"Amber","Brass","Cinder","Cloud","Copper","Dusty","Ember","Fable","Frosty","Gilded","Glass","Hazel","Indigo","Jade","Kindly","Lunar","Marble","Nimble","Ochre","Paper","Pebble","Quiet","Rusty","Saffron","Tidal","Umber","Velvet","Willow","Woolly","Yonder","Zephyr"};
static const char *const kSecond[] = {"Bakery","Canyon","Dominoes","Express","Ferry","Garden","Harbor","Keep","Kites","Lagoon","Maze","Orbit","Orchard","Parade","Post","Regatta","Relay","Signal","Tower","Voyage"};
enum { kAdj = sizeof(kFirst) / sizeof(*kFirst), kNoun = sizeof(kSecond) / sizeof(*kSecond), kMax = kAdj * kNoun };
static char Names[kMax][40];
static bool Star[kMax];
static unsigned NumNames, View[kMax], ViewCount, Kept;
static const struct { const char *Dir; RomPlatform_t P; unsigned Games; } kSystems[] = {
    {"GB", kRomPlatformGB, 518}, {"GBC", kRomPlatformGBC, 0}, {"GG", kRomPlatformGG, 187}, {"LYNX", kRomPlatformLynx, 64}, {"NES", kRomPlatformNES, 402}, {"SG", kRomPlatformSG, 41}, {"SMS", kRomPlatformSMS, 156}};
enum { kNumSystems = sizeof(kSystems) / sizeof(*kSystems) };
static enum { kTop, kFolder, kStars } At;

static uint32_t Hash(const char *S) { return RomView_Hash(S, strlen(S)); }
static void MakeNames(void)
{
    for (unsigned A = 0; A < kAdj; ++A)
        for (unsigned B = 0; B < kNoun; ++B) {
            if (!strcmp(kFirst[A], "Ember") && strcmp(kSecond[B], "Keep") && strcmp(kSecond[B], "Orbit") && strcmp(kSecond[B], "Tower")) continue;
            snprintf(Names[NumNames], sizeof(Names[0]), "%s %s.gbc", kFirst[A], kSecond[B]);
            Star[NumNames] = Hash(Names[NumNames]) % 53 == 3 || !strcmp(Names[NumNames], "Ember Keep.gbc") || !strcmp(Names[NumNames], "Cloud Post.gbc");
            ++NumNames;
        }
}
static unsigned CountStars(void) { unsigned N = 0; for (unsigned I = 0; I < NumNames; ++I) N += Star[I]; return N; }
static const char *NameAt(size_t I) { return At == kTop ? kSystems[I].Dir : Names[View[I]]; }
static bool IsDirectory(size_t I) { (void)I; return At == kTop; }
static bool AtRoot(void) { return At == kTop; }
static RomPlatform_t FolderPlatform(size_t I) { return At == kTop ? kSystems[I].P : kRomPlatformGBC; }
static RomPlatform_t GamePlatform(size_t I) { (void)I; return kRomPlatformGBC; }
static RomPlatform_t Place(char *Name, size_t Size) { snprintf(Name, Size, "%s", ""); return At == kTop ? kRomPlatformUnknown : kRomPlatformGBC; }
static void Remember(size_t I) { Kept = (unsigned)I; }
static bool PathOf(size_t I, char *Path, size_t Size) { if (At == kTop) return false; snprintf(Path, Size, "%s", NameAt(I)); return true; }
static bool IsFavorite(size_t I) { return At != kTop && Star[View[I]]; }
static esp_err_t Unused(size_t *C) { (void)C; abort(); }
static esp_err_t NoToggle(size_t I) { (void)I; abort(); }
static esp_err_t NoView(RomFilter_t F, RomSort_t O, const char *Q, size_t I, size_t *C, size_t *N) { (void)F; (void)O; (void)Q; (void)I; (void)C; (void)N; abort(); }
static esp_err_t NoCheats(CheatAction_t A, size_t I, CheatView_t *V) { (void)A; (void)I; (void)V; abort(); }

/* ---- The game ---- */
static bool Playing, AutoSaved = true, AlwaysFast;
static int Speed = 1;
static double GameMs, AutoMs;
static char Last[40] = "Cloud Post.gbc";
static bool LastGame(char *Title, size_t Size, bool *Running, bool *Auto)
{
    snprintf(Title, Size, "%.*s", (int)(strlen(Last) - 4), Last);
    if (Running) *Running = Playing;
    if (Auto) *Auto = AutoSaved;
    return true;
}
static bool LastGameArt(char *Path, size_t Size, RomPlatform_t *P) { snprintf(Path, Size, "%s", Last); *P = kRomPlatformGBC; return true; }
static bool IsPlaying(void) { return Playing; }
static void Resume(void) { OSD_SetVisiblityState(false); }
static esp_err_t Stop(void) { return ESP_OK; }
static bool CanFast(void) { return Playing; }
static void SendFast(bool On) { Speed = On ? 2 : 1; }
static bool KeepFast(bool Always) { AlwaysFast = Always; return true; }

/* ---- The worker: answers after a short while ---- */
static RomBrowserAction_t Act;
static size_t ActIndex;
static uint64_t DoneMs;
static bool Waiting, StartSoon;
static char Query[kRomQuerySize];
static void ShowAll(void) { ViewCount = NumNames; for (unsigned I = 0; I < NumNames; ++I) View[I] = I; }
enum { kLoadMs = 1300 };
static esp_err_t Begin(RomBrowserAction_t Action, size_t Index)
{
    Act = Action; ActIndex = Index; Waiting = true;
    const bool Load = Action == kRomActionStart || Action == kRomActionContinue || Action == kRomActionContinueAuto || Action == kRomActionStartAuto;
    DoneMs = ClockMs + (Load ? kLoadMs : Action == kRomActionStop ? 900 : 60);
    StartSoon = Load;
    if (Action == kRomActionStart || Action == kRomActionStartAuto) snprintf(Last, sizeof(Last), "%s", NameAt(Index));
    return ESP_OK;
}
static esp_err_t BeginView(RomFilter_t F, RomSort_t O, const char *Q, size_t Selected)
{
    (void)F; (void)O;
    snprintf(Query, sizeof(Query), "%s", Q);
    return Begin(kRomActionView, Selected);
}
static bool Poll(RomBrowserJobResult_t *Out)
{
    if (!Waiting || ClockMs < DoneMs || StartSoon) return false;
    Waiting = false;
    *Out = (RomBrowserJobResult_t){.Action = Act, .Error = ESP_OK};
    switch (Act) {
        case kRomActionOpenTop: case kRomActionParent: At = kTop; Out->Count = kNumSystems; Out->Selected = Act == kRomActionParent ? 1 : 0; break;
        case kRomActionOpen: case kRomActionEnter: At = kFolder; ShowAll(); Out->Count = ViewCount; break;
        case kRomActionOpenFavorites: At = kStars; ViewCount = 0; for (unsigned I = 0; I < NumNames; ++I) if (Star[I]) View[ViewCount++] = I; Out->Count = ViewCount; break;
        case kRomActionView: ViewCount = 0; for (unsigned I = 0; I < NumNames; ++I) if (RomView_Matches(Names[I], Query)) View[ViewCount++] = I; Out->Count = ViewCount; break;
        case kRomActionStop: AutoMs = GameMs; AutoSaved = true; Playing = false; FastForwardUI_Off(); break;
        default: break;
    }
    return true;
}
static void Cancel(void) { if (!StartSoon) Waiting = false; }

/* ---- Covers ---- */
static uint8_t Crops[2][kCoverW * kCoverH * 3];
static char Art[40], DetailFor[40];
static uint32_t ArtToken, DetailToken;
static uint64_t ArtMs, DetailMs;
static bool ArtWaits, DetailWaits, CountsWait;
static uint16_t To565(unsigned C) { return lv_color_hex(C).full; }
static void PaintArt(const char *Name, uint16_t *Px)
{
    const int Crop = !strcmp(Name, "Ember Keep.gbc") ? 0 : !strcmp(Name, "Cloud Post.gbc") ? 1 : -1;
    if (Crop >= 0) { for (int I = 0; I < kCoverW * kCoverH; ++I) Px[I] = To565(Crops[Crop][I * 3] << 16 | Crops[Crop][I * 3 + 1] << 8 | Crops[Crop][I * 3 + 2]); return; }
    static const unsigned Sky[6][4] = {{0x1B1B3A,0x3B2E5A,0x7A4069,0xE8875A}, {0x3E8EDE,0x6DB7F2,0xA5DDF7,0xDDF3F5}, {0x0B2B33,0x135058,0x2A8C82,0x9CD6A4}, {0x2A1430,0x5B1F45,0xA63A50,0xF2A65A}, {0x12243F,0x23476F,0x4C86A8,0xBFE3E0}, {0x4A2C4F,0x8A4F7D,0xD98BA0,0xF9D5B0}};
    static const unsigned Land[6][2] = {{0x1A1229,0x3D2A4A}, {0x2E8B57,0x4FB06D}, {0x08201F,0x1B4A40}, {0x1F0D1C,0x4A1D2E}, {0x16324A,0x2D5B73}, {0x3A2440,0x6B3F63}};
    const uint32_t H = Hash(Name);
    const unsigned *S = Sky[H % 6], *L = Land[H % 6], Kind = H / 7 % 5;
    const int SunX = 10 + H / 41 % 44, SunY = 9 + H / 97 % 10, SunR = 4 + H / 13 % 5;
    for (int Y = 0; Y < kCoverH; ++Y)
        for (int X = 0; X < kCoverW; ++X) {
            const int Band = Y * 4 / 34 > 3 ? 3 : Y * 4 / 34;
            unsigned C = S[Band];
            if ((Y * 4) % 34 > 28 && Band < 3 && (X + Y) % 2) C = S[Band + 1];
            if ((X - SunX) * (X - SunX) + (Y - SunY) * (Y - SunY) <= SunR * SunR) C = 0xFFF1C9;
            int Far = 30 - abs((X + (int)(H / 5 % 40)) % 26 - 13), Near = 37;
            if (Kind == 1) Far = 22 + (int)((X / 6 * 7 + H) % 5) * 3;                 /* a town */
            if (Kind == 2) Far = 34;                                                  /* open sea */
            if (Kind == 3) Far = 31 - ((X / 4 + H) % 3 ? 0 : 9);                      /* trees */
            if (Kind == 4) Far = X > 24 && X < 40 ? 10 + abs(X - 32) / 2 : 33;        /* a tower */
            if (Y >= Far) C = L[0];
            if ((Kind == 1 || Kind == 4) && Y > Far + 3 && X % 6 == 2 && Y % 6 < 2 && (Kind == 1 || (X > 25 && X < 39))) C = 0xFFD36B;
            if (Y >= Near) C = (Kind == 2 ? (X + Y * 3) % 9 < 3 : (X * 3 + Y * 5) % 11 == 0) ? S[2] : L[1];
            if (Kind == 2) { const int Dx = X - 30; if (Y >= 33 && Y < 37 && Dx > -9 + (Y - 33) && Dx < 10 - (Y - 33)) C = 0x6E3B2A; else if (Dx >= 0 && Dx < 8 && Y > 16 + Dx && Y < 32) C = 0xFFF6E5; }
            Px[Y * kCoverW + X] = To565(C);
        }
}
static void RequestArt(const char *Path, uint32_t Token) { ArtWaits = Path != NULL; if (Path) snprintf(Art, sizeof(Art), "%s", Path); ArtToken = Token; ArtMs = ClockMs + 60; }
static bool CopyArt(uint32_t Token, uint16_t *Px, bool *Valid) { if (!ArtWaits || Token != ArtToken || ClockMs < ArtMs) return false; ArtWaits = false; PaintArt(Art, Px); *Valid = true; return true; }
static void RequestDetails(const char *Path, uint32_t Token) { DetailWaits = Path != NULL; if (Path) snprintf(DetailFor, sizeof(DetailFor), "%s", Path); DetailToken = Token; DetailMs = ClockMs + 80; }
static bool CopyDetails(uint32_t Token, RomDetails_t *Out)
{
    if (!DetailWaits || Token != DetailToken || ClockMs < DetailMs) return false;
    DetailWaits = false;
    const uint32_t H = Hash(DetailFor);
    *Out = (RomDetails_t){.Plays = H / 3 % 3 ? H / 11 % 14 : 0};
    if (!strcmp(DetailFor, "Ember Keep.gbc")) { Out->Plays = 12; Out->Auto = Out->AutoTimed = true; Out->AutoSeconds = 3 * 3600 + 42 * 60; }
    Out->Save = Out->Plays > 0;
    Out->Cheats.Available = H % 3 == 0 || !strcmp(DetailFor, "Ember Keep.gbc");
    return true;
}
static void RequestCounts(void) { CountsWait = true; }
static bool CopyCounts(RomCounts_t *Out)
{
    if (!CountsWait) return false;
    CountsWait = false;
    *Out = (RomCounts_t){.Favorites = CountStars()};
    for (unsigned I = 0; I < kNumSystems; ++I) { Out->Games[kSystems[I].P] = kSystems[I].Games ? kSystems[I].Games : NumNames; Out->Listed[kSystems[I].P] = Out->Known[kSystems[I].P] = true; }
    return true;
}
static const RomBrowserDataSource_t Source = {.Open = Unused, .OpenTop = Unused, .OpenFavorites = Unused, .NameAt = NameAt, .IsDirectory = IsDirectory, .AtRoot = AtRoot, .FolderPlatform = FolderPlatform,
    .GamePlatform = GamePlatform, .Place = Place, .Remember = Remember, .RomPath = PathOf, .ArtPath = PathOf, .IsFavorite = IsFavorite, .ToggleFavorite = NoToggle, .SetView = NoView, .Cheats = NoCheats,
    .LastGame = LastGame, .LastGameArt = LastGameArt, .Running = IsPlaying, .Resume = Resume, .StopGame = Stop};
static const RomBrowserAsync_t Async = {.Begin = Begin, .Poll = Poll, .Cancel = Cancel, .RequestArt = RequestArt, .CopyArtHalf = CopyArt, .RequestDetails = RequestDetails, .CopyDetails = CopyDetails,
    .RequestCounts = RequestCounts, .CopyCounts = CopyCounts, .BeginView = BeginView};

/* ---- The link cable: another Chromatic answers a moment after it is turned on ---- */
static uint64_t LinkOnMs;
static void LinkToggle(bool On) { LinkOnMs = On ? ClockMs : 0; }
static void LinkStatus(LinkStatus_t *S)
{
    const bool In = LinkOnMs && ClockMs > LinkOnMs + 900;
    *S = (LinkStatus_t){.On = LinkOnMs != 0, .Ready = LinkOnMs != 0, .Linked = In, .Units = In ? 3 : 1, .Player = In ? 3 : 0};
}
static const char *LinkFree(void) { return NULL; }
static const LinkModeOps_t LinkOps = {.Toggle = LinkToggle, .GetStatus = LinkStatus, .Blocked = LinkFree};

/* ---- Save states ---- */
static NativeStatePhase Phase;
static unsigned Mask, OpSlot;
static uint64_t PhaseMs;
static bool AutosAsked;
static const uint32_t kAutoAt[kNativeStateAutos] = {3 * 3600 + 42 * 60, 3 * 3600 + 5 * 60, 2 * 3600 + 51 * 60, 1 * 3600 + 58 * 60, 1 * 3600 + 12 * 60};
static void ReadState(NativeStateView *V)
{
    *V = (NativeStateView){.Supported = true, .Available = Playing, .Slot = 1, .ValidMask = (uint8_t)(Mask | 4), .OpSlot = (uint8_t)OpSlot, .Phase = Phase,
        .AutosState = AutosAsked ? kNativeAutosReady : kNativeAutosNone, .AutoCount = AutosAsked ? kNativeStateAutos : 0};
    for (unsigned I = 0; AutosAsked && I < kNativeStateAutos; ++I) V->Autos[I] = (NativeStateAuto){.Slot = (uint8_t)(kNativeStateAutoSlot + I), .Timed = true, .Seconds = kAutoAt[I]};
}
static bool AskState(bool Load, unsigned Slot)
{
    OpSlot = Slot; Phase = Load ? kStateUILoading : kStateUISaving; PhaseMs = ClockMs + 700;
    if (Load) GameMs = 9000;
    return true;
}
static void AskAutos(void) { AutosAsked = true; }

/* ---- The made-up game: a lantern bearer runs along the castle wall ---- */
static uint8_t Game[kHostH][kHostW][3];
static void Dot(int X, int Y, unsigned C) { if (X >= 0 && Y >= 0 && X < kHostW && Y < kHostH) { Game[Y][X][0] = (uint8_t)(C >> 16); Game[Y][X][1] = (uint8_t)(C >> 8); Game[Y][X][2] = (uint8_t)C; } }
static void Box(int X, int Y, int W, int H, unsigned C) { for (int J = 0; J < H; ++J) for (int I = 0; I < W; ++I) Dot(X + I, Y + J, C); }
static void Sprite(int X, int Y, const char *const *Rows, int N)
{
    for (int J = 0; J < N; ++J)
        for (int I = 0; Rows[J][I]; ++I)
            switch (Rows[J][I]) {
                case 'k': Dot(X + I, Y + J, 0x180F28); break;
                case 'r': Dot(X + I, Y + J, 0xE0523F); break;
                case 'd': Dot(X + I, Y + J, 0x98283A); break;
                case 's': Dot(X + I, Y + J, 0xFFD2A0); break;
                case 'y': Dot(X + I, Y + J, 0xFFD65C); break;
                case 'w': Dot(X + I, Y + J, 0xFFF6DC); break;
                case 'b': Dot(X + I, Y + J, 0x3B4A8C); break;
                default: break;
            }
}
static void Digits(int X, int Y, unsigned N)
{
    static const uint16_t kGlyph[10] = {0x7B6F,0x2C97,0x73E7,0x73CF,0x5BC9,0x79CF,0x79EF,0x7249,0x7BEF,0x7BCF};
    for (int D = 100; D; D /= 10, X += 8)
        for (int B = 0; B < 15; ++B) if (kGlyph[N / D % 10] >> (14 - B) & 1) Box(X + B % 3 * 2, Y + B / 3 * 2, 2, 2, 0xFFF6DC);
}
static void DrawGame(void)
{
    static const char *const Run1[] = {"....rrrr....","...rrrrrr...","..rrdssss...","..rrdsksk...","..rrdssss...","...rrdrr....","..rrrrrrss..","..rrrrrr.k..",".rrrrrr.yyy.",".rrrrrr.ywy.","..bb.bb.yyy.",".bb...bb....",".kk....kk..."};
    static const char *const Run2[] = {"....rrrr....","...rrrrrr...","..rrdssss...","..rrdsksk...","..rrdssss...","...rrdrr....","..rrrrrrss..","..rrrrrr.k..","..rrrrrryyy.",".rrrrrr.ywy.","...bbbb.yyy.","...bbb......","...kkkk....."};
    static const char *const Glow[] = {"...y...","..yyy..",".yywyy.",".ywwwy.",".yywyy.","..yyy..","...y..."};
    const int Cam = (int)(GameMs * 0.066), Beat = (int)(GameMs / 110);
    for (int Y = 0; Y < kHostH; ++Y) {
        static const unsigned Sky[5] = {0x15123A, 0x241A52, 0x432A6E, 0x7A3E7C, 0xC9606E};
        const int B = Y / 22 > 4 ? 4 : Y / 22;
        for (int X = 0; X < kHostW; ++X) Dot(X, Y, B < 4 && Y % 22 > 18 && (X + Y) % 2 ? Sky[B + 1] : Sky[B]);
    }
    for (int I = 0; I < 26; ++I) if ((I * 7 + Beat / 3) % 9) Dot((I * 61 + 400 - Cam / 24) % 170, 14 + I * 37 % 52, I % 3 ? 0xB9A8E0 : 0xFFF6DC);
    for (int Y = -11; Y <= 11; ++Y) for (int X = -11; X <= 11; ++X) if (X * X + Y * Y <= 121 && (X + 5) * (X + 5) + (Y + 3) * (Y + 3) > 80) Dot(128 + X, 32 + Y, 0xFFF1C9);
    for (int X = 0; X < kHostW; ++X) {                                    /* hills, then the keep */
        const int W = X + Cam / 8;
        const int Top = 92 - abs(W % 70 - 35) / 2 - abs(W % 46 - 23) / 3;
        for (int Y = Top; Y < 120; ++Y) Dot(X, Y, 0x35235A);
    }
    for (int X = 0; X < kHostW; ++X) {
        const int W = X + Cam / 3, T = W % 96;
        int Top = 104;
        if (T < 22) Top = 62 + (T % 6 < 3 ? 0 : 4); else if (T > 48 && T < 64) Top = 76 + (T % 4 < 2 ? 0 : 3); else Top = 92 + (T % 8 < 4 ? 0 : 4);
        for (int Y = Top; Y < 120; ++Y) Dot(X, Y, 0x1F1538);
        if (T > 8 && T < 13) for (int Y = 74; Y < 81; ++Y) Dot(X, Y, 0xFFB84A);
        if (T > 54 && T < 58) for (int Y = 86; Y < 91; ++Y) Dot(X, Y, 0xFFB84A);
    }
    for (int Y = 120; Y < kHostH; ++Y)
        for (int X = 0; X < kHostW; ++X) {
            const int W = X + Cam, Row = (Y - 120) / 8;
            const bool Line = Y % 8 == 0 || (W + Row * 8) % 16 == 0;
            Dot(X, Y, Y < 122 ? 0xE8A06A : Line ? 0x4A2432 : Row ? 0x7A3E40 : 0x9C5348);
        }
    const int Hero = Cam + 46;
    int High = 0;
    unsigned Found = 0;
    for (int N = 0; N < Cam / 104 + 4; ++N) {
        const int Cx = 170 + N * 104 + N * N % 3 * 12, X = Cx - Cam, Tall = N % 2 ? 16 : 10, D = abs(Hero + 6 - Cx);
        if (D < 36) { const int H = (int)((Tall + 24) * (1.0 - D * D / 1296.0)); if (H > High) High = H; }
        if (Hero + 6 >= Cx) ++Found;
        if (X < -20 || X > 180) continue;
        Box(X - 8, 120 - Tall, 16, Tall, 0x5C3A2A); Box(X - 7, 121 - Tall, 14, Tall - 2, 0xB5763F);
        for (int I = 0; I < Tall - 2; I += 4) Box(X - 7, 121 - Tall + I, 14, 1, 0x85502F);
        if (Hero + 6 < Cx) Sprite(X - 3, 120 - Tall - 34 + (Beat + N) / 3 % 2, Glow, 7);
    }
    const bool Step = High > 3 || Beat % 2;
    Sprite(46, 120 - 13 - High, Step ? Run1 : Run2, 13);
    Box(0, 0, kHostW, 12, 0x180F28);
    Sprite(4, 2, Glow, 7); Digits(15, 1, Found);
    for (int I = 0; I < 3; ++I) { Box(126 + I * 11, 3, 8, 6, 0xE0523F); Box(128 + I * 11, 4, 2, 2, 0xFFD2A0); }
}

/* ---- The session ---- */
static lv_obj_t *Screen;
static FILE *Frames, *Track;
static unsigned Frame;
static bool Cut;   /* not filmed */
static void Put(void)
{
    if (Cut) return;
    static uint8_t Out[kHostH][kHostW][3];
    static MenuWarmth_t Warm;
    const unsigned Level = GBCColorTemp_GetLevel();
    if (Warm.Level != Level) MenuWarmth_Build(&Warm, Level);
    const bool Menu = OSD_IsVisible();
    if (Playing) DrawGame();
    for (int Y = 0; Y < kHostH; ++Y)
        for (int X = 0; X < kHostW; ++X) {
            const bool Through = !Menu || HostPixel(X, Y) == kSeeThrough;
            const lv_color32_t C = {.full = lv_color_to32(HostFrame[Y * kHostW + X])};
            for (int I = 0; I < 3; ++I) Out[Y][X][I] = Through ? Playing ? (uint8_t)(Game[Y][X][I] / (Menu ? 4 : 1)) : 0 : I == 0 ? C.ch.red : I == 1 ? C.ch.green : C.ch.blue;
            if (Level) {
                uint8_t *O = Out[Y][X];
                const uint16_t W = MenuWarmth_Pixel(&Warm, (uint16_t)((O[0] >> 3) << 11 | (O[1] >> 2) << 5 | O[2] >> 3));
                O[0] = (uint8_t)((W >> 11) * 255 / 31); O[1] = (uint8_t)((W >> 5 & 63) * 255 / 63); O[2] = (uint8_t)((W & 31) * 255 / 31);
            }
        }
    fwrite(Out, 1, sizeof(Out), Frames);
    ++Frame;
}
static void Tick(uint16_t Held)
{
    ClockMs += 20; lv_tick_inc(20);
    if (Playing && !OSD_IsVisible()) GameMs += 20 * Speed;
    if (Phase == kStateUISaving && ClockMs >= PhaseMs) { Phase = kStateUISaved; Mask |= 1u << (OpSlot - 1); }
    if (Phase == kStateUILoading && ClockMs >= PhaseMs) Phase = kStateUILoaded;
    if (StartSoon) {
        const uint64_t Left = DoneMs > ClockMs ? DoneMs - ClockMs : 0;
        RomBrowserUI_SetProgress((uint32_t)(Left > 250 ? (kLoadMs - Left) * 100 / (kLoadMs - 250) : 100), 100);
        if (!Left) {
            StartSoon = Waiting = false;
            assert(RomBrowserUI_SetComplete());
            GameMs = Act == kRomActionContinueAuto ? AutoMs : 0;
            Playing = true; OSD_SetVisiblityState(false);
            FastForwardUI_Started(AlwaysFast);
        }
    }
    Button_Update(Held);
    OSD_HandleInputs(); OSD_Draw(Screen); lv_refr_now(NULL);
    Put();
}
static void Wait(unsigned Ms) { for (unsigned I = 0; I < Ms / 20; ++I) Tick(0); }
static const char *const kButtons[] = {"Start", "Select", "B", "A", "Up", "Right", "Left", "Down"};
static void Hold(Button_t B, unsigned Ms) { if (!Cut) fprintf(Track, "B\t%u\t%u\t%s\n", Frame, Ms / 20, kButtons[B]); for (unsigned I = 0; I < Ms / 20; ++I) Tick((uint16_t)(1u << B)); }
static void Press(Button_t B, unsigned Then) { Hold(B, 100); Wait(Then); }
static void MenuButton(unsigned Then) { if (!Cut) fprintf(Track, "B\t%u\t5\tMenu\n", Frame); Wait(60); OSD_SetVisiblityState(true); Wait(Then); }
static void Say(const char *Big, const char *Small) { fprintf(Track, "C\t%u\t%s\t%s\n", Frame, Big, Small); }
static void WaitGame(void) { for (unsigned I = 0; !Playing; ++I) { assert(I < 500); Tick(0); } }

int main(int Argc, char **Argv)
{
    assert(Argc == 4);
    FILE *In = fopen(Argv[1], "rb"); assert(In && fread(Crops, 1, sizeof(Crops), In) == sizeof(Crops)); fclose(In);
    Frames = fopen(Argv[2], "wb"); Track = fopen(Argv[3], "w"); assert(Frames && Track);
    MakeNames();
    Screen = HostScreen();
    assert(OSD_Initialize() == kOSD_Result_Ok); Firmware_Initialize();
    RomBrowserUI_RegisterDataSource(&Source); RomBrowserUI_RegisterAsync(&Async);
    NativeStateUI_Register(ReadState, AskState, NULL); NativeStateUI_RegisterAutos(AskAutos); LinkMode_Register(&LinkOps); FastForwardUI_Register(CanFast, SendFast, KeepFast);
    OSD_Default_Init(Screen); Battery_UpdateVoltage(4.4f, kBatteryKind_AA);
    MenuTheme_Set(kMenuTheme_Kingfisher);
    OSD_SetVisiblityState(true);
    for (unsigned I = 0; I < 20; ++I) { ClockMs += 20; lv_tick_inc(20); OSD_Draw(Screen); lv_refr_now(NULL); }   /* the cover is there in the first frame */

    Say("Project Halcyon 1.3", "Open-source firmware for the ModRetro Chromatic");
    Wait(2200);
    Press(kButton_Right, 500);
    Say("Seven systems, one library", "Your own games, from the SD card");
    Wait(700);
    Press(kButton_A, 700);
    Say("Built for big libraries", "Covers, play counts and jump to letter");
    for (int I = 0; I < 2; ++I) Press(kButton_Down, 450);
    for (int I = 0; I < 2; ++I) Press(kButton_Right, 450);
    Wait(200);
    Say("Search as you type", "Press Start in any folder");
    Press(kButton_Start, 600);
    Press(kButton_A, 500);
    for (int I = 0; I < 4; ++I) Press(kButton_Right, 80);
    Wait(120); Press(kButton_A, 420);
    Press(kButton_Down, 80); Press(kButton_Left, 80); Press(kButton_Left, 200); Press(kButton_A, 420);
    Press(kButton_Up, 80); Press(kButton_Left, 200); Press(kButton_A, 900);
    Press(kButton_Start, 1000);
    Say("Carry on, or start fresh", "A on a game with an auto save");
    Press(kButton_A, 1800);
    Press(kButton_A, 0);
    WaitGame(); Wait(1500);
    Say("One menu, over your game", "Press Menu to pause and open it");
    MenuButton(1300);
    Press(kButton_Down, 350);
    Say("2× speed", "Game Boy and Game Boy Color, remembered per game");
    Press(kButton_A, 800);
    Press(kButton_B, 2000);
    Say("Auto save history", "The last five, with the time played");
    MenuButton(400);
    for (int I = 0; I < 3; ++I) Press(kButton_Down, 150);
    Wait(150); Press(kButton_A, 600);
    Press(kButton_A, 1500);
    Press(kButton_Down, 250); Press(kButton_Down, 450);
    Press(kButton_A, 1200);
    Cut = true; Press(kButton_B, 100); Press(kButton_B, 100); OSD_SetVisiblityState(false); Cut = false;
    Wait(1000);
    Say("Night light colours", "Down to 2700K, the menu warms too");
    MenuButton(300);
    for (int I = 0; I < 3; ++I) Press(kButton_Right, 180);
    for (int I = 0; I < 3; ++I) Press(kButton_Down, 100);
    Press(kButton_A, 400);
    for (int I = 0; I < 2; ++I) Press(kButton_Down, 150);
    Wait(150);
    for (int I = 0; I < 12; ++I) Press(kButton_Right, 140);
    Wait(600);
    OSD_SetVisiblityState(false); Wait(1600);
    Cut = true;
    GBCColorTemp_Update(0);
    MenuButton(100);
    for (int I = 0; I < 3; ++I) Press(kButton_Right, 100);
    Cut = false;
    Say("Wireless link cable", "Experimental: two or four players");
    Wait(300);
    for (int I = 0; I < 5; ++I) Press(kButton_Down, 110);
    Press(kButton_A, 350);
    Press(kButton_Down, 250);
    Press(kButton_A, 700);
    Press(kButton_Down, 500);
    Press(kButton_Right, 700); Press(kButton_Right, 700);
    Press(kButton_Down, 500);
    Press(kButton_Right, 600);
    Press(kButton_Up, 100); Press(kButton_Up, 300);
    Press(kButton_Right, 1900);
    Cut = true;
    Press(kButton_Left, 100);
    for (int I = 0; I < 2; ++I) Press(kButton_B, 100);
    for (int I = 0; I < 3; ++I) Press(kButton_Left, 100);
    for (int I = 0; I < 5; ++I) Press(kButton_Down, 60);
    Press(kButton_A, 100); Press(kButton_A, 0);
    for (unsigned I = 0; Playing; ++I) { assert(I < 500); Tick(0); }
    Wait(400);
    Cut = false;
    Say("Fourteen colour themes", "Settings › Colours & theme");
    Wait(600);
    for (int I = 1; I <= kNumMenuThemes; ++I) { MenuTheme_Set((MenuTheme_t)((kMenuTheme_Kingfisher + I) % kNumMenuThemes)); Wait(280); }
    Wait(300);
    fprintf(Track, "E\t%u\n", Frame);
    fclose(Frames); fclose(Track);
    printf("%u frames, %.1f s, %u games\n", Frame, Frame / 50.0, NumNames);
    return 0;
}
