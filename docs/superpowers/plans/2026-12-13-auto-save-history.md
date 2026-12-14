# Auto save history plan

**Goal:** keep the last five auto saves per game with the play time at each, and load any of them from Load state.
**Spec:** `docs/superpowers/specs/2026-12-13-auto-save-history-design.md`. Executed natively, test first, one review at the end.

## Constraints

- A failure in the history or the play time never fails the auto save.
- The library task has under 1 KB of stack to spare: frames of at most a few hundred bytes.
- No SD card access from the menu's drawing task.
- With no SD card (games kept on a cartridge) there is no history and no play time.

## Tasks

1. **Stamp** (`state_file.[ch]`, `state_file_test`): `StateFileStamp_t {bool Timed; uint32_t Seconds, Order;}`, `StateFile_SetStamp`, `StateFile_GetStamp`. Bytes 48 to 59 of the header: marker `HPT1`, seconds, order.
2. **Play time** (new `play_time.[ch]`, `play_time_test`): `PlayTime_Reset()`, `PlayTime_Tick(NowMs, Playing)`, `PlayTime_Flush(Path, &Total)`. Ticked by the drawing task in `main.c`, flushed from `virtual_cart.c`.
3. **History files** (new `auto_history.[ch]`, `auto_history_test`): `AutoHistory_Path`, `AutoHistory_List`, `AutoHistory_Keep`, `AutoHistory_Recover`.
4. **Virtual cart** (`native_state_sd_test`, `native_gg_state_test`): slot 3 keeps the old file before it publishes; slots 4 to 7 load history files 1 to 4; `VirtualCart_AutoSaves` reads the list.
5. **Controller** (`native_control_test`): `AskAutos`, the list in `NativeStateView`, load requests for slots 4 to 7 only when listed.
6. **Screen** (`ui_quick_test`): `StatesUI_Autos`, opened by A on Auto save in Load state.
7. Documents, version `halcyon-1.1.0-test.1`, review, full build.

## Review focus

- A power cut between moving the old file and publishing the new one.
- An auto save made by 1.0.0, with no stamp, next to stamped ones.
- A game replaced by another file of the same name.
- The menu closing, or the game changing, while the list is being read.
- The card pulled out while the list is open.
