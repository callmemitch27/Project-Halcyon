# Installer update flow: a pick list that writes only what changed

Status: design, 2026-12-14. Branch `halcyon/installer-update` against `main`.

## Why

The installer works but is clunky. Updating a Chromatic that already runs Halcyon takes four or five decisions:

- the risk tick, again on every launch;
- a backup folder, picked every time;
- sometimes a cloud-sync warning;
- a Yes/No paragraph.

After that come 10 to 15 minutes in which it rewrites the MCU every time and never says what it will change. It never reads which Game Boy core is installed, so Install quietly puts a unit on the Experimental core back on Standard (a bug).

In practice we flash with `installer/halcyon_mcu.py`. It is one command that checks the image, finds the one Chromatic, backs up, writes only the MCU app, verifies, and confirms the new version. It is quick because it writes only what changed and asks nothing it doesn't need to. The app should work the same way, and Claude and users should run the same steps.

## Goals

- Updating a unit already on Halcyon is: plug in, look at the list, press Update. The list itself is the confirmation.
- The app reads what the unit has and pre-ticks only what differs. The user can tick anything else to force a rewrite, or untick anything, unless that would leave the unit unable to boot or the installer unable to reach it.
- One engine runs both the app and a command line (`installer/halcyon.py`). The command line replaces `halcyon_mcu.py` as the tool Claude uses.
- The Game Boy core choice (Standard or Experimental) is shown and kept.

## Non-goals

- No functionality loss. Everything the installer does today stays: Library (add games, box art, cheats, clips, remove, card reader / Wi-Fi / USB), Cartridge (read, back up, keep / own game / Chromatic cart, add, replace ROM, box art, write, restore, backup history), Uninstall and Restore. Library and Cartridge get the new look and move onto tabs; their behaviour is unchanged.
- No new GUI toolkit. It stays Tkinter, so the PyInstaller builds keep working. The look is redone (below).
- No change to the low-level write, verify, retry or backup routines in `core.py` and `fpga.py`, apart from what the plan needs.
- No downgrades or multi-version bundles: the installer still carries one release.

## Anti-goals: a failure even if it works

- Any pick that bricks a unit, or leaves it on a core it can't leave over USB.
- Hiding what will be written. Every write shows in the list before Update.
- More dialogs than today. Questions belong in the list, not in popups.

## Approaches considered

1. **Pick list on the existing app and engine (chosen).** Add a planning layer to `core.py` that turns (what the unit has, what the user ticked) into an ordered write list with locks and warnings. Rebuild the Home screen around it. Add `halcyon.py` as a thin command line over the same layer. This keeps every hardware-proven write path and changes the decisions, not the writes.
2. **Command line first, app as a wrapper.** The app would spawn `halcyon.py` and parse its output. That is one code path in the truest sense, but it means fragile output parsing and a second process boundary on top of esptool and openFPGALoader, which already run as children.
3. **Rewrite the installer.** This would mean a new toolkit or a web UI. It is the most freedom, but it throws away hardware-tested behaviour (FPGA retries, stuck-programmer handling, backup reuse) and the build pipeline. It isn't justified by a UX problem.

## Design

### What the app reads on connect

When exactly one Chromatic is connected, the app reads three things:

- its versions over the console (`core.version`, no reset);
- the partition table and core record (`Session.quick_read` style: about 8 KiB, briefly restarts the MCU);
- its MAC, to find an earlier backup in the backups folder.

Until that finishes, the rows show "Checking…".

**My call:** the read starts automatically on connect, with a line "Reading your Chromatic (its menu restarts briefly)". A manual Check button would only add a step.

### The list

```
 This update: Project Halcyon 1.3.0
 [x] MCU firmware          1.2.0 -> 1.3.0
 [x] Game Boy core         Standard (rebuilt for 1.3.0)   ( ) Experimental
 [ ] Game Gear + NES       current, skip
 [ ] Atari Lynx            current, skip
 Backup                    reuse 14 Dec backup of this unit   [ ] make a fresh one
                                     [ Update - about 4 min ]
```

- **Rows:**
  - MCU firmware;
  - Game Boy core, with a Standard / Experimental choice that defaults to the installed one;
  - Game Gear + NES, which are always written together because Game Gear boots the NES slot;
  - Atari Lynx;
  - Partition layout, shown only when it needs changing.
