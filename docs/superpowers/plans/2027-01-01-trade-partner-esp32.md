# Trade partner on the ESP32 (Milestone 3) Implementation Plan

**Goal:** the trade partner runs on the Chromatic, from a page in the menu, and offers the placeholder Ditto.

**Architecture:** `trade_session.c` (portable) joins the library to the FPGA bridge's commands and events. `trade_partner.c` is a thin ESP32 task around it. `link_port.c` decides whether the wireless link or the partner has the bridge. `trade_mode.c` is the menu row. No FPGA change.

**Spec:** `docs/superpowers/specs/2026-12-31-trade-partner-design.md`

## Global constraints

- Off by default, off at every power-on, never saved. While it is off, nothing changes for the physical port or the wireless link.
- After the partner's "yes" it is not turned off until the game is done. Loading or stopping a game ends the trade: that game is gone.
- Memory is used only while the partner is on.
- No hardware is flashed here. Host-tested, built and hardware-tested are reported apart.

## Review focus

- A core without the bridge: says so after 3 s and turns off.
- The wireless link and the partner turned on at the same moment: only one gets the port.
- Turned off at "Finishing": stays until the game is done.
- Another game loaded in the middle of a trade: back to waiting, or off if it was being turned off.
- Messages waiting in the queue are handled before time limits are judged.

## Tasks

- [x] **1. Library:** `void TradeLink_GameGone(TradeLink_t *t, uint32_t now_ms)`, in `trade_link_test.c`: from every state back to waiting, or off when stopping
- [x] **2. Session:** `mcu/components/trade/trade_session.{c,h}`, `trade_session_test.c`: a whole visit over the model bridge, the config echo, no bridge, events 5, 6 and 7, and the bridge turned off last
- [x] **3. Port owner:** `mcu/main/link_port.{c,h}`, `link_port_test.c`; `wifi_link.c` and `fpga_rx.c` go through it
- [x] **4. Menu:** `mcu/components/osd/system/trade_mode.{c,h}`, the Trade partner page, `ui_settings_test.c`
- [x] **5. ESP32 task:** `mcu/main/trade_partner.{c,h}`, start-up, Wi-Fi Files and `virtual_cart.c`
- [x] **6.** Firmware build, size, stack and static RAM against the build before; whole host suite
- [x] **7.** `docs/trade-partner.md` with build, flash, recovery and test steps; `CHANGES.md`; review by a fresh reader
- [x] **Owner:** try it on a Chromatic
