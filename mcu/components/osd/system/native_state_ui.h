#pragma once
#include "osd_shared.h"
#include <stdbool.h>
#include <stdint.h>
typedef enum {
    kStateUIIdle, kStateUIWaiting, kStateUISaving, kStateUILoading,
    kStateUISaved, kStateUILoaded, kStateUIError
} NativeStatePhase;
/* Slots 1 and 2 are manual. Slot 3 is "A": written automatically when you
 * quit or switch game, and only loaded from the menu. */
enum { kNativeStateSlots = 3, kNativeStateAutoSlot = 3 };
static inline char NativeStateSlotName(unsigned N) { return N == kNativeStateAutoSlot ? 'A' : (char)('0' + N); }
typedef struct {
    /* Valid: the current slot can be loaded. ValidMask bit n-1: slot n can be loaded. */
    bool Supported, Valid, Shortcuts, Available;
    uint8_t ValidMask, Slot; /* Slot: 1-2, used by the shortcuts and the last manual action. */
    uint8_t OpSlot;          /* the slot of the running or last action, 1-3 */
    NativeStatePhase Phase;
    /* The menu closes by itself shortly: show the result large, then go. */
    bool Closing;
    char Message[64];
} NativeStateView;
typedef void (*NativeStateRead)(NativeStateView *);
typedef bool (*NativeStateRequest)(bool Load, unsigned Slot);
typedef void (*NativeStateShortcuts)(bool Enabled);
void NativeStateUI_Register(NativeStateRead Read, NativeStateRequest Request, NativeStateShortcuts Shortcuts);
OSD_Result_t NativeStateUI_Draw(void *Screen);
OSD_Result_t NativeStateUI_OnButton(Button_t Button, ButtonState_t State, void *Arg);
OSD_Result_t NativeStateUI_OnTransition(void *Arg);
bool NativeStateUI_HandlesButton(Button_t Button);
bool NativeStateUI_IsOpen(void);
void NativeStateUI_Open(void);

void NativeStateUI_RequestOpen(void);
/* Halcyon quick sheet: the controller's view, and a save (Load false) or load
 * of Slot 1-3; false when the controller turns the request down. */
void NativeStateUI_ReadView(NativeStateView *View);
void NativeStateUI_SetShortcuts(bool On);
bool NativeStateUI_Request(bool Load, unsigned Slot);
bool NativeStateUI_TakeOpenRequest(void);
