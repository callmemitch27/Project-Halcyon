#pragma once
/* Trade partner (docs/trade-partner.md): the ESP32 plays the other Game Boy in
 * Pokemon Crystal's Trade Center. What is said is in components/trade; this is
 * the task that runs it. Turned on in Settings > Wi-Fi & USB > Trade partner
 * (components/osd/system/trade_mode.c), never saved. Built only with
 * CONFIG_CHROMAGIC_WIFI_FILES, like the wireless link it shares the port with. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void TradePartner_Init(void);
void TradePartner_RegisterConsoleCommands(void);
/* A link-port event from the FPGA, while the partner has the port (link_port.c). */
void TradePartner_OnFpgaEvent(const uint8_t *Payload, size_t Len);
/* Another game was loaded, or the game was stopped (virtual_cart.c). */
void TradePartner_OnGameChanged(void);
