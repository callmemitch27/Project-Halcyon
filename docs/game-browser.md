# Game browser (Project Halcyon)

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
| SEARCH | Opens the letter wheel. Left/Right pick a letter, Up/Down jump 6 letters, A adds it, B deletes one (on an empty search, B goes back), Start finishes. The list filters as you type: every word must appear in the title, in any order (`ZEL LINK`). |
| SHOW | ALL, FAVOURITES, HAS SAVES (a `.sav` or save state beside the game), HAS CHEATS (a cheat pack on the card) |
| FAVOURITE | Stars or unstars the selected game |
| CLEAR ALL | Back to the full folder |

While a search or filter is on, folders are hidden and the hint line names it (`FIND: ZEL`, `SHOW: FAVOURITES`). If nothing matches, the screen says NO MATCHES: Start changes the search, B clears it. Opening another folder starts unfiltered.

## Favourites

- Starred games show a `*` before their name.
- Each system folder gets a **Favourites** folder at the top listing that system's starred games from any subfolder.
- They are kept in `CHROMAGIC/FAVORITES.TXT` on the SD card: one full path per line, so you can edit or back it up on a computer. Renaming or moving a game drops it from favourites.
- This is separate from any `_Favourites` folder you made yourself on the card; both work.

Search and filters cover the folder you are in, not the whole system.
