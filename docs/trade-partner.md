# Trade partner

One Chromatic trades with itself: the ESP32 plays the other Game Boy in Pokemon Crystal's Trade Center. The game sees an ordinary partner on the link cable. There is no second Game Boy core, no second ROM and no FPGA change.

> **Status: test version.** Tried on one Chromatic on 2027-01-01 with English Crystal 1.1 from the SD card and the Halcyon Game Boy core: tests 1 to 8 below passed, once each, with three trades in all. Not tried: a real link cable with this firmware, a game from a cartridge, Crystal 1.0, the Standard Game Boy core, 2x speed, and save states during a visit. English Crystal only.
>
> **In this version you get a level 5 Ditto for any Pokemon you trade away, and that Pokemon is gone.** Trading with a copy of your own party, and choosing what you receive, come later.

Project Halcyon is not affiliated with or endorsed by Nintendo, Game Freak, Creatures, The Pokemon Company or ModRetro.

## Back up your save first

The game saves during a trade.

- **Game on the SD card:** switch the Chromatic off, put the card in a computer and copy the game's `.SAV` file, which is next to the game, somewhere safe. To go back, switch off, copy it over the one on the card, and when you start the game choose **Game save**, not Auto save: an auto save brings back the newer save with it.
- **Game on a cartridge:** Settings > Cartridge backup copies the save to the SD card, but nothing on the Chromatic puts it back on the cartridge. Do not use this test version with a cartridge save you care about.

## Using it

1. Start Pokemon Crystal. Have at least two Pokemon that can battle, to be safe. You must have given Professor Elm the Mystery Egg.
2. Open Settings > Wi-Fi & USB > **Trade partner** and turn **Partner** on. It shows `Starting`, then `Waiting`.
3. Close the menu. Upstairs in a Pokemon Center, talk to the trade attendant (the left one), let the game save and go in.
4. Use the trade machine, pick a Pokemon to give away, pick the Ditto and say yes. To stop, choose Cancel and leave the room.
5. After the last trade wait until the game has saved, then a few seconds more for the SD card, before you switch off.
6. Turn the partner off. It is also off after every power-on.

| Partner shows | Meaning |
|---|---|
| Starting | It is asking the Game Boy core for its link port |
| Waiting | For a game to look for a friend |
| Connected, In the room, Exchanging, Choosing | Where the trade is |
| Finishing | The trade was agreed and the game is going to save. **Do not switch off.** It can't be turned off until the game is done. If you reset the game here, turn the partner off anyway: it gives up after 10 minutes of silence, or at once when you load a game from the SD card. Switching the Chromatic off and on also clears it, once no trade is running |
| Turning off | The game is waiting for it. Choose Cancel in the game |
| Restart game | The link was lost before anything was agreed. Load the game again and choose **Game save**, not Auto save: your save is as the game last saved it |
| No link in core | The Game Boy core has no link bridge. Update it with Halcyon Installer |

While it is on, a real link cable does nothing, and the Chromatic does not go to sleep. It can't be on together with the wireless link cable or Wi-Fi Files, or on a core other than the Game Boy one. **Do not save or load a state from the trade attendant until you have left the room:** the pause can break the link and leave the game waiting. Loading or stopping a game ends the trade.

## How it works

`link.v` and `link_net_cdc.v`, made for the [wireless link cable](link-cable.md), already let the ESP32 stand in for the cable. The partner uses the same commands and events, with the same settings.

| Part | Job |
|---|---|
| `mcu/components/trade/trade_wire.c` | A party, its checks, and the blocks the game exchanges |
| `mcu/components/trade/trade_link.c` | What is said when, time limits and cancels |
| `mcu/components/trade/trade_session.c` | The FPGA bridge's commands and events |
| `mcu/main/trade_partner.c` | The ESP32 task. Memory for the trade is taken only while it is on |
| `mcu/main/link_port.c` | One user of the port at a time: the wireless link or the partner |
| `mcu/components/osd/system/trade_mode.c` | The menu row |

With the partner off the bridge is off, and the port is the physical one. The full design, with its safety rules, is in [the design document](superpowers/specs/2026-12-31-trade-partner-design.md).

Console: `tradepartner [on|off]` prints its state, the trades made, how long the last exchange of parties took, and messages lost.

## Build it

As in [Build and test](building.md), with ESP-IDF v5.3 activated, from the repository root:

```sh
bash mcu/tools/build_wifi.sh
```

It builds the firmware, runs the host tests and never touches a device. The result is `mcu/build-wifi/halcyon-<version>-mcu.bin`. To tell a test build from the release in Settings > About, first change `CONFIG_APP_PROJECT_VER` in `mcu/sdkconfig.wifi.defaults`, for example to `halcyon-1.5.0-trade1`, and do not commit that.

## Flash it

For a Chromatic that already runs Halcyon 1.5.0. Only the ESP32's application is written: not the FPGA cores, the bootloader or the SD card. Read [Recovery](recovery.md) first.

1. Close Halcyon Installer and anything else that uses the Chromatic.
2. Switch the Chromatic on, stay in its menu with no game running, and connect it with a data cable.
3. From the repository root:

```sh
python -m pip install esptool==4.13.0
python installer/halcyon.py status
python installer/halcyon.py update --only mcu --mcu PATH/TO/halcyon-VERSION-mcu.bin
```

It lists what it will write and asks, saves and checks a backup (about 6 minutes, unless it can reuse one), writes, reads back, and checks which version answers. If `status` shows that cores need an update too, stop and update to 1.5.0 first.

4. Switch the Chromatic off and on. Settings > About shows the version you wrote.

## Go back

- **To normal Halcyon 1.5.0:** the same command without `--mcu`, which writes the bundled firmware: `python installer/halcyon.py update --only mcu --offline`.
- **It stopped halfway or does not start:** run the same command again. A rerun is safe. The loader in the ESP32's ROM can always be reached over USB.
- **Anything else:** [Recovery](recovery.md), in order.
- **Your save:** put the copy back, as above.

## Test it on a Chromatic

With a copy of a save you can lose. Stop at the first thing that is wrong, and note what the Partner row shows.

1. **Off:** after power-on the row says Off. Talk to the attendant: after a few seconds the game says your friend is not ready. If you have a second Game Boy and a cable, a normal trade still works.
2. **On:** the row goes from Starting to Waiting within a second or so.
3. **Look only:** go into the room, use the machine, see the Ditto, choose Cancel, leave.
4. **Say no:** pick both Pokemon, then say no at the last question. Your party is unchanged.
5. **Trade:** give away a Pokemon and get the Ditto. Wait, switch off and on, start the game with **Game save**: the Ditto is there.
6. **Twice:** two trades without leaving the machine.
7. **Turn off in the trade menu:** the row says Turning off. Choose Cancel in the game. It goes to Off and the game carries on.
8. **Link cable:** with the partner on, Link is greyed out with the reason, and the other way round.
9. **A game from a cartridge,** only if its save does not matter.

## Tests

- Host tests (`mcu/tests/host`): `trade_wire`, `trade_link_0` to `3`, `trade_session` (over a model of the bridge, and turned off at every moment), `link_port`, and the page in `ui_settings`.
- `mcu/tests/trade_harness/`: the library against the real game in an emulator. It has its own copy of the bridge, and does not run `trade_session.c` or the ESP32 code.
