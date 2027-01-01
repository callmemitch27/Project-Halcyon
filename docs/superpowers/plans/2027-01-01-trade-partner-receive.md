# Trade partner: what you receive (Milestones 4 and 5) Implementation Plan

**Goal:** the partner gives back the player's own Pokemon, one made in the menu, or one from a `.pk2` file, and keeps a copy of what is given away.

**Architecture:** `trade_deal.c` (portable) decides what is offered and whether to agree. `trade_make.c` builds a Pokemon from the facts in `trade_data.c`; `trade_pk2.c` reads and writes files. `trade_choice.c` holds the menu's choice, `trade_ui.c` the creator and the list. `trade_files.c` has the SD card. No FPGA change.

**Spec:** `docs/superpowers/specs/2026-12-31-trade-partner-design.md`. The owner asked for both milestones in one go, with one round of tests at the end.

## Global constraints

- The copy of what is given away is whole, on the card, before the partner agrees.
- My own only returns what the game has just sent from the same slot.
- Species data is in one file that can be left out.
- The creator offers only sets of moves that Crystal can produce; files are checked for safety, not for that.

## Review focus

- A choice changed or used up while a trade runs.
- The card missing, full or failing at the last question.
- The list closed while it is being read.
- A hostile `.pk2` file.
- Another game, or another trainer, after a copy was made.

## Tasks

- [x] **1. Deal:** `trade_deal.{c,h}`, `trade_session_test.c`
- [x] **2. Files:** `trade_pk2.{c,h}`, `trade_pk2_test.c`; `trade_files_core.{c,h}`, `trade_files_test.c`; `trade_files.{c,h}`
- [x] **3. Facts and rules:** `mcu/tools/trade_data.py`, `trade_data.{c,h}`, `trade_make.{c,h}`, `trade_make_test.c` with an independent search
- [x] **4. Harness:** scenarios 11 to 14
- [x] **5. Menu:** `trade_choice.{c,h}`, `trade_ui.{c,h}`, `ui_settings_test.c`
- [x] **6. ESP32 task:** `trade_partner.c`, the setting, the trainer
- [x] **7.** Firmware build with and without `trade_data.c`, memory, whole host suite, sanitizers
- [x] **8.** Guide, `CHANGES.md`, review by a fresh reader
- [ ] **Owner:** the harness with the real game, then a Chromatic
