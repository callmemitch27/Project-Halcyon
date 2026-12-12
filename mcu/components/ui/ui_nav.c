#include "ui_nav.h"

#include "battery.h"
#include "menu_theme.h"
#include "osd.h"

#include <string.h>

#ifdef ESP_PLATFORM
#include "esp_heap_caps.h"
#include <stdio.h>
/* Free memory once a screen shows and again as it is left, to compare releases. */
static void LogMemory(const char *When, unsigned Slot, unsigned Depth)
{
    lv_mem_monitor_t Pool;
    lv_mem_monitor(&Pool);
    printf("UI_MEM %s menu=%u depth=%u heap=%u block=%u lvgl=%u\n", When, Slot, Depth, (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT), (unsigned)Pool.free_size);
}
#else
#define LogMemory(When, Slot, Depth) ((void)0)
#endif

enum { kDepth = 4, kRepeatWaitMs = 350, kRepeatMs = 90, kWifiX = 129 };

static struct {
    const UiScreen_t *(*Pick[kNumUiMain])(void);
    const UiScreen_t *Stack[kDepth];   /* [0] is a main menu; empty while the menu is hidden */
    unsigned Depth, Slot;
    const UiScreen_t *Pending;         /* from a shortcut, until the menu shows */
    const UiScreen_t *(*Take)(void);
    bool (*GameRunning)(void), (*WifiConnected)(void);
    void (*CloseMenu)(void);
    lv_obj_t *Canvas;                  /* the one object painted screens draw on */
    uint32_t Hash, PictureVersion, PaintedMs, OpenedMs;
    unsigned Opening;                  /* OSD_Openings() when the menu was last drawn */
    bool Glass;
    Button_t Held;                     /* Up or Down, pressed on this screen */
    uint32_t NextMs;
    bool Repeating;
    bool Entered;                      /* not drawn yet */
} N;

const UiScreen_t *UiNav_Current(void) { return N.Depth ? N.Stack[N.Depth - 1] : NULL; }
bool UiNav_AtMain(void) { return N.Depth == 1; }

void UiNav_SetMain(unsigned Slot, const UiScreen_t *(*Pick)(void)) { if (Slot < kNumUiMain) N.Pick[Slot] = Pick; }
void UiNav_RegisterResume(bool (*GameRunning)(void), void (*CloseMenu)(void)) { N.GameRunning = GameRunning; N.CloseMenu = CloseMenu; }
void UiNav_RegisterShortcut(const UiScreen_t *(*Take)(void)) { N.Take = Take; }
void UiNav_RegisterWifi(bool (*Connected)(void)) { N.WifiConnected = Connected; }

static const UiScreen_t *MainAt(unsigned Slot) { return N.Pick[Slot] ? N.Pick[Slot]() : NULL; }

static void Enter(const UiScreen_t *Screen)
{
    N.Stack[N.Depth++] = Screen;
    N.Held = kButton_None;
    N.Entered = true;
    N.OpenedMs = lv_tick_get();
    if (Screen->Open) Screen->Open();
}
static void Leave(void)
{
    LogMemory("leave", N.Slot, N.Depth);
    const UiScreen_t *Screen = N.Stack[--N.Depth];
    N.Held = kButton_None;
    N.OpenedMs = lv_tick_get();
    if (Screen->Close) Screen->Close();
}
static void LeaveAll(void) { while (N.Depth) Leave(); }

void UiNav_Push(const UiScreen_t *Screen) { if (Screen && N.Depth && N.Depth < kDepth) Enter(Screen); }
void UiNav_Back(void) { if (N.Depth > 1) Leave(); }

static void GoMain(unsigned Slot, unsigned Step)
{
    for (unsigned Tried = 0; Tried < kNumUiMain; ++Tried, Slot = (Slot + Step) % kNumUiMain) {
        const UiScreen_t *Screen = MainAt(Slot);
        if (!Screen) continue;
        LeaveAll();
        N.Slot = Slot;
        Enter(Screen);
        return;
    }
}
void UiNav_GoMain(unsigned Slot) { GoMain(Slot % kNumUiMain, 1); }

/* ---- Lists ---- */
void UiList_Select(UiList_t *List, unsigned Index) { *List = (UiList_t){.Selected = Index, .SinceMs = lv_tick_get()}; }
bool UiList_Move(UiList_t *List, Button_t B, unsigned Count)
{
    if (B != kButton_Up && B != kButton_Down) return false;
    const unsigned End = B == kButton_Up ? 0 : Count - 1;
    if (Count < 2 || (List->Selected == End && N.Repeating)) return true;
    UiList_Select(List, B == kButton_Up ? (List->Selected + Count - 1) % Count : (List->Selected + 1) % Count);
    return true;
}

