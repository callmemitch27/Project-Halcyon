# Project Halcyon

Open-source custom firmware for the ModRetro Chromatic. Play your own Game Boy, Game Boy Color, NES, Game Gear, Master System, SG-1000 and Atari Lynx games from an SD card or cartridge, in one fast menu built for big libraries. **No games are included.**

### [⬇ Download Project Halcyon 1.5.0](https://github.com/callmemitch27/Project-Halcyon/releases/tag/v1.5.0)

Windows, Mac (Apple Silicon and Intel) and Linux. Then follow [Install](#install).

<p align="center">
  <img src="docs/images/demo/halcyon-demo.gif" width="540" alt="Demo of Halcyon 1.3.0: the game library and search, starting from an auto save, the quick menu and 2× speed, auto save history, the night light colour temperature, the link cable page and the fourteen themes">
</p>

<p align="center"><em>Menus drawn by the 1.3.0 firmware's own code on a computer, not filmed on a Chromatic.<br>The games and covers are made up, loading is shortened and 2× speed is simulated.</em></p>

## Highlights

<table>
<tr>
<td width="50%" valign="top"><img src="docs/images/highlights/continue.png" width="320" alt="Home with the last game, Ember Keep, ready to continue"><br><b>Carry on where you left off.</b> Home shows your last game. Quitting or switching game makes an auto save, and Start on Home picks up exactly there.</td>
<td width="50%" valign="top"><img src="docs/images/highlights/start-game.png" width="320" alt="Start game: Auto save, 3h 42m, or Game save"><br><b>Start from the auto save.</b> In Games and Favourites, A on a game with an auto save asks: carry on from it, or start with the game's own save.</td>
</tr>
<tr>
<td valign="top"><img src="docs/images/highlights/auto-saves.png" width="320" alt="Auto saves: the last five, each with the time played"><br><b>Auto save history.</b> The last five auto saves of every game, each with the time played when it was made. Load an older one if the latest went wrong.</td>
<td valign="top"><img src="docs/images/highlights/quick-menu.png" width="320" alt="The quick menu over a running game, with 2× speed on"><br><b>Quick menu and 2× speed.</b> Menu opens Resume, 2× speed, Save state, Load state, Cheats and Quit over the game. The game keeps running behind it, with its buttons blocked until the menu closes. 2× speed works in Game Boy and Game Boy Color games and can be remembered per game.</td>
</tr>
<tr>
<td valign="top"><img src="docs/images/highlights/library.png" width="320" alt="A folder of 603 games with a cover, play count and save file"><br><b>Built for big libraries.</b> Covers, play counts, jump to letter, sort by last or most played, filters, and one Favourites list for every system. Folders of more than 600 games open as one list.</td>
<td valign="top"><img src="docs/images/highlights/search.png" width="320" alt="Find: three games matching EMB"><br><b>Search as you type.</b> Start in any folder opens Find, with an on-screen keyboard that searches the folder and its subfolders.</td>
</tr>
<tr>
<td valign="top"><img src="docs/images/highlights/night-light.png" width="320" alt="Colour temperature set to 2700K, the menu warmed"><br><b>Night light colours.</b> Classic warm whites, or a night light from 5500K down to 2700K, in every game on every system. The menu warms with it.</td>
<td valign="top"><img src="docs/images/highlights/link-cable.png" width="320" alt="Link cable page: linked as player 3"><br><b>Wireless link cable (experimental).</b> Game Boy link games between Chromatics without a cable: two players, or four through a stand-in for the four-player adapter, direct or over Wi-Fi.</td>
</tr>
</table>

Also: **darker lowest brightness levels**, a **battery percentage** with ModRetro's pack, **fourteen menu themes**, a boot intro ("Halcyon dawn"), Home with a cartridge left in, **SG-1000** games on the Game Gear core, an opt-in Game Boy core with fixes from MiSTer, and a one-click installer that makes a verified backup before it writes anything.

## Install

<p align="center">
  <img src="docs/images/installer/update-dark.png" width="540" alt="The installer's Update tab in the dark theme: a Chromatic on Halcyon 1.2.0, with the MCU firmware, the Game Boy core and the backup ticked, and Update, about 5 minutes">
</p>

1. Download the Project Halcyon Installer for your computer from the [1.5.0 release](https://github.com/callmemitch27/Project-Halcyon/releases/tag/v1.5.0): Windows, Mac Apple Silicon, Mac Intel or Linux.
2. Connect the Chromatic by USB and switch it on. The Update tab shows what it has and what would change, with only the changes ticked. Press **Install** (or **Update**).
3. When it says it's done, turn the Chromatic off and on once.

The installer saves a full copy of your MCU before writing anything, then installs the halcyon-1.5.0 MCU firmware and the four FPGA cores. **More > Restore a backup** puts that copy back. Back up your saves first; the [installer guide](installer/README.md) has the details.

Already on Magic Trick 1.0 and building from source? `python installer/halcyon.py update --only mcu --mcu BUILD` puts a Halcyon build on with only the MCU app (see [docs/building.md](docs/building.md)); the same command line has `status`, `backup` and `restore`.

## Systems

| System | Core | Games from |
| --- | --- | --- |
| Game Boy | Game Boy core, with 2× speed and colour temperature (or the opt-in `gb-gbc-next`) | SD card or cartridge |
| Game Boy Color | Game Boy core, as above | SD card or cartridge |
| Game Gear | Game Gear core | SD card |
| Master System | Game Gear core, Master System mode | SD card |
| SG-1000 | Game Gear core, Master System mode | SD card |
| NES | NES core | SD card |
| Atari Lynx | Atari Lynx core | SD card |

Put games in the system's folder on the SD card (for SG-1000, `CHROMAGIC/BACKUPS/SG`). Quit is off on the Atari Lynx and NES cores, where it froze the screen; pick another game in Games to switch.

## The menu

![Six screens of the Halcyon menu: Home with the last game's cover, a game folder, the quick menu over a running game, Favourites, Load state and Settings](docs/images/menu/screens.png)

One full-screen menu for everything: Home (or the quick menu while a game runs), Games, Favourites and Settings, side by side. Left and Right change menu, A opens, B goes back. It comes in fourteen themes, in Settings > Colours & theme:

![Home in each of the fourteen themes](docs/images/menu/themes.png)

*By row: Classic, Soft Tabs, Kingfisher (also used in the pictures above), Mono; Amber, Pocket LCD, Grape, Sakura; Midnight, Mint, Sunset, Crimson; Slate, Forest. Drawn by the firmware's own menu code on a computer. The games and covers shown are made up.*

## All features

<details>
<summary><b>Game library</b></summary>

- **Systems** open with the number of games in each. In a folder, the list sits under the selected game's cover, with its place in the list, times played, save file and cheats.
- **Jump to letter:** Left and Right in a game folder move to the previous or next letter.
- **Find (Start):** live search with an on-screen keyboard, covering the folder and its subfolders.
- **Filters:** Favourites, Has saves, Has cheats, Translated, Unlicensed.
- **Sort:** by name, last played or most played (play counts are kept on the SD card).
- **Favourites:** star any game from the SD card; the Favourites menu lists them for every system.
- **Big folders:** a folder of more than 600 games opens as one list when the card has a game index, which the installer's SD card library writes for you.
- **Game list:** covers, or just names.

More in [docs/game-browser.md](docs/game-browser.md).
</details>

<details>
<summary><b>Menus and save states</b></summary>

- **Home:** the last game you played, with its cover. A continues it from its game save; Start continues from the auto save.
- **Quick menu:** what Menu opens during a game: Resume, 2× speed, Save state, Load state, Cheats and Quit game. Right goes to Games, to switch game without quitting.
- **Save states:** slots 1 and 2 are yours. The auto save is made when you quit or switch game.
- **Auto save history:** Load state > Auto save lists the last five, newest first, each with the time played when it was made. A power cut while saving can't lose the older ones.
- **Start game:** in Games and Favourites, A on a game with an auto save offers **Auto save** or **Game save**.
- **Start-up:** with Settings > Game library > Start-up set to Home, Home opens at power-on even with a cartridge in, with a **Play cartridge** row.
- **Boot intro, "Halcyon dawn":** the sun comes up over a still sea and a kingfisher (a halcyon) dives in. Any button skips it.
- **Fourteen themes** in Settings > Colours & theme > Menu theme.
- **Battery:** with ModRetro's rechargeable pack the title bar shows a percentage, and 100 once the charger says it's full. AA cells show four bars: set Rechargeable or Alkaline in Settings > Brightness & sound > AA batteries (greyed out with the pack in).
</details>

<details>
<summary><b>Gameplay</b></summary>

- **2× speed** for Game Boy and Game Boy Color games from the SD card: Off, On (until you quit the game) or Always (remembered for that game). Hold Menu+B to speed through waits. Works in games that use double speed too.
- **Wireless link cable (experimental):** Settings > Wi-Fi & USB > Link cable, where you pick the players (2, 4 hosting or 4 joining) and how to connect (Direct, or over your Wi-Fi). Two players also link with Shiny Relay units. See [docs/link-cable.md](docs/link-cable.md).
- **Cheats** for games that have them, from the quick menu. See [docs/cheats.md](docs/cheats.md).
- **Opt-in Halcyon Game Boy core** (`gb-gbc-next`) with HDMA and DMA timing, timer and Game Boy Color boot ROM fixes from the MiSTer Game Boy core. The installer's **Game Boy core** card switches to it (Halcyon) and back (Standard). Save states don't carry between the two Game Boy cores; in-game saves do.
</details>

<details>
<summary><b>Screen</b></summary>

- **Colour temperature:** Settings > Colours & theme > Colour temperature. Classic 1 to 5 warm the whites; the night levels, 5500K down to 2700K, warm the whole picture like a night light and leave black black. Every core, and the menu warms with it.
- **Brightness:** Menu + Left/Right in a game, or Settings > Brightness & sound. The four lowest levels go much darker than ModRetro's, for night play; the rest are unchanged. In every core.
- **Game Boy palettes** in Settings > Colours & theme; frame blend, Lynx and Master System screen shape and menu transitions in Settings > Screen.
</details>

<details>
<summary><b>Installer</b></summary>

- One app for Windows, Mac and Linux, with everything bundled. The Update tab lists what will be written before anything is.
- **Newer firmware without a new download:** it looks for a newer release's firmware on GitHub, checks every file, and falls back to the bundled firmware offline or on any problem. Turn it off in More > "Check GitHub for new firmware".
- A verified full backup before the first install, and Restore to put it back. Updates of the same Chromatic reuse that backup, so they take a few minutes instead of ten.
- **SD card library:** adds games, box art and cheats to the card, by USB or Wi-Fi.
- Light and dark mode.
</details>

## Status

**Version 1.5.0.** Built on Magic Trick 1.0 beta (`2ab9774`). Every change against the base is logged in [CHANGES.md](CHANGES.md); what comes next is in [ROADMAP.md](ROADMAP.md).

Project Halcyon is an independent community project. It is not made by, affiliated with or endorsed by ModRetro, Nintendo, Sega or Atari. "ModRetro Chromatic", "Game Boy" and other names are used only to describe compatibility.

## Lineage and credits

- **ModRetro** open-sourced the Chromatic's MCU firmware and FPGA design.
- **ChroMagic** by [CursedToast](https://github.com/cursedtoast2/ChroMagic) added cartridge backups and SD playback.
- **Magic Trick** by [Ryan Sag](https://github.com/agentichunter-blip/magic-trick) built the multi-system library, save states, cheats and installer that Halcyon starts from. Its original README is kept at [docs/MAGIC_TRICK_README.md](docs/MAGIC_TRICK_README.md).
- **MiSTer** cores for Game Boy, SMS/Game Gear, NES and Atari Lynx, and **SameBoy** boot ROM sources.
- **Shiny Relay** (GPL-3.0) for ideas and, where noted in CHANGES.md, code we port, including the link cable bridge.

Full provenance: [NOTICE](NOTICE) and [CREDITS.md](CREDITS.md).

## Build from source

- **MCU:** ESP-IDF v5.3, `mcu/tools/build_wifi.sh`. See [docs/building.md](docs/building.md).
- **FPGA:** Gowin EDA V1.9.12.04 on an x86 machine. See [fpga/cores/README.md](fpga/cores/README.md).
- **Installer:** see [installer/README.md](installer/README.md).

## Support

Project Halcyon is free. If it made your Chromatic better, you can [sponsor its development on GitHub](https://github.com/sponsors/callmemitch27).

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md). **Never upload ROMs, BIOS files or links to them.** Issues and pull requests containing them are closed. Fixes that help every Magic Trick user are offered upstream first.

## License

GPL-3.0, the same as the upstream firmware and FPGA design. See [LICENSE](LICENSE), [mcu/LICENSE](mcu/LICENSE), [fpga/LICENSE](fpga/LICENSE) and [NOTICE](NOTICE). Gowin's encrypted IP is included exactly as ModRetro published it and is not covered by Halcyon's license.
