#pragma once
/* Wireless link cable (docs/link-cable.md): the Game Boy link port between
 * Chromatics. Two players speak Shiny Relay's CWL2; four players run the
 * four-player adapter (components/cwl/dmg07.c). Either goes over the saved
 * Wi-Fi network or direct (ESP-NOW, no router), as Settings > Wi-Fi & USB
 * chooses (components/osd/system/link_mode.c). Built only with
 * CONFIG_CHROMAGIC_WIFI_FILES (wifi_link.c). */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void WifiLink_Init(void);
void WifiLink_RegisterConsoleCommands(void);
/* A link-port event from the FPGA (system monitor channel 0x0E). */
void WifiLink_OnFpgaEvent(const uint8_t *Payload, size_t Len);
/* True while the link owns Wi-Fi (Wi-Fi Files must wait). */
bool WifiLink_IsActive(void);
