#include "games_ui.h"

#include "cheats_ui.h"
#include "cover.h"
#include "esp_timer.h"
#include "find_ui.h"
#include "game_list_mode.h"
#include "games_state.h"
#include "home_ui.h"
#include "library_counts.h"
#include "loading_ui.h"
#include "menu_theme.h"
#include "rom_title.h"
#include "states_ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    kGamesCoverX = 4, kGamesCoverY = 16, kDetailX = 73, kDetailW = 86, kNamesY = 65, kNameH = 13, kNames = 5,
    kRestMs = 150, kClipMs = 1500, kSayReadingMs = 250, kStartWaitMs = 1000,
};

GamesState_t G;

static const RomBrowserDataSource_t *Lib(void) { return RomBrowserUI_GetSource(); }
static const RomBrowserAsync_t *Worker(void) { return RomBrowserUI_GetAsync(); }
static bool IsFolder(size_t Index) { return Lib()->IsDirectory && Lib()->IsDirectory(Index); }
/* False while a game in a big folder has no name yet (it is being read). */
static bool NameRead(size_t Index) { return !Lib()->LoadNames || IsFolder(Index) || Lib()->NameAt(Index); }
static bool HasList(void) { return G.State == kGamesList && G.Count; }
static bool ShowsCovers(void) { return !G.NumSystems && !GameList_IsListOnly(); }
bool Games_CanStar(void) { return HasList() && !IsFolder(G.Selected) && NameRead(G.Selected) && Lib()->ToggleFavorite; }

/* ---- Rows: at the top, the systems come first ---- */
static size_t IndexOf(size_t Row)
{
    if (Row < G.NumSystems) return G.System[Row];
    size_t Index = Row - G.NumSystems;
    for (size_t Before = 0;;) {
        /* As many rows on as there are systems up to here. */
        size_t Systems = 0;
        for (unsigned I = 0; I < G.NumSystems; ++I) Systems += G.System[I] <= Index;
        if (Systems == Before) return Index;
        Index += Systems - Before;
        Before = Systems;
    }
}
static size_t RowOf(size_t Index)
{
    size_t Before = 0;
    for (unsigned I = 0; I < G.NumSystems; ++I) {
        if (G.System[I] == Index) return I;
        Before += G.System[I] < Index;
    }
    return Index - Before + G.NumSystems;
}
static void FindSystems(void)
{
    G.NumSystems = 0;
    if (!G.Top || G.Favourites || !Lib()->FolderPlatform) return;
    size_t By[kRomPlatformCart + 1];
    bool Has[kRomPlatformCart + 1] = {false}, Folders = false;
    for (size_t I = 0; I < G.Count; ++I) {
        if (!IsFolder(I)) continue;
        const RomPlatform_t P = Lib()->FolderPlatform(I);
        Folders = true;
        if (P > kRomPlatformUnknown && P <= kRomPlatformCart && !Has[P]) { Has[P] = true; By[P] = I; }
    }
    for (unsigned P = kRomPlatformUnknown + 1; Folders && P <= kRomPlatformCart; ++P) if (Has[P]) G.System[G.NumSystems++] = By[P];
}

