# Trade partner

One Chromatic trades with itself: the ESP32 plays the other Game Boy in Pokemon Crystal's Trade Center. The game sees an ordinary partner on the link cable. There is no second Game Boy core, no second ROM and no FPGA change.

> **Status: test version.** This version (your own party, created Pokemon and files) has passed host tests and, with a homebrew stand-in for the game, the emulator harness. **It has not run on a Chromatic, or with the real game.** The version before it, which only gave a Ditto, passed tests on one Chromatic on 2027-01-01 with English Crystal 1.1 from the SD card and the Halcyon Game Boy core. Never tried: a real link cable with this firmware, a game from a cartridge, Crystal 1.0, the Standard Game Boy core, 2x speed, and save states during a visit. English Crystal only.

Project Halcyon is not affiliated with or endorsed by Nintendo, Game Freak, Creatures, The Pokemon Company or ModRetro.

## Back up your save first

The game saves during a trade.

- **Game on the SD card:** switch the Chromatic off, put the card in a computer and copy the game's `.SAV` file, which is next to the game, somewhere safe. To go back, switch off, copy it over the one on the card, and when you start the game choose **Game save**, not Auto save: an auto save brings back the newer save with it.
- **Game on a cartridge:** Settings > Cartridge backup copies the save to the SD card, but nothing on the Chromatic puts it back on the cartridge. Do not use this test version with a cartridge save you care about.

## What you can receive

| You receive | What happens | What you give away |
|---|---|---|
| **My own** | The same Pokemon comes back, evolved if trading does that, with its item, letter, nickname and trainer. Its friendship becomes the game's starting value, as in any trade | Nothing |
| **Created** | You make any of the 251 in the menu | Gone from the game. A safety copy is on the SD card |
| **From file** | You choose a `.pk2` file on the SD card | Gone from the game. A safety copy is on the SD card |

## Using it

1. Start Pokemon Crystal. Have at least two Pokemon that can battle, to be safe. You must have given Professor Elm the Mystery Egg.
2. Open Settings > Wi-Fi & USB > **Trade partner**. Choose what **You receive**, and for Created or From file open **Pokemon** and choose one. Turn **Partner** on. It shows `Starting`, then `Waiting`.
3. Close the menu. Upstairs in a Pokemon Center, talk to the trade attendant (the left one), let the game save and go in.
4. Use the trade machine, pick a Pokemon to give away, pick the one you want and say yes. To stop, choose Cancel and leave the room.
5. After the last trade wait until the game has saved, then a few seconds more for the SD card, before you switch off.
6. Turn the partner off. It is also off after every power-on.

**My own takes two goes at the machine.** The first time you see a Ditto: the partner is copying your party, and refuses any trade. Choose Cancel and use the machine again. Now you see your own party. Pick the **same Pokemon on both sides**; for anything else the partner says no. After a trade you can go on with the next one.

**Created and From file give each choice once.** If you go on without choosing again, you see the Ditto and the partner refuses. Choose the next one, then Cancel and use the machine again. Opening the creator and leaving it is enough to get the same one again.

### Creating a Pokemon

Pokemon, level, held item, shiny, stats, trainer and four moves.

- **Level** starts at the lowest at which it can exist, never below 5. Hold Left or Right to go faster.
- **Item:** the five that matter for trading. A Pokemon that evolves when traded does so on arrival; an Everstone stops that.
- **Stats** are what it was born with. A shiny one can't have the best.
- **Trainer:** You makes it obey whatever your badges. It is available once a game has been at the trade machine with the partner on.
- **Moves:** only sets it can really have together in Crystal, by level, evolution, TM, HM and the move tutor. Choosing one shortens the lists of the others. Egg moves and event moves are left out.
- Your choices in the creator are forgotten when you switch off.

Lowest levels for those you can't breed, or can't get at all in English Crystal, come from where and how the games, or an event by Nintendo, gave them. `mcu/tools/trade_data.py` names the source for each.

### Files

Put `.pk2` files in `CHROMAGIC/TRADES` on the SD card: 73 bytes, the international form, with battle stats in them. Files that hold a letter, or whose contents could upset the game, are not listed; the page shows how many. A list shows up to 300.

**Safety copies** go to `CHROMAGIC/TRADES/GIVEN`, and are in the same list, so what you gave away can come back. The copy is written and read back before the trade is agreed. If that fails there is no trade. A file can't hold a letter: take mail off first, or turn Safety copy off.

