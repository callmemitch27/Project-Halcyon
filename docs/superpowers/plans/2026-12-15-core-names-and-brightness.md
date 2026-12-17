# Core names and brightness for every core (1.5.0) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Bundle the four Magic Trick-named cores under Project Halcyon names, and give Game Gear, NES and Lynx the same backlight levels as the Game Boy cores in 1.4.0.

**Architecture:** The rename only changes the names of the files the installer ships. The installer tracks what is on a Chromatic by SHA-256, and a 1.4.0 installer that reads a 1.5.0 `firmware.json` matches images by key and hash (`online.to_download`). So a core that was renamed but not changed is neither downloaded nor flashed again. For the backlight, the Game Gear, NES and Lynx cores still have the PWM code that 1.3.0's gb-gbc had (8-bit `lcdcount`, which wraps at 256, compared with `{brightness, 4'd0}`). They get gb-gbc's 1.4.0 block unchanged: the `bl_count` input fed from `top.v`'s `secondCounter[12:0]`, the registered `bl_level`, the `lcd_on` table and the registered compare. That gives levels 5 to 16 the same duty as now, darker levels 1 to 4, and a 1.024 kHz PWM.

**Tech Stack:** Python 3 installer (unittest), Verilog/SystemVerilog, Icarus Verilog for simulation, Gowin V1.9.12.04 (`gw_sh`) for builds.

**Spec:** None written. The decisions were agreed in chat on 2026-12-15 and are listed under Decisions below. The backlight design is in `docs/brightness-curve.md`.

## Decisions

- New bundled names: `halcyon-gb-gbc.fs`, `halcyon-game-gear.fs`, `halcyon-nes.fs`, `halcyon-lynx.fs`. The Experimental core keeps `halcyon-gb-gbc-next.fs`.
- These keep their names: `magic-trick-1.0.0-beta.17-mcu.bin` (it really is Magic Trick's firmware, the way back), `chromagic-1.0.1-fpga.fs`, the cores' Gowin `output_base_name` (`magic_trick_*`, which are build internals and name Game Gear's tracked `impl/` files), the on-cart markers, and the credits.
- Historical text stays as it is: CHANGES entries and the 1.3.0 file name in `docs/brightness-curve.md`'s comparison section.
- Backlight: use gb-gbc's lookup-table form first (the default branch of the `ifdef`). If a core can't fit it or meet timing with it, use the `HALCYON_BL_FROM_LEVEL` form, as gb-gbc-next does.
- There is no MCU change. Command 0x05, the 0 to 15 values and the menu stay as they are.

## Global Constraints

- Commit as `callmemitch27 <callmemitch27@users.noreply.github.com>`: `git -c user.name=callmemitch27 -c user.email=callmemitch27@users.noreply.github.com commit`. Every message ends with `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`.
- Log every change in `CHANGES.md`, newest first, under a dated section.
- Never use em dashes in anything written: code comments, docs, CHANGES, commit messages and PR text.
- Never flash or connect to a Chromatic without the owner's explicit OK each time. Never run `programmer_cli` operations 5 or higher.
- No ROMs, BIOS files or links to them. Use Nintendo, Sega, Atari and ModRetro names only to describe.
- Don't commit bitstreams except into `installer/firmware/`, byte for byte. Gowin `impl/` folders stay ignored, except Game Gear's tracked `impl/`, which follows its bitstream as before.
- Every FPGA build must report 0 setup and 0 hold violations, no unplaced LUTs and no unrouted nets, with the utilisation recorded.
- One PR against `main`. No stacked PRs. Never merge.

## Review Focus

1. A Chromatic on 1.4.0 updated by a 1.4.0 installer that reads the 1.5.0 manifest: renamed, unchanged cores must not be downloaded or flashed again (Task 1 test).
2. The release assets made by `make_firmware_manifest.py` must use the new names, or a 1.4.0 installer would ask GitHub for files that don't exist (Task 1 test).
3. Power save drops the level to 0. With the new table that is 0.29% duty, not the old single 119 ns pulse. The screen must still light, not go black (the Task 2 simulation checks level 1's on-time; hardware check in Task 5).
4. `appear_off`, and the time before LCD init, must still force the backlight off in all three cores (the Task 2 simulation already checks this; it now runs on each core).
5. NES runs within about 0.1 ns of its 67.1 MHz clock. The backlight change must not cost it timing (Task 4 gate, NES built first).

---

### Task 1: Rename the bundled cores

**Files:**
- Rename (`git mv`): `installer/firmware/magic-trick-gb-gbc.fs` to `halcyon-gb-gbc.fs`; `magic-trick-game-gear.fs` to `halcyon-game-gear.fs`; `magic-trick-nes.fs` to `halcyon-nes.fs`; `magic-trick-lynx.fs` to `halcyon-lynx.fs`
- Modify: `installer/core.py` (the four names in `IMAGES`; hashes unchanged)
- Test: `installer/tests/test_online.py`, `installer/tests/test_core_names.py` (new)
- Modify: `CHANGES.md`

**Interfaces:**
- Produces: `core.IMAGES['fpga_gb'|'fpga_gg'|'fpga_nes'|'fpga_lynx'][0]` equal to the new names. Task 4 pins new hashes against these names.

- [ ] **Step 1: Write the failing tests**

`installer/tests/test_core_names.py`:
```python
class CoreNamesTest(unittest.TestCase):
    def test_bundled_cores_have_halcyon_names(self):
        for key, name in (('fpga_gb', 'halcyon-gb-gbc.fs'), ('fpga_gg', 'halcyon-game-gear.fs'),
                          ('fpga_nes', 'halcyon-nes.fs'), ('fpga_lynx', 'halcyon-lynx.fs')):
            self.assertEqual(core.IMAGES[key][0], name)
            self.assertTrue((core.FIRMWARE_DIR / name).is_file())
            self.assertEqual(hashlib.sha256((core.FIRMWARE_DIR / name).read_bytes()).hexdigest(), core.IMAGES[key][1])

    def test_no_magic_trick_core_left_in_the_bundle(self):
        self.assertEqual(sorted(p.name for p in core.FIRMWARE_DIR.glob('magic-trick-*.fs')), [])

    def test_release_assets_use_the_new_names(self):
        m = make_firmware_manifest.build('v9.9.9')
        self.assertEqual(m.images['fpga_gg'][0], 'halcyon-game-gear.fs')
        self.assertEqual(m.images['fpga_gb'][0], 'halcyon-gb-gbc.fs')
