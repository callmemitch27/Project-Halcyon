# Backlight brightness curve (gb-gbc test core)

Status: test core, 2026-12-15, branch `halcyon/brightness-curve`. Built and simulated, not yet tried on a Chromatic. The goal is a lowest brightness that is darker than 1.3.0's, with the rest of the range as it was. This is option 1 (slower PWM, darker bottom levels). Option 2 (also dimming the picture) waits for the hardware comparison below.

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

- **Period 8192 ticks, 1.024 kHz** (976.6 us), five times the ~200 Hz where PWM flicker becomes visible. It is taken from `top.v`'s free-running 23-bit `secondCounter` (new `system_monitor` input `bl_count`, its low 13 bits), so the PWM no longer has a counter of its own. The long period is what lets the lowest level be a pulse the driver can follow.
- **Levels 5 to 16 keep 1.3.0's duty exactly:** 512 x (level - 1) + 32 ticks out of 8192, the same 16 x (level - 1) + 1 out of 256 as before, from 25.4% to 94.1%.
- **Levels 1 to 4 are darker,** in even ratios of about 3 between the new lowest level and level 5: 24, 72, 224 and 680 ticks.
- **The lowest level is 24 ticks, 2.9 us on**, 24 times the old 119 ns pulse, at 0.29% duty.
- The on-times come from a 16-entry table in 8-tick steps. The table and the output are registered (one `gClk` each), which keeps the pin glitch-free and the cost low (see below).
- The UART command, the 0 to 15 values, Menu + Left/Right, the telemetry, power save and the setting are all unchanged. No MCU change.

| Level | 1.3.0 duty | New on-time | New duty |
|---|---|---|---|
| 1 | 0.39% (0.12 us) | 24 ticks, 2.9 us | 0.29% |
| 2 | 6.64% | 72 ticks, 8.6 us | 0.88% |
| 3 | 12.89% | 224 ticks, 26.7 us | 2.73% |
| 4 | 19.14% | 680 ticks, 81.1 us | 8.30% |
| 5 to 16 | 25.39% to 94.14% | 512 x (level - 1) + 32 ticks | same as 1.3.0 |

Ticks are 119.2 ns, out of 8192.

Things to expect:

- **Levels 5 to 16 look as they did,** assuming the driver's light output follows duty at both frequencies. The default 7 stays at 37.9%.
- **Levels 1 to 4 are dimmer,** and the steps between them are about the same size to the eye.
- **Power save** uses level 1, so on low AA batteries the screen is now darker than in 1.3.0.
- **Level 1 if the old pulse was honoured:** 0.29% against 0.39%, a quarter darker. If the driver stretched the old 119 ns pulse to a microsecond or more, the old level 1 was really 3% or more, and the new one is ten or more times darker.
- **An earlier version of this branch** spaced all 16 levels evenly by eye (on = 7712 x ((level + 2) / 18) ^ 3.3). That made every level but 16 dimmer and left only levels 12 to 16 above the old default, so it gave less control at the bright end. It was replaced by this one.

### Logic cost

After place and route, against 1.3.0 (origin/main rebuilt here): Logic 22901 against 22914 (**-13**), CLS 11501 against 11514, Register 11436 against 11429 (+7: the 4-bit level, the 10-bit table and the output register, less the old 8-bit counter).

Getting there took a few tries, recorded here because gb-gbc has no room:

- The first version (own 13-bit counter, combinational 13-bit table) cost +48 Logic and left 494 nets unrouted with place option 1 (659 with option 2).
- Using `secondCounter` and a 10-bit registered table brought it to a few LUTs. Whether pclk then meets 33.554 MHz depends on placement: the tight path is the existing cartridge path `u_cart/CART_DIN_r1` to `CART_A`, a half-cycle path that 1.3.0 met by 0.023 ns.
- With the darker levels 1 to 4, 11 builds missed: place options 1 and 3, the table written as arithmetic, retiming, route option 1 and nudged table values gave pclk 31.0 to 33.0 MHz or left nets unrouted (options 0, 2 and 4).
- Registering the 4-bit level in front of the table passed with both place option 1 (pclk 33.606) and option 3 (35.980). Comparing with `<=` against values one lower also passed (33.580). The committed core uses the registered level with option 3, the widest margin. The extra register delays a level change by one 119 ns clock, which nobody can see.
- origin/main rebuilt on this PC with option 1 gives the 1.3.0 result again (Logic 22914, pclk 33.606 MHz, no violations), so the misses came from the change, not the tools.

