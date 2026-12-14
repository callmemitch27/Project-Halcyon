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

**Status (2026-12-08):** picks 1, 2, 5 and 7 are in the opt-in core `fpga/cores/gb-gbc-next/` (image `halcyon-gb-gbc-next.fs`, built with `cd fpga/cores/gb-gbc-next && gw_sh build.tcl`) with save-state layout 3, so its states never load on the stock core (layout 0) or the reverse; the default `gb-gbc` build is unchanged. Pick 4 touches only the vendored `sgb.v`, which no build uses; picks 3 (Workboy only) and 6 (bug not present: this tree never took upstream's 16-bit OAM) need nothing. It has 2X SPEED like the stock core (2026-12-13) and builds with Gowin V1.9.12.04, meeting timing. The installer can write the core to slot 0 instead of the stock one once its image is bundled (`install(..., gb_next=True)`); a way to choose it in the installer window is still to come. Next: a hardware test, bundle the image with its SHA-256, then the gate below.

**Gate for each pick:** Blargg (cpu_instrs, instr_timing, mem_timing, dmg_sound/cgb_sound), Mooneye acceptance, dmg-acid2, cgb-acid2, then a fixed game list (Link's Awakening DX, Pokémon Crystal with RTC, Super Mario Land 2, Wario Land 3, Tetris DX, one EverDrive cart). Ship as an opt-in core until it passes.

## 2. Game browser overhaul (MCU only)

- ~~Jump to letter~~: done, Left/Right in a game folder (see CHANGES.md)
- ~~Search with an on-screen keyboard that filters as you type~~: done (Start; the open system folder and its subfolders)
- ~~Filters: Favourites, Has saves, Has cheats, Translated, Unlicensed~~: done (translated / unlicensed by folder name or file name tag, see `docs/game-browser.md`)
- ~~On-device favourites~~: done (`CHROMAGIC/FAVORITES.TXT`, virtual Favourites folder per system)
- ~~Sort by name, last played, most played~~: done (play counts in `CHROMAGIC/PLAYS.BIN`)
- ~~Index file~~: done, the installer writes it (`CHROMAGIC/INDEX/<SYSTEM>.TXT`) and the browser reads it, so folders over 600 games open as one list (`docs/game-browser.md`)

**Design rule:** the installer's SD card library writes an index file to the card (title, system, path, flags). The browser pages through that index instead of scanning folders, which keeps RAM use flat. With no index, the browser falls back to today's folder view.

## 3. Ports from Shiny Relay (GPL-3.0)

- ~~**Color Temp for Game Boy games**~~ (Shiny Relay FPGA 18.33): done, hardware test pending (see CHANGES.md). Settings > Colours & theme > Colour temperature now works in every game. Menu+Up/Down still cycles palettes in Game Boy games and changes the colour temperature in colour games.
- **Screen shake fix** for games played from PSRAM (Shiny Relay 18.32): not ported, because the code says our tree doesn't have the cause. Shiny Relay's PSRAM cart stops the whole core's clock enable on a cache miss, so a row's last pixel can reach `ST7785_panel_master.v` after the 16 hClk window that ends the row. Ours only holds the CPU (T80 `WAIT_n` in `gb.v`) and cart DMA; the PPU's clock enable stops only for save states, so the last pixel always arrives about one 4 hClk core step after the mode 3 fall. Still to do: a hardware check with Super Mario Land from SD (moving platforms). If it shakes, port 18.32's row-end change in `ST7785_panel_master.v` (no block RAM).

Each port is credited in CHANGES.md with the Shiny Relay version and file.

## 4. Double speed for SD games

Built on `halcyon/fast-forward` (see CHANGES.md, 2026-12-09); passed a hardware test on one Chromatic on 2026-12-11 (PR #28). What it does:

- `speedcontrol.vhd`'s MiSTer FASTFORWARD state gives exactly 2x on `hClk`. No new clock, no new timing paths.
- The request comes from UART command `0x14` (the quick sheet's FAST FORWARD row) or Menu+B held. `system_control[15]` was not free after all: Lynx stretch uses it.
- SD games only: the virtual cart stalls the CPU on cache misses through `cart_wait`, so 2x reads are safe. Physical cartridges stay at 1x.
- The panel stays genlocked, at 1x: `ff_video_retimer.v` writes every other core frame into the PSRAM frame buffer at 2x and drives the panel from a 1x timing generator that reads it back.
- Sound plays at 2x tempo, one octave up. Normal pitch would need audio from the kept frames stretched back to 1x (one block RAM), with a seam every frame.
- The cartridge RTC counts from a free-running `hClk` divider, not the CPU clock enable, so it keeps real time.

Left: the Game Gear core.

## 5. Wireless link cable

Base on Shiny Relay's CWL2 protocol (`docs/PROTOCOL.md` in Shiny Relay): a small FPGA link-port bridge plus the ESP32 link task. Being protocol-compatible with Shiny Relay lets a Halcyon Chromatic link with a Shiny Relay one.

- ~~LAN link (FPGA bridge in the GB/GBC core, ESP32 link task, SYSTEM > LINK CABLE)~~: written and simulated, see `docs/link-cable.md`. The Gowin build fits and closes timing, and a one-unit hardware test against a PC test peer passed (2026-12-11). Still to do: a two-unit hardware test (Pokemon trade and battle, Tetris, a Shiny Relay unit as the partner).
- Later, if there is room: ESP-NOW (no router), Shiny Relay's internet relay, send-ahead.

## 6. FPGA headroom in the Game Boy cores (parked)

Both GB cores are within a few logic sites of full (gb-gbc-next CLS 11519/11520). Nothing needs the room yet. `docs/fpga-gb-area-headroom.md` ranks where it could come from: about 370 LUTs with no user-visible cost (shared debouncer tick, drop the unused PSRAM self test), more at a cost (audio filter, baud divider, cheat slots). Gowin options freed nothing.

## Before the first release

- **Installer: hardware test with the bundled halcyon-0.1.0.** Install from stock and from ChroMagic, update over Magic Trick 1.0 and over Halcyon, uninstall, and restore a first-install backup, on a real Chromatic.
- **Release notes:** the apps are unsigned, so explain the macOS Gatekeeper and Windows SmartScreen prompts.

## Done

- **Installer, Wi-Fi uploads:** `Target.write()` no longer drops its cached folder listing after every file. Over Wi-Fi that forced a full re-listing of `CHROMAGIC/ART/<system>` per cover, which slowed down quadratically and timed out the Chromatic's file server around 40 covers in. Offered upstream as an issue.
- **Installer, branding and look:** renamed to the Project Halcyon Installer 0.1.0 and redesigned in the Reprint Paper palette (light and dark, following the system live), with WCAG AA contrast checked by `installer/tests/test_theme.py`.
- **Housekeeping:** removed Magic Trick's `website/` folder.