/* ---- The cover, the clip and the details ---- */
static void ForgetMedia(bool KeepCover)
{
    ++G.Token;
    if (G.Asked) {
        if (Worker()->RequestArt) Worker()->RequestArt(NULL, G.Token);
        if (Worker()->RequestVideo) Worker()->RequestVideo(NULL, G.Token);
    }
    if (G.DetailsAsked && Worker()->RequestDetails) Worker()->RequestDetails(NULL, G.Token);
    G.Asked = G.Resolved = G.ClipAsked = G.ClipPlays = G.HasDetails = G.DetailsAsked = G.StartWaiting = false;
    if (!KeepCover) G.HasCover = false;
}
/* For another screen or the game itself; the next tick here asks for the cover again. */
static void FreeMedia(void)
{
    ForgetMedia(false);
    free(G.Pixels);
    G.Pixels = NULL;
}
static void AskDetails(void)
{
    char Path[320];
    if (G.DetailsAsked || IsFolder(G.Selected) || !NameRead(G.Selected)) return;
    G.DetailsAsked = true;
    if (Worker()->RequestDetails && Lib()->RomPath && Lib()->RomPath(G.Selected, Path, sizeof(Path))) Worker()->RequestDetails(Path, G.Token);
}
static void NewPicture(void) { ++G.Version; Cover_SetImage(&G.Image, G.Pixels); G.HasCover = true; }
static void TickMedia(void)
{
    const RomBrowserAsync_t *W = Worker();
    const uint32_t Now = lv_tick_get();
    char Path[320];
    bool Valid = false;
    if (!ShowsCovers() || IsFolder(G.Selected) || !NameRead(G.Selected)) return;
    if (!G.Asked) {
        if (G.Scroll.Direction && Now - G.MovedMs < kRestMs) return;
        G.Asked = true;
        if (!G.Pixels) G.Pixels = malloc(kCoverBytes);
        const bool Cover = G.Pixels && W->RequestArt && W->CopyArtHalf && Lib()->ArtPath && Lib()->ArtPath(G.Selected, Path, sizeof(Path));
        if (Cover) W->RequestArt(Path, G.Token);
        else { G.Resolved = true; G.HasCover = false; G.CoverMs = Now; }
        AskDetails();
    }
    if (!G.Pixels) return;
    if (W->CopyArtHalf && W->CopyArtHalf(G.Token, G.Pixels, &Valid)) {
        G.Resolved = true;
        G.CoverMs = Now;
        if (Valid) NewPicture();
        else G.HasCover = false;
    }
    if (G.Resolved && !G.ClipAsked && !G.Scroll.Direction && Now - G.CoverMs >= kClipMs) {
        G.ClipAsked = true;
        if (W->RequestVideo && W->CopyVideoHalf && Lib()->VideoPath && Lib()->VideoPath(G.Selected, Path, sizeof(Path))) W->RequestVideo(Path, G.Token);
    }
    if (G.ClipAsked && W->CopyVideoHalf && W->CopyVideoHalf(G.Token, G.Pixels, &Valid)) {
        if (Valid) { NewPicture(); G.ClipPlays = true; }
        else if (G.ClipPlays) {
            /* It broke off: the cover again, and not the clip. */
            G.ClipPlays = G.HasCover = false;
            if (Lib()->ArtPath && Lib()->ArtPath(G.Selected, Path, sizeof(Path))) W->RequestArt(Path, G.Token);
        }
    }
}

/* ---- The list ---- */
static void ResetScroll(void) { RomBrowserScroll_Reset(&G.Scroll, HeldScroll()); G.Pressed = 0; }
static void Select(size_t Index)
{
    G.Selected = Index;
    UiList_Select(&G.List, 0);
    G.MovedMs = lv_tick_get();
    ForgetMedia(HasList() && !IsFolder(Index));
    if (HasList() && Lib()->Remember) Lib()->Remember(Index);
}
bool Games_ViewActive(void) { return G.Want.Filter != kRomFilterAll || G.Want.Sort != kRomSortName || G.Want.Query[0]; }
void Games_ClearView(void) { G.Want.Filter = kRomFilterAll; G.Want.Sort = kRomSortName; G.Want.Query[0] = '\0'; }

