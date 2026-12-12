#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif
#include "home_ui.h"

#include "legacy_ui.h"
#include "menu_theme.h"
#include "pc_backup_mode.h"
#include "wifi_files_ui.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    kCoverW = 64, kCoverH = 46,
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
} H;

const char *HomeUI_SystemName(RomPlatform_t Platform)
{
    static const char *const kNames[] = {"", "Game Boy", "Game Boy Color", "Game Gear", "Master System", "NES", "Atari Lynx", "SG-1000", "Cartridge"};
    return (unsigned)Platform < sizeof(kNames) / sizeof(kNames[0]) ? kNames[Platform] : "";
}

static bool Ask(bool (*Fn)(void)) { return Fn && Fn(); }
bool HomeUI_GameRunning(void)
{
    const RomBrowserDataSource_t *S = RomBrowserUI_GetSource();
    return Ask(S->Running) || Ask(S->CartridgePlaying);
}
const UiScreen_t *HomeUI_Pick(void) { return Ask(RomBrowserUI_GetSource()->CartridgePlaying) ? &CartridgeUI : &HomeUI; }

void HomeUI_StartLastGame(bool Auto)
{
    UiNav_GoMain(kUiMain_Games);
    RomBrowserUI_RequestContinue(Auto);   /* after the change of screen, which drops older requests */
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
static bool CardInUse(void)
{
#ifdef CONFIG_CHROMAGIC_WIFI_FILES
    if (WifiFilesUI_IsBusy()) return true;
#endif
    return PCBackupMode_GetState() == kPCBackupModeState_On;
}
static void HomeTick(void)
{
    const RomBrowserDataSource_t *S = RomBrowserUI_GetSource();
    const RomBrowserAsync_t *A = RomBrowserUI_GetAsync();
    if (!H.HasLast || H.Shown || !A->RequestArt || !A->CopyArtHalf || !S->LastGameArt) return;
    if (CardInUse()) { ForgetCover(); return; }
    if (!H.Asked) {
        char Path[320];
        H.Asked = true;
        const bool Found = S->LastGameArt(Path, sizeof(Path), &H.Platform);
        if (Found && !H.Pixels) H.Pixels = malloc(kCoverW * kCoverH * sizeof(*H.Pixels));
        if (Found && H.Pixels) A->RequestArt(Path, ++H.Token);
    }
    bool Valid = false;
    if (!H.Pixels || !A->CopyArtHalf(H.Token, H.Pixels, &Valid) || !Valid) return;
    H.Image = (lv_img_dsc_t){.header = {.cf = LV_IMG_CF_TRUE_COLOR, .w = kCoverW, .h = kCoverH},
                             .data_size = kCoverW * kCoverH * sizeof(*H.Pixels), .data = (const uint8_t *)H.Pixels};
    lv_img_cache_invalidate_src(&H.Image);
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
    UiList_Select(&H.List, 0);
}
static void HomeClose(void)
{
    ForgetCover();
    free(H.Pixels);
    H.Pixels = NULL;
    /* The worker lets go of its full-size picture too. */
    if (RomBrowserUI_GetAsync()->Cancel) RomBrowserUI_GetAsync()->Cancel();
}

/* Up to two lines, broken at a space. The second may still be too long. */
static const char *Break(const char *Text, int W, bool Bold, char First[64])
{
    snprintf(First, 64, "%s", Text);
    while (UiPaint_Width(First, Bold) > W) {
        char *Space = strrchr(First, ' ');
        if (!Space) { snprintf(First, 64, "%s", Text); return NULL; }
        *Space = '\0';
    }
    const char *Rest = Text + strlen(First);
    return *Rest ? Rest + 1 : NULL;
}
static void PaintCover(UiPaint_t *P)
{
    if (H.Shown) { UiPaint_Image(P, kCoverX, kCoverY, &H.Image, H.Token); return; }
    char First[64];
    const char *Rest = Break(HomeUI_SystemName(H.Platform), kCoverW - 8, false, First);
    UiPaint_Rect(P, kCoverX, kCoverY, kCoverW, kCoverH, MenuTheme_Grey(0x20));
    const int W = UiPaint_Width(First, false), Y = kCoverY + (Rest ? 14 : 20);
    UiPaint_Text(P, kCoverX + (kCoverW - W) / 2, Y, kCoverW, First, false, P->Muted);
    if (Rest) UiPaint_Text(P, kCoverX + (kCoverW - UiPaint_Width(Rest, false)) / 2, Y + 11, kCoverW, Rest, false, P->Muted);
}
static void PaintCard(UiPaint_t *P, bool Selected)
{
    if (Selected) UiPaint_Bar(P, kUiListX, kCardY, kUiListW, kCardH, P->Selected);
    PaintCover(P);
    const lv_color_t Ink = Selected ? P->Panel : P->Text, Small = Selected ? P->Panel : P->Accent;
    char First[64];
    const char *Rest = Break(H.Title, kTextW, Selected, First);
    UiPaint_Text(P, kTextX, kCardY + 6, kTextW, "Continue", false, Small);
    if (Selected && !Rest) UiPaint_Scroll(P, kTextX, kCardY + 18, kTextW, First, true, Ink, H.List.SinceMs);
    else UiPaint_Text(P, kTextX, kCardY + 18, kTextW, First, Selected, Ink);
    if (Rest && Selected) UiPaint_Scroll(P, kTextX, kCardY + 28, kTextW, Rest, true, Ink, H.List.SinceMs);
    else if (Rest) UiPaint_Text(P, kTextX, kCardY + 28, kTextW, Rest, false, Ink);
    UiPaint_Text(P, kTextX, kCardY + 41, kTextW + 2, HomeUI_SystemName(H.Platform), false, Small);
}

static const struct { const char *Name; unsigned Main; } kHomeRows[] = {{"Games", kUiMain_Games}, {"Settings", kUiMain_Settings}};
enum { kNumHomeRows = sizeof(kHomeRows) / sizeof(kHomeRows[0]) };
static void GetHomeRow(unsigned Index, UiRow_t *Row) { *Row = (UiRow_t){.Name = kHomeRows[Index].Name}; }
static bool OnCard(void) { return H.HasLast && !H.List.Selected; }

static void HomePaint(UiPaint_t *P)
{
    static const UiHint_t CardHints[] = {{"A", "Continue"}, {"St", "From slot A"}}, RowHints[] = {{"A", "Open"}};
    const unsigned Card = H.HasLast ? 1 : 0;
    UiPaint_Title(P, "Halcyon", true);
    if (Card) PaintCard(P, OnCard());
    UiPaint_List(P, Card ? 76 : kUiListY + 2, kUiRowH, kNumHomeRows, kNumHomeRows, H.List.Selected - Card, H.List.SinceMs, GetHomeRow);
    if (OnCard()) UiPaint_Hints(P, CardHints, H.HasAuto ? 2 : 1);
    else UiPaint_Hints(P, RowHints, 1);
}
static bool HomeButton(Button_t B)
{
    const unsigned Card = H.HasLast ? 1 : 0;
    if (UiList_Move(&H.List, B, kNumHomeRows + Card)) return true;
    if (OnCard() && (B == kButton_A || (B == kButton_Start && H.HasAuto))) HomeUI_StartLastGame(B == kButton_Start);
    else if (B == kButton_A) UiNav_GoMain(kHomeRows[H.List.Selected - Card].Main);
    else return false;
    return true;
}
const UiScreen_t HomeUI = {.StockAccent = kMenuAccent_Games, .Open = HomeOpen, .Close = HomeClose, .Tick = HomeTick, .Paint = HomePaint, .Button = HomeButton};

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
    else if (H.List.Selected == kCartBackup) UiNav_Push(&LegacyUI_CartBackup);
    else if (H.HasLast) HomeUI_StartLastGame(false);
    return true;
}
static bool CartGlass(void) { return true; }
const UiScreen_t CartridgeUI = {.StockAccent = kMenuAccent_Games, .Open = CartOpen, .Paint = CartPaint, .Button = CartButton, .Glass = CartGlass};
