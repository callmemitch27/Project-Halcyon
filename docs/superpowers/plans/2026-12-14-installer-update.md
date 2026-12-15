# Installer update flow Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** The installer reads what a Chromatic has, shows a pick list with only what changed ticked, and writes exactly the ticked items. It gets the Kingfisher look with Update, Library and Cartridge tabs, and the same engine is reachable from a `halcyon.py` command line.

**Architecture:**
- **`installer/plan.py`:** a new, pure planner. It turns what the device has, plus the user's ticks, into rows (ticked, locked, reason, warning), ordered write steps and an estimate.
- **`core.run(port, choice, ...)`:** executes a plan with the existing write, verify and backup routines. `core.install()` becomes `run` with the defaults.
- **`installer/settings.py`:** remembers consent and backup folders.
- **`app.py`:** gets tabs and the Kingfisher tokens. The Update tab is built from `Plan.rows`, and Library and Cartridge keep their logic under the new layout.

**Tech Stack:** Python 3.11+, Tkinter (custom Canvas widgets), esptool 4.13.0, openFPGALoader (bundled), unittest, PyInstaller 6.16.0.

**Spec:** `docs/superpowers/specs/2026-12-14-installer-update-design.md` (read it first; the decisions section at its end overrides anything older in it).

## Global Constraints

- No functionality loss:
  - Every action of today's app stays reachable: install, Game Boy core switch, uninstall, restore, all Library actions and all Cartridge actions.
  - Everything `halcyon_mcu.py` and `halcyon_versions.py` do stays reachable from `halcyon.py`.
