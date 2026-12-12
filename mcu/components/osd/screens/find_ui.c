#include "find_ui.h"

#include "games_state.h"
#include "menu_theme.h"

#include <stdio.h>
#include <string.h>

enum { kFindSearch, kFindShow, kFindSort, kFindStar, kFindClear, kFindRows };
/* "_" types a space, "<" deletes, and "OK", two keys wide, is done. */
enum { kKeyRows = 4, kKeyCols = 10, kKeyX = 5, kKeyY = 42, kKeyW = 15, kKeyH = 16 };
static const char *const kKeys[kKeyRows][kKeyCols] = {
    {"A","B","C","D","E","F","G","H","I","J"},
    {"K","L","M","N","O","P","Q","R","S","T"},
    {"U","V","W","X","Y","Z","0","1","2","3"},
    {"4","5","6","7","8","9","_","<","OK","OK"},
};
static struct {
    UiList_t List;
    bool Typing, CanStar, Starred;   /* the last two as last seen: not while the worker reads */
    unsigned KeyRow, KeyCol;
} F;

static bool Busy(void) { return G.State == kGamesReading || G.Saving; }
static void FindOpen(void)
{
    F.Typing = F.CanStar = false;
    G.FindOpen = true;
    G.Note = NULL;
    UiList_Select(&F.List, kFindSearch);
}
static void FindClose(void)
{
    G.FindOpen = false;
    G.Note = NULL;
    /* What could not be done goes. A read still running settles it when it ends. */
    if (G.State != kGamesReading) G.Want = G.Shown;
    RomBrowserScroll_Reset(&G.Scroll, HeldScroll());
    G.Pressed = 0;
}
static void FindTick(void)
{
    if (RomBrowserUI_Blocked()) { UiNav_Back(); return; }   /* the list says why */
    Games_Poll();
    if (Busy()) return;
    F.CanStar = Games_CanStar();
    F.Starred = F.CanStar && RomBrowserUI_GetSource()->IsFavorite && RomBrowserUI_GetSource()->IsFavorite(G.Selected);
}

static void GetFindRow(unsigned Index, UiRow_t *Row)
{
    static const char *const kNames[kFindRows] = {"Search", "Show", "Sort by", "Favourite", "Clear all"};
    *Row = (UiRow_t){.Name = kNames[Index]};
    switch (Index) {
        case kFindSearch: Row->Value = G.Want.Query[0] ? G.Want.Query : "Type..."; break;
        case kFindShow: Row->Value = RomView_FilterName(G.Want.Filter); break;
        case kFindSort: Row->Value = RomView_SortName(G.Want.Sort); break;
        case kFindStar: Row->Disabled = !F.CanStar; Row->Value = !F.CanStar ? NULL : F.Starred ? "On" : "Off"; break;
        default: break;
    }
}
static void PaintKeys(UiPaint_t *P)
{
    char Line[kRomQuerySize + 1];
    snprintf(Line, sizeof(Line), "%s_", G.Want.Query);
    const char *End = Line;   /* a long text shows its end */
    while (UiPaint_Width(End, true) > kUiListW - 8) ++End;
    UiPaint_Rect(P, kUiListX, 18, kUiListW, 17, MenuTheme_Grey(0x20));
    UiPaint_Text(P, kUiListX + 4, 23, kUiListW - 8, End, true, P->Text);
    for (unsigned R = 0; R < kKeyRows; ++R)
        for (unsigned C = 0; C < kKeyCols; ++C) {
            const char *Key = kKeys[R][C];
            if (C && !strcmp(Key, kKeys[R][C - 1])) continue;
            const bool Wide = C + 1 < kKeyCols && !strcmp(Key, kKeys[R][C + 1]), On = R == F.KeyRow && C == F.KeyCol;
            const int X = kKeyX + (int)C * kKeyW, Y = kKeyY + (int)R * kKeyH, W = Wide ? 2 * kKeyW : kKeyW;
            if (On) UiPaint_Bar(P, X, Y, W, kKeyH - 1, P->Selected);
            const int TextW = UiPaint_Width(Key, On);
            UiPaint_Text(P, X + (W - TextW + 1) / 2, Y + 4, TextW + 1, Key, On, On ? P->Panel : Key[0] == '_' || Key[0] == '<' || Wide ? P->Accent : P->Text);
        }
}
static void FindPaint(UiPaint_t *P)
{
    static const UiHint_t Typing[] = {{"A", "Type"}, {"B", "Delete"}, {"St", "Done"}};
    const char *const Does = F.List.Selected == kFindSearch ? "Type" : F.List.Selected == kFindClear ? "Clear" : "Change";
    const UiHint_t Choosing[] = {{"A", Does}, {"B", "Back"}};
    char Text[24];
    UiPaint_Title(P, F.Typing ? "Search" : "Find", false);
    if (F.Typing) PaintKeys(P);
    else UiPaint_List(P, kUiListY, kUiRowH, kFindRows, kFindRows, F.List.Selected, F.List.SinceMs, GetFindRow);
    if (G.Count) snprintf(Text, sizeof(Text), "%u game%s", (unsigned)G.Count, G.Count == 1 ? "" : "s");
    else snprintf(Text, sizeof(Text), "No games");
    UiPaint_Note(P, F.Typing ? 114 : 100, Busy() ? "Please wait" : G.State == kGamesError ? G.Error : G.Note ? G.Note : Text);
    if (F.Typing) UiPaint_Hints(P, Typing, 3);
    else UiPaint_Hints(P, Choosing, 2);
}