```

In `test_online.py`, add a test for an installer that bundles the old names and reads a release with the new ones:
```python
    def test_renamed_unchanged_core_is_not_downloaded(self):
        old = {k: ('magic-trick-' + v[0][len('halcyon-'):], v[1]) for k, v in core._BUNDLED['IMAGES'].items()
               if k in ('fpga_gg', 'fpga_nes', 'fpga_lynx')}
        doc, files = release()
        with mock.patch.dict(core._BUNDLED['IMAGES'], old):
            server = Server(doc, files)
            online.prepare(get=server, root=self.root)
        self.assertNotIn('halcyon-game-gear.fs', server.got)
        self.assertEqual(core.image('fpga_gg').name, 'magic-trick-game-gear.fs')   # bundled copy, own name
```
(Adjust only the setup if `release()` builds `doc['images']` from `core.IMAGES` at call time. The assertions stay as written.)

- [ ] **Step 2: Run to see them fail**

Run: `cd installer && python -m unittest tests.test_core_names tests.test_online -v`
Expected: `test_bundled_cores_have_halcyon_names` and `test_release_assets_use_the_new_names` fail on the names, and `test_no_magic_trick_core_left_in_the_bundle` lists four files. `test_renamed_unchanged_core_is_not_downloaded` passes already: it documents that the rename is safe.

- [ ] **Step 3: `git mv` the four files and change the four names in `core.py`**

- [ ] **Step 4: Run the whole installer suite**

Run: `cd installer && python -m unittest discover -s tests`
Expected: OK. Any other test that spelled out an old name should go through `core.IMAGES[...][0]`.

- [ ] **Step 5: Check that nothing else names the old files**

Run: `git grep -n "magic-trick-\(gb-gbc\|game-gear\|nes\|lynx\)" -- . ':!CHANGES.md' ':!docs/superpowers'`
Expected: only the 1.3.0 comparison line in `docs/brightness-curve.md`.

- [ ] **Step 6: CHANGES entry and commit**

The entry gives the new names, says the hashes are unchanged, and says why updates don't reflash a renamed core (matched by hash). Commit message: `Installer: bundle the cores under Project Halcyon names`.

### Task 2: Backlight simulation covers every core

**Files:**
- Modify: `fpga/cores/gb-gbc/tests/backlight/run.sh`

**Interfaces:**
- Produces: `run.sh` with no argument checks gb-gbc, game-gear, nes and lynx with the lookup table, plus gb-gbc-next's form. `run.sh <core>` checks one core. Task 3 makes it pass.

- [ ] **Step 1: Change `run.sh`**

Change it to loop over `CORES="gb-gbc game-gear nes lynx"`, with `SRC=../../../$core/src/rtl/BSP/system_monitor.sv` and `TOP=../../../$core/src/top.v`. For each core, run the existing `top.v` greps, the sed cut and the `tb_backlight.v` run, and print `== <core>`. A core given as `$1` limits the run to that core. The `HALCYON_BL_FROM_LEVEL` run stays: it is done once, from gb-gbc's file, and labelled gb-gbc-next. If a core falls back to that form in Task 4, its run adds `-D HALCYON_BL_FROM_LEVEL` whenever its own `src/rtl/halcyon_defines.v` defines the macro.

- [ ] **Step 2: Run it to see it fail**

Run: `sh fpga/cores/gb-gbc/tests/backlight/run.sh`
Expected: gb-gbc reports `PASS: 51 checks`, then the script exits 1 with `top.v: bl_count not fed from secondCounter[12:0]` for game-gear.

- [ ] **Step 3: Commit**

Message: `Backlight simulation: check every core`. Committing a failing check is fine: it goes on the same branch as Task 3, and the PR opens after both.

### Task 3: Port the backlight PWM to Game Gear, NES and Lynx

**Files:**
- Modify: `fpga/cores/{game-gear,nes,lynx}/src/rtl/BSP/system_monitor.sv`
- Modify: `fpga/cores/{game-gear,nes,lynx}/src/top.v`

**Interfaces:**
- Consumes: gb-gbc's `system_monitor.sv` (port `input [12:0] bl_count`, and the block from `reg [3:0] bl_level` to the `LCD_PWM` assign) and its `top.v` line `.bl_count(secondCounter[12:0]),`.

- [ ] **Step 1: In each core's `system_monitor.sv`**

Add the `bl_count` port next to where gb-gbc has it. Replace `reg [7:0] lcdcount` and its `always` block, and the `LCD_PWM` assign, with gb-gbc's block, copied byte for byte, including the `ifdef HALCYON_BL_FROM_LEVEL` and its comments. Then the cores can be diffed against gb-gbc later.

- [ ] **Step 2: In each core's `top.v`**

Add `.bl_count(secondCounter[12:0]),` to the `system_monitor u_system_monitor(` instance.

- [ ] **Step 3: Run the simulation**

Run: `sh fpga/cores/gb-gbc/tests/backlight/run.sh`
Expected: `PASS: 51 checks` for gb-gbc, game-gear, nes, lynx and gb-gbc-next.

- [ ] **Step 4: Check that the three cores match gb-gbc**

Run, for each core: `diff <(sed -n '/reg \[3:0\] bl_level/,/bl_on : 1.d0;/p' fpga/cores/gb-gbc/src/rtl/BSP/system_monitor.sv) <(sed -n '/reg \[3:0\] bl_level/,/bl_on : 1.d0;/p' fpga/cores/<core>/src/rtl/BSP/system_monitor.sv)`
Expected: no output.

- [ ] **Step 5: Commit**

Message: `Game Gear, NES, Lynx: the Game Boy cores' backlight levels`.

### Task 4: Build and pin the three cores

**Files:**
- Modify: `fpga/cores/{game-gear,nes,lynx}/build.tcl` (only if the place option has to change)
- Create, only if a core falls back: `fpga/cores/<core>/src/rtl/halcyon_defines.v`, listed first in its `sources.tcl`, the same as gb-gbc-next
- Replace: `installer/firmware/halcyon-{game-gear,nes,lynx}.fs`
- Modify: `installer/core.py` (three hashes), Game Gear's tracked `impl/`, `docs/brightness-curve.md` ("The other cores" section), `CHANGES.md`

**Interfaces:**
- Consumes: the Task 1 names. Task 3's sources.

- [ ] **Step 1: Baseline**

For each core, write down from 1.4.0's build what is available: Logic, CLS and Register, and the slack on each clock (Game Gear's tracked `impl/`; for NES and Lynx, rebuild `main` unchanged if nothing is recorded). This is what the new build is compared against.