### gb-gbc-next gets it too

gb-gbc-next has no `system_monitor.sv` or `top.v` of its own: its `sources.tcl` and `build.tcl` use gb-gbc's. It is the fullest core (CLS 11519/11520 in 1.3.0), and with gb-gbc's table it did not fit: 9 to 15 LUTs unplaced with place options 1 to 4, and 291 nets unrouted without the level register.

It now builds the same values a cheaper way: levels 5 to 16 are 64 x level + 4, which is the level's 4 bits followed by `000100`, so only levels 1 to 4 need a table. The switch `HALCYON_BL_FROM_LEVEL` picks this form; it is set in `gb-gbc-next/src/rtl/halcyon_defines.v`, listed first in its `sources.tcl`. gb-gbc keeps the lookup table, because the bit form left 65 LUTs unplaced there.

gb-gbc-next, Gowin V1.9.12.04, place option 3: no setup or hold violations, pclk 39.162 MHz (needs 33.554), hclk 16.783 (needs 16.777, a thin margin), Logic 23000/23040, CLS 11515/11520, bitstream SHA-256 `1c6dc3ca0d5e44c06ce1220979ed087ade9f3416a093eb61f5557c87568f9d00` (not committed).

## Simulation

`fpga/cores/gb-gbc/tests/backlight/run.sh` cuts the PWM out of the real `system_monitor.sv` and runs it in Icarus Verilog with a counter that behaves like `secondCounter`. It also checks that `top.v` still feeds `bl_count` from `secondCounter[12:0]` and that `secondCounter` still wraps at 2^23. For every level: one pulse per 8192 ticks, the on-time matches the table, each level is brighter than the one below; and the pin stays low while the unit appears off, before LCD init and before the backlight init. 51 checks pass, for both forms of the table (the script runs it twice, the second time with `HALCYON_BL_FROM_LEVEL`).

## Build

Gowin V1.9.12.04 on Windows, `fpga/cores/gb-gbc/build.tcl` with place option 3 (was 1), route option 0, from the committed source:

- **Utilisation:** Logic 22901/23040, Register 11436, CLS 11501/11520, BSRAM 53/56, DSP 22.5/28.
- **Timing:** no setup or hold violations. Worst setup slack 0.076 ns (hclk, `lcdc_7` to the VRAM clock enable), worst hold slack 0.130 ns (virtual cartridge cache).
- **Fmax (impl/pnr/magic_trick_gb_gbc.tr):** pclk 35.980 MHz (needs 33.554), hclk 16.820 (16.777), gclk 78.031 (8.389), xclk 82.707 (67.109), sclk 54.780 (40.000), usbintsclk 172.986 (125.000), PHY_CLKOUT 66.846 (60.000).
- **Bitstream:** `fpga/cores/gb-gbc/impl/pnr/magic_trick_gb_gbc.fs` (not committed), SHA-256 `e4f138052de164c44369e6186314ae44d78dbb22f549734ec1f7fcc2620d239c`.

## Comparing on hardware against 1.3.0

Best is two Chromatics side by side, one with 1.3.0 and one with this core; otherwise install 1.3.0's `magic-trick-gb-gbc.fs` and this one in turn. Use a dim room, set Colour temperature to Neutral on both, and look at the same screen.

**In a game** (Menu + Left/Right steps the level; a bright, mostly white screen such as a title screen or a text box shows the backlight best, then a dark scene for level 1):

