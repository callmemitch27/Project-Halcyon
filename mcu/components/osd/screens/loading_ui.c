#include "loading_ui.h"

#include "freertos/FreeRTOS.h"
#include "menu_theme.h"
#include "rom_browser_ui.h"

#include <stdio.h>
#include <string.h>

static struct {
    enum { kIdle, kLoading, kQuitting, kFailed } State;
    RomBrowserAction_t Action;
    size_t Index;
    char Title[128], Error[64];
    uint8_t Progress;
} L;
static portMUX_TYPE Lock = portMUX_INITIALIZER_UNLOCKED;   /* the load reports from another task */

/* ---- From the load ---- */
void RomBrowserUI_SetProgress(uint32_t Completed, uint32_t Total)
{
    portENTER_CRITICAL(&Lock);
    if (L.State == kLoading && Total) L.Progress = (uint8_t)((uint64_t)(Completed < Total ? Completed : Total) * 100u / Total);
    portEXIT_CRITICAL(&Lock);
}
bool RomBrowserUI_SetComplete(void)
{
    portENTER_CRITICAL(&Lock);
    const bool Was = L.State == kLoading;
    /* Full until the menu closes; nothing is left to cancel. */
    if (Was) { L.State = kIdle; L.Progress = 100; }
    portEXIT_CRITICAL(&Lock);
    return Was;
}
void RomBrowserUI_SetErrorText(const char *pDetail)
{
    portENTER_CRITICAL(&Lock);
    if (L.State == kLoading || L.State == kQuitting) {
        snprintf(L.Error, sizeof(L.Error), "%s", pDetail ? pDetail : "");
        L.State = kFailed;
    }
    portEXIT_CRITICAL(&Lock);
}
void RomBrowserUI_SetError(esp_err_t Error)
{
    char Text[64];
    switch (Error) {
        case ESP_ERR_NOT_FOUND: RomBrowserUI_SetErrorText("This game isn't on\nthe SD card."); break;
        case ESP_ERR_NO_MEM: RomBrowserUI_SetErrorText("Not enough memory."); break;
        case ESP_ERR_TIMEOUT: RomBrowserUI_SetErrorText("The SD card isn't responding."); break;
        case ESP_ERR_NOT_SUPPORTED: RomBrowserUI_SetErrorText("This game isn't\nsupported yet."); break;
        default:
            snprintf(Text, sizeof(Text), "Something went wrong.\n%s", esp_err_to_name(Error));
            RomBrowserUI_SetErrorText(Text);
            break;
    }
}

/* ---- The screen ---- */
static bool Quit(void) { return L.Action == kRomActionStop; }
static void Failed(esp_err_t Error)
{
    if (Quit()) RomBrowserUI_SetErrorText("Couldn't close the game.");
    else if (Error == ESP_ERR_INVALID_STATE) RomBrowserUI_SetErrorText("Another game is still loading.\nTry again in a moment.");
    else RomBrowserUI_SetError(Error);
}
static void Start(void)
{
    const RomBrowserAsync_t *A = RomBrowserUI_GetAsync();
    portENTER_CRITICAL(&Lock);
    L.Progress = 0;
    L.State = Quit() ? kQuitting : kLoading;
    portEXIT_CRITICAL(&Lock);
    const char *Blocked = Quit() ? NULL : RomBrowserUI_Blocked();
    if (Blocked) { RomBrowserUI_SetErrorText(Blocked); return; }
    const esp_err_t Error = A->Begin ? A->Begin(L.Action, L.Index) : ESP_ERR_NOT_SUPPORTED;
    if (Error != ESP_OK) Failed(Error);
}
static void PushLoading(RomBrowserAction_t Action, size_t Index, const char *Title)
{
    L.Action = Action;
    L.Index = Index;
    snprintf(L.Title, sizeof(L.Title), "%s", Title);
    UiNav_Push(&LoadingUI);
}
void LoadingUI_Start(size_t Index, const char *Title) { PushLoading(kRomActionStart, Index, Title); }
void LoadingUI_StartAuto(size_t Index, const char *Title) { PushLoading(kRomActionStartAuto, Index, Title); }
void LoadingUI_Continue(bool Auto, const char *Title) { PushLoading(Auto ? kRomActionContinueAuto : kRomActionContinue, 0, Title); }
void LoadingUI_Quit(const char *Title) { PushLoading(kRomActionStop, 0, Title); }

static void LoadingTick(void)
{
    RomBrowserJobResult_t Job;
    const RomBrowserAsync_t *A = RomBrowserUI_GetAsync();
    if (!A->Poll || !A->Poll(&Job) || Job.Action != L.Action) return;
    if (Job.Error != ESP_OK) Failed(Job.Error);
    else if (Quit()) { L.State = kIdle; UiNav_GoMain(kUiMain_First); }
}
static void LoadingPaint(UiPaint_t *P)
{
    static const UiHint_t Hints[] = {{"A", "Try again"}, {"B", "Back"}}, Wait[] = {{NULL, "Please wait"}};
    char Error[sizeof(L.Error)];
    portENTER_CRITICAL(&Lock);
    const bool Failure = L.State == kFailed;
    const unsigned Progress = L.Progress;
    memcpy(Error, L.Error, sizeof(Error));
    portEXIT_CRITICAL(&Lock);
    UiPaint_Title(P, Quit() ? "Quit game" : Failure ? "Couldn't load" : "Loading", false);
    UiPaint_Scroll(P, Failure || Quit() ? 8 : 12, Failure ? 26 : 44, 136, L.Title, true, P->Text, P->OpenedMs);
    if (Failure) UiPaint_Note(P, 42, Error);
    else if (Quit()) UiPaint_Note(P, 60, "Saving and closing...");
    else {
        UiPaint_Progress(P, 62, Progress);
        if (Progress == 100) UiPaint_Note(P, 92, "Starting...");
    }
    UiPaint_Hints(P, Failure ? Hints : Wait, Failure ? 2 : 1);
}
static bool LoadingButton(Button_t B)
{
    if (L.State != kFailed) return true;
    if (B == kButton_A) Start();
    return B != kButton_B;
}
static void LoadingClose(void)
{
    portENTER_CRITICAL(&Lock);
    const bool Busy = L.State == kLoading || L.State == kQuitting;
    L.State = kIdle;
    portEXIT_CRITICAL(&Lock);
    if (Busy && RomBrowserUI_GetAsync()->Cancel) RomBrowserUI_GetAsync()->Cancel();
}
/* Stays: the running game, and with it the first menu, changes while this shows. */
const UiScreen_t LoadingUI = {.StockAccent = kMenuAccent_Games, .Open = Start, .Close = LoadingClose, .Tick = LoadingTick, .Paint = LoadingPaint, .Button = LoadingButton, .Stays = true};
