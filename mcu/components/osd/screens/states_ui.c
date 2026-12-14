#include "states_ui.h"

#include "menu_theme.h"
#include "ui_font.h"

#include <stdio.h>
#include <string.h>

static UiList_t Slots;
static bool Acted;        /* asked here: show how it went, until the selection moves */

bool StatesUI_Busy(const NativeStateView *V) { return V->Phase >= kStateUIWaiting && V->Phase <= kStateUILoading; }
const char *StatesUI_Blocked(const NativeStateView *V)
{
    if (!V->Supported) return "No save states for this game.";
    return V->Available ? NULL : "Save states aren't available\nright now.";
}
const char *StatesUI_Progress(const NativeStateView *V, char Text[64])
{
    const char *Form = NULL;
    switch (V->Phase) {
        case kStateUIWaiting: return "Waiting for the game to save" UI_ELLIPSIS;
        case kStateUISaving: Form = "Saving to %s" UI_ELLIPSIS; break;
        case kStateUILoading: Form = "Loading %s" UI_ELLIPSIS; break;
        case kStateUISaved: Form = "Saved to %s."; break;
        case kStateUILoaded: Form = "Loaded %s."; break;
        case kStateUIError: snprintf(Text, 64, "%s", V->Message); return Text;
        default: return NULL;
    }
    snprintf(Text, 64, Form, V->OpSlot == 1 ? "slot 1" : V->OpSlot == 2 ? "slot 2" : "auto save");
    return Text;
}

/* ---- Save and Load: a list of slots ---- */
static bool Holds(const NativeStateView *V, unsigned Slot) { return V->ValidMask >> (Slot - 1) & 1; }
static bool Loading(void) { return UiNav_Current() == &StatesUI_Load; }
static void Open(void)
{
    NativeStateView V;
    NativeStateUI_ReadView(&V);
    unsigned Slot = V.Slot == 2 ? 2 : 1;
    if (Loading() && Holds(&V, kNativeStateAutoSlot)) Slot = kNativeStateAutoSlot;   /* where it was left */
    Acted = false;
    UiList_Select(&Slots, Slot - 1);
}
/* Quitting or changing game writes the automatic one: it can only be loaded. */
static bool Usable(const NativeStateView *V, unsigned Slot) { return Loading() ? Holds(V, Slot) : Slot != kNativeStateAutoSlot; }
static void GetSlot(unsigned Index, UiRow_t *Row)
{
    static const char *const kNames[kNativeStateSlots] = {"Slot 1", "Slot 2", "Auto save"};
    NativeStateView V;
    NativeStateUI_ReadView(&V);
    const bool Full = Holds(&V, Index + 1);
    *Row = (UiRow_t){.Name = kNames[Index], .Value = Full ? "Saved" : "Empty", .Disabled = StatesUI_Blocked(&V) || !Usable(&V, Index + 1),
        .Arrow = Full && Loading() && Index + 1 == kNativeStateAutoSlot};
}
static void Paint(UiPaint_t *P)
{
    NativeStateView V;
    NativeStateUI_ReadView(&V);
    char Text[64];
    const bool Load = Loading(), Busy = StatesUI_Busy(&V);
    const unsigned Slot = Slots.Selected + 1;
    const char *Blocked = StatesUI_Blocked(&V), *Progress = Busy || Acted ? StatesUI_Progress(&V, Text) : NULL;
    const char *Note = Progress ? Progress : Blocked ? Blocked
        : !Load && Slot == kNativeStateAutoSlot ? "Made when you quit or\nswitch game."
        : !Load ? (Holds(&V, Slot) ? "Overwrites this slot." : NULL)
        : !Holds(&V, Slot) ? "This slot is empty."
        : Slot == kNativeStateAutoSlot ? "The last five, from when you\nquit or switched game." : "Your current save is\nbacked up first.";
    const UiHint_t Hints[] = {{"A", !Load ? "Save" : Slot == kNativeStateAutoSlot ? "Open" : "Load"}, {"B", "Back"}}, Wait[] = {{NULL, "Please wait"}};
    UiPaint_Title(P, Load ? "Load state" : "Save state", false);
    UiPaint_List(P, kGlassListY, kGlassRowH, kNativeStateSlots, kNativeStateSlots, Slots.Selected, Slots.SinceMs, GetSlot);
    UiPaint_Note(P, kGlassNoteY, Note);
    if (Busy || V.Closing) UiPaint_Hints(P, Wait, 1);
    else if (Blocked || !Usable(&V, Slot)) UiPaint_Hints(P, Hints + 1, 1);
    else UiPaint_Hints(P, Hints, 2);
}
static bool Button(Button_t B)
{
    NativeStateView V;
    NativeStateUI_ReadView(&V);
    if (StatesUI_Busy(&V) || V.Closing) return true;
    const unsigned Slot = Slots.Selected + 1;
    if (UiList_Move(&Slots, B, kNativeStateSlots)) { Acted = false; return true; }
    if (B != kButton_A) return false;
    if (StatesUI_Blocked(&V) || !Usable(&V, Slot)) return true;
    if (Slot == kNativeStateAutoSlot) UiNav_Push(&StatesUI_Autos);
    else Acted = NativeStateUI_Request(Loading(), Slot);
    return true;
}
static bool Glass(void) { return true; }
const UiScreen_t StatesUI_Save = {.StockAccent = kMenuAccent_Games, .Open = Open, .Paint = Paint, .Button = Button, .Glass = Glass};
const UiScreen_t StatesUI_Load = {.StockAccent = kMenuAccent_Games, .Open = Open, .Paint = Paint, .Button = Button, .Glass = Glass};

