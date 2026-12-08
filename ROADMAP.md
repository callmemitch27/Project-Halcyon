# Roadmap

Base: Magic Trick `2ab9774` (1.0 beta, installer 1.0.0-beta.28). Work runs in this order. Items 1 and 2 can run in parallel: one is FPGA, the other MCU.

## Constraints that shape everything

- **FPGA space.** The GW5A-25 is close to full. Shiny Relay's 18.35 build reports 93% logic and 56/56 block RAM; Magic Trick ships four cores. Every FPGA item starts with a utilisation report and must close timing with 0 setup / 0 hold violations.
- **ESP32 RAM.** About 5 KB of heap is free with Wi-Fi running (see the comments in `mcu/main/wifi_files.c`). MCU features avoid large allocations.
- **Save-state compatibility.** Anything that changes core state bumps the save-state format version. Old states must fail cleanly, never load corrupt. In-game `.sav` files are never touched.

## 1. Upstream MiSTer Game Boy core fixes (experimental)

The vendored core in `fpga/esp32t/src/Gameboy_MiSTer` matches upstream `44f43d5` (Sep 2024) apart from local changes. Upstream has 21 commits since.

**Cherry-pick, not rebase,** in this order, one build each:

1. HDMA stops only on target overflow at `$FFFF` (`460addc`)
2. GBC boot ROM disabled by bit 0 only (`179ec75`)
3. RTC day of week (`7a5ff50`)
4. SGB attr_file wait (`0524660`)
5. Sync DMA/HDMA to PHI (`c01e0da`)
6. OAM in save state (part of `016f45b`, without the 3D LUT): save-state version bump
7. Timer module rewrite, APU clocked from timer (`1b131a0`)

**Skip:** 3D LUT colour correction (block RAM), MegaDuck, Workboy, keyboard and mouse peripherals.

**Risks:** merge conflicts in `gb.v`, `sprites.v` and `video.v`, which ModRetro and Magic Trick both modified; timing closure; games that relied on old inaccuracies; flash-cart timing.

**Gate for each pick:** Blargg (cpu_instrs, instr_timing, mem_timing, dmg_sound/cgb_sound), Mooneye acceptance, dmg-acid2, cgb-acid2, then a fixed game list (Link's Awakening DX, Pokémon Crystal with RTC, Super Mario Land 2, Wario Land 3, Tetris DX, one EverDrive cart). Ship as an opt-in core until it passes.

## 2. Game browser overhaul (MCU only)

- ~~Jump to letter~~: done, Left/Right in a game folder (see CHANGES.md)
- ~~Search with an on-screen keyboard that filters as you type~~: done (Start; the open system folder and its subfolders)
- ~~Filters: Favourites, Has saves, Has cheats, Translated, Unlicensed~~: done (translated / unlicensed by folder name or file name tag, see `docs/game-browser.md`)
- ~~On-device favourites~~: done (`CHROMAGIC/FAVORITES.TXT`, virtual Favourites folder per system)
- ~~Sort by name, last played, most played~~: done (play counts in `CHROMAGIC/PLAYS.BIN`)
- Index file: the installer writes it (`CHROMAGIC/INDEX/<SYSTEM>.TXT`, format in `docs/game-browser.md`). Still to do: the browser reading it, so big folders (over 600 games) open as one list. The planned paging design is in `docs/game-browser.md`.

**Design rule:** the installer's SD card library writes an index file to the card (title, system, path, flags). The browser pages through that index instead of scanning folders, which keeps RAM use flat. With no index, the browser falls back to today's folder view.

## 3. Ports from Shiny Relay (GPL-3.0)

- **Color Temp for Game Boy games** (Shiny Relay FPGA 18.33): today only colour games are warmed.
- **Screen shake fix** for games played from PSRAM (Shiny Relay 18.32). First confirm Magic Trick shows the 1 to 2 pixel shake in Super Mario Land.

Each port is credited in CHANGES.md with the Shiny Relay version and file.

## 4. Double speed for SD games

Findings from reading the code:

- `rtl/EMU/CORE/speedcontrol.vhd` already contains the MiSTer fast-forward state machine; Magic Trick ties `speedup` to `1'b0`.
- `hClk` is about 16.777 MHz, so fast-forward gives exactly 2x. No new clock, no new timing paths.
- `system_control[15]` is free for an MCU to FPGA fast-forward flag.
- The SD virtual cart stalls the CPU on cache misses through `cart_wait`, so 2x reads are safe.

Work:

1. FPGA: wire `speedup` to `system_control[15]`, gated off for physical cartridges.
2. FPGA: stop the LCD genlock while fast-forwarding. `ST7785_panel_master.v` resets the panel frame on each Game Boy VSYNC, which would cut every panel frame in half at 2x. Let the panel free-run at 60 Hz and drop every other frame.
3. MCU: hold-to-fast-forward hotkey (pattern: `color_temp_hotkey.c`), using `software_mute` to mute audio.
4. Check the RTC keeps real time at 2x (`virtual_cart_rtc`).

Physical cartridges stay at 1x: bus timing at 2x is unsafe, and 4x for CGB double-speed games is worse.

## 5. Wireless link cable

Base on Shiny Relay's CWL2 protocol (`docs/PROTOCOL.md` in Shiny Relay): a small FPGA link-port bridge plus the ESP32 link task. This is the largest item and goes last, after items 1 to 4 show how much FPGA and RAM headroom remains. Being protocol-compatible with Shiny Relay lets a Halcyon Chromatic link with a Shiny Relay one.

## Before the first release

- **Installer: bundle the halcyon-0.1.0 MCU image.** The installer says Project Halcyon 0.1.0 (`APP_VERSION` in `installer/app.py`), matching `halcyon-0.1.0` in `mcu/sdkconfig.wifi.defaults` (PR #5). Its `installer/firmware/` still holds Magic Trick's 1.0 beta MCU image (`1.0.0-beta.17`, see `core.RELEASE`). The release build must bundle the halcyon-0.1.0 MCU image from PR #5 before it ships.

## Done

- **Installer, Wi-Fi uploads:** `Target.write()` no longer drops its cached folder listing after every file. Over Wi-Fi that forced a full re-listing of `CHROMAGIC/ART/<system>` per cover, which slowed down quadratically and timed out the Chromatic's file server around 40 covers in. Offered upstream as an issue.
- **Installer, branding and look:** renamed to the Project Halcyon Installer 0.1.0 and redesigned in the Reprint Paper palette (light and dark, following the system live), with WCAG AA contrast checked by `installer/tests/test_theme.py`.
- **Housekeeping:** removed Magic Trick's `website/` folder.
