# Home screen UI: design

Status: approved by the owner on 2026-12-12. Target version: 1.0.0.

![Mockup](2026-12-12-home-screen-ui.png)

Game names, art and numbers in the mockup are examples. The mockup is the reference for look and spacing; this text wins where they differ.

## Why

The owner dislikes the current font and finds some menus janky. Going through the code showed three causes beyond the font:

- Six icon-only tabs, with settings spread across them (the game list style sits under Display).
- Every screen draws its own panel, row height, font and button hints.
- Tabs and borders take up much of a 160x144 screen.

## Goals

- One look and one set of button rules on every screen.
- Find any setting by reading names, not guessing icons.
- Last game one press away.
- All seven themes kept, colours unchanged.

## Not goals

- No FPGA changes, new game systems, or changes to how games, saves, states or cheats work.
- No change to SD card files, their formats or saved settings. Going back to 0.3.0 must keep working.
- No animations beyond the existing TRANSITIONS setting and scrolling of long names.

It has failed if any existing feature is lost, a list feels slower than in 0.3.0, or free memory drops enough to break Wi-Fi Files, covers or big folders.

## Approaches considered

| Approach | Trade-off |
|---|---|
| Tidy the six tabs | Smaller and safer, but keeps the tabs and scattered settings |
| **Home screen, no icon tabs (owner's pick)** | Fixes navigation too; navigation code is rebuilt |

The owner also picked style A (clean, mixed case), liked style B's bold text (used on the selected row), and asked for Left / Right between the quick menu and the other menus, and a full-screen, see-through quick menu.

## Button rules

These hold on every screen unless its section says otherwise.

| Button | Does |
|---|---|
| Up / Down | Move. Hold to repeat. Short lists wrap; game lists behave as in 0.3.0 |
| A | Open, or change the selected value to the next one |
| B | Back one screen. On a main menu: back to the game if one is running, otherwise to Home |
| Left / Right | On a main menu: the menu beside it. On a settings page or in Find: previous / next value. In a game list: previous / next letter |
| Start | Game list: Find. Favourites: add or remove the star. Home: see Home |
| Select | Game list: cheats for the selected game |
| Menu | As in 0.3.0: opens the quick menu while a game runs, otherwise opens or closes Home |

B no longer means "previous value". All in-game Menu shortcuts are unchanged.

Going back returns to the row you left. The menu always opens at the first main menu (quick menu or Home); the game list still remembers its place in each folder.

## Main menus

Left / Right move around four main menus, wrapping at the ends:

**Quick menu (or Home) > Games > Favourites > Settings**

- The first one is the quick menu while a game is running and Home when none is. They are never both there.
- Small arrows in the title bar show that Left / Right work. They are missing on screens one level down, where Left / Right do something else.
- Left / Right always switch menu on a main menu, whichever row is selected. Nothing on a main menu uses them for a value. Favourites is a main menu, so there they do not jump between letters.

## Look

- **Full screen.** Title bar 13 px in the theme's accent colour, using the existing `chromatic_banner` font. Battery at the right, Wi-Fi icon beside it while Wi-Fi is on. Both follow their current behaviour and settings.
- **Hint bar** along the bottom: only buttons that do something on this screen, as a badge and a word.
- **Rows** 14 px (13 px under a cover). Name on the left, value on the right in the accent colour. Selected row: filled bar with clipped corners in the theme's Selected colour, with bold text. If the bold text and value do not fit, both use the normal weight. If still too long, the name scrolls while selected and is cut with an ellipsis otherwise.
- **Unavailable rows** are grey. They can be selected, and the note line says why.
- **Font:** new 5x7 proportional font, normal and bold, upper and lower case, drawn for this project (GPL-3.0). Covers printable ASCII plus the ellipsis and multiplication sign. Any other character falls back to the current font.
- **Themes:** all seven stay (Classic, Soft Tabs, Kingfisher, Mono, Amber, Pocket LCD, Grape), and the saved choice carries over. The same table and per-section accents. In the Classic theme, game screens use the Games accent and each settings page uses the accent of the tab it came from.

## Screens

### While a normal cartridge is playing

0.3.0 only knows about games it started itself, so on its own this design would open Home with Continue selected, and one press of A would replace the cartridge game.

Instead the first menu is a short quick menu, see-through as usual, titled CARTRIDGE: Resume, Last game (value: its title, starts it as Continue does), Cartridge backup. B goes back to the game. The firmware treats a cartridge as playing when its start-up check found one and no other game has been started since. With Start-up set to Home, this menu is the one that opens.

### Home

- **Continue card:** cover, title and system of the last game. Selected on opening. A: continue from its game save. Start: resume from slot A, shown only when slot A holds a state. Without a last game, the card is absent and Games is selected.
- **Games:** opens Systems. Value: total games.
- **Favourites:** every starred game from all systems in one list. Value: how many.
- **Settings.**

Home shows only while no game is running, so it has no save states.

### Systems

The systems that have a folder on the card, in the current order, then Cartridge when present. Value: number of games.

Anything else at the top of the card (your own folders, loose games) follows as extra rows, and the list scrolls. Folders open and games play. They are not in the counts. With no SD card but a Halcyon cartridge inserted, Games shows that cartridge's games directly.

**Counts** come only from the first line of each system's index file, so they cost one short read per system. A system without an index shows no number, and the Home total is shown only when every listed system has one. Counts are read in the background and never delay a button press. They can be out of date after copying games by hand until the index is rebuilt.

### Game list

- Top: cover at 64x46 (half size), position ("4 of 640"), and, when true, times played, "Save file" and "Cheats". Below: five names.
- A plays the game at once. There is no separate preview step. A moving preview plays in the same spot after the current delay.
- The list moves immediately; the cover and details follow once the selection rests, as now. No cover: a plain tile with the system's name.
- Folders (Recent, Favourites, subfolders, letter ranges) show an arrow and the folder name in place of details.
- With Game list set to List only, there is no cover area and eight names show.
- The Favourites list from Home works the same way and shows each game's system in the details. Start removes or restores the star; an unstarred game stays in the list, without its star, until you leave. Find is not offered there.
- A starred game has a star before its name.

### Find, search and cheats

The same options, keyboard layout and behaviour as 0.3.0, in the new look. In Find, A or Left / Right change a value. The search keyboard keeps B as delete. Cheats shows On or Off at the right.

### Loading

Title, game name, progress bar and percentage. Errors show in plain words with A: Try again and B: Back.

### Quick menu

- Full screen. The title bar, hint bar and selected row are solid; everywhere else the running game shows through behind the text. Pixels in the see-through colour (0xF81F) are already shown as the game at a quarter of its brightness by the FPGA, so this needs no FPGA change. The game's paused or running state is the same as in 0.3.0.
- Text over the game uses the theme's full-strength text and accent colours, never grey, except for unavailable rows. If it is hard to read over bright games on the Chromatic, text gets a dark outline.
- Rows: Resume, 2x speed, Save state, Load state, Cheats, Quit game. All games and Full menu are gone, because Right and Left go there.
- A on 2x speed steps through Off, On and Always (owner, 2026-12-13). On lasts until the game stops. Always is remembered for that game, in the settings memory by its path (up to 256 games). Nothing else in the menu changes it; saving, loading and quitting run at normal speed. A on Save state or Load state opens the slots, with the cursor on the slot used last (Load starts on slot A when it holds a state, as now), so saving is A, A.
- Saving, results, reasons and the quit confirmation use a note line above the hints.
- The other main menus have a solid background.
- The library screen is not built underneath it, which is what lets the game show through and frees memory.

### Save states

Opened from Save state or Load state in the quick menu, see-through in the same way. Save shows slots 1 and 2, Load shows 1, 2 and A, each marked Saved or Empty, with the same warnings as now. Results from the Menu shortcuts use the same screen style and close by themselves.

### Settings

| Page | Holds |
|---|---|
| Screen | Frame blend, Streaming colour, Transitions, Lynx/SMS screen, Low battery icon |
| Brightness & sound | Brightness, Silent mode |
| Controls | Diagonals (Allow / Ignore), Save state shortcuts (On / Off), Button shortcuts (a page listing them) |
| Colours & theme | Menu theme, Game Boy palette, Colour temperature |
| Game library | Game list (Covers / List only), Start-up (Last game / Home) |
| Wi-Fi & USB | Wi-Fi, USB transfers, Player number |
| Cartridge backup | Opens the backup screen |
| About | MCU, FPGA and CM versions, serial number when present |

- A changes a value on the spot and saves it exactly as 0.3.0 does. A one-line explanation of the selected setting shows under the list where there is room.
- Brightness is a bar moved with Left / Right.
- Game Boy palette opens a list of the built-in and custom palettes, each with its colours. Moving tries it, A keeps it and goes back, B puts the previous one back. Palette is available for Game Boy games; Colour temperature for Game Boy Color, Game Gear, Master System, SG-1000, Lynx and NES. This is the same split as the old tabs.
- While a game runs, the Colours & theme page and the palette list are see-through like the quick menu, so the effect is visible.
- Menu theme applies at once.

### Wi-Fi

Connected: network, address and code at the top, then Turn Wi-Fi off and Change network, which scans and shows the list. Off: Turn Wi-Fi on and Choose a network. Network list and keyboard keep their behaviour. Wi-Fi keeps running while you use other screens, and the current rules on sharing the SD card stay.

### Cartridge backup and USB transfers

Same steps, safety checks and messages, in the new look. Nothing can leave a backup half done that could not before.

## How it is built

- **One shared set of drawing parts** (title bar, hint bar, row list, note line) used by every screen. Rows are painted by one object instead of one object per row: LVGL has only a 32 KB pool, and the quick menu already had to work around it.
- **A small screen stack** replaces the tab manager: open, back, remember the row. Only the top screen has objects in memory.
- **Settings as a table** of name, page, current value, change, and availability. The existing setting files keep their storage and lose their drawing code.
- **Game browser:** data, worker and index code stay. Only drawing and buttons change, plus the all-systems Favourites list and the counts.
- **Covers** are halved while loading from the existing files, so no new art files are needed. The picture buffer falls from about 23.5 KB to 5.9 KB.
- Old tab images, frames and unused fonts are removed. The app partition is 1,703,936 bytes and 0.3.0 uses 1,450,144.

Left to the builder: file layout, names, exact text positions within the rules above, and the wording of short explanations.

## Building and release

One branch, `halcyon/ui-rework`, and one PR at the end, so main never holds half of the new UI. Screens not converted yet stay reachable in their old look in test builds.

1. **Base:** font, shared parts, screen stack, main menus, Home, quick menu with save states, Settings.
2. **Games:** Systems, game list, Favourites, Find, search, cheats, loading.
3. **The rest:** Wi-Fi, USB, cartridge backup, removal of old code. README, docs and pictures updated.

Each stage ends with a test build installed only with the owner's OK. Release only after the owner has used stage 3.

## Checks

- Host tests draw every screen in all seven themes to pictures, which are looked at, and check buttons, back, and row memory. Existing tests for data, saves and settings still pass.
- A checklist of every 0.3.0 setting and action, each ticked off in the new UI.
- **On the Chromatic, early in stage 1:** the see-through quick menu over bright, dark and fast-moving games, and cover speed at half size. If text stays hard to read with an outline, use a solid background. If covers are slower than in 0.3.0, show names first.
- **Memory, logged on the Chromatic against 0.3.0:** free heap and LVGL pool at Home, in a folder of 600 or more games, with Wi-Fi on, and in the quick menu. None may be lower than the same point in 0.3.0.
- Going back to 0.3.0 keeps settings, favourites and saves.

## Calls the owner approved

1. The full-size cover preview goes away; covers show at half size beside the details.
2. Left / Right switch menus from every row of the quick menu, so slots are picked with A instead.
3. Counts need the installer's index, and can be out of date after copying games by hand.
4. Player number sits under Wi-Fi & USB.
5. Find is not offered in the all-systems Favourites list. Start removes the star there instead.
6. A normal cartridge gets its own short quick menu (Resume, Last game, Cartridge backup).
7. In the palette list, B puts the previous palette back.
8. Work stays on one branch and main stays on the old UI until all of it is ready.
