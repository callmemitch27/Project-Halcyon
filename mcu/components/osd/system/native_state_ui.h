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
enum { kNativeStateSlots = 3, kNativeStateAutoSlot = 3, kNativeStateAutos = 5 };
/* The automatic ones, newest first: Slot 3 is the latest, 4 to 7 are older. Seconds:
 * the play time in the game when it was made, if known (Timed). */
typedef struct { uint8_t Slot; bool Timed; uint32_t Seconds; } NativeStateAuto;
typedef enum { kNativeAutosNone, kNativeAutosReading, kNativeAutosReady, kNativeAutosFailed } NativeAutosState;
static inline char NativeStateSlotName(unsigned N) { return N == kNativeStateAutoSlot ? 'A' : (char)('0' + N); }
typedef struct {
    /* Valid: the current slot can be loaded. ValidMask bit n-1: slot n can be loaded. */
    bool Supported, Valid, Shortcuts, Available;
    uint8_t ValidMask, Slot; /* Slot: 1-2, used by the shortcuts and the last manual action. */
    uint8_t OpSlot;          /* the slot of the running or last action, 1-7 */
    NativeStatePhase Phase;
    /* The menu closes by itself shortly: show the result large, then go. */
    bool Closing;
    char Message[64];
    /* Read from the SD card when asked for. */
    NativeAutosState AutosState;
    uint8_t AutoCount;
    NativeStateAuto Autos[kNativeStateAutos];
} NativeStateView;
typedef void (*NativeStateRead)(NativeStateView *);
typedef bool (*NativeStateRequest)(bool Load, unsigned Slot);
typedef void (*NativeStateShortcuts)(bool Enabled);
void NativeStateUI_Register(NativeStateRead Read, NativeStateRequest Request, NativeStateShortcuts Shortcuts);

void NativeStateUI_RequestOpen(void);
/* Halcyon quick menu: the controller's view, and a save (Load false) or load
 * of Slot 1-3, or a load of a listed automatic one (3-7); false when the controller turns the request down. */
void NativeStateUI_ReadView(NativeStateView *View);
void NativeStateUI_SetShortcuts(bool On);
bool NativeStateUI_Request(bool Load, unsigned Slot);
bool NativeStateUI_TakeOpenRequest(void);
/* Reads the list of automatic ones again; the view says when it is there. */
void NativeStateUI_RegisterAutos(void (*Ask)(void));
void NativeStateUI_AskAutos(void);
