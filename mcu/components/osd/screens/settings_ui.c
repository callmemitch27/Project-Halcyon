#include "settings_ui.h"

#include "menu_theme.h"

#include <stddef.h>

static UiList_t Pages;
static bool (*Running)(void);

void SettingsUI_RegisterGameRunning(bool (*Fn)(void)) { Running = Fn; }
bool SettingsUI_GameRunning(void) { return Running && Running(); }

/* ---- One page: a page from the list, or a page opened from one of its rows ---- */
typedef struct { const SettingPage_t *Pg; UiList_t List; } PageState_t;
static PageState_t Outer = {.Pg = SettingPages}, Link = {.Pg = &LinkCablePage}, Trade = {.Pg = &TradePartnerPage};
static PageState_t *Cur = &Outer;
#define Page (Cur->Pg)
#define Rows (Cur->List)
static const char *Blocked(const SettingItem_t *Item) { return Item->Blocked ? Item->Blocked() : NULL; }

static void GetItem(unsigned Index, UiRow_t *Row)
{
    const SettingItem_t *Item = &Page->Items[Index];
    *Row = (UiRow_t){.Name = Item->Name, .Value = Item->Value ? Item->Value() : NULL, .Disabled = Blocked(Item) != NULL, .Arrow = Item->Opens != NULL};
    if (Item->Level) {
        unsigned Max = 0;
        Row->Bar = (uint8_t)Item->Level(&Max);
        Row->BarMax = (uint8_t)Max;
    }
}
static void PageOpen(void) { Cur = &Outer; UiList_Select(&Rows, 0); }
static void Paint(UiPaint_t *P)
{
    const SettingItem_t *Item = &Page->Items[Rows.Selected];
    const char *Why = Blocked(Item);
    const UiHint_t Hints[] = {{Item->Level ? "<>" : "A", Item->Opens ? "Open" : "Change"}, {"B", "Back"}};
    UiPaint_Title(P, Page->Title ? Page->Title : Page->Name, false);
    UiPaint_List(P, kUiListY, kUiRowH, kUiRows, Page->Count, Rows.Selected, Rows.SinceMs, GetItem);
    UiPaint_Note(P, kUiListY + (int)Page->Count * kUiRowH + 6, Why ? Why : Item->HelpNow ? Item->HelpNow() : Item->Help);
    UiPaint_Hints(P, Why ? Hints + 1 : Hints, Why ? 1 : 2);
}
static bool Button(Button_t B)
{
    if (UiList_Move(&Rows, B, Page->Count)) return true;
    const SettingItem_t *Item = &Page->Items[Rows.Selected];
    if (B != kButton_A && B != kButton_Left && B != kButton_Right) return false;
    if (Blocked(Item)) return true;
    if (Item->Step) Item->Step(B == kButton_Left ? -1 : 1);
    else if (B == kButton_A) UiNav_Push(Item->Opens);
    return true;
}
static void PagePaint(UiPaint_t *P) { Cur = &Outer; Paint(P); }
static bool PageButton(Button_t B) { Cur = &Outer; return Button(B); }
static bool PageGlass(void) { return Outer.Pg->Glass && SettingsUI_GameRunning(); }
/* One per page, so that each has its own accent. */
#define PAGE(I) {.Open = PageOpen, .Paint = PagePaint, .Button = PageButton, .Glass = PageGlass, .StockAccent = I}
static const UiScreen_t PageScreens[] = {
    PAGE(kMenuAccent_Status), PAGE(kMenuAccent_Display), PAGE(kMenuAccent_Controls), PAGE(kMenuAccent_Palette), PAGE(kMenuAccent_System),
};

/* Wi-Fi & USB > Link cable and > Trade partner: pages of their own. */
#define INNER(State) \
    static void State##Open(void) { Cur = &State; UiList_Select(&Rows, 0); } \
    static void State##Paint(UiPaint_t *P) { Cur = &State; Paint(P); } \
    static bool State##Button(Button_t B) { Cur = &State; return Button(B); } \
    static bool State##Glass(void) { return State.Pg->Glass && SettingsUI_GameRunning(); }
#define INNER_SCREEN(State) {.StockAccent = kMenuAccent_System, .Open = State##Open, .Paint = State##Paint, .Button = State##Button, .Glass = State##Glass}
INNER(Link)
INNER(Trade)
const UiScreen_t SettingsUI_LinkCable = INNER_SCREEN(Link), SettingsUI_TradePartner = INNER_SCREEN(Trade);

/* ---- The list of pages: a main menu ---- */
static void GetPage(unsigned Index, UiRow_t *Row)
{
    *Row = (UiRow_t){.Name = SettingPages[Index].Name, .Value = SettingPages[Index].Value ? SettingPages[Index].Value() : NULL};
}
static void MainOpen(void) { UiList_Select(&Pages, 0); }
static void MainPaint(UiPaint_t *P)
{
    const UiHint_t Hints[] = {{"A", "Open"}, {"B", SettingsUI_GameRunning() ? "Back to game" : "Home"}};
    UiPaint_Title(P, "Settings", true);
    UiPaint_List(P, kUiListY + 2, kUiRowH, kUiRows, SettingPageCount, Pages.Selected, Pages.SinceMs, GetPage);
    UiPaint_Hints(P, Hints, 2);
}
static bool MainButton(Button_t B)
{
    if (UiList_Move(&Pages, B, SettingPageCount)) return true;
    if (B != kButton_A) return false;
    Cur = &Outer;
    Page = &SettingPages[Pages.Selected];
    if (Page->Opens) { UiNav_Push(Page->Opens); return true; }
    for (unsigned I = 0; I < sizeof(PageScreens) / sizeof(PageScreens[0]); ++I)
        if (PageScreens[I].StockAccent == Page->StockAccent) { UiNav_Push(&PageScreens[I]); break; }
    return true;
}
const UiScreen_t SettingsUI_Main = {.StockAccent = kMenuAccent_System, .Open = MainOpen, .Paint = MainPaint, .Button = MainButton};
const UiScreen_t *SettingsUI_Pick(void) { return &SettingsUI_Main; }
