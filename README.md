# Project Halcyon

Open-source custom firmware for the ModRetro Chromatic.

Project Halcyon plays your own Game Boy, Game Boy Color, NES, Game Gear, Master System, SG-1000 and Atari Lynx games from an SD card or cartridge, with a faster game browser built for big libraries. **No games are included.**

### [⬇ Download Project Halcyon 0.2.1 (beta)](https://github.com/callmemitch27/Project-Halcyon/releases/tag/v0.2.1-beta.1)

Windows, Mac (Apple Silicon and Intel) and Linux. Then follow [Install](#install).

## What Halcyon adds

- **2X SPEED (fast forward)** for Game Boy and Game Boy Color games: toggle it on the in-game quick sheet, or hold Menu+B.
- **Continue where you left off:** the library opens on your last game, with an automatic save state when you quit or switch game.
- **In-game quick sheet:** Resume, Save State, Load State, All Games, Cheats and Quit, one press of Menu away.
- **A game browser for big libraries:** live search, jump to letter, filters, sort by last or most played, and Favourites.
- **Menu themes:** seven colour schemes for the menu, in Display → MENU THEME.
- **SG-1000** games on the Game Gear core.
- **One-click installer** for Windows, Mac and Linux, with a verified backup before anything is written.

> **Status: beta, version 0.2.1** (latest release [v0.2.1-beta.1](https://github.com/callmemitch27/Project-Halcyon/releases/tag/v0.2.1-beta.1)). Built on Magic Trick 1.0 beta (`2ab9774`). Every change against the base is logged in [CHANGES.md](CHANGES.md); what comes next is in [ROADMAP.md](ROADMAP.md).

Project Halcyon is an independent community project. It is not made by, affiliated with or endorsed by ModRetro, Nintendo, Sega or Atari. "ModRetro Chromatic", "Game Boy" and other names are used only to describe compatibility.

## Recent features and fixes

**Systems**
- **SG-1000:** `.sg` games run on the Game Gear core in Master System mode (no new FPGA image). Put them in `CHROMAGIC/BACKUPS/SG`.

**Game browser**
- **Jump to letter:** Left/Right in a game folder moves to the previous or next letter.
- **Find & Filter (Start):** live search with an on-screen keyboard, covering the folder and its subfolders.
- **Filters:** Favourites, Has saves, Has cheats, Translated, Unlicensed.
- **Sort:** by name, last played or most played (play counts kept on the SD card).
- **Favourites:** star any game; each system gets a Favourites folder listing them, wherever they live on the card.
- **Fix:** folders with 600+ games no longer fail with TOO MANY GAMES HERE.

**Menus and save states**
- **Continue card:** the games library opens on the last game you played. A plays it; while it is running, A goes back to it.
- **Quick sheet:** pressing Menu during a game opens a short list first: Resume, Save State, Load State, All Games (switch game without quitting), Cheats, Full Menu and Quit Game. Resume or B goes back to the game.
- **Slot A (automatic save state):** saved for you when you quit or switch game. Start on the Continue card picks up exactly where you left off; A starts from the game's own save instead. Slots 1 and 2 stay manual.
- **Start-up:** with System → START-UP set to GAMES MENU, the Chromatic now opens the games menu at power-on even with a cartridge in.
- Quit is off on the Atari Lynx and NES cores (it froze the screen there); use All Games to switch.

**Gameplay**
- **Fast forward (2x)** for Game Boy and Game Boy Color games from the SD card: the quick sheet's 2X SPEED row, or hold Menu+B to speed through waits (game buttons are blocked while Menu is held). Tested on hardware. The installer in this repository bundles it; the release download gets it with the next release.

**Build and install**
- Builds with ESP-IDF v5.3 and carries its own version (`halcyon-0.2.1`, shown on the Status screen).
- `installer/halcyon_mcu.py` installs a Halcyon build on a Chromatic already running Magic Trick 1.0: verified backup first, then the MCU app only.

**Installer**
- **UX pass:** a redesigned interface with a cleaner home screen, automatic light and dark mode, clearer empty and error states, and text that passes contrast checks in both modes.
- Folders of more than 600 games open as one list when the card has a game index. The SD card library writes it whenever it adds or removes games. Without one, they open as letter ranges.
- Wi-Fi box art and cheat uploads no longer stall after about 40 files.

**Built, in review** (not on main yet)
- **Wireless link cable over Wi-Fi** for two-player Game Boy games (experimental, [#11](https://github.com/callmemitch27/Project-Halcyon/pull/11)).
- **Color Temp for original Game Boy games**, ported from Shiny Relay ([#8](https://github.com/callmemitch27/Project-Halcyon/pull/8)).
- **Upstream MiSTer Game Boy core fixes** as an opt-in core ([#9](https://github.com/callmemitch27/Project-Halcyon/pull/9)).

These change the FPGA cores, which can only be built with Gowin EDA on an x86 machine, so none are fully tested on hardware yet.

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

Download the Project Halcyon Installer for your computer from the [0.2.1 release](https://github.com/callmemitch27/Project-Halcyon/releases/tag/v0.2.1-beta.1) (Windows, Mac Apple Silicon, Mac Intel or Linux), connect the Chromatic by USB, switch it on and choose Install. The installer saves a full copy of your MCU before writing anything, then installs the halcyon-0.2.1 MCU firmware and the four FPGA cores. Restore puts that saved copy back.

This is a beta: back up your saves first. The [installer README](installer/README.md) has the details.

Already on Magic Trick 1.0 and building from source? `installer/halcyon_mcu.py` puts a Halcyon build on with only the MCU app (see [docs/building.md](docs/building.md)).

![The Project Halcyon installer](docs/images/installer/after-home-light.png)

## Build from source

- **MCU:** ESP-IDF v5.3, `mcu/tools/build_wifi.sh`. See [docs/building.md](docs/building.md).
- **FPGA:** Gowin EDA V1.9.12.04. See [fpga/cores/README.md](fpga/cores/README.md).
- **Installer:** see [installer/README.md](installer/README.md).

## Support

Project Halcyon is free. If it made your Chromatic better, you can [sponsor its development on GitHub](https://github.com/sponsors/callmemitch27).

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md). **Never upload ROMs, BIOS files or links to them.** Issues and pull requests containing them are closed.

Fixes that help every Magic Trick user are offered upstream first.

## License

GPL-3.0, the same as the upstream firmware and FPGA design. See [LICENSE](LICENSE), [mcu/LICENSE](mcu/LICENSE), [fpga/LICENSE](fpga/LICENSE) and [NOTICE](NOTICE). Gowin's encrypted IP is included exactly as ModRetro published it and is not covered by Halcyon's license.