/* ---- Buttons ---- */
static void Press(Button_t B)
{
    const UiScreen_t *Screen = UiNav_Current();
    if (!Screen || (Screen->Button && Screen->Button(B))) return;
    if (B == kButton_B) {
        if (N.Depth > 1) UiNav_Back();
        else if (N.GameRunning && N.GameRunning() && N.CloseMenu) N.CloseMenu();
        else if (N.Slot != kUiMain_First) UiNav_GoMain(kUiMain_First);
    } else if (N.Depth == 1 && B == kButton_Right) GoMain((N.Slot + 1) % kNumUiMain, 1);
    else if (N.Depth == 1 && B == kButton_Left) GoMain((N.Slot + kNumUiMain - 1) % kNumUiMain, kNumUiMain - 1);
}
static OSD_Result_t OnButton(const Button_t B, const ButtonState_t State, void *Arg)
{
    (void)Arg;
    if (State != kButtonState_Pressed || !OSD_IsVisible()) return kOSD_Result_Ok;
    const UiScreen_t *Before = UiNav_Current();
    Press(B);
    const bool Same = Before && Before == UiNav_Current();
    N.Held = Same && (B == kButton_Up || B == kButton_Down) ? B : kButton_None;
    N.NextMs = lv_tick_get() + kRepeatWaitMs;
    return kOSD_Result_Ok;
}
static void Repeat(void)
{
    const UiScreen_t *Screen = UiNav_Current();
    if (N.Held == kButton_None || Screen->Draw || Screen->OwnRepeat) return;
    if (Button_GetHeldBits() != (1u << N.Held)) { N.Held = kButton_None; return; }
    if ((int32_t)(lv_tick_get() - N.NextMs) < 0) return;
    N.NextMs = lv_tick_get() + kRepeatMs;
    N.Repeating = true;
    if (Screen->Button) (void)Screen->Button(N.Held);
    N.Repeating = false;
}

/* ---- Drawing ---- */
static void PaintWifi(UiPaint_t *P)
{
    static const uint8_t Rows[7] = {0x3E, 0x41, 0x1C, 0x22, 0x08, 0x08, 0x00};
    for (unsigned Y = 0; Y < 7; ++Y)
        for (unsigned X = 0; X < 7; ++X)
            if (Rows[Y] >> (6 - X) & 1) UiPaint_Rect(P, kWifiX + (int)X, 3 + (int)Y, 1, 1, P->Panel);
}
static void PaintScreen(const UiScreen_t *Screen, UiPaint_t *P, lv_draw_ctx_t *Ctx)
{
    UiPaint_Begin(P, Ctx, Screen->StockAccent, N.Glass, N.PaintedMs);
    P->OpenedMs = N.OpenedMs;
    Screen->Paint(P);
    if (N.WifiConnected && N.WifiConnected()) PaintWifi(P);
}
static void OnPaint(lv_event_t *Event)
{
    const UiScreen_t *Screen = UiNav_Current();
    UiPaint_t P;
    if (Screen && Screen->Paint) PaintScreen(Screen, &P, lv_event_get_draw_ctx(Event));
}
static void DropCanvas(void)
{
    if (N.Canvas) lv_obj_del(N.Canvas);
    N.Canvas = NULL;
}

static OSD_Result_t DrawMenu(void *Arg)
{
    if (!Arg) return kOSD_Result_Err_NullDataPtr;
    if (N.Take) {
        const UiScreen_t *Wanted = N.Take();
        if (Wanted) N.Pending = Wanted;
    }
    if (!OSD_IsVisible()) {
        LeaveAll();
        DropCanvas();
        return kOSD_Result_Ok;
    }
    /* Closed and opened again since the last tick. */
    if (N.Opening != OSD_Openings()) LeaveAll();
    N.Opening = OSD_Openings();
    /* Opening, or what the first menu stands for changed (a game started or ended). */
    if (!N.Depth || (!UiNav_Current()->Stays && MainAt(N.Slot) != N.Stack[0])) UiNav_GoMain(N.Depth ? N.Slot : kUiMain_First);
    if (!N.Depth) return kOSD_Result_Ok;
    if (N.Pending) {
        UiNav_GoMain(kUiMain_First);
        UiNav_Push(N.Pending);
        N.Pending = NULL;
    }
    Repeat();

    const UiScreen_t *Screen = UiNav_Current();
    Battery_SetTitleBar(Screen->Paint != NULL, MenuTheme_Panel());
    if (!Screen->Paint) {
        DropCanvas();
        if (Screen->Draw) Screen->Draw(Arg);
        return kOSD_Result_Ok;
    }
    if (Screen->Tick) Screen->Tick();
    if (Screen != UiNav_Current()) return kOSD_Result_Ok;   /* it went elsewhere: from the next tick */
    N.PaintedMs = lv_tick_get();
    N.Glass = Screen->Glass && Screen->Glass();
    UiPaint_t P;
    PaintScreen(Screen, &P, NULL);
    if (!N.Canvas) {
        N.Canvas = lv_obj_create(Arg);
        lv_obj_remove_style_all(N.Canvas);
        lv_obj_set_size(N.Canvas, kUiWidth, kUiHeight);
        lv_obj_clear_flag(N.Canvas, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(N.Canvas, OnPaint, LV_EVENT_DRAW_MAIN, NULL);
    } else if (P.Hash != N.Hash) lv_obj_invalidate(N.Canvas);
    else if (P.PictureVersion != N.PictureVersion) lv_obj_invalidate_area(N.Canvas, &P.Picture);
    N.Hash = P.Hash;
    N.PictureVersion = P.PictureVersion;
    if (Screen->Draw) Screen->Draw(Arg);   /* after the canvas, so that it is on top */
    return kOSD_Result_Ok;
}

static OSD_Result_t Draw(void *Arg)
{
    const OSD_Result_t Result = DrawMenu(Arg);
    if (N.Entered && N.Depth) LogMemory("show", N.Slot, N.Depth);
    N.Entered = false;
    return Result;
}

OSD_Result_t UiNav_Initialize(OSD_Widget_t *Widget)
{
    if (!Widget) return kOSD_Result_Err_NullDataPtr;
    Widget->fnDraw = Draw;
    Widget->fnOnButton = OnButton;
    N.Held = kButton_None;
    return kOSD_Result_Ok;
}
