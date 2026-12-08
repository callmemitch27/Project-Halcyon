# Project Halcyon

Open-source custom firmware for the ModRetro Chromatic.

Project Halcyon plays your own Game Boy, Game Boy Color, NES, Game Gear, Master System and Atari Lynx games from an SD card or cartridge. It adds a rebuilt game browser (search, filters and favourites), double-speed play, a wireless link cable and improved accuracy. **No games are included.**

> **Status: pre-release.** Halcyon currently matches its base, Magic Trick 1.0 beta (`2ab9774`). The features above are on the [roadmap](ROADMAP.md) and land as they pass testing. Every change against the base is logged in [CHANGES.md](CHANGES.md).

Project Halcyon is an independent community project. It is not made by, affiliated with or endorsed by ModRetro, Nintendo, Sega or Atari. "ModRetro Chromatic", "Game Boy" and other names are used only to describe compatibility.

## Planned features

| Feature | Where | Status |
|---|---|---|
| Upstream MiSTer Game Boy core fixes (DMA/HDMA timing, timer, RTC, save-state OAM) | FPGA | Planned, experimental |
| Game browser: jump to letter (Left/Right) | MCU | Done, hardware test pending |
| Game browser: search, filters (favourites, saves, cheats), on-device favourites | MCU | Done, hardware test pending |
| Game browser: sorting, whole-system search | MCU | Planned |
| Color Temp for Game Boy (DMG) games | FPGA | Planned |
| Fix for sideways screen shake in games played from RAM | FPGA | Planned |
| Double speed for SD games (hold to fast-forward) | FPGA + MCU | Planned |
| Wireless link cable over Wi-Fi | FPGA + MCU | Planned |
| Installer: Wi-Fi box art and cheat uploads no longer re-read the folder after every file | Installer | Done |
| Installer: Project Halcyon branding and a redesigned interface | Installer | Done |

Details, risks and test plans are in [ROADMAP.md](ROADMAP.md).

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

There is no Halcyon release yet. Until there is, use the [Magic Trick installer](https://github.com/agentichunter-blip/magic-trick/releases). Halcyon releases will ship the same way: one installer that backs up your Chromatic first and can restore stock firmware.

The [Project Halcyon installer](installer/README.md) in this repository (version 0.1.0) is Magic Trick's installer with Halcyon's name and a new look that follows the system's light or dark mode. Its release build must bundle the halcyon-0.1.0 MCU image (PR #5) before it ships; until then the bundled image is Magic Trick's 1.0 beta build.

![The Project Halcyon installer](docs/images/installer/after-home-light.png)

## Build from source

Same as Magic Trick for now:

- **MCU:** ESP-IDF v5.3, `mcu/tools/build_wifi.sh`. See [docs/building.md](docs/building.md).
- **FPGA:** Gowin EDA V1.9.12.04. See [fpga/cores/README.md](fpga/cores/README.md).
- **Installer:** see [installer/README.md](installer/README.md).

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md). **Never upload ROMs, BIOS files or links to them.** Issues and pull requests containing them are closed.

Fixes that help every Magic Trick user are offered upstream first.

## License

GPL-3.0, the same as the upstream firmware and FPGA design. See [LICENSE](LICENSE), [mcu/LICENSE](mcu/LICENSE), [fpga/LICENSE](fpga/LICENSE) and [NOTICE](NOTICE). Gowin's encrypted IP is included exactly as ModRetro published it and is not covered by Halcyon's license.