- Hardware behaviour stays as it is:
  - The multiboot slot-0 rule (`fpga_plan`'s `temporary`).
  - Game Gear and NES are always written together.
  - The core record is cleared before slots are written and rewritten after.
  - FPGA retries, stuck-programmer handling and the 60 s backup settle are unchanged.
- An MCU-only plan never calls `fpga.preflight`, `fpga.flash` or `fpga.reset`.
- Kingfisher tokens, exact:
  - Dark: bg #06151A, surface #0C2229, ink #FFFFFF, dim #8FB1B8, rule #1E3C45, accent #35B6C4, on_accent #06151A, progress #FFA34D, track #163038.
  - Light: bg #EAF3F4, surface #F7FBFB, ink #06151A, dim #4A6168, rule #BFD3D7, accent #0B6F7C, on_accent #FFFFFF, progress #D9741C, track #D3E3E6.
- Text contrast is at least 4.5:1, and state marks at least 3:1, in both modes (`tests/test_theme.py`).
- No em dashes in any UI text, docs or commits.
- Settings file: `~/.halcyon-installer.json`. Default backups root: `<Documents>/Project Halcyon/backups`.
- Commits: `git -c user.name=callmemitch27 -c user.email=callmemitch27@users.noreply.github.com commit`, with messages ending `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`. Every change is logged in `CHANGES.md`.
- Tests are run from `installer/` with `C:/Espressif/python_env/idf5.3_py3.11_env/Scripts/python.exe -m unittest discover -s tests` (it has esptool and pyserial). Only the 4 Pillow tests in `test_library` may error.
- Never connect to or flash a Chromatic while building this.

## Review Focus

1. **The Chromatic is unplugged or restarts between the plan read and Update.** Update re-reads the versions and refuses with "Your Chromatic changed since it was read. Check again." if they differ from the plan's. (Task 2, `test_device_changed_since_read_refuses`.)
2. **The user unticks everything except a locked row, or unticks everything.** With nothing ticked, the Update button reads "Nothing to write" and does nothing; locked rows still count. (Task 1, `test_nothing_ticked_has_no_steps`.)
3. **An interrupted earlier write left the record cleared for some slots.** Those slots show "unknown", are pre-ticked, and the GB choice defaults to Standard and is visible. (Task 1, `test_cleared_record_slots_pre_ticked`.)
4. **Theme switch or tab switch during a run.** The running rows survive a redraw, and the tabs stay greyed until it finishes. (Task 6, `test_redraw_keeps_running_rows`.)
5. **Two Chromatics or none at Update time.** Same refusal as today, and the plan rows show "Connect one Chromatic" instead of stale rows. (Task 6, `test_rows_cleared_without_one_device`.)

---

### Task 1: Planner (`installer/plan.py`)

**Files:**
- Create: `installer/plan.py`
- Test: `installer/tests/test_plan.py`

**Interfaces:**
- Consumes:
  - `core.IMAGES`, `core.OPTIONAL_IMAGES`, `core.RELEASE`;
  - `core.SLOT_GB/GG/NES/LYNX`;
  - `core.digest(key)`, `core.bundled(key)`.
  - Import core lazily inside functions if a cycle appears (core will import plan).
- Produces:
  - `Device(layout: str, running: dict | None, record: dict[int, str], mac: str | None, earlier: str | None)`, a frozen dataclass. `earlier` is the date label of an earlier full backup of this unit, or None.
  - `Choice(ticks: frozenset[str] | None = None, gb: str | None = None, fresh_backup: bool = False)`.
    - `ticks=None` means the defaults.
    - `gb` is `'standard'`, `'experimental'` or None (None means the installed core, or Standard).
  - `Row(key: str, label: str, status: str, ticked: bool, locked: bool, reason: str = '', warning: str = '')`.
  - `Plan(rows: list[Row], steps: list[str], gb_key: str, temporary: bool, estimate_s: int, record_after: dict[int, str], table: bool)` with property `writes -> list[str]` (steps minus check, backup, confirm) and `row(key) -> Row`.
  - `ITEMS = ('backup', 'mcu', 'gb', 'ggnes', 'lynx')`.
  - Step keys (as in `app.PLANS` and `core.emit`): `'check', 'backup', 'mcu', 'fpga_chromagic', 'fpga_gg', 'fpga_nes', 'fpga_lynx', 'fpga_gb', 'table', 'confirm'`.
  - `installed_gb(device) -> str` returns `'standard' | 'experimental' | 'unknown'`.
  - `make_plan(device: Device, choice: Choice = Choice()) -> Plan`.
  - `ESTIMATE_S = {'backup_full': 180, 'backup_reused': 10, 'mcu': 60, 'fpga_core': 150, 'table': 10, 'confirm': 30}`.

Rules `make_plan` implements (the spec's lock table plus the decisions):

- **Trusted:** `layout == 'three-systems'` and the running FPGA starts with `'50.'`.
- **A slot is "current":** trusted, and `record[slot]` equals the bundled digest. For GB, that is the digest of the chosen GB key.
- **MCU "current":** `running['mcu'] == 'v' + RELEASE.removeprefix('halcyon-')`.
- **Default ticks:**
  - every non-current item;
  - backup is always ticked (fresh when `earlier is None` or `fresh_backup`, otherwise reused).
- **Locks:**
  - **Stock layout:** all rows ticked and locked, with reason "Needed for the first install". The table step is added.
  - **Untrusted:** gb, ggnes and lynx ticked and locked, with reason "Your Chromatic's cores can't be checked, so all are written".
  - **ggnes or lynx ticked while slot 0 holds a multiboot core** (trusted, or running 50.x): gb ticked and locked, with reason "Needed after writing other cores". `temporary=True`.
  - **GB choice differs from the installed core:** gb ticked and locked, with reason "Switching the Game Boy core".
  - **`earlier is None`:** backup locked to fresh, with reason "First backup of this Chromatic".
  - **Installed is experimental and `fpga_gb_next` is not bundled:** gb locked unticked, with reason "Your Experimental core is kept: this download doesn't include it". ggnes and lynx are locked unticked with the same reason.
- **Warnings:**
  - MCU ticked and gb not ticked, while gb's record digest isn't this release's: "The link cable needs the 1.3.0 Game Boy core".
  - Gb ticked and MCU not ticked, while the MCU isn't current: "Mixing releases is untested".
  - A current item ticked: "Already current, rewriting anyway".
- **Steps order:**
  1. check;
  2. backup;
  3. mcu if ticked;
  4. fpga_chromagic if temporary;
  5. fpga_gg and fpga_nes if ggnes;
  6. fpga_lynx if lynx;
  7. fpga_gb if gb;
  8. table if stock;
  9. confirm.
- **`record_after`:** the record with the written slots set to their new digests.
- **Labels and status text:** the spec's list sketch.
  - MCU status: `"1.2.0 -> 1.3.0"`, using an arrow character.
  - Otherwise `"current"`, `"rebuilt"`, `"new"` or `"unknown"`.

- [ ] **Step 1: Write the failing table-driven tests** in `tests/test_plan.py`. One test per rule, built from `Device(...)` fixtures that reuse `tests/test_safety.py` constants (`MB1`, and `core.TARGET` for a current unit). Include:
  - `test_update_from_previous_release_ticks_mcu_and_gb`: record with the old GB digest and current GG/NES/Lynx digests, running Halcyon 1.2.0, and earlier set. Rows mcu and gb ticked; ggnes and lynx unticked with status "current"; backup reused. Steps `['check','backup','mcu','fpga_gb','confirm']`.
  - `test_stock_layout_locks_everything`: steps include `'table'`, and every row is `locked=True`.
  - `test_ggnes_forces_gb_and_temporary`: Choice ticks `{'mcu','ggnes'}`. gb is ticked and locked with reason "Needed after writing other cores", and steps include `'fpga_chromagic'` before `'fpga_gg'`.
  - `test_untick_mcu_only_gb`: Choice ticks `{'gb'}`. Steps are `['check','backup','fpga_gb','confirm']`, with the warning "Mixing releases is untested".
  - `test_mcu_only_warns_about_link`: Choice ticks `{'mcu'}` with an old GB digest. The gb row warning is "The link cable needs the 1.3.0 Game Boy core".
  - `test_gb_switch_locks_gb`: an installed Standard core with `Choice(gb='experimental')`. gb is locked and ticked, and `plan.gb_key == 'fpga_gb_next'`.
  - `test_experimental_not_bundled_is_kept`: with `OPTIONAL_IMAGES` patched to a None digest and an installed next digest, gb, ggnes and lynx are locked unticked, with no fpga steps.
  - `test_unknown_record_defaults_standard_visible`: the record is empty. `installed_gb` returns `'unknown'`, the gb row status is `"unknown"`, and `gb_key == 'fpga_gb'`.
  - `test_cleared_record_slots_pre_ticked`: the record has GG and NES only. gb and lynx are pre-ticked.
  - `test_first_backup_locked_fresh`: `earlier=None`. The backup row is locked with reason "First backup of this Chromatic", and the estimate includes 180.
  - `test_nothing_ticked_has_no_steps`: a current unit with `Choice(ticks=frozenset())`. Steps are `['check','backup','confirm']`, and `Plan.writes` (a property: steps minus check, backup and confirm) is empty.
  - `test_estimate_sums_ticked`: mcu plus gb with a reused backup gives `10+60+150+30`.
  - `test_matches_fpga_plan`: for every record combination already in `test_gb_next.test_plan_compares_slot0_with_the_chosen_core`, `make_plan` with the default Choice gives the same (temporary, gg, nes, lynx, gb).

- [ ] **Step 2: Run** `python -m unittest tests.test_plan -v`. Expected: ImportError, no module plan.
- [ ] **Step 3: Implement `installer/plan.py`** with the interfaces above. Then make `core.fpga_plan(layout, running, record, gb_key)` a thin wrapper that returns the tuple from `make_plan`, so the old tests keep their meaning.
- [ ] **Step 4: Run** `python -m unittest tests.test_plan tests.test_gb_next tests.test_safety -v`. Expected: all pass.
- [ ] **Step 5: Commit** with the message "Installer: pick list planner".

### Task 2: Run a plan, inspect a device, back up only

**Files:**
- Modify: `installer/core.py`
- Test: `installer/tests/test_run_plan.py`, plus the existing `test_safety.py` and `test_gb_next.py` (unchanged expectations)

**Interfaces:**
- Consumes: `plan.Device`, `plan.Choice`, `plan.make_plan`, `plan.Plan`.
- Produces:
  - `core.inspect(port, folder, log=print) -> plan.Device`. It calls `version(port)`, then `read_flash` of the table (0x8000, 0xC00) and the core record sector (`CORE_RECORD_OFFSET`, `CORE_RECORD_SIZE`), then `read_mac`, then `earlier_backup`. That is about 8 KiB read, with no 4 MiB backup.
  - `core.run(port, backup_dir, log, choice=plan.Choice(), sleep=time.sleep, expect=None)`, where `expect` is the Device the plan was shown for.
  - `core.install(port, backup_dir, log, sleep=time.sleep, gb_next=False)` stays and calls `run` with `Choice(gb='experimental' if gb_next else None)`.
  - `core.backup_only(port, backup_dir, log, sleep=time.sleep) -> Path`.
  - `DEVICE_CHANGED = "Your Chromatic changed since it was read. Check again. Nothing was written."`

Behaviour of `run`:
- **Inputs:** preconditions only for the images the plan uses.
- **Device check:** if `expect` is given and `version(port)` differs from `expect.running`, raise `ValueError(DEVICE_CHANGED)` before any write.
- **Backup:** a fresh full backup when the plan's backup row is fresh, otherwise reuse (the existing `Session.backup(reuse=...)`).
- **Writes:** the steps in `plan.steps` order with the existing calls. The record is cleared and rewritten exactly as `install` does now, but only for the written slots.
- **MCU-only plan:** skips `fpga.preflight`. Confirm uses the esptool-only wait (move `halcyon_mcu.wait_for_version` into core as `wait_for_version`, and have halcyon_mcu import it).
- **Confirm:** expects the MCU version to be the bundled one if mcu was written, otherwise the version it had before.

- [ ] **Step 1: Write failing tests** in `tests/test_run_plan.py`, reusing `test_safety.Flows.perform`. Extend `perform` with `choice=None, expect=None`; when `op == 'run'` it calls `core.run(..., choice=choice, expect=expect)`.
  - `test_mcu_only_never_touches_fpga`: `fpga.preflight` is patched to append `'preflight'`. Assert no `'preflight'`, `('fpga', ...)` or `'reset'` in the events, and exactly one MCU write at 0x260000.
  - `test_gb_only_writes_slot0_and_record`: the writes are `[(SLOT_GB, gb image)]`, and the records are `[record minus GB, record with new GB]`.
  - `test_ggnes_writes_temporary_then_gb`: the FPGA order is chromagic@0, gg, nes, gb@0.
  - `test_device_changed_since_read_refuses`: `expect` has `running` 1.2.0 while the device answers `core.TARGET`. The error is `DEVICE_CHANGED`, and there are no writes.
  - `test_confirm_expects_old_mcu_when_unticked`: gb only, and the device answers the old MCU version. Stage `'complete'`.
  - `test_inspect_reads_about_8k`: `self.reads` is `[(0x8000, 0xC00), (CORE_RECORD_OFFSET, 0x1000)]`.
  - `test_backup_only_writes_nothing`: no write events, and `mcu-backup.bin` exists and verifies.
  - `test_install_still_matches_old_flows`: run all of `test_safety.Flows` and `test_gb_next.Flows`; they must pass unchanged.
- [ ] **Step 2: Run** `python -m unittest tests.test_run_plan -v`. Expected: fail, no `core.run`.
- [ ] **Step 3: Implement `inspect`, `run`, `backup_only` and `wait_for_version` in `core.py`.** Make `install` call `run`, and keep `emit('plan', steps=...)` and `emit('step', key=...)` with the same keys.
- [ ] **Step 4: Run** the full suite. Expected: only the 4 Pillow errors.
- [ ] **Step 5: Commit** with the message "Installer: run a pick list plan".

### Task 3: Settings, backups root, device lock

**Files:**
- Create: `installer/settings.py`
- Modify: `installer/core.py` (`earlier_backup`)
- Test: `installer/tests/test_settings.py`

**Interfaces:**
- Produces:
  - `settings.load() -> dict`; `settings.save(data: dict) -> None`. Stored in `Path.home()/'.halcyon-installer.json'`; a missing or bad file gives `{}`.
  - `settings.consented(installer_version: str) -> bool`: true if the stored major equals the current major.
  - `settings.accept(installer_version)`.
  - `settings.backups_root() -> Path`: the chosen folder or `documents_folder()/'Project Halcyon'/'backups'`, created on demand. Move `app.documents_folder` into settings and keep the app name as an alias.
  - `settings.set_backups_root(path)`: appends to `known_roots`.
  - `settings.known_roots() -> list[Path]`: the default plus every chosen root, deduplicated.
  - `core.earlier_backup(folder, mac, roots=None)`: also searches `*/backup.json` under each root in `roots` (default: only `folder.parent`, as today).
  - `core.DeviceLock`, a module-level `threading.Lock` wrapper with `try_take(owner: str) -> bool`, `release(owner)` and `owner() -> str | None`.

- [ ] **Step 1: Write failing tests:**
  - `test_missing_or_bad_file_is_empty`;
  - `test_consent_survives_minor_and_resets_on_major` (`'1.3.0'` accepted, then `'1.4.0'` true and `'2.0.0'` false);
  - `test_default_root_under_documents`;
  - `test_changed_root_remembered_and_known`;
  - `test_earlier_backup_found_in_other_root`;
  - `test_lock_refuses_second_owner`.

  Patch `Path.home` to a temp dir.
- [ ] **Step 2: Run them.** Expected: fail.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** the full suite. Expected: only the Pillow errors.
- [ ] **Step 5: Commit** with the message "Installer: remembered settings, backup folders and device lock".

### Task 4: `halcyon.py` command line

**Files:**
- Create: `installer/halcyon.py`
- Modify: `installer/halcyon_mcu.py` and `installer/halcyon_versions.py`. Each becomes an alias: it prints `"halcyon_mcu.py is now: python halcyon.py update --only mcu --mcu IMAGE"` (and the matching text for versions), then runs the same thing. The `--read-flash` child entry stays working.
- Test: `installer/tests/test_halcyon_cli.py`. Keep `tests/test_halcyon_mcu.py` passing; retarget it at `core.wait_for_version` where needed.

**Interfaces:**
- Consumes: `core.inspect`, `core.run`, `core.backup_only`, `core.restore`, `plan.make_plan`, `halcyon_mcu.check_image`, `settings.backups_root`.
- Produces: `main(argv) -> int`, with these subcommands:
  - `status [--json]` prints the versions, the GB core and the plan rows: `"[x] MCU firmware  1.2.0 -> 1.3.0"`, `"[ ] Atari Lynx  current"`, `"[#] ... (reason)"` for locked rows.
  - `update [--only mcu,gb,ggnes,lynx] [--all] [--gb standard|experimental] [--mcu PATH] [--gb-image PATH] [--fresh-backup] [--no-backup] [--backup-dir DIR] [--yes]`. It prints the plan, asks `"Write this? [y/N]"` unless `--yes`, then calls `core.run`. A locked item that is added prints `"+ <label>: <reason>"`.
  - `backup [--backup-dir DIR]`.
  - `restore [BACKUP]`. With no BACKUP it picks the newest backup for this MAC under `known_roots()`.
- `--mcu PATH` is checked with `halcyon_mcu.check_image`, which accepts Halcyon builds and Magic Trick 1.0.0-beta.17. `--gb-image PATH` must end in `.fs` and be at most the slot size `0x100000`. Both override the image used for that step only. They are passed into `core.run` via `choice` and an `images: dict[str, Path] | None` parameter; add that parameter to `core.run` in this task.
- `--no-backup` keeps the old behaviour: it reads only the table, and refuses unless the plan is MCU-only.

- [ ] **Step 1: Write failing tests:**
  - `test_status_prints_rows` (inspect patched);
  - `test_update_only_mcu_with_local_image_never_runs_programmer`;
  - `test_update_refuses_unknown_only_key`;
  - `test_locked_addition_is_announced`;
  - `test_no_backup_refused_for_core_writes`;
  - `test_old_scripts_print_pointer_and_still_work`.
- [ ] **Step 2: Run them.** Expected: fail.
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run** the full suite. Expected: only the Pillow errors.
- [ ] **Step 5: Commit** with the message "Installer: halcyon.py command line".

### Task 5: Kingfisher tokens and flat widgets

**Files:**
- Modify: `installer/app.py` (`THEMES`, `Theme.use`, `PixelButton.draw`, `Indicator.draw`, `Pill`)
- Test: `installer/tests/test_theme.py`, `installer/tests/test_buttons.py`

**Interfaces:**
- Produces:
  - **Token roles:** `bg, surface, fill, ink, mid, dim, rule, accent, on_accent, progress, track, thumb, flag, down, up, sheet`.
  - **Kingfisher values:** exact from Global Constraints. `fill` and `mid` are derived and must pass contrast:
    - light: fill #DDEBED, mid #2A4249;
    - dark: fill #163038, mid #C9DCE0.
  - **Role colours:**
    - flag (warning text): #B45F12 light, #FFA34D dark;
    - down (danger): #B3261E light, #EF6B5E dark;
    - up (success): #1E7A55 light, #7FD1A8 dark;
    - sheet = bg;
    - thumb: #F7FBFB light, #2E4E57 dark.
  - **Buttons:** `PixelButton` is drawn flat, with no lip and radius 8.
    - `kind='primary'`: accent fill with on_accent text.
    - `kind='secondary'`: surface fill, a 1 px rule outline and ink text.
    - `kind='danger'`: down fill.
  - **New widgets** in app.py:
    - `Segmented(master, options: list[tuple[str, str]], value: str, command)`, with `set(value)`. The selected option is drawn ink on bg-inverted, as in the mockup.
    - `Tabs(master, names: list[str], current: str, command, enabled=True)`.
    - `TickRow(app, master, row: plan.Row, command)`: the box (tick, lock or empty), label, status in mono font and warning text. It has `set_progress(fraction | None, text)` for running mode, which draws the bar and status in the `progress` colour.
- [ ] **Step 1: Update `tests/test_theme.py` `pairs()`.** Add `('Progress bar against its track', T.progress, T.track, ui)`, `('Progress text on surface', T.progress, T.surface, ui)` and `('Status text in mono', T.dim, T.bg, text)`, and remove the lip pairs if any. Run it; expected: the old values fail the new pairs, or the test fails on the missing `progress` role.
- [ ] **Step 2: Implement the token change and the flat drawing.** Run `python tests/test_theme.py` and `python -m unittest tests.test_theme tests.test_buttons`. Expected: pass, every pair at or above its minimum. Tune only the derived colours (fill, mid, flag, up, thumb) if a pair misses, and keep the spec's exact values unchanged.
- [ ] **Step 3: Write `test_segmented_and_tabs`** in `test_buttons.py`. Clicking option 2 calls the command with its key and redraws it as selected; a disabled Tabs ignores clicks. Implement, then run.
- [ ] **Step 4: Commit** with the message "Installer: Kingfisher look and flat controls".

### Task 6: Update tab

**Files:**
- Modify: `installer/app.py` (`build_header` with Tabs, `show_home` becomes `show_update`, `refresh_device`, `begin`, `show_running`, `draw_steps`, `show_result`, `redraw`, demo mode)
- Test: `installer/tests/test_update_tab.py`; update `tests/test_gb_next.py::AppButton` to the new entry points

**Interfaces:**
- Consumes: `core.inspect`, `core.run`, `core.backup_only`, `plan.make_plan`, `settings.*`, `core.DeviceLock`, `TickRow`, `Segmented`, `Tabs`.
- Produces:
  - `App.show_update()`;
  - `App.inspect_device()`: runs `core.inspect` on a worker thread when the Update tab is showing and `DeviceLock.try_take('inspect')` succeeds; it sets `self.device` and redraws the rows;
  - `App.choice: plan.Choice`;
  - `App.toggle(key)`, `App.set_gb(value)`;
  - `App.begin_update()`, `App.more_menu()`.
- **Behaviour:**
  - **First run:** if `settings.consented(APP_VERSION)` is false, the Update tab shows the beta notice with its tick and a Continue button (accent) in place of the list. Continue calls `settings.accept` and shows the list. Uninstall and Restore under More also require consent.
  - **Header:** Tabs (Update, Library, Cartridge; Cartridge only `if CARTRIDGE`) and the status pill.
  - **Body:**
    - the device title "Chromatic", with the line "On Halcyon 1.2.0 · Game Boy core Standard · backup from 14 Dec";
    - while reading, the line "Reading your Chromatic (its menu restarts briefly)";
    - the rows from `make_plan(self.device, self.choice)`;
    - the Backup row with its "make a fresh one" tick;
    - if `core.cloud_service(settings.backups_root())` is set, the line "Backups go to <root>, which syncs to <service>." with a Change folder link (`ask_directory`, then `settings.set_backups_root`);
    - the More link (Reinstall everything, Restore a backup…, Back up only, Uninstall in red);
    - the Update button "Update · about N min", or "Install · about N min" on the stock layout, or "Nothing to write".
  - **Confirm:** no Yes/No popup for Update. Uninstall and Restore keep one confirm each (their text is today's, shortened to two sentences).
  - **Running:** the same rows switch to progress mode; the backup row is first and confirm ("Restart and check") last. Tabs are disabled. The pill reads "Working, keep it plugged in" in the progress colour.
  - **Result:** the rows stay, each with "written, verified" or "skipped". The title is "Done", "Almost done" or "Stopped", with the existing buttons (Open folder, Copy log, Help, Check again, Start over → back to the Update tab with a fresh `inspect_device`).
  - **Port polling:** the 1.5 s polling stays. Zero or several ports clear `self.device` and show the line "Connect one Chromatic". The inspect read only re-runs when the single port appears or changes.
  - **Demo:** `--demo` gets a fake `Device` (Halcyon 1.2.0, old GB digest, the others current, earlier "14 Dec"), so screenshots show the 1.3.0 update. A stock demo is available with `--demo-stock`.
- [ ] **Step 1: Write failing tests** in `tests/test_update_tab.py`. Use a Tk root with `withdraw()`, and skip if Tk is unavailable, as `test_buttons` does.
  - `test_rows_from_plan`;
  - `test_toggle_ggnes_locks_gb_row`;
  - `test_update_calls_run_with_choice_and_expect`;
  - `test_nothing_ticked_button_inactive`;
  - `test_rows_cleared_without_one_device`;
  - `test_redraw_keeps_running_rows`;
  - `test_first_run_needs_consent_once`;
  - `test_more_menu_has_four_actions`.
- [ ] **Step 2: Run them.** Expected: fail.
- [ ] **Step 3: Implement.** Remove the old home cards; keep `begin_restore` and the uninstall flow reachable via More.
- [ ] **Step 4: Run** the full suite, then `python app.py --demo` with `HALCYON_THEME=light` and with `dark`. Check the update in both, by eye or with a screenshot (see Task 8).
- [ ] **Step 5: Commit** with the message "Installer: Update tab with the pick list".

### Task 7: Library and Cartridge in the new layout

**Files:**
- Modify: `installer/app.py` (`show_library`, `draw_routes`, `show_cartridge`, `draw_cart_routes`, `cart_editor`, `draw_cart`, and the helpers `action_card`, `column_cards`, `eyebrow`, `notice`)
- Test: the existing `test_library.py`, `test_cartridge.py`, `test_pickers.py`, `test_scrolling.py`, plus `installer/tests/test_tabs_layout.py`

**Interfaces:**
- Consumes: `Tabs`, `Segmented`, `core.DeviceLock`.
- Produces:
  - **Shared:** `App.ruled_row(master, title, note, buttons: list[tuple[str, callable, str]])`.
  - **Library:**
    - the title "SD card" with a counts line (games, with box art, with cheats, clips) when a card is chosen;
    - route Segmented (Card reader / Wi-Fi / USB (slow));
    - ruled rows for Add games [Files][Folder], Box art [Get N], Cheats [Get cheats], Gameplay clips [Files][Folder] with a "How to get clips" link, and Remove games [Choose…];
    - the "Replace box art and cheats that are already there" tick.
    - Same handlers as today (`begin_library` and friends).
  - **Cartridge:**
    - the cart title and mode Segmented (Keep it / Own game / Chromatic cart), each with its one-line note;
    - the mono games list;
    - buttons Add games, Replace ROM and Remove, plus Box art Find / Pick / None;
    - the space and saves bars;
    - links for Backup history, Restore a cart backup and Read again;
    - the main action "Write to cart · N KB".
    - Same handlers as today.
  - Library USB/Wi-Fi jobs and every Cartridge job take `DeviceLock.try_take('library'|'cartridge')`. If it is held, the line "Waiting for the Update tab to finish reading" shows and the job retries every 500 ms.
- [ ] **Step 1: Write failing tests** in `test_tabs_layout.py`:
  - `test_library_has_every_action` (the button commands map to the same `App` methods as today: list them and assert each is reachable);
  - `test_cartridge_has_every_action`;
  - `test_library_waits_for_device_lock`.
- [ ] **Step 2: Run them.** Expected: fail.
- [ ] **Step 3: Implement.** Keep every handler; change only the layout code.
- [ ] **Step 4: Run** the full suite. Expected: only the Pillow errors.
- [ ] **Step 5: Commit** with the message "Installer: Library and Cartridge in the new layout".

### Task 8: Docs, screenshots and final checks

**Files:**
- Modify: `installer/README.md`, `CHANGES.md`, `docs/recovery.md` (backup folder and the halcyon.py commands), and the README Install section if it describes the old screens.
- Create: `docs/images/installer/v2-*.png` (light and dark: update, first install, running, done, library, cartridge).

- [ ] **Step 1:** Produce the screenshots with `HALCYON_THEME=light|dark python app.py --demo` and `--demo-stock`, captured by a tiny script using `root.after` to call `ImageGrab` on the window bbox. ImageGrab needs Pillow; use the ESP-IDF Python only if it has Pillow, otherwise ask before installing anything.
- [ ] **Step 2:** Update the docs, and the CHANGES entry under a new "Unreleased" heading at the top.
- [ ] **Step 3:** Run the full suite, plus `python -m PyInstaller --noconfirm --onedir --windowed --name Project-Halcyon-Installer --collect-all esptool --paths ../mcu/tools --hidden-import prepare_cheats --add-data "firmware;firmware" --add-data "assets;assets" app.py` in a scratch copy, to prove the build still freezes. Only if PyInstaller is already available; do not install it.
- [ ] **Step 4:** Commit with the message "Installer: docs and screenshots for the update flow". Then run a whole-branch review with a fresh reviewer.
