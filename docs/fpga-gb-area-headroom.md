# FPGA headroom in the Game Boy cores (parked)

Status: parked, 2026-12-14. Nothing here is needed yet. This records where logic could be freed in `fpga/cores/gb-gbc` and `fpga/cores/gb-gbc-next` when a future feature needs room, and what each saving costs. None of the changes below have been made, built or tested; the savings are estimates from the synthesis hierarchy.

## Where the cores stand

Gowin V1.9.12.04, builds of `feb338a` (wireless link bridge in both cores):

| Core | Logic | CLS | Registers | BSRAM | DSP | Tightest clock |
|---|---|---|---|---|---|---|
| gb-gbc | 22914/23040 | 11514/11520 | 11429 | 53/56 | 22.5/28 | pclk 33.606 MHz for 33.554 |
| gb-gbc-next | 23008/23040 | 11519/11520 | 11396 | 53/56 | 22.5/28 | hclk 16.783 MHz for 16.777 |

CLS (the packed logic sites) is the real limit: both cores are within a few sites of full. A LUT saved frees about half a CLS.

## Already free (removing these saves nothing)

Synthesis already prunes these, so cutting them from the sources only tidies the file lists:

- Timer and debug overlays (`overlayTimer*`, `overlayDebug.vhd`): `showTimer`, `runTimer` and `debug_system_on` are tied to 0 in `top.v`.
- Video test pattern `vid_tpg.v`: listed in `sources.tcl`, never instantiated.
- UVC video and UAC audio in `usbuvcuart_top.v`: no logic left after synthesis; the USB block is the CDC serial path only. The UVC colour correction branch in `vid_system_top.v` is pruned with it.
- `iir_filter.sv` and `audio_filter.v` from `esp32t`: listed, not instantiated (the cores use `audio_filter_deterministic.sv`).
- Rewind in `gb_statemanager`: `rewind_on` is tied to 0.

## Biggest modules (gb-gbc-next, synthesis LUT+ALU)

gb-gbc is within a few dozen LUTs of these figures for every shared module.

| Module | LUT+ALU | Registers | BSRAM | Needed on the Chromatic |
|---|---|---|---|---|
| USB stack (`u_usb_top`: PHY 1037, controller 1577, CDC UART 607, FIFOs 388) | 3950 | 1764 | 8 | Yes: USB TRANSFERS, and the installer's serial link to the MCU |
| Sound (`gbc_snd`) | 2294 | 1288 | 1 | Yes |
| CPU (T80) | 1870 | 808 | 1 | Yes |
| Video (`video.v`, sprites 462, palettes 270) | 1827 | 1042 | 1 | Yes |
| Save state engine (`gb_savestates` in `capture_engine_lowered.v`) | 1511 | 258 | 0 | Yes, for save states |
| `gb.v` own logic | 1091 | | | Yes |
| Cart backup and write (`cart_maintenance_engine`) | 1156 | 332 | 0 | Yes: documented feature |
| Virtual cart runtime (MBC3 with RTC 404, cache 425) | 1034 | 575 | 7 | Yes |
| Audio filter (3 tap IIR 530, DC blockers 2 x 157) | 938 | 604 | 0 | Partly; also 7 DSP |
| `system_monitor` (packet TX 345, core reload 115) | 863 | 695 | 0 | Yes |
| PSRAM controller and port arbiter | 677 | 212 | 0 | Yes |
| `vid_system_top` (panel, colour correction, battery overlay) | 684 | 279 | 3 | Yes |
| `videoBypass` (screen timing while the game turns the LCD off) | 419 | 216 | 0 | Yes |
| Cheat engine `CODES`, 8 codes, plus `gg_cheat_loader` 78 | 358 | 214 | 0 | Yes: documented feature |
| PSRAM self test `PSRAMBIST_Burst` | 247 | 68 | 0 | No: `BIST_failed` is never read |
| 8 button debouncers, 25 each | 200 | 152 | 0 | Yes, but wasteful |
| Wireless link bridge `link_net_cdc` | 169 | 266 | 0 | Yes |

## Gowin option experiments (gb-gbc-next)

Run against the same sources, outputs outside the repo:

| Options | Logic | CLS | hclk Fmax |
|---|---|---|---|
| Baseline (place 3, route 0, area goal) | 23008 | 11519 | 16.783 MHz |
| `-route_option 1` | fails: 6515 unrouted nets | | |
| `-ireg_in_iob 1 -oreg_in_iob 1 -ioreg_in_iob 1` | 23008 | 11519 | 16.783 MHz (identical result) |
| `-replicate_resources 0 -retiming 0` | 23008 | 11519 | 16.783 MHz (identical result) |

No option frees space. Room has to come from the logic.

## Savings, ranked

| # | Change | LUTs saved | User-visible cost | Risk |
|---|---|---|---|---|
| 1 | Debouncers: one shared tick for all 8 buttons, each with a short counter | about 130, plus about 100 registers | None | Low |
| 2 | Remove `PSRAMBIST_Burst`; raise `BIST_finished` after a fixed delay and keep the port handover to the virtual cart path in `mem_system_top.sv` | about 240 | No PSRAM test at boot (its result is unused) | Low |
| 3 | Audio: replace the 3 tap IIR with a 1 pole low pass | 350 to 450, plus 4 to 6 DSP | Slightly different sound | Medium: must stay deterministic for save states |
| 4 | CDC UART: replace the runtime baud divider (`Fixed_Point_Divider_Top`, 191) with a table of common rates | 150 to 190 | Unusual baud rates stop working | Medium: test ChroMagician, the installer and esptool |
| 5 | Cheat codes from 8 to 4 | about 170 | Fewer Game Boy RAM codes per game; `docs/cheats.md` says 8 | Low |
| 6 | Slim `videoBypass` (it has its own sprite logic, 157) | 150 to 250 | None if correct | High: LCD off timing |
| 7 | Smaller USB TX packet FIFO | 0 LUTs, 2 BSRAM | None | Medium |
| 8 | Drop cart backup and write from gb-gbc-next | about 1200 | Cart backup and write gone while the experimental core is installed: it replaces the standard core in slot 0, so there is no other GB core to fall back on | Medium; a real feature loss |

Items 1 and 2 touch files both cores share, so both cores gain.

## When this is picked up

1. Start with items 1 and 2 (about 370 LUTs, no user-visible cost).
2. Then item 3, the largest saving that only changes the sound slightly.
3. Item 8 is the only saving in the thousand LUT range, and it costs a feature.

Rebuild both cores after each change and check Logic, CLS and every clock in `impl/pnr/*_tr_content.html`; placement option 3 is the only one that routes gb-gbc-next today. Per module figures come from `impl/gwsynthesis/*_syn_rsc.xml` (the `T_Lut` and `T_Alu` attributes are totals including submodules).
