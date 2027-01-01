# Trade partner, Milestone 2: desktop harness

**Goal:** run the partner library against the real game in an emulator, on the owner's computer, with the owner's ROM and save never leaving it.

**Spec:** `docs/superpowers/specs/2026-12-31-trade-partner-design.md`, Milestones and Testing.

**How it is built** (`mcu/tests/trade_harness/`):

| File | Job |
|---|---|
| `emu.c` | SameBoy's core, with a copy of the FPGA bridge's behaviour on its link port and a delay each way |
| `pilot.c` | Plays the game: reads its memory, presses its buttons, reads the party |
| `run.c` | Ten scenarios and their checks |
| `main.c`, `web/` | The command line, and the web page |
| `test_game/`, `stand_in.c` | A homebrew stand-in for the game, to test the harness itself |
| `build.py` | Fetches SameBoy and builds all of it |

## Decisions

- **A web page as well as a program.** The owner runs it, so it must need no installation. Its content policy forbids every connection.
- **It plays by itself.** Memory addresses come from pret/pokecrystal's symbol files, as facts, and are the same in 1.0 and 1.1. It accepts only unchanged ROMs of those versions.
- **No console start-up code.** Ours is about 30 bytes and sets the registers; the console's own is not needed or included.
- **The game's clock** is set to a valid fixed time, so no run starts with the question about the time.
- **The game was not available while this was written.** The stand-in uses the same addresses, menus and link steps on an emulated serial port. It can be told to misbehave in four ways, and the harness must notice each.

## Known differences from the console

- A transfer the game starts itself is answered at normal speed. The FPGA holds it until the ESP32 answers, so the write barrier in `link.v` is not exercised.
- The delay between FPGA and ESP32 is fixed (2 ms, and 12 ms in one scenario), with no lost messages. The host tests cover those.

## Steps

- [x] The stand-in game, and one full trade against it
- [x] Ten scenarios pass against the stand-in; its four faults are caught
- [x] The web page, tested in a browser: wrong files, no connections, a full run
- [x] A fresh check of the autopilot against the disassembly
- [x] **Owner:** a run with the real game
- [x] Fix what that shows (nothing to fix)

## Result with the real game

Emulator only, reported by the owner on 2027-01-01 from a run on their computer (Windows 11, command line, commit dedc2b7): **10 of 10 passed** with English Crystal 1.1. Each test was run once. The ROM and the save were unchanged afterwards.

Not covered: English 1.0, more than one save, and a real Chromatic.
