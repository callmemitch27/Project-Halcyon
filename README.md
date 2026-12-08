# Project Halcyon

Open-source custom firmware for the ModRetro Chromatic.

Project Halcyon plays your own Game Boy, Game Boy Color, NES, Game Gear, Master System and Atari Lynx games from an SD card or cartridge, with a faster game browser built for big libraries. **No games are included.**

> **Status: pre-release, version 0.1.0.** Built on Magic Trick 1.0 beta (`2ab9774`). Every change against the base is logged in [CHANGES.md](CHANGES.md); what comes next is in [ROADMAP.md](ROADMAP.md).

Project Halcyon is an independent community project. It is not made by, affiliated with or endorsed by ModRetro, Nintendo, Sega or Atari. "ModRetro Chromatic", "Game Boy" and other names are used only to describe compatibility.

## Recent features and fixes

**Look and feel**
- **Boot intro:** an animated Halcyon visor HUD replaces the Magic Trick logo (any button skips it).
- **Halcyon name throughout:** the Wi-Fi Files page, messages to PC apps and the docs now say Halcyon.

**Game browser**
- **Jump to letter:** Left/Right in a game folder moves to the previous or next letter.
- **Find & Filter (Start):** live search with an on-screen keyboard, covering the folder and its subfolders.
- **Filters:** Favourites, Has saves, Has cheats, Translated, Unlicensed.
- **Sort:** by name, last played or most played (play counts kept on the SD card).
- **Favourites:** star any game; each system gets a Favourites folder listing them, wherever they live on the card.
- **Fix:** folders with 600+ games no longer fail with TOO MANY GAMES HERE.

**Build and install**
- Builds with ESP-IDF v5.3 and carries its own version (`halcyon-0.1.0`, shown on the Status screen).
- `installer/halcyon_mcu.py` installs a Halcyon build on a Chromatic already running Magic Trick 1.0: verified backup first, then the MCU app only.

**Installer**
- Project Halcyon branding and a redesigned interface that follows the system's light or dark mode.
- The SD card library writes a game index to the card for faster browsing in a future update.
- Wi-Fi box art and cheat uploads no longer stall after about 40 files.

**Built, in review** (not on main yet)
- **Wireless link cable over Wi-Fi** for two-player Game Boy games (experimental, [#11](https://github.com/callmemitch27/Project-Halcyon/pull/11)).
- **Color Temp for original Game Boy games**, ported from Shiny Relay ([#8](https://github.com/callmemitch27/Project-Halcyon/pull/8)).
- **Upstream MiSTer Game Boy core fixes** as an opt-in core ([#9](https://github.com/callmemitch27/Project-Halcyon/pull/9)).

These change the FPGA cores, which can only be built with Gowin EDA on an x86 machine, so none are tested on hardware yet.

Browser controls: [docs/game-browser.md](docs/game-browser.md).

## Lineage and credits

Halcyon stands on a long line of open-source work:

- **ModRetro** open-sourced the Chromatic's MCU firmware and FPGA design.
- **ChroMagic** by [CursedToast](https://github.com/cursedtoast2/ChroMagic) added cartridge backups and SD playback.
- **Magic Trick** by [Ryan Sag](https://github.com/agentichunter-blip/magic-trick) built the multi-system game library, save states, cheats and installer that Halcyon starts from. Its original README is kept at [docs/MAGIC_TRICK_README.md](docs/MAGIC_TRICK_README.md).
- **MiSTer** cores for Game Boy, SMS/Game Gear, NES and Atari Lynx, and **SameBoy** boot ROM sources.
- **Shiny Relay** (GPL-3.0) for ideas and, where noted in CHANGES.md, code we port.

Full provenance: [NOTICE](NOTICE) and [CREDITS.md](CREDITS.md).

## Install

There is no packaged Halcyon release yet. To try a build: install [Magic Trick 1.0.0-beta.28](https://github.com/agentichunter-blip/magic-trick/releases) first, then put Halcyon on with `installer/halcyon_mcu.py` (see [docs/building.md](docs/building.md)). Halcyon releases will ship as one installer that backs up your Chromatic first and can restore stock firmware.

The [Project Halcyon installer](installer/README.md) in this repository (version 0.1.0) is Magic Trick's installer with Halcyon's name and a new look that follows the system's light or dark mode. Its release build must bundle the halcyon-0.1.0 MCU image (PR #5) before it ships; until then the bundled image is Magic Trick's 1.0 beta build.

![The Project Halcyon installer](docs/images/installer/after-home-light.png)

## Build from source

- **MCU:** ESP-IDF v5.3, `mcu/tools/build_wifi.sh`. See [docs/building.md](docs/building.md).
- **FPGA:** Gowin EDA V1.9.12.04. See [fpga/cores/README.md](fpga/cores/README.md).
- **Installer:** see [installer/README.md](installer/README.md).

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md). **Never upload ROMs, BIOS files or links to them.** Issues and pull requests containing them are closed.

Fixes that help every Magic Trick user are offered upstream first.

## License

GPL-3.0, the same as the upstream firmware and FPGA design. See [LICENSE](LICENSE), [mcu/LICENSE](mcu/LICENSE), [fpga/LICENSE](fpga/LICENSE) and [NOTICE](NOTICE). Gowin's encrypted IP is included exactly as ModRetro published it and is not covered by Halcyon's license.
