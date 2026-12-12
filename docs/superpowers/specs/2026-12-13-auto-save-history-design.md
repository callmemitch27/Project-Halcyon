# Auto save history and play time (1.1)

**Status:** agreed with the owner on 2026-12-13.

## Why

The auto save is overwritten each time you quit or switch game. If you quit in a bad spot, the earlier one is gone. A short history lets you go further back, and a time stamp tells the saves apart.

## What you see

In Load state, A on **Auto save** opens a list, newest first. A loads the selected one, B goes back.

```
 AUTO SAVES
 Latest        12h 40m
 2             11h 05m
 3              9h 52m
 4              9h 10m
 5              7h 31m
```

- The time is the total play time in that game when the save was made. Under an hour it reads `42m`. A save from 1.0.0 or earlier shows no time.
- With only one auto save, the list still opens and has one row.
- Rows that do not exist are left out.
- Loading any of them backs up the current game save first, as today.
- Save state still shows Auto save greyed out. Home's Start still loads the latest.

## Rules

- Five auto saves per game: the latest and four older ones.
- Play time counts only while the game is running and the menu is closed. 2x speed counts real time, not game time. It starts at zero when 1.1 is installed.
- No dates: the Chromatic has no clock that survives power-off.
- If making the history fails, the new auto save must still be made. Losing an older one is acceptable, losing the new one is not.
- Loading an older auto save does not delete the newer ones.
- The latest stays `<game>.state3`, so 1.0.0 can still load it.

## Approaches

1. **History files beside the game (`.state4` and so on).** Simple, but every rename searches the whole game folder. With hundreds of games in it, quitting could slow down.
2. **A small folder per game, `CHROMAGIC/AUTOSAVE/<hash>/` (chosen).** Only one rename touches the game folder. The other files are in a folder of four, so they are quick to find. Cost: renaming or moving a game leaves its history behind, like its 2x speed setting and play count.
3. **One big file per game.** No renames, but a power cut while writing could damage every save in it.

## How

- **Time stamp:** 12 bytes of the 64-byte state file header (48 to 59) are always zero today and are covered by the header checksum, but nothing reads them. Four of them hold the play time in seconds, with a marker that says it is there. 1.0.0 ignores both, so the format version does not change.
- **Moving the old one:** before the new auto save is published, the current `.state3` is renamed into the history folder in the place of the oldest. A sequence number in the header gives the order, so no other file is renamed.
- **Play time:** counted in memory, and added to one small file (`CHROMAGIC/PLAYTIME.BIN`) whenever the card is already in use for that game: an in-game save, a save state, or quitting. Nothing extra is written during play. Switching the Chromatic off loses the time since the last of those.
- **Power cut while the old one moves:** the new file is complete before anything moves. If `.state3` is then missing at the next start, the complete new file takes its place, or else the newest one in the history.
- **Full card:** the oldest one is deleted once to make room for the new auto save.
- **Reading the list:** the menu's drawing task does not read the card. A background job reads the headers when the list opens.
- **Loading:** the chosen file goes through the same checks and the same path as the three slots.

## To check first

- How long the rename takes on quitting in a folder of about 500 games, on the Chromatic.
- Whether the card can be read while a game is paused under the menu. Today that is limited, and the list needs it.

## Tests

- Order after six auto saves, with the oldest replaced.
- Power cut at each step: the latest or the one before it always loads.
- A 1.0.0 file loads and shows no time. A 1.1 file passes 1.0.0's header checks.
- Play time stops while the menu is open and goes on after it.
- The list with none, one and five saves, in all seven themes.

## Not included

Pictures of the saves, dates, deleting one save, and a history for slots 1 and 2.
