#pragma once

#include "button.h"
#include "lvgl.h"
#include "osd_shared.h"
#include "ui_paint.h"

#include <stdbool.h>
#include <stdint.h>

/* The menu's navigator: four main menus side by side (Left and Right, wrapping), each
 * with screens below it (A opens, B goes back). Every opening starts at the first one. */
typedef struct UiScreen {
    uint32_t StockAccent;
    void (*Open)(void);                  /* optional: reset the selection */
    void (*Tick)(void);                  /* optional, before Paint: take the results of background work */
    void (*Paint)(UiPaint_t *P);         /* may be NULL for a screen with Draw */
    void (*Draw)(lv_obj_t *Screen);      /* every tick, for one that keeps objects of its own (over Paint) */
    bool (*Button)(Button_t B);          /* a press; true = used */
    void (*Close)(void);                 /* optional: the screen is left, free what it holds */
    bool (*Glass)(void);                 /* optional: the running game shows through */
    bool OwnRepeat;                      /* it handles a held Up or Down by itself */
    bool Stays;                          /* it goes on when the main menu below it would change */
} UiScreen_t;

enum { kUiMain_First, kUiMain_Games, kUiMain_Favourites, kUiMain_Settings, kNumUiMain };

OSD_Result_t UiNav_Initialize(OSD_Widget_t *Widget);
/* Pick names the screen for this place now (the first one depends on what is running).
 * Without Pick the place is skipped. */
void UiNav_SetMain(unsigned Slot, const UiScreen_t *(*Pick)(void));
void UiNav_Push(const UiScreen_t *Screen);
void UiNav_Back(void);
void UiNav_GoMain(unsigned Slot);
const UiScreen_t *UiNav_Current(void);
bool UiNav_AtMain(void);
/* B on a main menu returns to the running game, or to the first menu without one. */
void UiNav_RegisterResume(bool (*GameRunning)(void), void (*CloseMenu)(void));
/* Asked every tick: a screen to show over the first menu, for the save state buttons. */
void UiNav_RegisterShortcut(const UiScreen_t *(*Take)(void));
void UiNav_RegisterWifi(bool (*Connected)(void));

/* A list's selection. Move handles Up and Down, and wraps on a fresh press only. */
typedef struct UiList { unsigned Selected; uint32_t SinceMs; } UiList_t;
bool UiList_Move(UiList_t *List, Button_t B, unsigned Count);
void UiList_Select(UiList_t *List, unsigned Index);
