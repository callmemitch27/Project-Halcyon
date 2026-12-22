# Project Halcyon Installer

The desktop app for Project Halcyon: it reads what your ModRetro Chromatic has, shows what an update would change, installs or updates it, restores a backup, manages the games on your SD card and writes game carts. The same engine runs from the command line (`halcyon.py`).

> **Version 1.5.0.** The installer is Project Halcyon 1.5.0 and installs the MCU firmware `halcyon-1.5.0` (built from `mcu/` with `mcu/tools/build_wifi.sh`) with four FPGA cores: Magic Trick's, with colour temperature on every core, and fast forward and the link cable bridge on the GB/GBC core. The opt-in `gb-gbc-next` Game Boy core is bundled too: the **Game Boy** row on the Update tab has a Standard / Halcyon switch, and the installer keeps the core your Chromatic already has. It started as Magic Trick's installer `1.0.0-beta.28`; its write paths, backups and recovery come from there, and the pick list now decides what is written.

> **Beta firmware, installed at your own risk.** Project Halcyon and Magic Trick are independent community projects, not made, endorsed or supported by ModRetro. The installer rewrites your Chromatic's MCU and FPGA firmware and may void your warranty. Read the [recovery guide](../docs/recovery.md) before you install.

One app installs Project Halcyon 1.5.0 on a ModRetro Chromatic, updates an earlier install, or uninstalls it. It has three tabs: **Update**, **Library** (the SD card) and **Cartridge** (game carts). Python, esptool, openFPGALoader and all firmware are bundled. No internet connection is needed; with one, the installer also picks up newer firmware from GitHub (see [Newer firmware](#newer-firmware-from-github)).

**What you get:** Game Boy, Game Boy Color, Game Gear, Master System, NES and Atari Lynx on one device, switching cores automatically. Cover art and gameplay previews, Game Genie cheats, Recent games, last-game startup, native save states for all six systems (three slots per game, kept on the SD card), Game Gear in-game saves on the SD card, Wi-Fi file transfers, game carts that play without an SD card, and the Magic Trick boot animation.

**Running it from source:** `pip install -r requirements.txt`, then `python app.py`. `python app.py --demo` shows a pretend Chromatic on Halcyon 1.2.0 and plays a pretend update without touching any device (`DEMO_SPEED=0.2` speeds it up, `--fail` shows the stopped screen); `python app.py --demo-stock` shows a first install on a stock Chromatic.

**Light and dark:** the window follows the system's light or dark setting, and switches while it is open (macOS appearance, Windows app mode, GNOME `color-scheme`). `HALCYON_THEME=light` or `HALCYON_THEME=dark` overrides it. The colours are the Kingfisher tokens (`THEMES` in `app.py`); `python tests/test_theme.py` prints their WCAG contrast table.

## Before you start

- Back up your SD card yourself, especially saves.
- Backups go to `Documents/Project Halcyon/backups` unless you change the folder (the Update tab shows a **Change folder** link when it sits in a cloud-synced folder, and the choice is remembered in `~/.halcyon-installer.json`). After your first install, copy its backup folder somewhere safe. Its `mcu-backup.bin` is your way back to how the device was (see [recovery](../docs/recovery.md)).
- Use a data-capable USB cable. Power the Chromatic on and close other device apps (ModRetro's updater, ChroMagician, serial monitors).
- **Windows:** you may need ModRetro's MRUpdater USB driver setup before the programmer can reach the device. **Linux:** allow USB access once first (see [Linux: USB permissions](#linux-usb-permissions)). The app checks access before it writes anything.
- Supported starting points: stock 4.2, 4.5 and 4.6, ChroMagic 1.0.1 and art-series firmware, Magic Trick 1.0 beta, or an earlier Halcyon build. Anything else is refused before anything is written, and firmware the installer doesn't know is named when the Chromatic is read (see [ModRetro's beta](#modretros-beta)).

## Linux: USB permissions

Most Linux systems don't let a normal user open the Chromatic's serial port or its FPGA programmer. Without access, the installer stops before writing anything. To allow it once, run these in a terminal (sudo asks for your password):

```bash
sudo tee /etc/udev/rules.d/70-modretro-chromatic.rules <<'EOF'
SUBSYSTEM=="usb", ATTR{idVendor}=="33aa", ATTR{idProduct}=="0120", MODE="0660", TAG+="uaccess"
SUBSYSTEM=="tty", ATTRS{idVendor}=="374e", MODE="0660", TAG+="uaccess"
EOF
sudo udevadm control --reload && sudo udevadm trigger
```

Then unplug the Chromatic and plug it back in. You don't need to log out, reboot or join a group. The rule gives the person signed in at the computer access to the Chromatic's FPGA programmer (USB ID 33aa:0120) and its serial port (USB vendor 374e).

## Install or update

Extract the whole archive and open Project Halcyon Installer. **Mac:** open the .app. **Windows:** run Project-Halcyon-Installer.exe from its folder. **Linux:** run Project-Halcyon-Installer from its folder (Ubuntu 22.04+ x64). The first time, tick the box under the beta warning and choose Continue; it is asked once per major version.

Plug in and switch on the Chromatic and stay in its menu. The **Update** tab reads what it has (its menu restarts briefly) and lists what this release would write:

- **MCU firmware**, **Game Boy core**, **Game Gear + NES** and **Atari Lynx**, each marked current, older or to be installed. Only what differs is ticked. Tick a current row to rewrite it, or untick a row to leave it alone. A row that can't be changed is locked and says why (for example, every row is locked on a first install, and the Game Boy core is locked on when it has to be rewritten after other cores or when you switch cores).
- **Game Boy core:** a Standard / Halcyon switch (the Halcyon core was called Experimental before 1.5.0). The installer reads which core your Chromatic has and keeps it, so updating a unit on the Halcyon core leaves it on Halcyon. When the core can't be recognised the row says so and defaults to Standard, shown before you press Update.
- **Backup:** a full 4 MiB backup is always taken. When a full backup of the same Chromatic (matched by its MAC address) is already in your backups folders, the row says it will reuse that one and the update reads only the parts it needs, which saves about 6 minutes. Tick **Make a fresh one** to take a full backup anyway.
- The button reads **Update** (or **Install** on a stock Chromatic) with the estimated time. The list is the confirmation: there is no extra question. With nothing ticked it reads **Nothing to write**. If the Chromatic changed since it was read, the installer refuses and asks you to check again.

**More** holds the rare actions: **Reinstall everything** (ticks every row), **Restore a backup…**, **Back up only** (a verified backup and nothing else) and **Uninstall (back to ChroMagic)**.

What the installer does when you press Update, for the ticked rows:

1. Saves and verifies a full 4 MiB backup of the MCU flash in a new `Halcyon-backup-<time>` folder in your backups folder. Keep it private: it contains your device's settings. Reusing an earlier full backup of the same Chromatic works for a Chromatic that already runs Project Halcyon or Magic Trick; a backup made on that layout can't be restored anyway (Restore needs the one from your first install), so nothing is lost. A Chromatic on its standard firmware always gets a full backup, and so does an uninstall.
2. Writes and verifies the MCU application in an unused area. Until the last step your old application still starts.
3. Writes and verifies the Game Gear and NES FPGA cores, then the Game Boy / Game Boy Color core. Updating an existing Magic Trick 1.0 install? The installer first puts the ChroMagic FPGA in the Game Boy slot so the other slots can be rewritten safely. It keeps a small record of the cores it wrote (in an unused MCU flash sector at 0x25F000), so a later update skips a core that is already the bundled version. An update that only changes the MCU firmware skips the FPGA writes and takes about 10 minutes instead of 15; most of that is the MCU backup, and with a reusable backup it is much shorter.
4. FPGA writes sometimes fail a few times before they go through. That's expected: the installer restarts the FPGA and retries, up to 12 times at about 80 seconds per attempt. Every completed write is read back and verified.
5. Switches the MCU partition table to the new layout, last.
6. Restarts the Chromatic and checks the running versions. If a different version answers than the one written, that is an error, not a quiet "unconfirmed".

It never writes the SD card or the bootloader, and never erases the whole flash. When it says it's done, turn the Chromatic off and on once. Settings > About shows MCU **vhalcyon-1.5.0** (or the release downloaded from GitHub). The tabs stay greyed out until a run finishes.

## Newer firmware from GitHub

When it opens, the installer checks the latest Project Halcyon release on GitHub. If it has newer MCU firmware or cores, they are downloaded to `~/.halcyon-installer-firmware`, each one checked against the SHA-256 the release lists, and used in place of the bundled ones: the Update tab then says **Using Halcyon X firmware, downloaded from GitHub** and ticks what changed. Only the MCU firmware and the four Halcyon cores come this way: the MCU build must report the release's version and fit its slot, and each core must fit its FPGA slot. A file that fails a check is deleted and never written. Nothing switches while a job runs, and Update only writes the list it shows. If the latest release goes back to an older one (a release was pulled), the installer goes back to its bundled firmware.

Most releases only change firmware, so this installer keeps working. A release that changes the partition tables or the ChroMagic core used by Uninstall and Restore, or that needs installer changes, says **Halcyon X is out and needs the new installer** with a link, and the installer keeps offering the firmware it has. With no connection, it uses the newest complete download, or the bundled firmware.

To use only the bundled firmware, untick **More > Check GitHub for new firmware**. The checksums come from the same release, so they catch a broken download, not a changed release.

## Command line: halcyon.py

`installer/halcyon.py` runs the same engine without the window, for scripts and for checking a unit. It needs esptool (`pip install esptool==4.13.0`); only runs that write a core, and restore, also use the bundled FPGA programmer.

```sh
python halcyon.py status [--json] [--online | --offline]
python halcyon.py update [--only mcu,gb,ggnes,lynx] [--all] [--gb standard|halcyon]
                         [--mcu PATH] [--gb-image PATH] [--fresh-backup | --no-backup]
                         [--backup-dir DIR] [--online | --offline] [--yes]
python halcyon.py backup [--backup-dir DIR]
python halcyon.py restore [BACKUP] [--yes] [--allow-unknown]
```

- **status** prints what the connected Chromatic runs and the same pick list the Update tab shows (what an update would write). It replaces `halcyon_versions.py`, which is now an alias.
- **update** writes what differs, or only the items in `--only`; `--all` writes every item. A locked item that has to come with another is added with a line saying why. Without `--yes` it shows the list and asks first.
- **--mcu PATH** and **--gb-image PATH** write a local build instead of the bundled image. `--mcu` takes a Halcyon `mcu_fw` build, or `firmware/magic-trick-1.0.0-beta.17-mcu.bin`, the way back to Magic Trick.
- **status** and **update** look on GitHub for newer firmware as the window does (stderr says which firmware is used), unless the window's setting is off. **--online** checks anyway; **--offline** uses only the bundled firmware. `status --json` adds `firmware` (`release`, `source`: `bundled` or `downloaded`) and `needs_installer`.
- **--no-backup** reads only the partition table (for MCU-only updates, keeping an earlier backup); **--fresh-backup** forces a full one.
- **backup** takes a verified backup and writes nothing else. **restore** takes an `mcu-backup.bin` or its folder; by default it picks the newest backup of the connected Chromatic from every backups folder the installer has used.
- **restore** first reads what the Chromatic runs. If that is firmware this installer doesn't know, or it can't be read (no serial port, for example), it says what Restore overwrites and asks you to type RESTORE. **--yes** alone doesn't cover this and stops; **--allow-unknown** accepts it, so a script needs both. With no serial port, name the backup: `python halcyon.py restore PATH`.
- For firmware it doesn't know, **status** and **update** say so and exit 1; `status --json` then gives only `versions` and `unrecognised`.
- Backups go to the installer's backups folder (`Documents/Project Halcyon/backups`, or the folder chosen in the app) unless `--backup-dir` says otherwise.
- One installer window or `halcyon.py` uses the Chromatic at a time (a lock on `~/.halcyon-installer.lock`, let go when the program ends): while one is working, the other refuses, and the Update tab waits to read the Chromatic.
- Exit code 0 is success, 1 a refusal or failure, 2 a wrong argument (found before the Chromatic is touched). A different version answering after a write is a failure, exit 1.

**halcyon_mcu.py** is now an alias for `halcyon.py update --only mcu --mcu IMAGE` and stays MCU-only: if the Chromatic also needs cores (a stock layout, an old FPGA, an unreadable core record) it refuses, as it always did, and points to `halcyon.py update`. It never runs the FPGA programmer. Its default backup folder is now the installer's backups folder, not `~/Documents/Halcyon-backup-*`.

## Lost in-game progress after loading a state

Firmware before 1.0.0-beta.4 (installer 1.0.0-beta.7) wrote a Game Boy game's in-game saves to a separate file after you loaded a save state, and the next start read the old save instead. Your progress isn't lost: it's in the newest `<game>.SAV.state-NNNN.sav` next to the game on the SD card. After updating, copy your current `<game>.SAV` somewhere safe, then rename that newest `.state-NNNN.sav` file to `<game>.SAV`. Updated firmware keeps saving to `<game>.SAV`, and keeps the save you had before a state load as `<game>.SAV.before-load-0001.sav`.

## Uninstall

Choose **More > Uninstall (back to ChroMagic)** on the Update tab. The installer writes the ChroMagic 1.0.1 FPGA and restores the standard partition table, so the application you had before Magic Trick 1.0 runs again. It's kept untouched at 0x10000. To return fully to stock afterwards, use ModRetro's official updater.

ModRetro's updater and ChroMagician can't reflash the FPGA of a device running Magic Trick 1.0: their FPGA writes fail and they don't retry. Uninstall with this app first, whichever channel you use.

## Restore a backup

Choose **More > Restore a backup…** on the Update tab. It offers this Chromatic's newest backup from your backups folders; pick `mcu-backup.bin` from your **first** install (the one marked stock layout) if it offers another. It works whatever state the device is in, even with no USB serial port: it writes the ChroMagic 1.0.1 FPGA first, then puts back your saved MCU flash. Use it when install, update or uninstall can't finish. Afterwards ModRetro's updater works normally.

If the Chromatic runs firmware this installer doesn't know, or can't be read, the installer first says what Restore overwrites (the MCU flash from 0x8000 to the end and FPGA slot 0) and asks. Go on if the Chromatic doesn't start; stop if ModRetro's beta may be on it and you want its save states.

## ModRetro's beta

ModRetro's "Chromatic Beta" (v5.13, the BETA channel of its updater) keeps save states on the device. Halcyon has not been tried with it.

- Halcyon can't be installed over the beta. First use ModRetro's updater on the normal (not beta) channel; the beta's save states may be lost when you do.
- Uninstall Halcyon before you use ModRetro's updater, on any channel. Its FPGA write is expected to fail while Halcyon is installed.
- Halcyon's backups hold the MCU flash, not the FPGA flash, so they may not have the beta's save states.

More in the [recovery guide](../docs/recovery.md#modretros-beta).

## SD card library

The **Library** tab adds games, box art and gameplay clips to your SD card, and removes games you no longer want. Everything goes in the right folder with the right name, and nothing on the card is deleted unless you use **Remove games**. It doesn't change the firmware, so no backup is needed.

**1. Choose how to reach your SD card**

| | Speed | What to do |
|---|---|---|
| **Card reader** | Fastest | Take the SD card out of the Chromatic, put it in your computer and choose it. |
| **Wi-Fi** | About 40 KB/s | On the Chromatic open **Settings > Wi-Fi & USB > Wi-Fi** and turn it on. Type the address it shows, then the 6-number code (on 0.3.0 and earlier, press A to see it). |
| **USB** | Very slow, about 3 KB/s | On the Chromatic turn Wi-Fi off and **USB transfers** on (Settings > Wi-Fi & USB). One box art takes about 8 s, one game about 5 min and one clip about 12 min, so use it for a few files only. |

**2. Choose what to do**

- **Add games:** pick game files (`.gb`, `.gbc`, `.gg`, `.lnx`, `.lyx`), zip files with games inside, or a folder of them. You don't need to sort them first: the installer puts each game in its system's folder for you, Game Boy games in the Game Boy folder (`BACKUPS/GB`), Game Gear games in the Game Gear folder (`BACKUPS/GG`), and so on. If that folder is split into A to Z folders (like `0-F`, `G-L`, `M-R`, `S-Z`), it picks the right one of those too. A game that's already on the card is skipped. Game Boy Color-only games go to `GBC` even when they end in `.gb`.
- **Get box art:** press **START**. It finds box art for every game on the card that has none, by file name or by checking the game's contents, so renamed games are found too. Homebrew and rare games often have no box art. Box art comes from [ScreenScraper](https://www.screenscraper.fr), through the [MiSTer Artwork Pack](https://github.com/chipster6502/MiSTer_artwork_pack) by chipster6502. It's downloaded to your computer when you ask; the installer doesn't include any.
- **Get cheats:** press **START**. It makes a cheat pack for every Game Boy, Game Boy Color, Game Gear and NES game on the card that has cheats in the [libretro cheat database](https://github.com/libretro/libretro-database) (Game Genie, GameShark and Action Replay codes). Each pack is made on your computer from your own copy of the game, so the installer reads those games from the card: quick with a card reader, slower over Wi-Fi, and very slow over USB. Only the cheat lists your games need are downloaded; the installer doesn't include any. **Add games** makes packs for the games it adds by itself. On the Chromatic, press **Select** on a game to pick its cheats.
- **Add gameplay clips:** pick video clips 10 seconds or longer, or a folder of them. Name each clip like its game file (`Tetris (World).mp4`) or just its title (`Tetris.mp4`, used for every version of that game). See **Getting gameplay clips** below. The installer includes the video converter (FFmpeg), so there's nothing else to install.
- **Remove games:** press **CHOOSE**. The installer reads the card and lists its games; type to filter, click the games to delete, then press **DELETE** and confirm. Each game's box art, gameplay clip and cheat pack go with it. Its saves and save states stay on the card, so if you add the game again later it carries on where you left off. Deleting can't be undone. Over Wi-Fi this needs the Magic Trick firmware that came with this installer.

**Getting gameplay clips.** Most people use [EmuMovies](https://emumovies.com), which has gameplay clips for thousands of games. The installer can't include them, so you download them yourself (the app's **How do I get clips?** link shows the same steps):

1. Make an account at emumovies.com.
2. Find the **Video Snaps (SQ)** pack for each system you play: Game Boy, Game Boy Color, Game Gear or Atari Lynx.
3. Download every part of the pack (files ending in `.part1.rar`, `.part2.rar` and so on) into one folder.
4. Open the first part to unzip it. Windows 11 can do this by itself; on a Mac, use a free app such as The Unarchiver.
5. In the installer, press **FOLDER** next to **ADD GAMEPLAY CLIPS** and pick the unzipped folder.

The clips are already named like the games, so they match by themselves; clips for games that aren't on your card are skipped.

Box art, clips and cheat packs already on the card are kept. Tick **Replace box art, clips and cheats already there** to replace them (card reader and USB only; Wi-Fi can't replace files). A replaced cheat pack turns that game's cheats off again.

If it stops partway, nothing is lost: run it again and it carries on, skipping what's already there.

From the command line (card access only; the Chromatic's firmware is `halcyon.py`): `app.py --library games|covers|previews TARGET [FILES…] [--replace]`, where `TARGET` is the card's folder, `wifi:ADDRESS:CODE` or `usb:PORT`. `app.py --library list TARGET` prints the games on the card, and `app.py --library remove TARGET PATH…` deletes the ones named (paths as `list` prints them). Adding or removing games also rewrites that system's game index (`CHROMAGIC/INDEX/<SYSTEM>.TXT`, see `docs/game-browser.md`); `app.py --library index TARGET` rebuilds every index, for example after copying games by hand.

## Game carts

The **Cartridge** tab turns a rewritable Game Boy cart into a multi-game cart for the Chromatic. ModRetro carts (MR.TETRIS has 2 MB) and most flash carts with AMD-style flash chips work; the 4 MB Codex cart should work but hasn't been tested yet. The Chromatic lists the cart's games under **Games > Cartridge**, with their box art, and plays them **without an SD card**. The only limit on how many games fit is the cart's size.

**Connect.** Put the cart in and switch the Chromatic on. It reaches the cart only from its Game Boy side: the cart's own Game Boy game or the menu. If the cart starts a Game Gear or Lynx game by itself (a Magic Trick cart with one game), switch off and on holding **B** to stay in the menu. Then either turn Wi-Fi off and **USB transfers** on (Settings > Wi-Fi & USB) and plug in a USB cable, or open **Settings > Wi-Fi & USB > Wi-Fi** for Wi-Fi (faster: a 2 MB cart reads in about 80 s instead of about 110 s). The installer picks USB when a Chromatic is plugged in.

**1. Read cart.** The whole cart, and its save memory, are copied to your computer first (`Documents/Magic Trick/Cartridge backups`, a `.bin` and a `.sav`; the folder keeps Magic Trick's name so backups made with its installer still show up). **Restore a cart backup** (on the tab, or in the editor once a cart is read) puts one back exactly, save included. **Open backup folder** opens the folder; the files are for the installer, not to be opened.

**2. Choose what kind of cart.**

- **Keep it:** the cart's own game stays first (it still plays on any Game Boy), and your games go in its free space.
- **Own game:** put a Game Boy or Game Boy Color game of your choice first, instead of the cart's game, and an original Game Boy or Game Boy Color plays it (not tested on original hardware yet). The cart acts like an MBC5 cartridge, the chip most Game Boy Color games use; the installer warns when a game was made for another chip (MBC1 games may not run, MBC2 and special chips won't, an MBC3 game's clock won't work) or saves more than the cart's 32 KB of save memory. **Blank save** wipes the old game's save (it's in your backup). You can still add more games for the Chromatic.
- **Chromatic cart:** only games for the Chromatic, behind a title card. With one game, the Chromatic starts straight into it.

**3. Add games** (`.gb`, `.gbc`, `.gg`, `.lnx`, `.lyx`, or zips with them). The first bar shows how full the cart is; the second shows how much of the Chromatic's internal memory the games' saves and save states could need when there's no SD card (about 1.2 MB).

**4. Box art.** **Find** (Box art) looks up box art for released games (the same catalogue as the SD card library), including the cart's own game. Homebrew isn't in it: select the game and use **Pick** with any picture. Gameplay clips can't go on a cart.

**5. Write to cart.** Only the parts that change are written and every block is checked. Writing is slow, about 4 to 5 KB/s: about 5 minutes for 1 MB.

To update a build, select its row and choose **Replace ROM**. The cart entry keeps its name and box art. For added games, choose the microSD option to back up existing saves and states over USB or Wi-Fi. Then choose whether to keep them or start fresh. A fresh start clears only the backed-up files after the replacement ROM passes verification. This firmware keeps added games’ internal saves on the Chromatic when there is no microSD. Choose the internal storage option to keep those saves in place. For the first game on the cart, the save choice applies to the physical cartridge’s save chip. Leave the game and let the Chromatic finish writing its save before using **Read Cart** or **Write to Cart**.

**Backup history** lists timestamped save snapshots and lets you export individual `.sav` files. Every cart read creates a new backup, even when the ROM image matches an earlier read. The progress screen reports the active phase and shows measured ROM transfer counts during reads and writes.

**On the Chromatic.** At power-on the cart's own game starts by itself, straight from the cart, like on any Game Boy. Choosing it in **Games > Cartridge** instead copies it into the Chromatic's memory first (about 7 s for 256 KB, 30 s for 1 MB), so it has save states. Its in-game save always stays on the cart: it's copied in when the game loads and written back when you leave it or at the next power-on. Game Gear and Lynx games are always copied in. With an SD card in, the cart's games keep their saves and states on the card (`CHROMAGIC/CART`); without one, in the Chromatic's internal memory. A cart with no Magic Trick games, such as a stock MR.TETRIS, also shows its game in **Games > Cartridge**, so a Chromatic without an SD card has something to play and save states for it.

**Good to know.**

- Switching off within a few seconds of an in-game save can lose that save, as with SD games: the power switch cuts the power at once.
- Saves and states made with and without an SD card are kept apart; a game finds the ones from where it's playing now.
- Lynx games can't use Wi-Fi or USB transfers while loaded: start the cart's Game Boy game or open the menu first.

## If something goes wrong

The full step-by-step is in the [recovery guide](../docs/recovery.md).

- Keep the backup folder and its `installation.json`. It records how far the installer got.
- If a step fails, run the installer again. The Chromatic's FPGA can always be reached over USB, even when an FPGA write was interrupted. If the screen stays dark, the FPGA slot is incomplete; running the installer again rewrites it.
- If the Chromatic isn't detected, unplug it, power-cycle it and reconnect. Don't erase flash and don't overwrite your only backup.
- If the installer refuses to start ("partition table checksum", "unsupported layout") or Uninstall finds no earlier application, use **More > Restore a backup…** on the Update tab.
- Still stuck? [Open a GitHub issue](https://github.com/callmemitch27/Project-Halcyon/issues/new) with `installation.json` and the log. Never attach the backup itself, ROMs or saves.

## Status

**Beta.** Hardware-tested on one Chromatic with the Mac app: install from stock 4.6 and from ChroMagic, updates, uninstall (to ChroMagic and to stock), Restore backup, and ModRetro's updater returning the device to stock afterwards, with switching between Game Boy and Game Gear games in both directions. Game carts were tested on a ModRetro MR.TETRIS cart over USB and Wi-Fi: backup and restore with save memory, Game Gear, Lynx and Game Boy games with box art, a 1 MB own game, own-game save states and its save written back to the cart, with and without an SD card. The Windows app was also tested on hardware for install, update, uninstall and Restore backup, and the Linux app for install and uninstall. Master System and NES games were tested on the same Chromatic with the Mac app: loading from the SD card and from a game cart, switching between all four FPGA cores, save states (including repeated saves and loads during play), NES battery saves and Game Genie codes. Known issue: on test builds an NES game occasionally stopped responding right after a save state was loaded (the bundled NES core passed 12 of 12 loads); loading the state again or reopening the game gets it going. The packages are unsigned and the Mac apps aren't notarized.

Source: https://github.com/callmemitch27/Project-Halcyon. The installer comes from [Magic Trick](https://github.com/agentichunter-blip/magic-trick) by Ryan Sag, based on CursedToast's [ChroMagic](https://github.com/cursedtoast2/ChroMagic) and ModRetro's open-source firmware. The app's **Credits** link lists everyone. Installer source is GPL-3.0; bundled tools keep their own licenses (programmer/licenses).
