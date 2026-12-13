# Game browser (Project Halcyon)

**Games** is the second of the four main menus: from Home, or from the quick menu while a game runs, press Right. It opens on your systems. **Home** shows the last game played: A continues it from its game save, and Start from the auto save, the state written when you last quit or switched game.

Controls inside a game folder (for example Game Boy, NES):

| Button | Does |
|---|---|
| Up / Down | Move through the list (hold to speed up) |
| Left / Right | Jump to the previous / next letter |
| A | Play the game, or open the folder |
| Select | Cheats for the selected game |
| **Start** | **Find** |
| B | Back up one folder, then to the systems |

The selected game's cover is above the list, and its gameplay clip plays there after a moment. Beside it: the game's place in the list, how often you played it, and whether it has a save file or cheats. Settings → Game library → Game list turns covers off for a longer list.

On the systems, Left and Right change main menu.

## Find (Start)

| Row | A, Left or Right |
|---|---|
| Search | Opens an on-screen keyboard (A to Z, 0 to 9, `_` space, `<` delete, OK). The D-pad moves around it, A types, B deletes a letter (on an empty search, B goes back), Start or OK finishes. The list filters as you type. Each word can appear anywhere in the title, in any order: `ZELDA` finds *Legend of Zelda, The - Link's Awakening*, and `ZEL LINK` narrows it. |
| Show | All, Favourites, Has saves (a `.sav` or save state beside the game), Has cheats (a cheat pack on the card), Translated, Unlicensed (see below) |
| Sort by | Name (the default), Last played, Most played (see below) |
| Favourite | Stars or unstars the selected game |
| Clear all | Back to the full folder, sorted by name |

While a search, filter or played sort is on, folders are hidden and the title names it. If nothing matches, Start changes the search and B clears it. Opening another folder starts unfiltered and sorted by name.

## Translated and Unlicensed

A game counts as **translated** when either:

- a folder on its path has "translat" in its name (`Fan Translations`, `Translations`, `Translated`), or
- its file name has a translation tag in brackets: `[T+Eng]`, `[T-Fre]` (GoodTools style), or any `(...)` / `[...]` tag containing "translat", such as `(Translated)` or `(Fan Translation)`.

A game counts as **unlicensed** when either:

- a folder on its path has "unlicensed" in its name, or is called `Unl`, or
- its file name has a tag with the word `Unl` or `Unlicensed`: `(Unl)`, `(USA) (Unl)`, `(Asia, Unlicensed)`.

Only folder names and tags in `()` or `[]` count, so a title such as *Lost in Translation* or *Unlimited* is not flagged. A game can be both. Folder names and tags are read from the path alone, so these filters cost no extra SD card reads. The rule is `RomView_PathFlags` in `mcu/components/common/rom_view.c`; the installer's `library.path_flags` follows the same rule for the index file.

## Sort: last played, most played

Every time a game starts from the SD card, the Chromatic adds one to that game's count in `CHROMAGIC/PLAYS.BIN` and marks it as the latest. The file holds up to 256 games (12 bytes each, about 3 KB); when it is full, the game started longest ago makes room. Games started from a cartridge are not counted.

- **Last played**: the most recently started game first.
- **Most played**: the most often started game first.
- Games never started (since this firmware) follow, by name. Ties are by name.

Like a search, a played sort covers the folder and its subfolders. Counting started with this firmware: games played before it are not in the file yet (the Recent folder still shows the last 20). Deleting `PLAYS.BIN` on a computer resets the counts. A missing or damaged file never stops a folder from opening: the list is then by name.

Memory: sorting reads the file into a table sized to it (8 bytes a game, at most 2 KB) for as long as the sort takes, and each listed game keeps its sort key in its existing entry. Recording a start writes 12 bytes in place and uses no heap.

## Favourites

- Starred games show a star before their name.
- The **Favourites** main menu lists every starred game from all systems. Start unstars the selected one; it stays in the list until you leave, so a slip is easy to undo.
- Each system folder also has a **Favourites** folder at the top, with that system's starred games from any subfolder.
- They are kept in `CHROMAGIC/FAVORITES.TXT` on the SD card: one full path per line, so you can edit or back it up on a computer. Renaming or moving a game drops it from favourites.
- This is separate from any `_Favourites` folder you made yourself on the card; both work.

## What gets searched

Search and filters cover the folder you are in **and its subfolders**: open GB and search, and it looks through GB, GB/_Favourites, GB/Fan Translations and GB/Unlicensed (two levels down). Results from subfolders are mixed in, sorted by title. To search another system, go back and open it. There is no all-systems search.

## Index file

The installer's SD card library writes one index per system folder, `CHROMAGIC/INDEX/<SYSTEM>.TXT` (for example `GB.TXT`), whenever it adds or removes games there. To rebuild every index after copying games by hand: `python app.py --library index <card folder | wifi:ADDRESS:CODE | usb:PORT>`.

Format (UTF-8, `\n` line ends, tab-separated):

```
HALCYON-INDEX<TAB>1<TAB>GB<TAB>640
-<TAB>Alleyway (World)<TAB>Alleyway (World).gb
U<TAB>Bomb (Asia)<TAB>Unlicensed/Bomb (Asia).gb
T<TAB>Pocket (Japan) [T+Eng]<TAB>Fan Translations/Pocket (Japan) [T+Eng].gb
```

- Line 1: magic, format version, system folder, number of games.
- One line per game, in the browser's title order (`RomTitle_Compare`): flags (`-`, or `T` translated and/or `U` unlicensed, as above), title (the file name without its extension), path below the system folder.
- Listed: the games the browser would list (known extensions, no `[BIOS]` files, no `(Demo)`/`(Kiosk)` tags, no hidden folders, paths short enough to play).

### How the Chromatic uses it

Folders of up to 600 games are read from the card as before. For a bigger system folder (GB, GBC and so on) the browser uses its index and shows one list: the folders first, then every game. Left / Right jump between letters, and search, Show, Sort by and favourites work as in a small folder, subfolders included.

The index is only used when it matches the card exactly. Opening the folder compares the number of games and a checksum of their names (the folder and two levels of subfolders) with the index. If games were added, removed or renamed by hand, or the index is missing or from another version, the folder opens as letter ranges (A-F, G-L, ...) as it does without an index. `--library index` brings the single list back.

What stays in memory (`mcu/main/game_index.c`):

- One file offset for every 32 lines: 4 bytes each, 256 bytes for 2,000 games.
- The first game of each letter.
- 2 bytes a game when the list is not simply every line of the file: when the folder has subfolder games, and for a search, filter or played sort.
- The names of 48 games around the selection, about 3 KB, and the favourites' hashes.

The browser worker reads the next names before scrolling reaches them. A jump shows `...` for a moment until they arrive, and A, Select and Start wait for them.
