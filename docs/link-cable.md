# Wireless link cable

Chromatics can trade, battle and play multiplayer Game Boy and Game Boy Color games as if a link cable joined them. Two players speak the CWL2 protocol from [Shiny Relay](https://github.com/twodayslate/shinyrelay), so a Halcyon unit also links with a Shiny Relay unit. Up to four players can join through a stand-in for the four-player adapter (DMG-07), for games made for it. Units link **direct** (no router needed) or over a **Wi-Fi network** they have both joined.

> **Status: experimental.** Two players over a network: on one Chromatic (2026-12-11), with a CWL2 test peer on a PC standing in for the partner, the unit joined Wi-Fi, found the partner, showed Linked, and a cartridge game's link bytes went out and were answered (376 exchanges, no bad packets). Direct mode and four players pass the host tests (four simulated units and games, with up to 30% packet loss) but have not run on hardware yet. No two units have linked yet.

To trade with yourself on one Chromatic, see [Trade partner](trade-partner.md).

## Using it

1. On each unit open Settings > Wi-Fi & USB > **Link cable** and pick:
   - **Players**: `2` for two players, like a link cable. For four-player games, `4: host` on one unit (it is the four-player adapter and player 1) and `4: join` on the others (players 2, 3 and 4, in the order they join).
   - **Connect**: `Direct` (no router) or `Wi-Fi` (your network). All units in one game pick the same. For "Wi-Fi", join a network once on each unit (Settings > Wi-Fi & USB > Wi-Fi), then turn Wi-Fi Files off again; the link uses the saved network.
2. Start the same game on every unit (Game Boy and Game Boy Color games only, from SD or cartridge, on the Game Boy core).
3. Turn on **Link** on the same page on every unit. The row shows:
   - `Starting`: the radio is starting, or joining the saved network.
   - `Looking`: waiting for the other unit (two players) or for a host (joining).
   - `Linked` (two players), `Player 3` (joined, with its number), `Waiting` or `3 players` (host, units in the game).
   - When it stops: why, for example `No network` or `Radio failed`.
4. Close the menu and use the game's link feature as with a cable or adapter. For four players, start the host first, let the others join, then start the game's multiplayer mode.
5. Turn Link off the same way. It is also off after every power-on. Players and Connect can only change while the link is off.

While the link is off, nothing changes: the physical link port and physical cartridges work exactly as before.

Wi-Fi Files and the link cable cannot run at the same time; the one started second asks to turn the other off. The link is refused while the Atari Lynx, NES or Game Gear core is loaded.

## Limits

- **Direct** uses ESP-NOW on Wi-Fi channel 1, the same as Shiny Relay's local radio mode, so a Halcyon unit and a Shiny Relay unit link direct too (two players). Range is about that of Wi-Fi between two handhelds.
- **Wi-Fi network:** the network must pass UDP broadcasts between the units (most home routers do; some guest and public networks isolate clients). Both units must be on the same network; Shiny Relay's internet relay and its send-ahead extension are not ported.
- **Two players:** the first unit heard becomes the partner and is kept while it keeps answering (3 s). A third unit is ignored until the partner goes quiet.
- **Four players:** one host per game. Units that join after the game has started are seated but the game decides whether it accepts them. A player silent for 3 s leaves its seat; the game then sees that player as unplugged.
- **Speed.** Each byte crosses the air as a request and an answer. Games that exchange a few bytes per frame (trading, most battles) are fine; games that stream many bytes per frame run slower than with a cable. With four players the host waits for everyone before the next packet, so the slowest link sets the pace. Lag only slows the game; it never puts the units out of step.
- **Battery.** The radio stays fully powered and the unit does not sleep while the link is on.
- **UART cost.** Every link event is a small FPGA-to-ESP32 packet. While the menu is closed each one carries the usual wake preamble, about 2 ms of UART time.
- **Save states.** The link state is not part of a save state. Saving or loading a state in the middle of an exchange is untested; the bridge's safety timeout releases a transfer that never completes.

## How it works

### FPGA (GB/GBC core only)

`fpga/cores/gb-gbc/src/rtl/EMU/CORE/link.v` is the core's serial port (SB/SC) with Shiny Relay's network bridge added. It replaces the shared `fpga/esp32t/src/rtl/EMU/CORE/link.v` in the Game Boy cores only (the stock `gb-gbc` and the opt-in `gb-gbc-next`, which uses the same file and the same `gb.v` changes); the other cores are unchanged. With the bridge off (the power-on state), it behaves like the shared file: `tests/link/tb_link_equiv.v` runs both side by side and compares every output.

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

- `mcu/main/wifi_link.c`: the link task. Over a network it joins the saved one (`wifi_network.c`) and opens UDP port 47820 (two players) or 47821 (four); direct, it starts the radio without a network (`WifiNetwork_StartRadio`) and ESP-NOW (`link_espnow.c`). It keeps the bridge on and runs the protocol. FPGA events are handled straight from the UART receive task.
- `mcu/components/cwl/cwl_proto.c`: the CWL2 protocol state machine, unchanged from Shiny Relay.
- `mcu/components/cwl/cwl_lx.c`: Shiny Relay's local-radio framing and peer lock (two players, direct), unchanged.
- `mcu/components/cwl/cwl_bridge.c`: maps FPGA events onto the protocol and holds the LAN partner rule.
- `mcu/components/cwl/dmg07.c`: the four-player adapter (below).
- `mcu/components/osd/system/link_mode.c`: the Link, Players and Connect rows (Settings > Wi-Fi & USB > Link cable). The mode is saved (`link-mode`); the link itself is not.
- Console: `wifilink [on|off]` prints the state and counters.

No large buffers: the protocol state (or the adapter state, about 300 bytes), an 8-frame receive queue and a 4 KB task stack.

### Four players (DMG-07)

The real adapter is the clock master on four link ports: it pings every port, then sends data packets in which each player's bytes from the previous packet are passed on to everyone (see Pan Docs, "4-Player Adapter"). Halcyon splits it over the units:

- The **host** runs the adapter (`Dmg07Hub_t`): it builds each ping or data packet from the replies to the last one, exactly as the adapter does: ping status bits for connected players, `88 88 RATE SIZE` acknowledgements, `AA` to start transmission, the `CC` indicator, data packets of SIZE bytes per player in player order, and a restart to pinging after three `FF` bytes in a row.
- Every unit, the host included, runs a **port** (`Dmg07Port_t`): it hands the packet's bytes one at a time to its own game as standing slave offers, the same FPGA commands two-player mode uses, so the game always sees an external clock as with the adapter. The game's bytes come back as the reply.
- The host sends each packet to the joined units and waits for all of them to reply before the next one; a lost packet or reply is sent again after 25 ms. The adapter's real timing (17 to 42 ms per packet, from RATE) is the minimum; the network can only make it slower, never skip a byte.

Messages (UDP 47821 or ESP-NOW): `'H' 'L' 1 type`, then JOIN (nonce), WELCOME (nonce, player), PACKET (sequence, phase, status, bytes), REPLY (sequence, bytes) and BYE. Shiny Relay units ignore them, and Halcyon ignores Shiny Relay's frames in four-player mode.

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
- Host tests (`mcu/tests/host`): `cwl_proto` (Shiny Relay's protocol test), `cwl_bridge` (event mapping, LAN partner rule, three units on one network exchanging 3,000 bytes), `dmg07` (four simulated units, each with a model game that follows the adapter protocol, over a network with 2 to 7 ms delay and 0, 20 or 30% loss, for SIZE 1 to 4; a player leaving; a game that never acks), and the link rows in `ui_settings`.
- Gowin V1.9.12.04 builds of both Game Boy cores with the bridge: see the PR for the numbers.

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
| `mcu/components/cwl/cwl_lx.c`, `cwl_lx.h` | the same files at Shiny Relay commit `f38b41d`, unchanged |
| `mcu/main/link_espnow.c` | written for Halcyon, following `mcu/components/cwl/cwl_espnow.c` at `f38b41d` (receive queue, peers, channel and power settings) |
| `mcu/components/cwl/cwl_bridge.c`, `cwl_bridge.h`, `mcu/main/wifi_link.c` | written for Halcyon, following `mcu/components/cwl/cwl_esp.c` (event handling, host callbacks, LAN partner rule) |

Halcyon's own changes to the system monitor (`system_monitor.sv`), `gb.v`, `top.v` and the ESP32 UART code connect these files.