- **Pre-ticked:** a row whose installed version or hash differs from the bundled one, or is unknown. A row with no changes is unticked and says "current".
- **Time estimate:** from the ticked rows, using fixed per-item estimates. The MCU takes about 1 min, each core about 2 to 3 min, a full backup about 3 min and a reused backup about 10 s. These get tuned from real logs.
- **Update button:** disabled when nothing is ticked. Its label carries the estimate.

### Locks: when a box can't be changed

A locked box shows a lock and one short reason on hover or tap.

| Situation | Lock |
|---|---|
| Stock partition layout (first install) | Everything ticked: MCU, all cores, layout |
| Running FPGA is not a Magic Trick/Halcyon core (not 50.x), or the core record is missing or doesn't match | All cores ticked (today's rule: the record can't be trusted) |
| Game Gear + NES or Lynx ticked, while slot 0 holds a multiboot core | Game Boy core ticked: those slots need a temporary core in slot 0, which then has to be replaced |
| Game Boy core switched between Standard and Experimental | Game Boy core ticked |
| First backup of this unit (no earlier full backup with its MAC) | Backup: fresh backup, required |

### Warnings, not locks

These rows can be unticked, with a yellow line next to them:

- **The MCU and Game Boy core would come from different releases.** "The link cable needs the 1.3.0 Game Boy core" when the MCU is 1.3.0 and the core isn't. In general: "Mixing releases is untested".
- **Forcing a rewrite of a current item.** "Already current, rewriting anyway" (informational).

### After Update

- **Progress:** the existing Running screen, with one row per write, the current one live, and time left.
- **Write order:** the same as `core.install`:
  1. backup;
  2. MCU;
  3. the temporary core, if needed;
  4. GG/NES;
  5. Lynx;
  6. GB;
  7. the core record;
  8. the table;
  9. confirm.
- **Rows not ticked:** never written. The core record keeps their entries.
- **Confirm:** checks the versions of what was written. If an MCU write was unticked, it expects the version the unit already had.

### Backups

- **Where:** one fixed folder, `Documents/Project Halcyon/backups/`, with a `Halcyon-backup-<time>` folder per run as today, so `earlier_backup` finds earlier backups of the unit by MAC. There is no folder picker.
- **Cloud sync:** if `Documents` syncs to the cloud, the app says so in one line under Backup and offers "Change folder". It doesn't block.
- **Restore:** finds backups from the same folder and picks the one for this unit, with a file picker as the fallback.

### First run and the risk notice

- The beta notice shows once, as the first screen, with its tick. Accepting is remembered in `~/.halcyon-installer.json`.
- It shows again if the installer major version changes.
- Uninstall and Restore stay under More.

### Look (direction A, chosen 2026-12-14)

Mockups: `docs/images/installer/redesign-a.png` (Kingfisher light).

- Ruled rows instead of a stack of boxed cards. Hierarchy comes from type size and weight, not borders and fills.
- Kingfisher colours, after the MCU menu theme (chosen 2026-12-14; `docs/images/installer/redesign-kingfisher-themes.png`), replacing Reprint Paper. Light or dark follows the system as today.
  - Dark is the MCU theme exactly: background #06151A, surface #0C2229, text #FFFFFF, secondary text #8FB1B8, rules #1E3C45, accent #35B6C4 (text on it #06151A), progress #FFA34D, track #163038.
  - Light uses the same hues: background #EAF3F4, surface #F7FBFB, text #06151A, secondary text #4A6168, rules #BFD3D7, accent #0B6F7C (text on it #FFFFFF), progress #D9741C, track #D3E3E6.
  - Danger stays red for Uninstall and errors only. Contrast is checked for body text on both backgrounds.
- The accent (cyan) is only on the one main action per tab, ticked boxes and the selected tab. The progress colour (orange) is only on the step that is running now.
- Versions, sizes and hashes in a fixed-width font so they line up.
- Flat buttons: one filled main action, outlined secondary ones, text links for rare actions. No 3D lip.
- Choices between a few options (card reader / Wi-Fi / USB, keep / own game / Chromatic cart, Standard / Experimental) are segmented controls in the row, not big option tiles.
- Status lives in the header pill. No warning boxes in the body.
- During an update the same rows become the progress; tabs are greyed until it finishes.

### Screen layout

- **Tabs** across the top: Update, Library, Cartridge.
- **Update tab:** the device line, the list and the Update button. More (a small link) holds Switch to stock (uninstall), Restore a backup and Reinstall everything (ticks all rows).
- **Header pill and footer:** unchanged.

### Command line: `installer/halcyon.py`

