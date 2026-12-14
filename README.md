# Project Halcyon

Open-source custom firmware for the ModRetro Chromatic.

Project Halcyon plays your own Game Boy, Game Boy Color, NES, Game Gear, Master System, SG-1000 and Atari Lynx games from an SD card or cartridge, with a faster game browser built for big libraries. **No games are included.**

### [⬇ Download Project Halcyon 1.2.0](https://github.com/callmemitch27/Project-Halcyon/releases/tag/v1.2.0)

Windows, Mac (Apple Silicon and Intel) and Linux. Then follow [Install](#install).

<p align="center">
  <img src="docs/images/demo/halcyon-demo.gif" width="540" alt="Demo of Halcyon 1.0.0: the seven systems, a folder of 603 games, search, the quick menu, 2× speed, save states, resuming a game and the seven themes">
</p>

<p align="center"><em>Menus drawn by the 1.0.0 firmware's own code on a computer, not filmed on a Chromatic.<br>The games and covers are made up, loading is shortened and 2× speed is simulated.</em></p>

## What Halcyon adds

- **2× speed (fast forward)** for Game Boy and Game Boy Color games: Off, On, or Always for the games you always play that way. Set it in the quick menu, or hold Menu+B.
- **Continue where you left off:** Home shows your last game and its cover, with an automatic save state when you quit or switch game.
- **In-game quick menu:** Resume, 2× speed, Save state, Load state, Cheats and Quit, one press of Menu away, with the game showing through.
- **A game browser for big libraries:** live search, jump to letter, filters, sort by last or most played, and one Favourites list for every system.
- **Menu themes:** seven colour schemes, in Settings → Colours & theme.
- **SG-1000** games on the Game Gear core.
- **One-click installer** for Windows, Mac and Linux, with a verified backup before anything is written.

> **Status: version 1.2.0** ([release](https://github.com/callmemitch27/Project-Halcyon/releases/tag/v1.2.0)). Built on Magic Trick 1.0 beta (`2ab9774`). Every change against the base is logged in [CHANGES.md](CHANGES.md); what comes next is in [ROADMAP.md](ROADMAP.md).

Project Halcyon is an independent community project. It is not made by, affiliated with or endorsed by ModRetro, Nintendo, Sega or Atari. "ModRetro Chromatic", "Game Boy" and other names are used only to describe compatibility.

## Recent features and fixes

**Systems**
- **SG-1000:** `.sg` games run on the Game Gear core in Master System mode (no new FPGA image). Put them in `CHROMAGIC/BACKUPS/SG`.

- **Opt-in Game Boy core with upstream MiSTer fixes** (`gb-gbc-next`): HDMA and DMA timing, a rewritten timer (which also clocks the sound) and a Game Boy Color boot ROM fix from the MiSTer Game Boy core, with 2× speed like the stock core. In the installer, the **Game Boy core** card switches to it (**Experimental**) and back (**Standard**); only the Game Boy core is rewritten when the rest is up to date. Save states made on one Game Boy core don't load on the other (the menu says so); in-game saves work on both, and the two cores share the save state slots, so saving a state on one replaces the other's in that slot.

**Game browser**
- **Jump to letter:** Left/Right in a game folder moves to the previous or next letter.
- **Find & Filter (Start):** live search with an on-screen keyboard, covering the folder and its subfolders.
- **Filters:** Favourites, Has saves, Has cheats, Translated, Unlicensed.
- **Sort:** by name, last played or most played (play counts kept on the SD card).
- **Favourites:** star any game; the Favourites menu lists them all, and each system has its own Favourites folder.
- **Fix:** folders with 600+ games no longer fail to open.

**Menus and save states**
- **Four menus side by side:** Home (or the quick menu while a game runs), Games, Favourites and Settings. Left and Right change menu, A opens, B goes back.
- **Home:** the last game you played, with its cover. A continues it.
- **Quick menu:** what Menu opens during a game: Resume, 2× speed, Save state, Load state, Cheats and Quit game. Resume or B goes back to the game; Right goes to Games, to switch game without quitting.
- **Auto save (a save state of its own):** saved for you when you quit or switch game. Start on Home picks up exactly where you left off; A starts from the game's own save instead. Slots 1 and 2 stay manual. Load state > Auto save lists the last five, each with the time played when it was made. In Games and Favourites, A on a game with an auto save asks whether to carry on from it or start with the game's own save.
- **Boot intro, "Halcyon dawn":** the sun comes up over a still sea and a kingfisher (a halcyon) dives in before HALCYON rises. Any button skips it.
- **Start-up:** with Settings → Game library → Start-up set to Home, the Chromatic opens Home at power-on even with a cartridge in. Continue is still your last game, and a **Play cartridge** row (with the cartridge's game name) starts the cartridge.
- Quit is off on the Atari Lynx and NES cores (it froze the screen there); pick another game in Games to switch.

**Gameplay**
- **Wireless link cable (experimental):** Game Boy link games between Chromatics without a cable, direct or over Wi-Fi, two players (also with Shiny Relay units) or up to four through a stand-in for the four-player adapter. Settings > Wi-Fi & USB > Link cable, where you pick the players and how to connect. See [docs/link-cable.md](docs/link-cable.md).
- **Fast forward (2×)** for Game Boy and Game Boy Color games from the SD card: **2× speed** in the quick menu steps through Off, On (until you quit the game) and Always (remembered for that game), or hold Menu+B to speed through waits (game buttons are blocked while Menu is held). Since 0.3.0 it also works in Game Boy Color games that use double speed. Tested on hardware.

**Screen**
- **Colour temperature in every game, with night levels:** Settings → Colours & theme → Colour temperature. Classic 1 to 5 warms the whites, as before; the night levels, 5500K down to 2700K, warm the whole picture like a night light and leave black black. Works on every core: Game Boy (original games too, ported from Shiny Relay 18.33), Game Boy Color, Game Gear, NES and Atari Lynx. The menu warms with it, so it matches the game behind it; the boot intro stays as it is.

**Build and install**
- Builds with ESP-IDF v5.3 and carries its own version (`halcyon-1.2.0`, shown in Settings → About).
- `installer/halcyon_mcu.py` installs a Halcyon build on a Chromatic already running Magic Trick 1.0: verified backup first, then the MCU app only.

**Installer**
- **UX pass:** a redesigned interface with a cleaner home screen, automatic light and dark mode, clearer empty and error states, and text that passes contrast checks in both modes.
- Folders of more than 600 games open as one list when the card has a game index. The SD card library writes it whenever it adds or removes games. Without one, they open as letter ranges.
- Wi-Fi box art and cheat uploads no longer stall after about 40 files.

**Built, in review** (not on main yet)
- **Wireless link cable over Wi-Fi** for two-player Game Boy games (experimental, [#11](https://github.com/callmemitch27/Project-Halcyon/pull/11)).

These change the FPGA cores, which can only be built with Gowin EDA on an x86 machine.

Browser controls: [docs/game-browser.md](docs/game-browser.md).

## The menu

![Six screens of the Halcyon menu: Home with the last game's cover, a game folder, the quick menu over a paused game, Favourites, Load state and Settings](docs/images/menu/screens.png)

New in 1.0.0: one full-screen menu for everything. Home continues your last game, the quick menu opens over the paused game, and Left and Right go to Games, Favourites and Settings. It comes in fourteen themes:

![Home in each of the fourteen themes](docs/images/menu/themes.png)

*By row: Classic, Soft Tabs, Kingfisher (also used in the pictures above), Mono; Amber, Pocket LCD, Grape, Sakura; Midnight, Mint, Sunset, Crimson; Slate, Forest.*

*Drawn by the firmware's own menu code on a computer. The games and covers shown are made up.*

## Lineage and credits

Halcyon stands on a long line of open-source work:

- **ModRetro** open-sourced the Chromatic's MCU firmware and FPGA design.
- **ChroMagic** by [CursedToast](https://github.com/cursedtoast2/ChroMagic) added cartridge backups and SD playback.
- **Magic Trick** by [Ryan Sag](https://github.com/agentichunter-blip/magic-trick) built the multi-system game library, save states, cheats and installer that Halcyon starts from. Its original README is kept at [docs/MAGIC_TRICK_README.md](docs/MAGIC_TRICK_README.md).
- **MiSTer** cores for Game Boy, SMS/Game Gear, NES and Atari Lynx, and **SameBoy** boot ROM sources.
- **Shiny Relay** (GPL-3.0) for ideas and, where noted in CHANGES.md, code we port.

Full provenance: [NOTICE](NOTICE) and [CREDITS.md](CREDITS.md).

## Install

Download the Project Halcyon Installer for your computer from the [1.2.0 release](https://github.com/callmemitch27/Project-Halcyon/releases/tag/v1.2.0) (Windows, Mac Apple Silicon, Mac Intel or Linux), connect the Chromatic by USB, switch it on and choose Install. The installer saves a full copy of your MCU before writing anything, then installs the halcyon-1.2.0 MCU firmware and the four FPGA cores. Restore puts that saved copy back.

Back up your saves first. The [installer README](installer/README.md) has the details.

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
