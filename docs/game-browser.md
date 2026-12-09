# Game browser (Project Halcyon)

At the top of the library, the CONTINUE card shows the last game played:

| Button | Does |
|---|---|
| A | Play it from its game save (RESUME while it is running: back to the game) |
| Start | Resume from slot A, the automatic save state written when you last quit or switched game (shown as START:RESUME when there is one) |
| Down | The systems |

Controls inside a game folder (for example GB, GBC, NES):

| Button | Does |
|---|---|
| Up / Down | Move through the list (hold to speed up) |
| Left / Right | Jump to the previous / next letter |
| A | Preview the game (cover view) or play it (list view) |
| Select | Cheats for the selected game |
| **Start** | **Find & Filter panel** |
| B | Back up one folder; at the top, Left / Right switch menu tabs |

## Find & Filter (Start)

| Row | A / Left / Right |
|---|---|
| SEARCH | Opens an on-screen keyboard (A to Z, 0 to 9, `_` space, `<` delete, `OK`). The D-pad moves around it, A types the key, B deletes a letter (on an empty search, B goes back), Start or OK finishes. The list filters as you type. Each word can appear anywhere in the title, in any order: `ZELDA` finds *Legend of Zelda, The - Link's Awakening*, and `ZEL LINK` narrows it. |
| SHOW | ALL, FAVOURITES, HAS SAVES (a `.sav` or save state beside the game), HAS CHEATS (a cheat pack on the card), TRANSLATED, UNLICENSED (see below) |
| SORT | NAME (the default), LAST PLAYED, MOST PLAYED (see below) |
| FAVOURITE | Stars or unstars the selected game |
| CLEAR ALL | Back to the full folder, sorted by name |

While a search, filter or played sort is on, folders are hidden and the hint line names it (`FIND: ZEL`, `SHOW: FAVOURITES`, `SORT: MOST PLAYED`; a search is named before a filter, a filter before a sort). If nothing matches, the screen says NO MATCHES: Start changes the search, B clears it. Opening another folder starts unfiltered and sorted by name.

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

- **LAST PLAYED**: the most recently started game first.
- **MOST PLAYED**: the most often started game first.
- Games never started (since this firmware) follow, by name. Ties are by name.

Like a search, a played sort covers the folder and its subfolders. Counting started with this firmware: games played before it are not in the file yet (the Recent folder still shows the last 20). Deleting `PLAYS.BIN` on a computer resets the counts. A missing or damaged file never stops a folder from opening: the list is then by name.

Memory: sorting reads the file into a table sized to it (8 bytes a game, at most 2 KB) for as long as the sort takes, and each listed game keeps its sort key in its existing entry. Recording a start writes 12 bytes in place and uses no heap.

## Favourites

- Starred games show a `*` before their name.
- Each system folder gets a **Favourites** folder at the top listing that system's starred games from any subfolder.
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

**Status: the installer writes the index; the firmware does not read it yet.** The browser still reads folders, and a folder of more than 600 games still opens as letter ranges. The planned reader, kept to flat RAM:

1. Opening a system folder that has an index: one streaming pass over the file (a 512-byte buffer) that counts lines and keeps the byte offset of every 32nd line (640 games: 20 offsets, 80 bytes) and of the first game of each letter group (28 offsets).
2. The list keeps a window of 32 entries around the selection (names and flags, about 3 KB), filled on the browser worker task by seeking to the nearest saved offset. Scrolling out of the window queues a refill; `NameAt` on the UI task only reads the window, never the card.
3. Jump to letter uses the letter offsets; search and the TRANSLATED / UNLICENSED filters stream the file once and keep only matching line numbers (2 bytes each).
4. Starting a game, favourites, saves and cheats use the full path (system folder plus the line's path), as now.
5. If the index is missing, has another version, or names a game that is not on the card, the browser falls back to reading folders as today. The installer rewrites an index on every add and remove, so an index only goes stale when games are copied by hand; `--library index` fixes that.

This changes how the data source answers `NameAt` and the scroll and letter-jump code, so it is a separate piece of work. The installer side and the format are in place so a card prepared now is ready for it.