1. Level 1: is the new one clearly darker? Is it steady, or does it flicker, shimmer, or light the panel unevenly (signs the driver can't follow a 2.9 us pulse)? Does it ever go fully black?
2. Levels 1 to 5 in turn: each step should look like a similar change. On 1.3.0 the jump from 1 to 2 is huge.
3. At levels 1 to 4, move your eyes quickly across the screen or wave the Chromatic: a trail of separate images (phantom array) means 1 kHz is visible to you.
4. At levels 1 to 4, with the sound off, listen close to the unit: a 1 kHz whine would come from the backlight driver or its inductor.
5. Levels 5 to 16 should match 1.3.0's, level for level.

**In the menu** (Settings > Brightness & sound > Brightness, Left/Right): step through 1 to 4 and check the same things on the dark menu panels, where a too-dark level 1 shows as text that is hard to read in a dim room, and uneven lighting shows on the flat backgrounds.

Report: whether level 1 is darker, usable and steady; whether 1 to 4 look evenly spaced; any flicker, whine or uneven lighting; and whether levels 5 to 16 still match 1.3.0. If level 1 flickers or is uneven, try a slower PWM (`bl_count` from `secondCounter[13:1]`, 512 Hz, doubling every on-time) or a larger first table entry; if 1 kHz is visible, a faster one (2.048 kHz from `secondCounter[11:0]`, the table halved, level 1 raised). Each is a change to the counter bits and the table only, but every rebuild of gb-gbc needs the timing check above.

## The other cores (1.5.0)

Game Gear, NES and Lynx had the same 8-bit PWM as 1.3.0's gb-gbc. Each now has gb-gbc's block byte for byte (the `bl_count` input from `top.v`'s `secondCounter[12:0]`, the registered level, the table and the registered compare), so all five cores give the same levels. `fpga/cores/gb-gbc/tests/backlight/run.sh` simulates every core: 51 checks each.

Built on Gowin V1.9.12.04 (Windows), route option 0. "main" is main's source rebuilt here for comparison (same settings as 1.4.0; a rebuild never gives the same hash, Gowin stamps the build). Fmax is each core's own 67.109 MHz `xclk`, the tightest clock in all three; every other clock has wide room.

| Core | Build | Result | xclk | Logic | CLS |
|---|---|---|---|---|---|
| Lynx | main, place 4 | pass | 68.212 | 17184 | 10534 |
| Lynx | table, place 4 | **pass, used** | 67.110 | 17227 | 10519 |
| NES | main, place 2 | pass | 67.158 | 21357 | 11187 |
| NES | table, place 2 | 499 nets unrouted | | 21356 | 11143 |
| NES | table, place 1 | pass | 67.144 | 21349 | 11217 |
| NES | table, place 3 | pass | 67.158 | 21345 | 11128 |
| NES | table, place 4 | 31 setup violations | 65.852 | 21347 | 11418 |
| NES | `HALCYON_BL_FROM_LEVEL`, place 2 | **pass, used** | 67.132 | 21480 | 11182 |
| Game Gear | main, place 2 | pass | 67.138 | 20501 | 11113 |
| Game Gear | table, place 2 | 48 setup violations | 62.233 | 20984 | 11135 |
| Game Gear | table, place 1 | 291 nets unrouted | | 20984 | 11160 |
| Game Gear | table, place 3 | **pass, used** | 67.191 | 20981 | 11221 |
| Game Gear | table, place 4 | 134 setup violations | 59.921 | 20975 | 11378 |
| Game Gear | `HALCYON_BL_FROM_LEVEL`, place 2 | 93 setup violations | 61.728 | 20499 | 11126 |

Every build used has 0 setup and 0 hold violations and nothing unplaced or unrouted. NES keeps place option 2 because option 3 once met timing on paper but froze a PAL game after a save or load on the Chromatic (commit 9d2cf10), so NES uses the `HALCYON_BL_FROM_LEVEL` form through its own `src/rtl/halcyon_defines.v`, as gb-gbc-next does. Game Gear goes back to place option 3, which it used before the night colour temperature work. Lynx's `xclk` margin is very thin (1 kHz over), like gb-gbc-next's `hclk`.

Bitstreams, SHA-256: `installer/firmware/halcyon-lynx.fs` `c657cdc953fc0b112445a4477234a1c18cd20643254806f8768f5209d603a1e2`, `halcyon-nes.fs` `003e0cfc7b08bd232d61258374d7b9e648edbb1fffcee055ac2e249308c4ff27`, `halcyon-game-gear.fs` `6449e08b0eb07d8062e35ec391d2739ab4ebf7052219dd52548d29550614ba32`. Game Gear's tracked `impl/` was not updated with this build.

Checked on a Chromatic on 2026-12-16 (test build `halcyon-1.5.0-cores-test.1`, these three bitstreams with the 1.4.0 MCU and Game Boy cores): all three work. The checks were, in each core: levels 1 to 4 darker step by step with level 1 still lit, 5 to 16 as before and matching the Game Boy cores, power save and wake, no flicker; on NES, repeated save and load in a PAL game; on Lynx, a few minutes of play.