static void MakeTitle(void)
{
    char Name[64] = "";
    G.Platform = G.Favourites || !Lib()->Place ? kRomPlatformUnknown : Lib()->Place(Name, sizeof(Name));
    const char *System = Cover_SystemName(G.Platform);
    if (G.Favourites) snprintf(G.Title, sizeof(G.Title), "Favourites");
    else if (G.Shown.Query[0]) snprintf(G.Title, sizeof(G.Title), "Find: %s", G.Shown.Query);
    else if (G.Shown.Filter != kRomFilterAll) snprintf(G.Title, sizeof(G.Title), "%s", RomView_FilterName(G.Shown.Filter));
    else if (G.Shown.Sort != kRomSortName) snprintf(G.Title, sizeof(G.Title), "%s", RomView_SortName(G.Shown.Sort));
    else snprintf(G.Title, sizeof(G.Title), "%s", Name[0] ? Name : System[0] ? System : "Games");
}
static const char *CardError(esp_err_t Error)
{
    switch (Error) {
        case ESP_ERR_NOT_FOUND: return "No SD card.";
        case ESP_ERR_TIMEOUT: return "The SD card isn't responding.";
        case ESP_ERR_NO_MEM: return G.Favourites ? "Too many favourites.\nUnstar some in Games." : "Too many games here.\nSplit them into folders.";
        default: return "Couldn't read the SD card.";
    }
}
static bool IsTop(void) { return G.Favourites || !Lib()->AtRoot || Lib()->AtRoot(); }
static void SetList(esp_err_t Error, size_t Count, size_t Selected)
{
    G.NamesAsked = G.Saving = false;
    G.State = Error == ESP_OK ? kGamesList : kGamesError;
    G.Count = Error == ESP_OK ? Count : 0;
    if (Error == ESP_OK) G.Top = IsTop();
    else G.Error = CardError(Error);
    if (Error == ESP_OK) MakeTitle();
    FindSystems();
    ResetScroll();
    Select(Selected < G.Count ? Selected : 0);
}
static void Read(RomBrowserAction_t Action, size_t Index)
{
    ForgetMedia(false);
    ResetScroll();
    Games_ClearView();   /* the data source drops its own too */
    G.Shown.Filter = G.Want.Filter; G.Shown.Sort = G.Want.Sort; G.Shown.Query[0] = '\0';
    G.Note = NULL;
    G.Saving = G.NamesAsked = G.Resetting = false;
    G.State = kGamesReading;
    G.ReadingMs = lv_tick_get();
    if (Action == kRomActionEnter) G.Top = false;
    const esp_err_t Error = Worker()->Begin ? Worker()->Begin(Action, Index) : ESP_ERR_NOT_SUPPORTED;
    if (Error != ESP_OK) SetList(Error, 0, 0);
}
static void ReadAgain(void) { Read(G.Favourites ? kRomActionOpenFavorites : kRomActionOpen, 0); }

static void ViewResult(esp_err_t Error, size_t Count, size_t Selected)
{
    bool Taken;
    if (Lib()->TakeNames) (void)Lib()->TakeNames(&Taken);   /* the names read for this view */
    if (Error != ESP_OK && !G.Resetting) {
        /* The data source is back on the whole folder: fetch that. What was typed stays
         * in Find, so that the next key tries again. */
        G.Note = Error == ESP_ERR_NO_MEM ? "Not enough memory." : "Something went wrong.";
        G.Resetting = true;
        G.Shown.Filter = kRomFilterAll; G.Shown.Sort = kRomSortName; G.Shown.Query[0] = '\0';
        const esp_err_t Again = Worker()->BeginView(kRomFilterAll, kRomSortName, "", G.Selected);
        if (Again != ESP_OK) SetList(Again, 0, 0);
        return;
    }
    if (!G.Resetting) G.Shown = G.Want;
    else if (!G.FindOpen) Games_ClearView();
    G.Resetting = false;
    SetList(Error, Count, Selected);
}
void Games_ApplyView(void)
{
    G.Note = NULL;
    if (!Worker()->BeginView) return;
    ForgetMedia(false);
    G.Resetting = G.NamesAsked = false;
    G.State = kGamesReading;
    G.ReadingMs = lv_tick_get();
    const esp_err_t Error = Worker()->BeginView(G.Want.Filter, G.Want.Sort, G.Want.Query, G.Selected);
    if (Error != ESP_OK) ViewResult(Error, 0, 0);
}
static void StarResult(esp_err_t Error)
{
    G.Saving = G.NamesAsked = false;
    if (Error != ESP_OK) G.Note = "Couldn't save the star";
    LibraryCounts_Want();
}
void Games_ToggleStar(void)
{
    if (!Games_CanStar() || G.Saving || !Worker()->Begin) return;
    /* The job drops what was still being read for this game. */
    ForgetMedia(true);
    G.Note = NULL;
    const esp_err_t Error = Worker()->Begin(kRomActionFavorite, G.Selected);
    if (Error == ESP_OK) G.Saving = true;
    else StarResult(Error);
}
void Games_Poll(void)
{
    RomBrowserJobResult_t Job;
    if (!Worker()->Poll || !Worker()->Poll(&Job)) return;
    if (Job.Action == kRomActionView) ViewResult(Job.Error, Job.Count, Job.Selected);
    else if (Job.Action == kRomActionFavorite) StarResult(Job.Error);
    else if (G.State == kGamesReading) {
        SetList(Job.Error, Job.Count, Job.Selected);
        G.Top = IsTop();   /* after an error too: going up may have failed at the systems, where B leaves */
    }
}
/* Big folders: puts newly read names on the list, and asks for the next ones before
 * scrolling reaches them. */
