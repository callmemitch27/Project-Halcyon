#include "home_ui.h"

#include "cover.h"
#include "cart_backup_ui.h"
#include "library_counts.h"
#include "loading_ui.h"
#include "menu_theme.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    kCardY = 16, kCardH = 56, kCoverX = 9, kCoverY = kCardY + 5, kTextX = 79, kTextW = 73,
    kGlassY = 19, kGlassRowH = 17,
};

static struct {
    char Title[64];
    bool HasLast, HasAuto;     /* HasAuto: slot A holds where it was left */
    RomPlatform_t Platform;
    uint16_t *Pixels;          /* the cover, while Home shows */
    lv_img_dsc_t Image;
    uint32_t Token;
    bool Asked, Shown;
    UiList_t List;             /* row 0 is the card, with a last game */
    bool CartRow;              /* "Play cartridge", while the cartridge waits */
    char CartTitle[24];
} H;

static bool Ask(bool (*Fn)(void)) { return Fn && Fn(); }
bool HomeUI_GameRunning(void)
{
    const RomBrowserDataSource_t *S = RomBrowserUI_GetSource();
    return Ask(S->Running) || Ask(S->CartridgePlaying);
}
/* At power-on with a cartridge in and Start-up Home, the menu is Home: Continue is
 * still the last game played, and the cartridge is a row. Once the cartridge has been
 * played, its own menu (Resume first) takes over. */
static bool CartWaiting(void) { return Ask(RomBrowserUI_GetSource()->CartridgeWaiting); }
const UiScreen_t *HomeUI_Pick(void)
{
    return Ask(RomBrowserUI_GetSource()->CartridgePlaying) && !CartWaiting() ? &CartridgeUI : &HomeUI;
}

static void ReadLastGame(void)
{
    const RomBrowserDataSource_t *S = RomBrowserUI_GetSource();
    H.HasLast = H.HasAuto = false;
    H.Title[0] = '\0';
    if (S->LastGame) H.HasLast = S->LastGame(H.Title, sizeof(H.Title), NULL, &H.HasAuto);
}

/* ---- The cover ---- */
static void ForgetCover(void)
{
    const RomBrowserAsync_t *A = RomBrowserUI_GetAsync();
    if (H.Asked && A->RequestArt) A->RequestArt(NULL, ++H.Token);
    H.Asked = H.Shown = false;
}
/* For the game itself; the next tick here asks again. */
static void FreeCover(void)
{
    ForgetCover();
    free(H.Pixels);
    H.Pixels = NULL;
    /* The worker lets go of its full-size picture too. */
    if (RomBrowserUI_GetAsync()->Cancel) RomBrowserUI_GetAsync()->Cancel();
}
static void HomeTick(void)
{
    const RomBrowserDataSource_t *S = RomBrowserUI_GetSource();
    const RomBrowserAsync_t *A = RomBrowserUI_GetAsync();
    LibraryCounts_Tick();
    if (!H.HasLast || H.Shown || !A->RequestArt || !A->CopyArtHalf || !S->LastGameArt) return;
    if (RomBrowserUI_Blocked()) { ForgetCover(); return; }
    if (!H.Asked) {
        char Path[320];
        H.Asked = true;
        const bool Found = S->LastGameArt(Path, sizeof(Path), &H.Platform);
        if (Found && !H.Pixels) H.Pixels = malloc(kCoverBytes);
        if (Found && H.Pixels) A->RequestArt(Path, ++H.Token);
    }
    bool Valid = false;
    if (!H.Pixels || !A->CopyArtHalf(H.Token, H.Pixels, &Valid) || !Valid) return;
    Cover_SetImage(&H.Image, H.Pixels);
    H.Shown = true;
}

/* ---- Home ---- */
static void HomeOpen(void)
{
    char Path[320];
    ReadLastGame();
    H.Platform = kRomPlatformUnknown;
    if (H.HasLast && RomBrowserUI_GetSource()->LastGameArt) (void)RomBrowserUI_GetSource()->LastGameArt(Path, sizeof(Path), &H.Platform);
    H.Token |= 0x80000000u;   /* apart from the Games screen's own requests */
    const RomBrowserDataSource_t *S = RomBrowserUI_GetSource();
    H.CartRow = Ask(S->CartridgePlaying) && CartWaiting();
    if (!H.CartRow || !S->CartridgeTitle || !S->CartridgeTitle(H.CartTitle, sizeof(H.CartTitle))) H.CartTitle[0] = '\0';
    LibraryCounts_Want();
    UiList_Select(&H.List, 0);
}
static void PaintCard(UiPaint_t *P, bool Selected)
{
    if (Selected) UiPaint_Bar(P, kUiListX, kCardY, kUiListW, kCardH, P->Selected);
    Cover_Paint(P, kCoverX, kCoverY, H.Shown ? &H.Image : NULL, H.Token, H.Platform);
    const lv_color_t Ink = Selected ? P->Panel : P->Text, Small = Selected ? P->Panel : P->Accent;
    char First[64];
    const char *Rest = UiPaint_Break(H.Title, kTextW, Selected, First, sizeof(First));
    UiPaint_Text(P, kTextX, kCardY + 6, kTextW, "Continue", false, Small);
    if (Selected && !Rest) UiPaint_Scroll(P, kTextX, kCardY + 18, kTextW, First, true, Ink, H.List.SinceMs);
    else UiPaint_Text(P, kTextX, kCardY + 18, kTextW, First, Selected, Ink);
    if (Rest && Selected) UiPaint_Scroll(P, kTextX, kCardY + 28, kTextW, Rest, true, Ink, H.List.SinceMs);
    else if (Rest) UiPaint_Text(P, kTextX, kCardY + 28, kTextW, Rest, false, Ink);
    UiPaint_Text(P, kTextX, kCardY + 41, kTextW + 2, Cover_SystemName(H.Platform), false, Small);
}