- [ ] **Step 2: Build NES first, then Lynx, then Game Gear**

Run, from each core folder: `/c/Gowin/Gowin_V1.9.12.04_x64/Gowin_V1.9.12.04_x64/IDE/bin/gw_sh.exe build.tcl > build.log`
Read `impl/pnr/*.tr` (Fmax per clock, setup and hold violations) and `*.rpt.txt` (Logic, CLS, Register; unplaced or unrouted). It passes with 0 violations and nothing unplaced or unrouted.

- [ ] **Step 3: If a core fails, in this order**

(a) The other place options, 1 to 4, keeping the core's current route option. (b) The `HALCYON_BL_FROM_LEVEL` form through a `halcyon_defines.v`, with the place options again. Write every build tried, with its numbers, into `docs/brightness-curve.md`. Stop and report a core that fails every option, without pinning it.

- [ ] **Step 4: Pin each passing build**

Copy `impl/pnr/<base>.fs` to `installer/firmware/halcyon-<core>.fs` and put its SHA-256 in `core.IMAGES`. Update Game Gear's tracked `impl/` to that build. Run `cd installer && python -m unittest discover -s tests`. Expected: OK.

- [ ] **Step 5: Docs, CHANGES and commit**

Rewrite "The other cores" in `docs/brightness-curve.md` with what was done and the numbers. The CHANGES entry gives each core's place option, utilisation against the baseline, slack on each clock and SHA-256, and "Not yet tried on a Chromatic". Message: `Rebuild Game Gear, NES and Lynx with the new backlight levels`.

### Task 5: Hardware check (owner) and PR

- [ ] **Step 1: Ask the owner before anything connects to a Chromatic**

Offer the branch's installer, run from source: `python installer/app.py`. It bundles the new cores, so an install over 1.4.0 rewrites only the Game Gear, NES and Lynx slots. The owner presses Update.

- [ ] **Step 2: The owner checks each core**

For each of Game Boy, Game Gear, NES and Lynx: levels 1 to 4 get darker step by step, level 1 still lights, levels 5 to 16 look the same in every core, power save and wake work, and there is no flicker at 1.024 kHz.

- [ ] **Step 3: Push and open one PR against `main`, after the owner says yes**

The PR body gives what changed, the build numbers and the hardware result, and ends with `🤖 Generated with [Claude Code](https://claude.com/claude-code)`. Don't merge.