static void TickNames(void)
{
    if (!Lib()->LoadNames || !Lib()->TakeNames || !Lib()->NamesWanted || !Worker()->RequestNames || G.Saving) return;
    bool Taken = false;
    const esp_err_t Error = Lib()->TakeNames(&Taken);
    if (Error != ESP_OK) { SetList(Error, 0, 0); return; }
    if (Taken) { G.NamesAsked = false; if (Lib()->Remember) Lib()->Remember(G.Selected); }
    if (G.NamesAsked || !Lib()->NamesWanted(G.Selected)) return;
    G.NamesAsked = true;
    Worker()->RequestNames(G.Selected);
}
static void TickScroll(void)
{
    const RomBrowserScrollStep_t Step = RomBrowserScroll_Update(&G.Scroll, (uint64_t)esp_timer_get_time() / 1000u, HeldScroll(), G.Pressed);
    G.Pressed = 0;
    if (!Step.Steps) return;
    const size_t Row = RowOf(G.Selected), Last = G.Count - 1, By = (size_t)(Step.Steps < 0 ? -Step.Steps : Step.Steps);
    size_t Next;
    if (Step.Steps < 0) Next = Step.Wrap && !Row ? Last : By > Row ? 0 : Row - By;
    else Next = Step.Wrap && Row == Last ? 0 : By > Last - Row ? Last : Row + By;
    if (Next != Row) Select(IndexOf(Next));
}

/* ---- The screens ---- */
static void OpenList(bool Favourites)
{
    G.Favourites = Favourites;
    G.Top = true;
    G.Count = G.NumSystems = 0;
    G.Platform = kRomPlatformUnknown;
    snprintf(G.Title, sizeof(G.Title), "%s", Favourites ? "Favourites" : "Games");
    LibraryCounts_Want();
    if (RomBrowserUI_Blocked()) G.State = kGamesIdle;
    else Read(Favourites ? kRomActionOpenFavorites : kRomActionOpenTop, 0);
}
static void GamesOpen(void) { OpenList(false); }
static void FavouritesOpen(void) { OpenList(true); }
static void LetGo(void)
{
    FreeMedia();
    if (G.State != kGamesIdle && Worker()->Cancel) Worker()->Cancel();
    G.State = kGamesIdle;
    G.Saving = false;
}
static void TickStart(void);
static void GamesTick(void)
{
    if (RomBrowserUI_Blocked()) { LetGo(); return; }
    if (G.State == kGamesIdle) ReadAgain();
    Games_Poll();
    if (G.NumSystems || G.Favourites) LibraryCounts_Tick();
    if (!HasList()) return;
    TickNames();
    if (HasList()) TickScroll();
    if (HasList()) TickMedia();
    if (HasList()) TickStart();
}

