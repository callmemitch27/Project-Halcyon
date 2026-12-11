# Wireless link cable

Two Chromatics on the same Wi-Fi network can trade, battle and play two-player Game Boy and Game Boy Color games as if a link cable joined them. Halcyon speaks the CWL2 protocol from [Shiny Relay](https://github.com/twodayslate/shinyrelay), so a Halcyon unit can also link with a Shiny Relay unit on the same LAN.

> **Status: experimental, not yet tested between two units.** The bitstream builds with Gowin V1.9.12.04 and closes timing. On one Chromatic (2026-12-11), with a CWL2 test peer on a PC standing in for the partner, the unit joined Wi-Fi, found the partner, showed LINKED, and a cartridge game's link bytes (Tetris, 2 PLAYER) went out and were answered: 376 exchanges, no bad packets. No two units have linked yet, and the unit was never the receiving side.

## Using it

1. Join a Wi-Fi network once on each unit: SYSTEM > WI-FI, choose the network and enter its password, then turn Wi-Fi Files off again (B, then A on WI-FI). The link uses the saved network.
2. Start the same game, or two games that link with each other, on both units. Game Boy and Game Boy Color games only, from SD or cartridge.
3. On both units open the menu, go to SYSTEM > LINK CABLE and press A. The panel shows:
   - `JOINING WI-FI`: connecting to the saved network.
   - `PLAY GB GAME`: the loaded core has no link bridge (another system's core, or an FPGA image built before this feature).
   - `LOOKING...`: on the network, waiting for the other unit.
   - `LINKED` and the partner's address: the two units found each other.
4. Close the menu and use the game's link feature as with a cable.
5. Press A again in SYSTEM > LINK CABLE to turn the link off. It is also off after every power-on.

While the link is off, nothing changes: the physical link port and physical cartridges work exactly as before.

Wi-Fi Files and the link cable cannot run at the same time; the one started second asks to turn the other off. The link is refused while the Atari Lynx or NES core is loaded, for the same reason Wi-Fi Files is.

## Limits

- **Same LAN only.** Both units must be on the same network, and the network must pass UDP broadcasts between them (most home routers do; some guest and public networks isolate clients). Shiny Relay's other transports (ESP-NOW without a router, the internet relay) and its send-ahead extension are not ported.
- **Two units.** The first unit heard becomes the partner and is kept while it keeps answering (3 s). A third unit on the network is ignored until the partner goes quiet.
- **Speed.** Each byte crosses Wi-Fi as a request and an answer. Games that exchange a few bytes per frame (trading, most battles) are fine; games that stream many bytes per frame run slower than with a cable. A byte the partner never answers is abandoned after 1.5 s.
- **Battery.** Wi-Fi stays fully powered and the unit does not sleep while the link is on.
- **UART cost.** Every link event is a small FPGA-to-ESP32 packet. While the menu is closed each one carries the usual wake preamble, about 2 ms of UART time.
- **Save states.** The link state is not part of a save state. Saving or loading a state in the middle of an exchange is untested; the bridge's safety timeout releases a transfer that never completes.
- **Not tested between two units**, see the status note above.

## How it works

### FPGA (GB/GBC core only)

`fpga/cores/gb-gbc/src/rtl/EMU/CORE/link.v` is the core's serial port (SB/SC) with Shiny Relay's network bridge added. It replaces the shared `fpga/esp32t/src/rtl/EMU/CORE/link.v` in this core only; the other cores are unchanged. With the bridge off (the power-on state), it behaves like the shared file: `tests/link/tb_link_equiv.v` runs both side by side and compares every output.

With the bridge on, a transfer started by this unit's game (internal clock) is held instead of clocked out, and its byte goes to the ESP32. The transfer completes when the partner's byte comes back. A unit whose game waits for the partner's clock (external clock, "armed") reports that, and takes the partner's byte when it arrives. The bridge implements Shiny Relay FPGA 18.20 behaviour: held master transfers, a write barrier that stalls the CPU while a game rewrites SB or SC under a held transfer, standing offers, and a safety timeout of about 4 s that releases a stuck transfer.

`fpga/cores/gb-gbc/src/rtl/BSP/link_net_cdc.v` moves commands and events between the core clock and the UART clock, with a 16-entry event queue in registers (no block RAM).

UART numbers inside Halcyon (they differ from Shiny Relay's, whose numbers are taken here; only the UDP packets need to match):

| Direction | Address | Payload |
|---|---|---|
| ESP32 to FPGA | `0x13` | `[command, byte]` |
| FPGA to ESP32 | channel `14` (`0x0E`) | `[event, byte]` |

Commands: 1 master reply, 2 slave transfer (offer), 3 config, 4 master drop, 6 slave withdraw. Config bits: 0 enable, 2 write barrier, 3 standing offers (`0x0D` = on, `0x00` = off).

Events: 0 config echo (Halcyon addition: confirms the core has the bridge), 1 armed, 2 disarmed, 3 master (byte), 4 slave done (byte), 5 slave refused, 6 master abandoned, 7 slave refused while the CPU is stalled.

### ESP32

- `mcu/main/wifi_link.c`: the link task. It joins the saved network (`wifi_network.c`), opens UDP port 47820, keeps the bridge on, and runs the protocol. FPGA events are handled straight from the UART receive task.
- `mcu/components/cwl/cwl_proto.c`: the CWL2 protocol state machine, unchanged from Shiny Relay.
- `mcu/components/cwl/cwl_bridge.c`: maps FPGA events onto the protocol and holds the LAN partner rule.
- `mcu/components/osd/system/link_cable_ui.c`: the SYSTEM > LINK CABLE panel.
- Console: `wifilink [on|off]` prints the state and counters.

No large buffers: the protocol state, a 16-byte receive buffer and a 4 KB task stack.

### Wire protocol (CWL2)

UDP port 47820. Every packet is 6 bytes: `'C' 'W' 0x02 type seq byte`. The slave side decides: a master's byte counts as exchanged only when the slave's port took it.

| Type | Name | Meaning |
|---|---|---|
| 1 | REQ | master to slave: sequence number, master byte (resent every 20 ms) |
| 2 | ACK | slave to master: the exchange happened, slave byte |
| 3 | CANCEL | master to slave: the master wants to give up (resent every 20 ms) |
| 4 | CANCELLED | slave to master: the exchange did not happen |
| 5 | HELLO | session id, every 500 ms |
| 6 | HELLO_PROBE | a HELLO that asks for an immediate HELLO back |

Types 7 to 11 (send-ahead) are ignored, as any CWL2 peer does. Discovery: HELLO goes to the broadcast address until a partner is heard, then to the partner directly. Exchange packets are sent only while the partner was heard in the last 3 s. The full specification is `docs/PROTOCOL.md` in Shiny Relay.

## Tests

- `fpga/cores/gb-gbc/tests/link/run.sh`: Verilator lint, the Shiny Relay bridge testbench (79 checks), the off-state equivalence test against the shared `link.v` (about 16 million cycles, 2,000 CPU writes, 559 serial interrupts compared), and a Yosys size estimate. Needs `iverilog`, `verilator` and `yosys`.
- Host tests (`mcu/tests/host`): `cwl_proto` (Shiny Relay's protocol test), `cwl_bridge` (event mapping, LAN partner rule, three units on one network exchanging 3,000 bytes), and the LINK CABLE panel in `osd_test`.

Size estimate (Yosys, generic 4-input LUTs, not Gowin's numbers): the bridge adds about 160 LUTs and 50 flip-flops to `link.v`, and `link_net_cdc.v` is about 240 LUTs and 270 flip-flops. No block RAM. A Gowin build must confirm that the core still fits and closes timing.

## Credits

Ported from Shiny Relay 1.1.15 by Shiny Gen (GPL-3.0), <https://github.com/twodayslate/shinyrelay>, commit `fc69807` ("Import Shiny Relay 1.1.15 source release"). Each file says what it took:

| Halcyon file | From Shiny Relay 1.1.15 |
|---|---|
| `fpga/cores/gb-gbc/src/rtl/EMU/CORE/link.v` | `fpga/esp32t/src/rtl/EMU/CORE/link.v` (network bridge); ports bundled, reset of two registers added |
| `fpga/cores/gb-gbc/src/rtl/BSP/link_net_cdc.v` | `fpga/esp32t/src/rtl/BSP/link_net_cdc.v`, without the cartridge power, engine and boot commands; config echo added |
| `fpga/cores/gb-gbc/tests/link/tb_link_net.v` | `fpga/esp32t/sim_cwl/tb_link_net.v`, adapted to the bundled ports |
| `fpga/cores/gb-gbc/tests/link/eReg_SavestateV_stub.v` | `fpga/esp32t/sim_cwl/eReg_SavestateV_stub.v` |
| `mcu/components/cwl/cwl_proto.c`, `cwl_proto.h` | the same files, unchanged |
| `mcu/tests/host/cwl_proto_test.c` | `mcu/components/cwl/host/proto_test.c`, unchanged |
| `mcu/components/cwl/cwl_bridge.c`, `cwl_bridge.h`, `mcu/main/wifi_link.c` | written for Halcyon, following `mcu/components/cwl/cwl_esp.c` (event handling, host callbacks, LAN partner rule) |

Halcyon's own changes to the system monitor (`system_monitor.sv`), `gb.v`, `top.v` and the ESP32 UART code connect these files.
