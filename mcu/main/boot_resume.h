#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "esp_err.h"

typedef struct {
    esp_err_t Result;
    bool Present;
    /* A dedicated Halcyon cart (header title "MAGIC TRICK", written by
     * tools/mtcart.py): its single game boots instead of the cart's own
     * explanation program. */
    bool MagicTrick;
} BootResumeCartridge_t;

/* Probe once as soon as UART/QSPI are ready, before UI setup and startup waits.
 * The existing maintenance command resets the core, even for a read-only probe. */
BootResumeCartridge_t BootResume_CheckCartridge(void);
/* A plain cartridge found by the check stays held (not running) until this is
 * called, right after the intro, so it boots once the intro is over. */
void BootResume_ReleaseCartridge(void);
/* Hands the start-up hold to the caller (cart_store's staging session):
 * true when the cartridge was still held, which the caller now ends. */
bool BootResume_TakeHeldCartridge(void);
/* Whether the start-up hold is still on (the cartridge kept in maintenance). */
bool BootResume_CartridgeHeld(void);
/* A normal cartridge was found at start-up and no other game has been started since. */
bool BootResume_CartridgePlaying(void);
/* A game was started from the menu or the console: its load takes the cartridge's place, even if it fails. */
void BootResume_GameStarted(void);
/* The cartridge's header title in title case ("Tetris"); false if none was read. */
bool BootResume_CartridgeTitle(char *Title, size_t Size);
/* The menu opened at power-on over a cartridge (Start-up Home) is still the
 * first one: the cartridge runs under it but has not been played yet. Turns
 * false for good once that menu closes or a game starts. UI task. */
bool BootResume_CartridgeWaiting(void);
/* A start-up continuing a core switch: open the menu overlay over the loading
 * card the caller drew. BootResume_Run calls Hide and closes the overlay once
 * the game runs (or leaves the menu up when it falls back). */
bool BootResume_ShowSwitchCard(void (*Hide)(void));
/* Use the early result after UI, console and power task are ready. An unknown
 * result falls back to the menu rather than probing a running cartridge late. */
void BootResume_Run(const BootResumeCartridge_t *Cartridge);
/* Power-on intro. Call after LVGL/display setup but before the LVGL timer
 * task starts drawing. Present() must send Frame to the OSD and return once
 * the transfer is complete. Skips after a core switch, in PC mode, or while
 * a button is held; any button press ends it early.
 * Returns true when it played (the caller may skip its startup delay). */
#include <stdint.h>
bool BootResume_PlayIntro(const BootResumeCartridge_t *Cartridge,
                          uint16_t *Frame, void (*Present)(void));
