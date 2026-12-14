# Backlight brightness curve (gb-gbc test core)

Status: test core, 2026-12-15, branch `halcyon/brightness-curve`. Built and simulated, not yet tried on a Chromatic. The goal is a lowest brightness that is darker than 1.3.0's, with the 16 levels spaced by eye and the same maximum. This is option 1 (slower PWM and a new curve). Option 2 (also dimming the picture) waits for the hardware comparison below.

## How the backlight works in 1.3.0

All five cores drive the backlight the same way, from their own copy of `system_monitor.sv` (gb-gbc-next uses gb-gbc's copy, see below).

- **Clock.** The PWM counter runs on `gClk`, PLL output `clkout3`, 8.388608 MHz (one tick is 119.2 ns).
- **Period and frequency.** `lcdcount` is 8 bits. The code says to count to 448 and wrap, but an 8-bit counter is always below 448, so it simply wraps at 256. Period 256 ticks (30.5 us), **32.768 kHz**.
- **Duty.** `LCD_PWM = (lcdcount <= {brightness, 4'd0})`, where `brightness` is a 4-bit register (0 to 15). The pin is high for 16 x brightness + 1 ticks per period: 1, 17, 33 ... 241 out of 256. `top.v` also keeps it off until the panel has sent three frames and during a core reload.
- **From the MCU.** The menu level is 1 to 16 (`mcu/components/osd/status/brightness.c`, saved as setting `backlight`, default 7). `mcu/main/fpga_tx.c` sends level - 1 (0 to 15) as UART command **0x05** (`kTxCmd_BacklightCtl`, two bytes), and `system_monitor.sv` stores it in `brightness` when `rx_address == 5`.
- **In a game.** Menu + Left/Right is handled in the FPGA itself (`system_monitor.sv`). The FPGA then ignores the next three 0x05 writes and reports the level on telemetry channel 3 (`audio_brightness`, bits 11:8); `mcu/main/fpga_rx.c` turns it back into 1 to 16 and saves it.
- **Power save.** On AA batteries below about 2.55 V the core forces `brightness` to 0 (the lowest level) until the voltage recovers.

### The analysis, checked

| Claim | Verdict |
|---|---|
| Each core drives the backlight with PWM | Right. The same code is in gb-gbc, gb-gbc-next (shared file), game-gear, nes and lynx, all on the 8.388608 MHz `gClk`. |
| 16 levels in even steps of 16/256: level 1 is 1/256, level 2 is 17/256, up to 16 at 241/256 | Right, counting menu levels 1 to 16 (FPGA values 0 to 15). The steps are even in duty, so the bottom steps are huge to the eye (level 2 is 17 times level 1) and the top ones small (level 16 is 7% above level 15). The MCU comment "the FPGA has 15 levels" is wrong: it has 16. |
| At level 1 the on-time is one FPGA clock tick | Right: 119 ns every 30.5 us. Whether the backlight driver honours it can't be told from the source, because the driver chip isn't named anywhere in the repo. A boost driver typically needs several of its own switching cycles, around a microsecond each, to deliver a pulse, so level 1 is probably brighter, or less steady, than 0.39% suggests. |
| The colour temperature tables live in the cores, so the MCU can only dim menus | Right. Colour temperature is applied to the game's pixels in `vid_system_top.v`. The MCU draws only the menu overlay, and its only control of the backlight is choosing one of the FPGA's 16 levels, so neither a darker backlight nor picture dimming in a game can be done from the MCU. |

## The change (option 1, gb-gbc)

`fpga/cores/gb-gbc/src/rtl/BSP/system_monitor.sv` and one line of `fpga/cores/gb-gbc/src/top.v`:

- **Period 8192 ticks, 1.024 kHz** (976.6 us), five times the ~200 Hz where PWM flicker becomes visible. It is taken from `top.v`'s free-running 23-bit `secondCounter` (new `system_monitor` input `bl_count`, its low 13 bits), so the PWM no longer has a counter of its own.
- **On-time from a 16-entry table in 8-tick steps:** on = 7712 x ((level + 2) / 18) ^ 3.3 ticks for menu levels 1 to 15, rounded to 8, and 7712 for level 16. 7712/8192 is exactly 241/256, the old maximum. The curve gives nearly even steps in CIE L* (perceived lightness), about 6.4 L* per step, a little smaller at the very bottom.
- **The lowest level is 24 ticks, 2.9 us on**, 24 times the old 119 ns pulse, at 0.29% duty.
- The table and the output are registered (one `gClk` each), which keeps the pin glitch-free and the cost low (see below).
- The UART command, the 0 to 15 values, Menu + Left/Right, the telemetry, power save and the setting are all unchanged. No MCU change.

| Level | 1.3.0 duty | New on-time | New duty | New L* |
|---|---|---|---|---|
| 1 | 0.39% (0.12 us) | 24 ticks, 2.9 us | 0.29% | 2.6 |
| 2 | 6.64% | 56 ticks, 6.7 us | 0.68% | 6.2 |
| 3 | 12.89% | 112 ticks, 13.4 us | 1.37% | 11.7 |
| 4 | 19.14% | 208 ticks, 24.8 us | 2.54% | 18.1 |
| 5 | 25.39% | 344 ticks, 41.0 us | 4.20% | 24.3 |
| 6 | 31.64% | 528 ticks, 62.9 us | 6.45% | 30.5 |
| 7 (default) | 37.89% | 784 ticks, 93.5 us | 9.57% | 37.1 |
| 8 | 44.14% | 1112 ticks, 132.6 us | 13.57% | 43.6 |
| 9 | 50.39% | 1520 ticks, 181.2 us | 18.55% | 50.2 |
| 10 | 56.64% | 2024 ticks, 241.3 us | 24.71% | 56.8 |
| 11 | 62.89% | 2632 ticks, 313.8 us | 32.13% | 63.4 |
| 12 | 69.14% | 3368 ticks, 401.5 us | 41.11% | 70.3 |
| 13 | 75.39% | 4224 ticks, 503.5 us | 51.56% | 77.0 |
| 14 | 81.64% | 5232 ticks, 623.7 us | 63.87% | 83.9 |
| 15 | 87.89% | 6384 ticks, 761.0 us | 77.93% | 90.7 |
| 16 | 94.14% | 7712 ticks, 919.3 us | 94.14% | 97.7 |

Ticks are 119.2 ns, out of 8192. L* assumes light output follows duty.

Things to expect:

- **Every level but 16 is dimmer than before.** A saved level keeps its number, so the default 7 drops from 38% to about 10%. The old 7 sits between the new 11 and 12. This is what spacing by eye means: 1.3.0 spent 14 of its 16 levels on the brightest two thirds of the range.
- **Power save** uses level 1, so on low AA batteries the screen is now much darker than in 1.3.0.
- **Level 1 if the old pulse was honoured:** 0.29% against 0.39%, a quarter darker. If the driver stretched the old 119 ns pulse to a microsecond or more, the old level 1 was really 3% or more, and the new one is ten or more times darker.

### Logic cost

After place and route, against 1.3.0 (origin/main rebuilt here): Logic 22920 against 22914 (**+6**), CLS 11511 against 11514, Register 11433 against 11429 (+4: the 10-bit table and the output register, less the old 8-bit counter).

Getting there took a few tries, recorded here because gb-gbc has no room:

- The first version (own 13-bit counter, combinational 13-bit table) cost +48 Logic and left 494 nets unrouted with place option 1 (659 with option 2).
- Using `secondCounter` and a 10-bit table still cost +30 in synthesis: Gowin merged the table into the compare. Registering the table cut that to +8 (synthesis 22798 against 22790).
- At that size the core routes with place option 1, but whether pclk meets 33.554 MHz depends on placement (the tight path is the existing cartridge path `u_cart/CART_DIN_r1` to `CART_A`, a half-cycle path; 1.3.0 met it by 0.023 ns). Equivalent netlists gave pclk 32.4 to 33.0 MHz; registering the output as well gave 33.77 MHz. Place options 0, 2 and 3, and route option 1, all left nets unrouted.
- origin/main rebuilt on this PC with option 1 gives the 1.3.0 result again (Logic 22914, pclk 33.606 MHz, no violations), so the misses came from the change, not the tools.

### gb-gbc-next gets it too

gb-gbc-next has no `system_monitor.sv` or `top.v` of its own: its `sources.tcl` and `build.tcl` use gb-gbc's. Its next build picks up the new curve. It has not been built or checked here; it is the fullest core (CLS 11519/11520 in 1.3.0) and also only just met timing, so that build needs its own utilisation and timing check, and may need the same kind of search.

## Simulation

`fpga/cores/gb-gbc/tests/backlight/run.sh` cuts the PWM out of the real `system_monitor.sv` and runs it in Icarus Verilog with a counter that behaves like `secondCounter`. It also checks that `top.v` still feeds `bl_count` from `secondCounter[12:0]` and that `secondCounter` still wraps at 2^23. For every level: one pulse per 8192 ticks, the on-time matches the formula, each level is brighter than the one below; and the pin stays low while the unit appears off, before LCD init and before the backlight init. 51 checks pass.

## Build

Gowin V1.9.12.04 on Windows, `fpga/cores/gb-gbc/build.tcl` unchanged (place option 1, route option 0), from the committed source:

- **Utilisation:** Logic 22920/23040 (19763 LUT, 2797 ALU), Register 11433, CLS 11511/11520, BSRAM 53/56, DSP 22.5/28.
- **Timing:** no setup or hold violations. Worst setup slack 0.095 ns (pclk, the cartridge path `CART_DIN_r1_5` to `CART_A_5`), worst hold slack 0.103 ns (xclk, PSRAM output enable).
- **Fmax (impl/pnr/magic_trick_gb_gbc.tr):** pclk 33.770 MHz (needs 33.554), hclk 17.081 (16.777), gclk 69.238 (8.389), xclk 107.018 (67.109), sclk 57.072 (40.000), usbintsclk 186.506 (125.000), PHY_CLKOUT 75.425 (60.000).
- **Bitstream:** `fpga/cores/gb-gbc/impl/pnr/magic_trick_gb_gbc.fs` (not committed), SHA-256 `309515b0781a24cada0964405cf35e184e9a7f89fc82453417def90bc5fe359a`.

## Comparing on hardware against 1.3.0

Best is two Chromatics side by side, one with 1.3.0 and one with this core; otherwise install 1.3.0's `magic-trick-gb-gbc.fs` and this one in turn. Use a dim room, set Colour temperature to Neutral on both, and look at the same screen.

**In a game** (Menu + Left/Right steps the level; a bright, mostly white screen such as a title screen or a text box shows the backlight best, then a dark scene for level 1):

1. Level 1: is the new one clearly darker? Is it steady, or does it flicker, shimmer, or light the panel unevenly (signs the driver can't follow a 2.9 us pulse)? Does it ever go fully black?
2. Levels 1, 2, 3 and 4 in turn: each step should look like a similar, small change. On 1.3.0 the jump from 1 to 2 is huge.
3. At levels 1 to 4, move your eyes quickly across the screen or wave the Chromatic: a trail of separate images (phantom array) means 1 kHz is visible to you.
4. At levels 1 to 4, with the sound off, listen close to the unit: a 1 kHz whine would come from the backlight driver or its inductor.
5. Level 16 should match 1.3.0's level 16.

**In the menu** (Settings > Brightness & sound > Brightness, Left/Right): step through 1 to 4 and check the same things on the dark menu panels, where a too-dark level 1 shows as text that is hard to read in a dim room, and uneven lighting shows on the flat backgrounds.

Report: whether level 1 is darker, usable and steady; whether 1 to 4 look evenly spaced; any flicker, whine or uneven lighting; and which new level matches the 1.3.0 level you normally use. If level 1 flickers or is uneven, try a slower PWM (`bl_count` from `secondCounter[13:1]`, 512 Hz, doubling every on-time) or a larger first table entry; if 1 kHz is visible, a faster one (2.048 kHz from `secondCounter[11:0]`, the table halved, level 1 raised). Each is a change to the counter bits and the table only, but every rebuild of gb-gbc needs the timing check above.

## The other cores

Game Gear, NES and Lynx each have their own `src/rtl/BSP/system_monitor.sv` with the identical 8-bit PWM (`lcdcount` at line 412, the compare at line 421), on the same 8.388608 MHz `gClk`, and each `top.v` has the same 23-bit `secondCounter` wrapping at 2^23. Each needs the same change: the `bl_count` input fed from `secondCounter[12:0]`, the registered table and the registered compare, copied from gb-gbc; then a rebuild with a utilisation and timing check, and the new bitstream pinned in `installer/core.py`. Do it after the hardware comparison settles the frequency and the table, so all five cores match.