static const char *TitleOf(size_t Index);
static void StartGame_Open(size_t Index, const char *Title, const RomDetails_t *D);
/* A on a game: with an auto save, ask how to start; else start it. */
static void StartSelected(void)
{
    if (G.HasDetails && G.Details.Auto) { StartGame_Open(G.Selected, TitleOf(G.Selected), &G.Details); return; }
    char Title[128];
    snprintf(Title, sizeof(Title), "%s", TitleOf(G.Selected));
    FreeMedia();
    LoadingUI_Start(G.Selected, Title);
}
static void TickStart(void)
{
    if (Worker()->CopyDetails && Worker()->CopyDetails(G.Token, &G.Details)) G.HasDetails = true;
    if (!G.StartWaiting) return;
    if (!G.HasDetails && lv_tick_get() - G.StartSinceMs < kStartWaitMs) return;
    G.StartWaiting = false;   /* the details came, or start without them */
    StartSelected();
}

static const char *TitleOf(size_t Index)
{
    static char Title[256];
    if (!NameRead(Index)) return "...";
    RomTitle_Show(Lib()->NameAt(Index), IsFolder(Index), Title, sizeof(Title));
    return Title;
}
static void GetGameRow(unsigned Row, UiRow_t *Out)
{
    static char Number[16];
    const size_t Index = IndexOf(Row);
    if (Row < G.NumSystems) {
        const RomPlatform_t P = Lib()->FolderPlatform(Index);
        *Out = (UiRow_t){.Name = Cover_SystemName(P), .Value = LibraryCounts()->Known[P] ? LibraryCounts_Text(LibraryCounts()->Games[P], Number) : NULL};
        return;
    }
    const bool Folder = IsFolder(Index);
    *Out = (UiRow_t){.Name = TitleOf(Index), .Arrow = Folder, .Star = !Folder && Lib()->IsFavorite && Lib()->IsFavorite(Index)};
}
static void PaintDetails(UiPaint_t *P)
{
    const bool Folder = IsFolder(G.Selected);
    char Text[64], A[16], B[16];
    int Y = 18;
    const RomPlatform_t Platform = Folder || !Lib()->GamePlatform ? G.Platform : Lib()->GamePlatform(G.Selected);
    Cover_Paint(P, kGamesCoverX, kGamesCoverY, G.HasCover && !Folder ? &G.Image : NULL, G.Version, Platform);
    snprintf(Text, sizeof(Text), "%s of %s", LibraryCounts_Text((uint32_t)RowOf(G.Selected) + 1, A), LibraryCounts_Text((uint32_t)G.Count, B));
    UiPaint_Text(P, kDetailX, Y, kDetailW, Text, false, P->Muted);
    if (Folder) {
        const char *Rest = UiPaint_Break(TitleOf(G.Selected), kDetailW, false, Text, sizeof(Text));
        UiPaint_Text(P, kDetailX, Y += 12, kDetailW, Text, false, P->Accent);
        if (Rest) UiPaint_Text(P, kDetailX, Y + 11, kDetailW, Rest, false, P->Accent);
        return;
    }
    if (G.Favourites) UiPaint_Text(P, kDetailX, Y += 12, kDetailW, Cover_SystemName(Platform), false, P->Muted);
    if (!G.HasDetails) return;
    if (G.Details.Plays && !G.Favourites) {
        if (G.Details.Plays == 1) snprintf(Text, sizeof(Text), "Played once");
        else snprintf(Text, sizeof(Text), "Played %lu times", (unsigned long)G.Details.Plays);
        UiPaint_Text(P, kDetailX, Y += 12, kDetailW, Text, false, P->Muted);
    }
    if (G.Details.Save) UiPaint_Text(P, kDetailX, Y += 12, kDetailW, "Save file", false, P->Accent);
    if (G.Details.Cheats.Available) UiPaint_Text(P, kDetailX, Y += 12, kDetailW, G.Details.Cheats.Enabled ? "Cheats on" : "Cheats", false, P->Accent);
}
static bool CanFind(void) { return !G.Top && !G.Favourites && Lib()->SetView; }
static void PaintHints(UiPaint_t *P)
{
    const UiHint_t Back = {"B", !G.Top && !RomBrowserUI_Blocked() ? "Back" : HomeUI_GameRunning() ? "Back to game" : "Home"};
    UiHint_t H[3];
    unsigned N = 0;
    if (G.Note && G.State == kGamesList) H[N++] = (UiHint_t){NULL, G.Note};
    else if (HasList() && IsFolder(G.Selected)) {
        H[N++] = (UiHint_t){"A", "Open"};
        H[N++] = Back;
        if (CanFind()) H[N++] = (UiHint_t){"St", "Find"};
    } else if (HasList()) {
        H[N++] = (UiHint_t){"A", "Play"};
        if (Lib()->Cheats) H[N++] = (UiHint_t){"Se", "Cheats"};
        if (G.Favourites) H[N++] = (UiHint_t){"St", Lib()->IsFavorite && Lib()->IsFavorite(G.Selected) ? "Unstar" : "Star"};
        else if (CanFind()) H[N++] = (UiHint_t){"St", "Find"};
    } else if (G.State == kGamesList && Games_ViewActive()) {
        H[N++] = (UiHint_t){"St", "Find"};
        H[N++] = (UiHint_t){"B", "Clear"};
    } else {
        if (G.State == kGamesError || (G.State == kGamesList && G.Top && !G.Favourites)) H[N++] = (UiHint_t){"A", "Try again"};
        H[N++] = Back;
    }
    UiPaint_Hints(P, H, N);
}
static void GamesPaint(UiPaint_t *P)
{
    const char *Blocked = RomBrowserUI_Blocked();
    UiPaint_Title(P, G.Title, G.Top || Blocked);   /* then Left and Right change menu in a folder too */
    if (Blocked) UiPaint_Note(P, 30, Blocked);
    else if (G.State == kGamesError) UiPaint_Note(P, 30, G.Error);
    else if (G.State != kGamesList) { if (P->NowMs - G.ReadingMs >= kSayReadingMs) UiPaint_Note(P, 30, "Reading games..."); }
    else if (!G.Count) UiPaint_Note(P, 30, G.Favourites ? "No favourites yet.\n\nPress Start on a game and\nturn Favourite on." :
                                           Games_ViewActive() ? "No games match." : G.Top ? "No games on the SD card." : "No games in this folder.");
    else if (ShowsCovers()) {
        PaintDetails(P);
        UiPaint_List(P, kNamesY, kNameH, kNames, (unsigned)G.Count, (unsigned)RowOf(G.Selected), G.List.SinceMs, GetGameRow);
    } else UiPaint_List(P, kUiListY, kUiRowH, kUiRows, (unsigned)G.Count, (unsigned)RowOf(G.Selected), G.List.SinceMs, GetGameRow);
    PaintHints(P);
}

