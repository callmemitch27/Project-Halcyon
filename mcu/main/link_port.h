#pragma once
/* The FPGA's link-port bridge has one user at a time: the wireless link cable
 * (wifi_link.c) or the trade partner (trade_partner.c). With neither, the port
 * is the physical one. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum { kLinkPort_Physical, kLinkPort_Wireless, kLinkPort_Partner } LinkPortUser_t;

/* False: someone else has it (or the same user still does). */
bool LinkPort_Claim(LinkPortUser_t User);
/* After the bridge was turned off. Ignored from anyone who does not have it. */
void LinkPort_Release(LinkPortUser_t User);
LinkPortUser_t LinkPort_User(void);
/* A link-port event from the FPGA (system monitor channel 0x0E), for whoever
 * has the port. wifi_link.c also gets those nobody waits for, and turns the
 * bridge off. */
void LinkPort_OnFpgaEvent(const uint8_t *Payload, size_t Len);