/* ---- The last auto saves, newest first ---- */
static UiList_t Autos;
static void AutosOpen(void) { Acted = false; UiList_Select(&Autos, 0); NativeStateUI_AskAutos(); }
static void GetAuto(unsigned Index, UiRow_t *Row)
{
    static const char *const kNames[kNativeStateAutos] = {"Latest", "2", "3", "4", "5"};
    static char Time[16];
    NativeStateView V;
    NativeStateUI_ReadView(&V);
    const NativeStateAuto *A = &V.Autos[Index];
    const unsigned Minutes = (unsigned)(A->Seconds / 60);
    Time[0] = '\0';
    if (A->Timed && Minutes >= 60) snprintf(Time, sizeof(Time), "%uh %02um", Minutes / 60, Minutes % 60);
    else if (A->Timed) snprintf(Time, sizeof(Time), "%um", Minutes);
    /* Without a sound latest one the list starts at 2. */
    const unsigned Name = Index + (V.Autos[0].Slot != kNativeStateAutoSlot);
    *Row = (UiRow_t){.Name = kNames[Name < kNativeStateAutos ? Name : Index], .Value = Time, .Disabled = StatesUI_Blocked(&V) != NULL};
}
static void AutosPaint(UiPaint_t *P)
{
    NativeStateView V;
    NativeStateUI_ReadView(&V);
    char Text[64];
    const bool Busy = StatesUI_Busy(&V), Any = V.AutosState == kNativeAutosReady && V.AutoCount;
    const char *Blocked = StatesUI_Blocked(&V), *Progress = Busy || Acted ? StatesUI_Progress(&V, Text) : NULL;
    const UiHint_t Hints[] = {{"A", "Load"}, {"B", "Back"}}, Wait[] = {{NULL, "Please wait"}};
    UiPaint_Title(P, "Auto saves", false);
    if (Any) {
        if (Autos.Selected >= V.AutoCount) UiList_Select(&Autos, V.AutoCount - 1u);
        UiPaint_List(P, kGlassListY, kGlassRowH, kNativeStateAutos, V.AutoCount, Autos.Selected, Autos.SinceMs, GetAuto);
    }
    UiPaint_Note(P, kGlassNoteY, Progress ? Progress : Blocked ? Blocked
        : V.AutosState == kNativeAutosFailed ? "Couldn't read the SD card."
        : V.AutosState != kNativeAutosReady ? "Looking for auto saves" UI_ELLIPSIS
        : !Any ? "No auto saves found." : "Time played. Your current\nsave is backed up first.");
    if (Busy || V.Closing) UiPaint_Hints(P, Wait, 1);
    else if (Blocked || !Any) UiPaint_Hints(P, Hints + 1, 1);
    else UiPaint_Hints(P, Hints, 2);
}
static bool AutosButton(Button_t B)
{
    NativeStateView V;
    NativeStateUI_ReadView(&V);
    if (StatesUI_Busy(&V) || V.Closing) return true;
    const bool Any = V.AutosState == kNativeAutosReady && V.AutoCount;
    if (Any && UiList_Move(&Autos, B, V.AutoCount)) { Acted = false; return true; }
    if (B != kButton_A) return false;
    if (Any && Autos.Selected < V.AutoCount && !StatesUI_Blocked(&V)) Acted = NativeStateUI_Request(true, V.Autos[Autos.Selected].Slot);
    return true;
}
const UiScreen_t StatesUI_Autos = {.StockAccent = kMenuAccent_Games, .Open = AutosOpen, .Paint = AutosPaint, .Button = AutosButton, .Glass = Glass};

/* ---- What a shortcut did ---- */
static void ResultPaint(UiPaint_t *P)
{
    NativeStateView V;
    NativeStateUI_ReadView(&V);
    char Text[64];
    const char *Progress = StatesUI_Progress(&V, Text);
    const UiHint_t Back[] = {{"B", "Back"}}, Wait[] = {{NULL, "Please wait"}};
    UiPaint_Title(P, "Save states", false);
    if (Progress) {
        /* One or two lines, on a bar of their own so that they are easy to read. */
        const char *Second = strchr(Progress, '\n');
        char First[64];
        snprintf(First, sizeof(First), "%.*s", Second ? (int)(Second - Progress) : (int)strlen(Progress), Progress);
        UiPaint_Bar(P, kUiListX, kGlassListY, kUiListW, Second ? kGlassRowH + 11 : kGlassRowH, P->Selected);
        UiPaint_Text(P, kUiListX + 4, kGlassListY + 5, kUiListW - 8, First, UiPaint_Width(First, true) <= kUiListW - 8, P->Panel);
        if (Second) UiPaint_Text(P, kUiListX + 4, kGlassListY + 16, kUiListW - 8, Second + 1, UiPaint_Width(First, true) <= kUiListW - 8, P->Panel);
    }
    if (StatesUI_Busy(&V)) UiPaint_Hints(P, Wait, 1);
    else UiPaint_Hints(P, Back, V.Closing ? 0 : 1);
}
static bool ResultButton(Button_t B)
{
    (void)B;
    NativeStateView V;
    NativeStateUI_ReadView(&V);
    return StatesUI_Busy(&V);
}
const UiScreen_t StatesUI_Result = {.StockAccent = kMenuAccent_Games, .Paint = ResultPaint, .Button = ResultButton, .Glass = Glass};
const UiScreen_t *StatesUI_TakeShortcut(void) { return NativeStateUI_TakeOpenRequest() ? &StatesUI_Result : NULL; }
