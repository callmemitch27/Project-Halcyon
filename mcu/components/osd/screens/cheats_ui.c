#include "cheats_ui.h"

#include "esp_timer.h"
#include "games_state.h"
#include "menu_theme.h"
#include "rom_browser_ui.h"

#include <stdio.h>

/* The worker keeps the list: every move and change asks it for the three rows to show. */
static struct {
    RomBrowserAction_t Opened;
    size_t Index;
    CheatView_t View;       /* Count 0: nothing read yet */
    const char *Error;
    bool Busy;
    RomBrowserScroll_t Scroll;
    unsigned Pressed;
    uint32_t SinceMs;
} K;

static const char *CheatReason(esp_err_t Error)
{
    if (RomBrowserUI_Blocked()) return RomBrowserUI_Blocked();
    switch (Error) {
        case ESP_ERR_NOT_FOUND: return "No cheats for this game.";
        case ESP_ERR_INVALID_STATE: return "This clashes with another\ncheat. Turn that off first.";
        case ESP_ERR_INVALID_CRC: return "These cheats are for\nanother version of the game.";
        case ESP_ERR_INVALID_SIZE: return "Too many cheats are on, or\nthe cheat file is damaged.";
        default: return "Couldn't read or save\nthe cheats.";
    }
}
static void AskCheats(RomBrowserAction_t Action, size_t Index)
{
    const RomBrowserAsync_t *A = RomBrowserUI_GetAsync();
    const esp_err_t Error = RomBrowserUI_Blocked() || !A->Begin ? ESP_ERR_NOT_SUPPORTED : A->Begin(Action, Index);
    K.Busy = Error == ESP_OK;
    K.Error = K.Busy ? NULL : CheatReason(Error);
}
static void CheatScroll(void) { RomBrowserScroll_Reset(&K.Scroll, HeldScroll()); K.Pressed = 0; }

static void CheatsOpen(void)
{
    K.View = (CheatView_t){0};
    CheatScroll();
    AskCheats(K.Opened, K.Index);
}
static void PushCheats(RomBrowserAction_t Action, size_t Index) { K.Opened = Action; K.Index = Index; UiNav_Push(&CheatsUI); }
void CheatsUI_Open(size_t Index) { PushCheats(kRomActionCheatsOpen, Index); }
void CheatsUI_OpenRunning(void) { PushCheats(kRomActionActiveCheats, 0); }
static void CheatsClose(void)
{
    /* Over the game list, that list is still open: it cancels when it closes. */
    if (K.Opened == kRomActionActiveCheats && RomBrowserUI_GetAsync()->Cancel) RomBrowserUI_GetAsync()->Cancel();
}

static void CheatsTick(void)
{
    const RomBrowserAsync_t *A = RomBrowserUI_GetAsync();
    RomBrowserJobResult_t Job;
    if (K.Busy && A->Poll && A->Poll(&Job)) {
        K.Busy = false;
        if (Job.Error != ESP_OK) K.Error = CheatReason(Job.Error);
        else {
            if (Job.Cheats.Selected != K.View.Selected) K.SinceMs = lv_tick_get();
            K.View = Job.Cheats;
        }
    }
    if (K.Busy || K.Error || !K.View.Count) return;
    const RomBrowserScrollStep_t Step = RomBrowserScroll_Update(&K.Scroll, (uint64_t)esp_timer_get_time() / 1000u, HeldScroll(), K.Pressed);
    K.Pressed = 0;
    const int Last = K.View.Count - 1;
    int Next = K.View.Selected + Step.Steps;
    if (Next < 0) Next = Step.Wrap ? Last : 0;
    else if (Next > Last) Next = Step.Wrap ? 0 : Last;
    if (Next != K.View.Selected) AskCheats(kRomActionCheatsView, (size_t)Next);
}

enum { kRowY = 17, kRowH = 28, kTextX = 8, kTextW = 116, kValueEnd = 152 };
static void PaintCheat(UiPaint_t *P, unsigned I)
{
    const bool Selected = K.View.First + I == K.View.Selected;
    const int Y = kRowY + (int)I * kRowH;
    const lv_color_t Ink = Selected ? P->Panel : P->Text;
    char First[CHEAT_NAME_SIZE];
    const bool Cheat = K.View.First + I > 0;
    const char *Rest = UiPaint_Break(K.View.Rows[I].Name, kTextW, Selected, First, sizeof(First));
    if (Selected) UiPaint_Bar(P, kUiListX, Y, kUiListW, kRowH - 1, P->Selected);
    UiPaint_Text(P, kTextX, Y + (Rest ? 5 : 10), kTextW, First, Selected, Ink);
    if (Rest && Selected) UiPaint_Scroll(P, kTextX, Y + 15, kTextW, Rest, true, Ink, K.SinceMs);
    else if (Rest) UiPaint_Text(P, kTextX, Y + 15, kTextW, Rest, false, Ink);
    if (!Cheat) return;
    const char *Value = K.View.Rows[I].Enabled ? "On" : "Off";
    const int W = UiPaint_Width(Value, Selected);
    UiPaint_Text(P, kValueEnd - W, Y + 10, W + 1, Value, Selected, Selected ? P->Panel : P->Accent);
}
static void CheatsPaint(UiPaint_t *P)
{
    static const UiHint_t Hints[] = {{"A", "Change"}, {"B", "Back"}}, Wait[] = {{NULL, "Please wait"}};
    UiPaint_Title(P, "Cheats", false);
    if (K.Error) UiPaint_Note(P, 30, K.Error);
    else if (!K.View.Count) UiPaint_Note(P, 30, "Reading cheats...");
    else {
        char Text[64];
        for (unsigned I = 0; I < CHEAT_ROWS && K.View.First + I < K.View.Count; ++I) PaintCheat(P, I);
        const int At = snprintf(Text, sizeof(Text), "%u on. Applies at next start.\n", K.View.Enabled);
        if (K.View.Selected) snprintf(Text + At, sizeof(Text) - (size_t)At, "Cheat %u of %u", K.View.Selected, K.View.Count - 1);
        else snprintf(Text + At, sizeof(Text) - (size_t)At, "%u cheats", K.View.Count - 1);
        UiPaint_Note(P, 107, Text);
    }
    if (K.Error) UiPaint_Hints(P, Hints + 1, 1);
    else if (!K.View.Count) UiPaint_Hints(P, Wait, 1);
    else UiPaint_Hints(P, Hints, 2);
}
static bool CheatsButton(Button_t B)
{
    if (K.Busy) return true;
    if (B == kButton_B) {
        if (!K.Error || !K.View.Count) return false;
        K.Error = NULL;   /* a change that failed: the list is as it was */
        CheatScroll();
    } else if (K.Error) return true;
    else if (B == kButton_Up || B == kButton_Down) K.Pressed |= B == kButton_Up ? kScrollUp : kScrollDown;
    else if (B == kButton_A && K.View.Count) { CheatScroll(); AskCheats(K.View.Selected ? kRomActionCheatsToggle : kRomActionCheatsDisableAll, K.View.Selected); }
    return true;
}
const UiScreen_t CheatsUI = {.StockAccent = kMenuAccent_Games, .Open = CheatsOpen, .Close = CheatsClose, .Tick = CheatsTick, .Paint = CheatsPaint, .Button = CheatsButton, .OwnRepeat = true};
