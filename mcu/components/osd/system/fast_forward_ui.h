#pragma once
/* Halcyon: fast forward (2x) for Game Boy and Game Boy Color games from the
 * SD card. The quick sheet's FAST FORWARD row toggles it. It turns off when
 * the game stops, a state loads, or the menu is used for anything other than
 * Resume. The FPGA also runs fast forward while Menu+B is held; that needs no
 * MCU state. */
#include <stdbool.h>

/* Available: whether the running core can fast forward (GB/GBC core).
 * Send: tells the FPGA (UART 0x14). Both are set by main. */
typedef bool (*FastForwardAvailable)(void);
typedef void (*FastForwardSend)(bool On);
void FastForwardUI_Register(FastForwardAvailable Available, FastForwardSend Send);

/* Available: on the GB/GBC core and the game is not in GBC double speed. */
bool FastForwardUI_Available(void);
/* Why the row is greyed out (status line). */
const char *FastForwardUI_Unavailable(void);
/* GBC double speed, from the FPGA's status (the FPGA never runs fast forward
 * then). Cleared when a game starts. */
void FastForwardUI_SetDoubleSpeed(bool Double);
bool FastForwardUI_IsOn(void);
/* Sends only when the state changes. Set(true) does nothing when not available. */
void FastForwardUI_Set(bool On);
void FastForwardUI_Off(void);
