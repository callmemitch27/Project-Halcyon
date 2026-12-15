# Battery percentage and bars

Status: test build, 2026-12-15, branch `halcyon/brightness-curve` (MCU only). Built and host-tested, not yet tried on a Chromatic. The curves are first guesses until a run-down log from a real unit replaces them.

## What it shows

- **ModRetro's rechargeable pack:** a percentage in the menu's title bar, left of the battery icon (and of the Wi-Fi icon when it is on). The icon fills by the same percentage. It turns yellow at 20% and red at 8%.
- **AA cells:** no number, but the icon fills in 4 bars. It turns yellow at 1 bar and red at none.
- **Settings > Brightness & sound > AA batteries:** Rechargeable (the default, ModRetro's own tuning for 1.2 V NiMH) or Alkaline. It picks the voltage steps of the bars. With the pack in, the row is greyed out and reads "ModRetro pack".

## Why the pack gets a number and AA cells don't

- The FPGA measures the battery voltage and reports it about every 1.3 s. An external switch picks the AA holder or the pack, and the FPGA reports which (`kRxCmd_VoltageAA` or `kRxCmd_VoltageLiPo` in `mcu/main/fpga_rx.c`).
- The pack's charger (BQ24296M) has no fuel gauge, so the percentage comes from the voltage alone. A Li-ion cell's voltage falls steadily enough for that.
- AA chemistry can't be measured: alkaline cells start near 1.5 V and fall evenly, NiMH cells sit near 1.2 V for most of their charge and then drop. The same voltage means very different charge, so AA cells get coarse bars and a setting to say which kind is in.

## How it works

`mcu/components/battery/battery_level.c` (pure functions, host test `battery_level_test.c`) and `battery.c`:

- **Smoothing.** Each reading moves a running average 11.5% of the way (about 10 s at one reading per 1.3 s). Only a new kind of battery starts it again: a reading far off (a load spike) just nudges it.
- **Pack percentage.** Piecewise linear on the smoothed voltage, as the FPGA reports it. That reads about 0.4 V under the cell: a full pack (charger "done", REG08 `0xB4`) read 3.734 V on a Chromatic, where a Li-ion cell rests near 4.15 V. The curve is a typical Li-ion one scaled to that reading:

  | Volts | 3.72 | 3.65 | 3.58 | 3.51 | 3.45 | 3.41 | 3.37 | 3.30 | 3.19 | 3.05 |
  |---|---|---|---|---|---|---|---|---|---|---|
  | % | 100 | 90 | 78 | 62 | 45 | 30 | 18 | 9 | 4 | 0 |

  0% sits above ModRetro's depleted level (3.00 V), so 0% shows before the unit turns off.
- **Steady number.** Playing and the backlight move the voltage. On battery the shown number only goes down, and while charging only up. While the charger says done (`kRxCmd_PMIC`, CHRG_STAT 3) it shows 100. A restart or a new kind of battery starts from the reading again.
- **AA bars.** The lowest voltage for 4, 3, 2 and 1 bars:

  | AA batteries | 4 | 3 | 2 | 1 |
  |---|---|---|---|---|
  | Rechargeable | 3.55 V | 3.35 V | 3.15 V | 2.90 V |
  | Alkaline | 3.95 V | 3.60 V | 3.25 V | 2.90 V |

  These are the reported voltages, which read below the cells (ModRetro notes about 0.4 V lost in the switch). Power save (forced lowest brightness below about 2.55 V) and the low battery icon in games are unchanged.

## The run-down log (battlog)

To replace the guesses with real curves. Over the USB console (the installer's serial port, 115200 baud):

- `battlog start` clears the log and starts recording: a sample every 2 minutes, from 15 s after each power-on.
- Unplug USB, set a brightness and play until the Chromatic turns itself off. Samples are kept in NVS, so they survive that.
- Plug in again and send `battlog print`. It prints CSV: sample, minute since power-on, volts, pack or AA, charging, playing, brightness, and the percentage and bars this build would show. `# power on` marks each restart.
- `battlog stop` stops; `battlog clear` empties it. It holds 360 samples (12 hours) and then stops by itself.

Each sample is 4 bytes in NVS namespace `battlog` (chunks `c0` to `c5` of 60 samples, count `n`, switch `on`), so recording rewrites at most 240 bytes every 2 minutes.

Useful runs: the pack from full to off at the default brightness; the same with fresh alkaline AAs; and with charged NiMH AAs. Then the pack table and the bar steps are set from where each run's time falls in quarters (bars) or percent (pack).

## Hardware check

1. With the pack: does the number look sensible after a full charge (95 to 100) and fall steadily while playing, without jumping back up?
2. With AA cells: 4 bars when fresh? Does the AA batteries setting change the bars at once?
3. In the menu, with Wi-Fi on, the percentage moves left of the Wi-Fi icon and a long title scrolls before it.