static void Letter(int Direction)
{
    size_t Target = G.Selected;
    if (!Lib()->JumpLetter || !Lib()->JumpLetter(&Target, Direction)) Target = RomBrowserScroll_JumpLetter(G.Count, G.Selected, Direction, Lib()->NameAt, Lib()->IsDirectory);
    if (Target == G.Selected) return;
    ResetScroll();
    Select(Target);
}
/* ---- A on a game with an auto save: carry on from it, or start with the game's own save ---- */
static struct { UiList_t List; size_t Index; char Title[128], Time[16]; } SG;
enum { kStartAuto, kStartGameSave, kStartRows };
static void StartGame_Open(size_t Index, const char *Title, const RomDetails_t *D)
{
    SG.Index = Index;
    snprintf(SG.Title, sizeof(SG.Title), "%s", Title);
    const unsigned Minutes = (unsigned)(D->AutoSeconds / 60);
    SG.Time[0] = '\0';
    if (D->AutoTimed && Minutes >= 60) snprintf(SG.Time, sizeof(SG.Time), "%uh %02um", Minutes / 60, Minutes % 60);
    else if (D->AutoTimed) snprintf(SG.Time, sizeof(SG.Time), "%um", Minutes);
    UiNav_Push(&StartGameUI);
}
static void StartOpen(void) { UiList_Select(&SG.List, kStartAuto); }
static void GetStartRow(unsigned Index, UiRow_t *Row)
{
    *Row = Index == kStartAuto ? (UiRow_t){.Name = "Auto save", .Value = SG.Time[0] ? SG.Time : NULL}
                               : (UiRow_t){.Name = "Game save"};
}
static void StartPaint(UiPaint_t *P)
{
    static const UiHint_t Hints[] = {{"A", "Play"}, {"B", "Back"}};
    UiPaint_Title(P, SG.Title, false);
    UiPaint_List(P, kGlassListY, kGlassRowH, kStartRows, kStartRows, SG.List.Selected, SG.List.SinceMs, GetStartRow);
    UiPaint_Note(P, kGlassNoteY, SG.List.Selected == kStartAuto ? "Where you left off." : "Starts the game with its\nown save.");
    UiPaint_Hints(P, Hints, 2);
}
static bool StartButton(Button_t B)
{
    if (UiList_Move(&SG.List, B, kStartRows)) return true;
    if (B != kButton_A) return false;
    FreeMedia();
    if (SG.List.Selected == kStartAuto) LoadingUI_StartAuto(SG.Index, SG.Title);
    else LoadingUI_Start(SG.Index, SG.Title);
    return true;
}
const UiScreen_t StartGameUI = {.StockAccent = kMenuAccent_Games, .Open = StartOpen, .Paint = StartPaint, .Button = StartButton};

