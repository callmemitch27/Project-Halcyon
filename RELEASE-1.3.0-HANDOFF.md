# Handoff: finish 1.3.0 with the rebuilt Game Boy cores

For a Claude Code session on the desktop with Gowin EDA V1.9.12.04. Delete this file in the last commit before the release PR is merged.

## Where things are

- Branch `halcyon/release-1.3.0`, release PR open as a draft against `main`. #11, #53, #54 and #57 are all merged into `main`.
- Done on the Mac: version 1.3.0 everywhere, MCU `halcyon-1.3.0` built and bundled (`installer/firmware/halcyon-1.3.0-mcu.bin`, SHA-256 `07815cf528026b416d05946d87731d6bbb5ddc63a31e8e2d753b989531d4ed08`, 21% free, pinned in `installer/core.py`), README rework, new demo GIF and highlight pictures, CHANGES entry ("Version 1.3.0 (in preparation)"). Host tests: 61 of 64 pass, only the 3 that need Pillow fail. Installer tests: 194 ran, only the 4 that need Pillow error.
- Missing: the Game Boy cores. `installer/firmware/magic-trick-gb-gbc.fs` (957cc702) and `halcyon-gb-gbc-next.fs` (7c1c028b) are still 1.2.0's, built before #11, so they have no link cable bridge. Without it the Link cable page says Linked but games never connect.
- Game Gear, NES and Lynx have no FPGA change since v1.2.0 (`git diff --stat v1.2.0..HEAD -- fpga` touches only `gb-gbc` and `gb-gbc-next`). Keep their bitstreams.

## Steps

1. `git fetch && git switch halcyon/release-1.3.0`.
2. Build both cores, each from its own directory:
   ```sh
   cd fpga/cores/gb-gbc && gw_sh build.tcl
   cd ../gb-gbc-next && gw_sh build.tcl
   ```
   Expect timing met on every clock, 0 setup and 0 hold violations. #11 reported Logic 22914/23040 (gb-gbc) and 23008/23040 (gb-gbc-next), BSRAM 53/56, DSP 22.5/28, gb-gbc-next hclk 16.783 MHz for 16.777. Both are nearly full. If one doesn't route, try the other placement options in its `build.tcl` and say which one in CHANGES (history: gb-gbc moved between options 1 and 2, gb-gbc-next needed 3).
3. Before copying, run the link bridge test: `fpga/cores/gb-gbc/tests/link/run.sh` (equivalence with the bridge off, and the network path).
4. Copy the bitstreams from `impl/pnr/` over `installer/firmware/magic-trick-gb-gbc.fs` and `installer/firmware/halcyon-gb-gbc-next.fs`, and put their SHA-256 in `installer/core.py` (`fpga_gb`, `fpga_gb_next`).
5. Installer tests: `cd installer && python -m unittest discover -s tests` (only the Pillow ones may fail).
6. Update the CHANGES entry: drop "(in preparation)" and the sentence about the missing cores; add the Gowin version, placement options, utilisation, worst setup and hold, and the two new short hashes. Also say a 1.2.0 install rewrites only the Game Boy core on update.
7. Commit (`git -c user.name=callmemitch27 -c user.email=callmemitch27@users.noreply.github.com commit`, message ending `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`), push.

## Then, back on the Mac with the Chromatic (each needs the owner's OK)

8. Hardware test: install the branch's installer from source on the Chromatic (full install, so both MCU and FPGA). Check: a Game Boy and a Game Boy Color game run, colour temperature still warms them, save states and the auto save history work, 2× speed works. Link cable on, `2`, `Direct` and `Wi-Fi`: status moves from Looking (and to Linked if a second unit or Shiny Relay unit is there). Then the same on `gb-gbc-next` (installer, Game Boy core > Experimental).
9. Mark the PR ready. Merge only with the owner's OK (`gh pr merge N --merge`), then tag `v1.3.0` on main, let CI build the installers, and publish the release with the notes below.

## Draft release notes

Project Halcyon 1.3.0: carry on from any auto save, a wireless link cable and seven new themes. Open-source custom firmware for the ModRetro Chromatic, built on Magic Trick and ChroMagic. No games or BIOS files are included.

**Back up your saves before installing.** The installer saves a full copy of your MCU first, and its Restore puts that copy back.

### New

- **Start from the auto save.** In Games and Favourites, A on a game with an auto save asks whether to carry on from it or start with the game's own save.
- **Auto save history.** Load state > Auto save lists the last five auto saves of the game, each with the time played when it was made.
- **Wireless link cable (experimental).** Game Boy link games between Chromatics without a cable: two players, or four through a stand-in for the four-player adapter, direct or over Wi-Fi. Settings > Wi-Fi & USB > Link cable.
- **Seven new menu themes:** Sakura, Midnight, Mint, Sunset, Crimson, Slate and Forest, fourteen in all.
- **Faster updates.** Updating the same Chromatic reuses the full backup from before, so it no longer reads the whole MCU flash every time.

### Good to know

- Updating from 1.2.0 rewrites the Game Boy core (for the link cable). The other cores are unchanged.
- The link cable has been tested against a PC test peer, not yet between two Chromatics.

Magic Trick is free, by Ryan Sag. If it made your Chromatic better, [support his work](https://ko-fi.com/ryansag).
