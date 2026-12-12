#include "quick_menu_ui.h"

#include "cheats_ui.h"
#include "fast_forward_ui.h"
#include "home_ui.h"
#include "loading_ui.h"
#include "menu_theme.h"
#include "rom_browser_ui.h"
#include "states_ui.h"
#include "ui_font.h"

enum { kRowResume, kRowSpeed, kRowSave, kRowLoad, kRowCheats, kRowQuit, kRows };

static UiList_t List;
static char Game[64];
static bool AskQuit, NotKept;

const UiScreen_t *QuickMenuUI_Pick(void)
{
    const RomBrowserDataSource_t *S = RomBrowserUI_GetSource();
    return S->Running && S->Running() ? &QuickMenuUI : HomeUI_Pick();
}

static void MenuOpen(void)
{
    if (!RomBrowserUI_RunningGame(Game, sizeof(Game))) Game[0] = '\0';
    AskQuit = NotKept = false;
    UiList_Select(&List, kRowResume);
}
/* Why a row can't be used, or NULL. */
static const char *Why(unsigned Row)
{
    NativeStateView V;
    if (Row == kRowSpeed) return FastForwardUI_Available() ? NULL : "Only for Game Boy and\nGame Boy Color games.";
    if (Row == kRowQuit) return RomBrowserUI_CanQuit() ? NULL : "Not on this system. Start\nanother game from Games.";
    if (Row != kRowSave && Row != kRowLoad) return NULL;
    NativeStateUI_ReadView(&V);
    return StatesUI_Blocked(&V);
}
static const char *Help(unsigned Row)
{
    switch (Row) {
        case kRowSpeed:
            if (NotKept) return "Could not be remembered.";
            return FastForwardUI_Mode() == kSpeedOn ? "Until you quit the game." : FastForwardUI_Mode() == kSpeedAlways ? "On each time you play\nthis game." : NULL;
        case kRowCheats: return "Changes apply the next time\nthe game starts.";
        case kRowQuit: return AskQuit ? "Press A again to quit." : "Saves the game first.";
        default: return NULL;
    }
}
static void GetRow(unsigned Index, UiRow_t *Row)
{
    static const char *const kNames[kRows] = {"Resume", "2" UI_TIMES " speed", "Save state", "Load state", "Cheats", "Quit game"};
    static const char *const kSpeeds[kNumSpeedModes] = {"Off", "On", "Always"};
    *Row = (UiRow_t){.Name = Index == kRowQuit && AskQuit ? "Quit game?" : kNames[Index], .Disabled = Why(Index) != NULL};
    if (Index == kRowSpeed) Row->Value = kSpeeds[FastForwardUI_Mode()];
}
static void MenuPaint(UiPaint_t *P)
{
    static const UiHint_t Hints[] = {{"A", "Select"}, {"B", "Back to game"}}, Wait[] = {{NULL, "Please wait"}};
    NativeStateView V;
    NativeStateUI_ReadView(&V);
    char Text[64];
    const bool Busy = StatesUI_Busy(&V);
    const char *Blocked = Why(List.Selected);
    UiPaint_Title(P, Game, true);
    /* 15 px rows leave room for the note. */
    UiPaint_List(P, kUiListY, 15, kRows, kRows, List.Selected, List.SinceMs, GetRow);
    UiPaint_Note(P, kGlassNoteY, Busy ? StatesUI_Progress(&V, Text) : Blocked ? Blocked : Help(List.Selected));
    if (Busy) UiPaint_Hints(P, Wait, 1);
    else UiPaint_Hints(P, Blocked ? Hints + 1 : Hints, Blocked ? 1 : 2);
}
static bool MenuButton(Button_t B)
{
    NativeStateView V;
    NativeStateUI_ReadView(&V);
    if (StatesUI_Busy(&V)) return true;   /* slot A loading after Continue */
    const unsigned Row = List.Selected;
    if (UiList_Move(&List, B, kRows)) { AskQuit = NotKept = false; return true; }
    if (B != kButton_A) return false;
    if (Why(Row)) return true;
    switch (Row) {
        case kRowResume: RomBrowserUI_Resume(); break;
        case kRowSpeed: NotKept = !FastForwardUI_SetMode((FastForwardUI_Mode() + 1) % kNumSpeedModes); break;
        case kRowSave: UiNav_Push(&StatesUI_Save); break;
        case kRowLoad: UiNav_Push(&StatesUI_Load); break;
        case kRowCheats: CheatsUI_OpenRunning(); break;
        default:
            AskQuit = !AskQuit;
            if (!AskQuit) LoadingUI_Quit(Game);
            break;
    }
    return true;
}
static bool MenuGlass(void) { return true; }
const UiScreen_t QuickMenuUI = {.StockAccent = kMenuAccent_Games, .Open = MenuOpen, .Paint = MenuPaint, .Button = MenuButton, .Glass = MenuGlass};
