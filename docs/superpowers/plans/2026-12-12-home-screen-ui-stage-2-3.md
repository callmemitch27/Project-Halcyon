# Home Screen UI, Stages 2 and 3 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: superpowers:executing-plans. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Games, Favourites, Find, cheats, loading, Wi-Fi and cartridge backup in the new look, and the old menu code gone.

**Architecture:** `rom_browser_ui.h` stays the interface between the menu and `main/` (data source, background jobs, load progress). Its 1,410-line implementation is replaced by one small registry and four painted screens: `games_ui.c` (Systems, folders, Favourites), `find_ui.c` (Find and its keyboard), `cheats_ui.c` and `loading_ui.c`, stacked by the navigator. Wi-Fi and backup become painted screens in their own files, with their setters unchanged.

**Tech Stack:** C11, LVGL 8.4 drawing calls through `ui_paint`, ESP-IDF 5.3, host tests with CMake.

**Spec:** `docs/superpowers/specs/2026-12-12-home-screen-ui-design.md`

## Global Constraints

- 160x144, LVGL pool 32 KB; painted screens create no LVGL object of their own.
- No change to SD card files, formats, NVS keys or saved values.
- Every worker job runs inside the existing 6,144-byte stack. Least free was 852 bytes in a big folder: nothing new may sit deeper than that path, and buffers over 256 bytes in new code go to the heap or existing statics.
- Reads use the SD card only on the worker. The UI task never waits.
- Cover 64x46, 5 names at 13 px; List only: 8 names at 14 px. Clip starts after 1,500 ms.
- British spelling. No ROM or BIOS names beyond made-up ones in tests and pictures.
- Slot A is called "Auto save" everywhere on screen (owner, 2026-12-12).

## Review Focus

1. The menu is closed with Menu while a folder, search, favourite, cheat change or load is running: the next opening starts clean and no result lands on the wrong screen.
2. A big folder (index) scrolled at full speed, with names still being read: no wrong name, cover or details beside a game, and A, Select and Start do nothing until the name is there.
3. USB transfers or Wi-Fi Files switched on while Games, Favourites or Find is open: SD use stops, the screen says why, and browsing works again afterwards.
4. Favourites with a missing file, more than fit in memory, or the last star removed: a list or plain words, never a stuck screen.
5. A load that fails or ends while the menu is closing: "Try again" starts the same game, from the list, Favourites and Home's card alike.

---

### Task 1: Shared parts

**Files:** Modify `mcu/components/ui/ui_paint.[ch]`, `ui_nav.[ch]`; test `mcu/tests/host/ui_test.c`

**Interfaces (produces):**
- `UiPaint_Title(P, Text, MainMenu)` scrolls from when the screen opened (`UiPaint_t.OpenedMs`, set by the navigator).
- `UiPaint_Progress(UiPaint_t *P, int Y, unsigned Percent)`: the bar, 136 px wide, centred, with the percentage under it.
- `UiPaint_Image`: a new `Version` alone redraws only the picture's area.
- `UiScreen_t.OwnRepeat` (bool): the navigator does not repeat Up and Down for this screen.

- [ ] Tests: a long title starts unscrolled after the menu was open for a while; a 250-letter name is cut with at most one measuring pass (count glyph lookups); a new image version redraws 64x46 pixels only (count flushed pixels); closing and reopening between two ticks starts at the first menu.
- [ ] Run, see them fail; implement; run `ui_test`, all pass; commit.

### Task 2: Data for the new screens

**Files:** Modify `mcu/main/rom_browser.c`, `play_counts.[ch]`, `mcu/components/osd/system/rom_browser_ui.h`; test `rom_browser_test.c`, `play_counts_test.c`

