#pragma once
/* Wireless link cable (docs/link-cable.md): the Game Boy link port over Wi-Fi
 * between two units, speaking Shiny Relay's CWL2 packets on the LAN. Built
 * only with CONFIG_CHROMAGIC_WIFI_FILES (wifi_link.c). */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void WifiLink_Init(void);
void WifiLink_RegisterConsoleCommands(void);
/* A link-port event from the FPGA (system monitor channel 0x0E). */
void WifiLink_OnFpgaEvent(const uint8_t *Payload, size_t Len);
/* True while the link owns Wi-Fi (Wi-Fi Files must wait). */
bool WifiLink_IsActive(void);
