#pragma once
/* Halcyon: 2x speed for Game Boy and Game Boy Color games from the SD card, set in
 * the quick menu. On lasts until the game stops; Always is also there the next time
 * this game starts. The FPGA also runs at 2x while Menu+B is held; that needs no MCU
 * state. */
#include <stdbool.h>

typedef enum { kSpeedOff, kSpeedOn, kSpeedAlways, kNumSpeedModes } SpeedMode_t;

/* Available: whether the running core can do it (GB/GBC). Send: tells the FPGA
 * (UART 0x14), only when the speed changes. Keep: remembers Always for the running
 * game, or forgets it; false when it could not. All are set by main. */
typedef bool (*FastForwardAvailable)(void);
typedef void (*FastForwardSend)(bool On);
typedef bool (*FastForwardKeep)(bool Always);
void FastForwardUI_Register(FastForwardAvailable Available, FastForwardSend Send, FastForwardKeep Keep);

bool FastForwardUI_Available(void);
SpeedMode_t FastForwardUI_Mode(void);
/* False when it could not be remembered (the mode is then what is true: On in place
 * of Always, or still Always), or when it is not available. */
bool FastForwardUI_SetMode(SpeedMode_t Mode);
/* A game started; Always: it was remembered for this one. */
void FastForwardUI_Started(bool Always);
/* The game stops or another starts: normal speed. What is remembered stays. */
void FastForwardUI_Off(void);
/* Normal speed while a game loads or stops or a save state is written or read. In pairs. */
void FastForwardUI_Hold(void);
void FastForwardUI_Release(void);