static void ListButton(Button_t B)
{
    const bool Folder = IsFolder(G.Selected), Game = !Folder && NameRead(G.Selected);
    switch (B) {
        case kButton_Up: case kButton_Down: G.Pressed |= B == kButton_Up ? kScrollUp : kScrollDown; break;
        case kButton_Left: case kButton_Right: Letter(B == kButton_Right ? 1 : -1); break;
        case kButton_A:
            if (Folder) Read(kRomActionEnter, G.Selected);
            else if (Game && G.HasDetails) StartSelected();
            else if (Game && !G.StartWaiting) { AskDetails(); G.StartWaiting = true; G.StartSinceMs = lv_tick_get(); }
            break;
        case kButton_Select: if (Game && Lib()->Cheats) { FreeMedia(); CheatsUI_Open(G.Selected); } break;
        case kButton_Start:
            if (G.Favourites) Games_ToggleStar();
            else if (CanFind() && (Folder || Game)) { FreeMedia(); UiNav_Push(&FindUI); }
            break;
        default: break;
    }
}
static bool GamesButton(Button_t B)
{
    G.Note = NULL;
    if (B != kButton_A) G.StartWaiting = false;   /* another button: forget the early A */
    if (RomBrowserUI_Blocked()) return false;
    /* Leaving would drop the star that is being written. */
    if (G.Saving) { if (B == kButton_Up || B == kButton_Down) ListButton(B); return true; }
    if (G.Top && (B == kButton_B || B == kButton_Left || B == kButton_Right)) return false;
    if (G.State == kGamesReading || G.State == kGamesIdle) return true;
    if (B == kButton_B) {
        if (G.State == kGamesList && !G.Count && Games_ViewActive()) { Games_ClearView(); Games_ApplyView(); }
        else Read(kRomActionParent, 0);
    } else if (HasList()) ListButton(B);
    else if (B == kButton_Start && G.State == kGamesList && CanFind()) UiNav_Push(&FindUI);
    else if (B == kButton_A && (G.State == kGamesError || (G.Top && !G.Favourites))) ReadAgain();
    return true;
}
const UiScreen_t GamesUI = {.StockAccent = kMenuAccent_Games, .Open = GamesOpen, .Close = LetGo, .Tick = GamesTick, .Paint = GamesPaint, .Button = GamesButton, .OwnRepeat = true};
const UiScreen_t FavouritesUI = {.StockAccent = kMenuAccent_Games, .Open = FavouritesOpen, .Close = LetGo, .Tick = GamesTick, .Paint = GamesPaint, .Button = GamesButton, .OwnRepeat = true};
