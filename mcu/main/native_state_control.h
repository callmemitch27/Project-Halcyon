#pragma once
#include "esp_err.h"
#include <stdint.h>
esp_err_t NativeStateControl_Init(void);
uint16_t NativeStateControl_Buttons(uint16_t Raw);
/* Console diagnostics: run the Menu+Select (1) or Menu+Start (2) shortcut as if
 * its buttons were pressed; the controller logs each step. */
void NativeStateControl_DebugShortcut(unsigned Event);
/* Slot A resume: load slot 3 once the game at Path runs; NULL disarms. */
void NativeStateControl_ArmAutoLoad(const char *Path);
/* Close the menu and go back to the game. The FPGA drops a menu pulse while any
 * button is held, and the A or B press that asks for this still is: the worker
 * sends the pulse once every button is up, and again if the menu stays open. */
void NativeStateControl_CloseMenu(void);
