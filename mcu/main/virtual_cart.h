#pragma once
#include "auto_history.h"

#include "esp_err.h"

#include <stdbool.h>
#include <stdint.h>

esp_err_t VirtualCart_Start(const char *pPath);
esp_err_t VirtualCart_Stop(void);
bool VirtualCart_IsActive(void);
/* Halcyon: the running SD game's ROM path (false when no SD game runs). */
bool VirtualCart_ActiveRomPath(char *pPath, size_t Size);
bool VirtualCart_IsBusy(void);

esp_err_t VirtualCart_RegisterConsoleCommands(void);

esp_err_t VirtualCart_StateCapture(bool load);

/* True when the last successful native save could not be written to the SD card. */
bool VirtualCart_LastStateSdFailed(void);
/* After a failed load: the state was saved by the other Game Boy core (its state layout
 * differs), not damaged. Reset by every VirtualCart_StateCaptureSlot. */
bool VirtualCart_LastStateOtherCore(void);
esp_err_t VirtualCart_NativeInfo(bool *Supported, bool *Valid, bool *Uncertain, uint32_t *Session);
void VirtualCart_RegisterStateWait(void (*Callback)(void));

esp_err_t VirtualCart_StateCaptureForSession(bool load, uint32_t Session);

/* Three save-state slots per game (1-3). Bit n-1 of ValidMask: slot n can be loaded. */
esp_err_t VirtualCart_NativeSlotInfo(bool *Supported, uint8_t *ValidMask, bool *Uncertain, uint32_t *Session);
/* Halcyon: the running game's auto saves, newest first, for the menu's list. Slot
 * is what StateCaptureSlot loads: 3 for the latest, 4 to 7 for the older ones.
 * ESP_ERR_NOT_FINISHED: busy, ask again. */
typedef struct { uint8_t Slot; bool Timed; uint32_t Seconds; } VirtualCartAutoSave_t;
esp_err_t VirtualCart_AutoSaves(VirtualCartAutoSave_t List[kAutoHistoryMax], unsigned *Count, uint32_t Session);
esp_err_t VirtualCart_StateCaptureSlot(bool load, unsigned Slot, uint32_t Session);