### What the page shows

| Partner shows | Meaning |
|---|---|
| Starting | It is asking the Game Boy core for its link port |
| Waiting | For a game to look for a friend |
| Connected, In the room, Exchanging, Choosing | Where the trade is |
| Copied. Go again. | My own: the party is copied. Cancel, and use the machine again |
| Go again | The Pokemon or the trainer is not the one it knew. It does now. Cancel, and use the machine again |
| Can't read party | It could not make a safe copy. Cancel, and use the machine again |
| Choose first | Nothing is chosen, or it has been given. Choose, Cancel, and use the machine again |
| Mail on it | The safety copy can't hold a letter |
| Not traded | The safety copy could not be saved. Check the SD card |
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
| `mcu/components/trade/trade_deal.c` | What is offered, and whether the partner says yes |
| `mcu/components/trade/trade_make.c` | Creates a Pokemon; which moves fit together |
| `mcu/components/trade/trade_data.c` | The facts about species and moves, made by `mcu/tools/trade_data.py`. Without this one file the firmware still builds, and Created is gone |
| `mcu/components/trade/trade_pk2.c` | `.pk2` files and their checks |
| `mcu/main/trade_files.c`, `trade_files_core.c` | The folder on the SD card, the list and the safety copy |
| `mcu/components/osd/system/trade_choice.c`, `screens/trade_ui.c` | The choice; the creator and the lists |
| `mcu/main/trade_partner.c` | The ESP32 task. Memory for the trade is taken only while it is on |
| `mcu/main/link_port.c` | One user of the port at a time: the wireless link or the partner |
| `mcu/components/osd/system/trade_mode.c` | The Partner row |

Your trainer name and ID are kept in the ESP32's settings for **Trainer: You**. They stay on the device, and are also in an installer backup of it.

With the partner off the bridge is off, and the port is the physical one. The full design, with its safety rules, is in [the design document](superpowers/specs/2026-12-31-trade-partner-design.md).

Console: `tradepartner [on|off]` prints its state, the trades made, how long the last exchange of parties took, and messages lost.

## Build it

As in [Build and test](building.md), with ESP-IDF v5.3 activated, from the repository root:

```sh
bash mcu/tools/build_wifi.sh
```

It builds the firmware, runs the host tests and never touches a device. The result is `mcu/build-wifi/halcyon-<version>-mcu.bin`. To tell a test build from the release in Settings > About, first change `CONFIG_APP_PROJECT_VER` in `mcu/sdkconfig.wifi.defaults`, for example to `halcyon-1.5.0-trade2`, and do not commit that.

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
3. **My own, look:** with You receive on My own, go into the room and use the machine. You see a Ditto and the row says Copied. Go again. Cancel, use the machine again: you see your own party.
4. **My own, wrong one:** pick two different Pokemon. The partner says no and your party is unchanged.
5. **My own, trade:** pick the same Pokemon on both sides, if you can one that evolves when traded (Kadabra, Machoke, Graveler, Haunter). It comes back, evolved.
6. **Keeps:** wait, switch off and on, start the game with **Game save**: it is still there.
7. **Created:** turn the partner on, choose Created and make one, for example a shiny Haunter with two moves changed. Trade away one you don't need. Check level, moves, item and colours in the game.
8. **Once only:** trade again without choosing. You see a Ditto and the row says Choose first.
9. **Trainer:** create one with Trainer: You. In the game its trainer name and ID are yours.
10. **From file:** choose From file and take back the Pokemon you gave away in test 7. It is the same one.
11. **Mail:** with Safety copy on, try to give away a Pokemon holding mail. The partner says no.
12. **Turn off in the trade menu:** the row says Turning off. Choose Cancel in the game. It goes to Off and the game carries on.
13. **A game from a cartridge,** only if its save does not matter.

## Tests

- Host tests (`mcu/tests/host`): `trade_wire`, `trade_link_0` to `3`, `trade_session` (over a model of the bridge, turned off at every moment, and every way to receive), `trade_make` (the move rules for all 251 against a separate, slower search), `trade_pk2`, `trade_files`, `link_port`, and the page in `ui_settings`.
- `mcu/tests/trade_harness/`: the library against the real game in an emulator. It has its own copy of the bridge, and does not run `trade_session.c` or the ESP32 code.