```
python halcyon.py status
python halcyon.py update [--only mcu,gb,ggnes,lynx] [--all] [--gb standard|experimental]
                         [--mcu PATH] [--gb-image PATH] [--fresh-backup] [--yes]
python halcyon.py restore [BACKUP]
```

- **`status`:** prints what `halcyon_versions.py` prints, plus the plan: what differs and what would be written.
- **`update`:**
  - With no `--only`, it writes what differs.
  - It prints the plan and asks once, unless `--yes`.
  - It uses the same planner and locks; a locked item is added with a line saying why.
  - `--mcu PATH` and `--gb-image PATH` take a local build instead of the bundled image. This is how Claude flashes test builds, and it replaces `halcyon_mcu.py`. The checks are the same as `halcyon_mcu.check_image` for the MCU, plus "is a Gowin .fs" for the core.
- **Removed scripts:** `halcyon_mcu.py` and `halcyon_versions.py` become thin aliases that print a pointer to `halcyon.py`. They are removed one release later.
- **Never:** it never runs `programmer_cli` and never writes FPGA flash outside the planned slots.

### Engine changes in `core.py`

- **Inputs, a new `Plan`:**
  - `layout`, `running`, `record` and `mac`;
  - `earlier` (the earlier backup);
  - the ticks;
  - the GB choice;
  - image overrides.
- **Outputs, from `Plan`:**
  - the ordered steps;
  - locks with their reasons;
  - warnings;
  - the estimate;
  - the record to write.
- **Pure function:** no I/O, fully unit-tested.
- **`fpga_plan`:** becomes part of it.
- **`install`:** becomes `run(plan)`, using the same write calls. `install()` stays as `run(plan with everything that differs)`, so existing tests keep their meaning.
- **Bug fix:** the GB core default comes from the record, not `gb_next=False`.

## Decisions after the builder check (my calls, 2026-12-14)

1. **`halcyon.py` keeps everything `halcyon_mcu.py` can do.** `--mcu PATH` accepts a Halcyon build or Magic Trick 1.0.0-beta.17, which is the way back. `--no-backup` stays. A plan with only the MCU ticked never touches the FPGA programmer: no `fpga.preflight`, and the version wait is the esptool-only one from `halcyon_mcu.wait_for_version`. Only plans that write a core run the programmer.
2. **Experimental core installed, but this download doesn't bundle it.** The Game Boy row is locked unticked with "Your Experimental core is kept: this download doesn't include it". Writing other cores would need slot 0 rewritten, so in that case Game Gear + NES and Lynx are locked unticked too, with the same reason. The unit is never silently switched to Standard.
3. **Game Boy choice when the record is unknown** (no record, an untrusted record, or a first install). The default is Standard, shown in the row's Standard / Experimental switch before Update, so it is never silent. The row reads "installed core unknown".
4. **MCU "current"** means the version string from the console equals the bundled app's version. There is no hash read. A rebuilt app with the same version is written only if ticked (Reinstall everything, or tick it). The connect read stays about 8 KiB.
5. **Connect read** runs only while the Update tab is showing and no other device job is running. One device lock is shared by Update, Library (USB and Wi-Fi modes) and Cartridge. A tab that needs the device while another job holds it waits and says so. The connect read is skipped, never forced, while Library or Cartridge work is running.
6. **Spec over mockup:**
   - Backup is a row in the list, as in the spec.
   - First install shows the same separate rows, locked, not merged rows.
   - "Back up only" stays in More. It is a small new operation: `Session.backup()` on its own, into the backups folder.
7. **"Change folder" is remembered** in `~/.halcyon-installer.json`. `earlier_backup` and Restore search every backups folder the app has used (the default plus any chosen ones), so backups split across folders are still found by MAC.

## Constraints

- **Hardware truths carried over:**
  - the multiboot slot-0 rule;
  - GG and NES go together;
  - FPGA write retries;
  - stuck-programmer handling;
  - the 60 s backup settle;
  - the core record must be cleared before slots are written.
- **Tests:** installer tests must pass (Pillow ones excepted). The planner gets a table-driven test covering every lock and warning.
- **Builds:** the PyInstaller builds for Windows, Linux and both Macs must still build.
- **Writing rules:** no em dashes in any UI text.

## Left to the builder

- Widget details for the tick rows and the lock and warning visuals, within the existing look.
- Exact estimate numbers, from the checkpoint timings in existing logs if available.
- How `status` formats its output (human by default; `--json` is nice to have).
