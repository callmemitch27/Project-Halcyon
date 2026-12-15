#pragma once

/* Halcyon battlog (docs/battery-level.md): while recording, a sample of the
 * battery every 2 minutes is kept in NVS, so a run-down test survives the
 * unit switching itself off. Console: battlog start | stop | clear | print. */

void BattLog_Init(void);                  /* starts the sampling task */
void BattLog_RegisterConsoleCommand(void);