static const struct { const char *Name; unsigned Main; } kHomeRows[] = {{"Games", kUiMain_Games}, {"Favourites", kUiMain_Favourites}, {"Settings", kUiMain_Settings}};
enum { kNumHomeRows = sizeof(kHomeRows) / sizeof(kHomeRows[0]) };
static unsigned Rows(void) { return kNumHomeRows + (H.CartRow ? 1 : 0); }
static void GetHomeRow(unsigned Index, UiRow_t *Row)
{
    static char Number[16];
    Number[0] = '\0';
    if (H.CartRow && Index-- == 0) { *Row = (UiRow_t){.Name = "Play cartridge", .Value = H.CartTitle}; return; }
    if (kHomeRows[Index].Main == kUiMain_Games) LibraryCounts_Total(Number);
    else if (kHomeRows[Index].Main == kUiMain_Favourites && LibraryCounts()->Favorites) (void)LibraryCounts_Text(LibraryCounts()->Favorites, Number);
    *Row = (UiRow_t){.Name = kHomeRows[Index].Name, .Value = Number};
}
static bool OnCard(void) { return H.HasLast && !H.List.Selected; }
static bool OnCartRow(void) { return H.CartRow && H.List.Selected == (H.HasLast ? 1u : 0u); }

static void HomePaint(UiPaint_t *P)
{
    static const UiHint_t CardHints[] = {{"A", "Continue"}, {"St", "Auto save"}}, RowHints[] = {{"A", "Open"}}, CartHints[] = {{"A", "Play"}};
    const unsigned Card = H.HasLast ? 1 : 0;
    UiPaint_Title(P, "Halcyon", true);
    if (Card) PaintCard(P, OnCard());
    UiPaint_List(P, Card ? 76 : kUiListY + 2, kUiRowH, Rows(), Rows(), H.List.Selected - Card, H.List.SinceMs, GetHomeRow);
    if (OnCard()) UiPaint_Hints(P, CardHints, H.HasAuto ? 2 : 1);
    else UiPaint_Hints(P, OnCartRow() ? CartHints : RowHints, 1);
}
static bool HomeButton(Button_t B)
{
    const unsigned Card = H.HasLast ? 1 : 0;
    if (UiList_Move(&H.List, B, Rows() + Card)) return true;
    if (OnCard() && (B == kButton_A || (B == kButton_Start && H.HasAuto))) { FreeCover(); LoadingUI_Continue(B == kButton_Start, H.Title); }
    else if (OnCartRow() && B == kButton_A) RomBrowserUI_Resume();   /* the cartridge runs under the menu */
    else if (B == kButton_A) UiNav_GoMain(kHomeRows[H.List.Selected - Card - (H.CartRow ? 1 : 0)].Main);
    else return false;
    return true;
}
const UiScreen_t HomeUI = {.StockAccent = kMenuAccent_Games, .Open = HomeOpen, .Close = FreeCover, .Tick = HomeTick, .Paint = HomePaint, .Button = HomeButton};

/* ---- While a cartridge plays ---- */
enum { kCartResume, kCartLast, kCartBackup, kCartRows };
static void CartOpen(void) { ReadLastGame(); UiList_Select(&H.List, kCartResume); }
static void GetCartRow(unsigned Index, UiRow_t *Row)
{
    static const char *const kNames[kCartRows] = {"Resume", "Last game", "Cartridge backup"};
    *Row = (UiRow_t){.Name = kNames[Index]};
    if (Index == kCartLast) { Row->Value = H.HasLast ? H.Title : "None"; Row->Disabled = !H.HasLast; }
}
static void CartPaint(UiPaint_t *P)
{
    static const UiHint_t Hints[] = {{"A", "Select"}, {"B", "Back to game"}};
    UiPaint_Title(P, "Cartridge", true);
    UiPaint_List(P, kGlassY, kGlassRowH, kCartRows, kCartRows, H.List.Selected, H.List.SinceMs, GetCartRow);
    UiPaint_Hints(P, Hints, 2);
}
static bool CartButton(Button_t B)
{
    if (UiList_Move(&H.List, B, kCartRows)) return true;
    if (B != kButton_A) return false;
    if (H.List.Selected == kCartResume) RomBrowserUI_Resume();
    else if (H.List.Selected == kCartBackup) UiNav_Push(&CartBackupUI);
    else if (H.HasLast) LoadingUI_Continue(false, H.Title);
    return true;
}
static bool CartGlass(void) { return true; }
const UiScreen_t CartridgeUI = {.StockAccent = kMenuAccent_Games, .Open = CartOpen, .Paint = CartPaint, .Button = CartButton, .Glass = CartGlass};
