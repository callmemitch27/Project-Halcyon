# Start a game from its auto save, from Games and Favourites

## Why
Home's Start carries on the last game from its auto save, but any other game has to be loaded and then have its auto save loaded from the quick menu. The owner wants to carry on any game in one step.

## What it does
- In Games and Favourites, A on an SD card game that has an auto save (`<game>.state3`) opens a small **Start game** screen, titled with the game's name: **Auto save** (value: the time played, as in Load state > Auto save; note "Where you left off.") and **Game save** (note "Starts the game with its\nown save."). Auto save is selected first. A starts the selected row, B goes back to the list.
- A game without an auto save, a cartridge game, the game that is already running, or a game whose details haven't been read yet starts straight away, as now.
- Home is unchanged (Start: auto save, A: game save). Older auto saves stay in Load state > Auto save.

## Approaches
1. **A choice screen on A (picked by the owner).** No new button; Start is taken in both lists (Find, Favourite).
2. A second button (e.g. Select) for "carry on": Select already opens Cheats.
3. Always carry on from the auto save: hides the game's own save, which some people want.

## How (builder's calls)
- Whether a game has an auto save and its play time come with the details already read for the selected game (`RomDetails_t` gets `Auto` and the stamp), so no extra SD access on A.
- New worker action `kRomActionStartAuto` (index): `StartAutoIndex` in `rom_browser.c` checks the file is still there, saves the running game's auto save, sets the pending auto load (as `ContinueAuto` does) and starts the game; a failed start clears it.