**Interfaces (produces), new optional members of `RomBrowserDataSource_t`:**
- `esp_err_t (*OpenFavorites)(size_t *pCount)` every starred game on the card that still exists; `Open` afterwards returns to the folder Games was in.
- `RomPlatform_t (*Place)(char *Name, size_t Size)` the open folder: its system, and its own name ("" for a system's top folder).
- `RomPlatform_t (*GamePlatform)(size_t Index)` by folder, else by file type.
- `void (*Details)(const char *Path, RomDetails_t *Out)`, worker, card mounted; `RomDetails_t {uint32_t Plays; bool Save; CheatBadge_t Cheats;}`.
- `void (*Counts)(RomCounts_t *Out)`, worker, mounts the card; `RomCounts_t {uint32_t Games[kRomPlatformCart + 1]; bool Listed[...], Known[...]; uint32_t Favorites;}`.
- `uint32_t PlayCounts_Of(const char *Path)`.

- [ ] Tests: favourites of two systems in one list by title with missing files left out; removing a star keeps the row until reopened; Open returns to the earlier folder; Place and GamePlatform for system, subfolder, range, Recent, Cartridge and loose game; Details with each of save, state, cheats, plays; Counts with a good index, none, a wrong header, and favourites with CRLF and no last newline.
- [ ] Fail, implement, pass, commit.

### Task 3: Background jobs

**Files:** Modify `mcu/main/rom_browser_worker.c`, `rom_browser_ui.h`; test `browser_worker_test.c`

**Interfaces (produces), `RomBrowserAsync_t`:** `RequestDetails(Path, Token)`, `CopyDetails(Token, RomDetails_t *)` (replace the badge pair), `CopyVideoHalf(Token, uint16_t *, bool *)`, `RequestCounts(void)`, `CopyCounts(RomCounts_t *)`; action `kRomActionFavorites` before the cheat actions.

- [ ] Tests: the cover is ready before details are read; a newer request drops late details; a busy card retries; counts run only when nothing else waits and a new job drops them; a clip gives 64x46 frames.
- [ ] Fail, implement, pass, commit.

### Task 4: Loading and quitting

**Files:** Create `mcu/components/osd/screens/loading_ui.[ch]`; test `mcu/tests/host/ui_games_test.c` (new, grows through task 7)

**Interfaces (produces):** `LoadingUI_Start(size_t Index, const char *Title)`, `LoadingUI_Continue(bool Auto, const char *Title)`, `LoadingUI_Quit(const char *Title)`; each pushes the one screen. Implements `RomBrowserUI_SetProgress/SetComplete/SetError/SetErrorText` under the existing lock.

- [ ] Tests: progress, 100% says Starting; B ignored while loading; each error in plain words; A tries the same start again; B back; quitting shows Saving and closing, then Home; a failed quit; closing the menu drops the job and late progress is ignored.
- [ ] Fail, implement, pass, commit.

### Task 5: Cheats

**Files:** Create `mcu/components/osd/screens/cheats_ui.[ch]`; test `ui_games_test.c`

**Interfaces (produces):** `CheatsUI_Open(size_t Index, const char *Title)`, `CheatsUI_OpenRunning(void)`. B returns to the screen it was opened from.

- [ ] Tests: the three rows of a `CheatView_t` window, On and Off, Disable all, wrap and hold, errors with B back to the list, count line "2 on, from the next start".
- [ ] Fail, implement, pass, commit.

### Task 6: Games and Favourites

**Files:** Create `mcu/components/osd/screens/games_ui.[ch]`, `games_state.h` (shared with Find); test `ui_games_test.c`

**Interfaces (produces):** `const UiScreen_t GamesUI, FavouritesUI;`

- [ ] Tests: system order, counts, extra rows and scrolling; details and cover after rest; tile with system name; folder rows; stars; A plays; Left/Right letters in a folder and menus at the top and in Favourites; hold speeds up; clip after 1,500 ms and its fallback; List only reads nothing; big folder names; no card, empty, too many games, blocked by Wi-Fi or USB; cartridge-only; unstar and restar; place remembered.
- [ ] Fail, implement, pass, pictures in all themes looked at, commit.

### Task 7: Find

**Files:** Create `mcu/components/osd/screens/find_ui.[ch]`; test `ui_games_test.c`

- [ ] Tests carried over from `osd_test.c`: typing, delete, no double or leading space, OK spans two keys, filters and sorts go round, favourite row, failure falls back to the whole folder and keeps the text, Clear all, B on no matches clears.
- [ ] Fail, implement, pass, commit.

### Task 8: Join them up

**Files:** Modify `home_ui.c`, `quick_menu_ui.c`, `osd_default.c`, `components/osd/CMakeLists.txt`; replace `rom_browser_ui.c` with the registry; tests `ui_home_test.c`, `ui_quick_test.c`, `ui_menu_test.c`

- [ ] Home: Games (total with a thousands comma, only when every listed system is known), Favourites (count), Settings. Cheats and Quit open over the quick menu. Four main menus.
- [ ] Fail, implement, pass, commit.

### Task 9: Wi-Fi

**Files:** Rewrite `mcu/components/osd/system/wifi_files_ui.[ch]` as painted screens `WifiUI`; test `ui_wifi_test.c` (new)

- [ ] Tests: the spec's two home pages; Choose and Change scan; the list with Other network, unsupported greyed; keyboard with all 95 characters, 32 and 64 limits, password dots with the last letter shown; a half-typed password survives closing the menu and is wiped after joining, going back or Wi-Fi off.
- [ ] Fail, implement, pass, commit.

### Task 10: Cartridge backup

**Files:** Rewrite `mcu/components/osd/system/cart_backup_ui.[ch]` as `CartBackupUI`; test `ui_wifi_test.c`

- [ ] Tests: idle, running (B, Left, Right and A do nothing), done with file name, error and retry, blocked by USB or Wi-Fi.
- [ ] Fail, implement, pass, commit.

### Task 11: Remove the old menu

**Files:** Delete `menu_mgr/`, `tab/`, `quick_sheet_ui.*`, `legacy_ui.*`, `progress_font.c`, `genie_lamp.h`, `osd_test.c`, `ui_legacy_test.c`, unused pictures and fonts; strip `Draw` and `OnTransition` from the setting files and `native_state_ui.c`

- [ ] List every behaviour check in `osd_test.c` and where it lives now in the ledger before deleting it.
- [ ] Host tests and firmware build with no reference left; commit.

### Task 12: Small things from the stage 1 review

- [ ] Battery drawn in the new style from the first frame; the shortcut slot in the Controls help ("Slot 1"); `UI_MEM` lines removed after the stage 3 check on the Chromatic (kept in the test build).
- [ ] Tests where there is behaviour; commit.

### Task 13: Pictures, documents, test build

- [ ] Every screen in all seven themes looked at. `README.md`, `docs/game-browser.md`, `CHANGES.md`, settings checklist and pictures updated. Version `halcyon-1.0.0-test.2`. Full build: only the three known Pillow tests fail.