static void TypeKey(const char *Key)
{
    const size_t Length = strlen(G.Want.Query);
    if (!strcmp(Key, "OK")) { UiNav_Back(); return; }
    if (!strcmp(Key, "<")) {
        if (!Length) return;
        G.Want.Query[Length - 1] = '\0';
    } else {
        const char Letter = Key[0] == '_' ? ' ' : Key[0];
        if (Length + 1 >= sizeof(G.Want.Query) || (Letter == ' ' && (!Length || G.Want.Query[Length - 1] == ' '))) return;
        G.Want.Query[Length] = Letter;
        G.Want.Query[Length + 1] = '\0';
    }
    Games_ApplyView();
}
/* Each key finds at once. One pressed before the last was done replaces it. */
static void TypingButton(Button_t B)
{
    const unsigned Back = B == kButton_Left ? kKeyCols - 1 : 1;
    const char *From = kKeys[F.KeyRow][F.KeyCol];
    switch (B) {
        case kButton_Left: case kButton_Right:
            do F.KeyCol = (F.KeyCol + Back) % kKeyCols; while (!strcmp(kKeys[F.KeyRow][F.KeyCol], From));
            break;
        case kButton_Up: case kButton_Down: F.KeyRow = (F.KeyRow + (B == kButton_Up ? kKeyRows - 1 : 1)) % kKeyRows; break;
        case kButton_A: TypeKey(From); return;
        case kButton_B:
            if (G.Want.Query[0]) TypeKey("<");
            else F.Typing = false;
            return;
        case kButton_Start: UiNav_Back(); return;
        default: return;
    }
    while (F.KeyCol && !strcmp(kKeys[F.KeyRow][F.KeyCol], kKeys[F.KeyRow][F.KeyCol - 1])) --F.KeyCol;
}
static bool FindButton(Button_t B)
{
    if (F.Typing) { if (!G.Saving) TypingButton(B); return true; }
    if (B == kButton_B || B == kButton_Start) { UiNav_Back(); return true; }
    if (Busy() || UiList_Move(&F.List, B, kFindRows)) return true;
    if (B != kButton_A && B != kButton_Left && B != kButton_Right) return true;
    const int Step = B == kButton_Left ? -1 : 1;
    switch (F.List.Selected) {
        case kFindSearch: if (B == kButton_A) { F.Typing = true; F.KeyRow = F.KeyCol = 0; } break;
        case kFindShow: G.Want.Filter = (RomFilter_t)(((int)G.Want.Filter + kRomFilterCount + Step) % kRomFilterCount); Games_ApplyView(); break;
        case kFindSort: G.Want.Sort = (RomSort_t)(((int)G.Want.Sort + kRomSortCount + Step) % kRomSortCount); Games_ApplyView(); break;
        case kFindStar: Games_ToggleStar(); break;
        default: if (B == kButton_A) { Games_ClearView(); Games_ApplyView(); UiNav_Back(); } break;
    }
    return true;
}
const UiScreen_t FindUI = {.StockAccent = kMenuAccent_Games, .Open = FindOpen, .Close = FindClose, .Tick = FindTick, .Paint = FindPaint, .Button = FindButton};
