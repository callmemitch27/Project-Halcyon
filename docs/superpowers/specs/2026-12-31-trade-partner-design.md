# Trade partner (design)

**Status:** approved by the owner on 2026-12-31. Milestone 1 (the library) is built and passes host tests against a model of the game. Milestone 2 (the harness) is built, and all ten of its scenarios pass with English Crystal 1.1 in an emulator; 1.0 has not been run. Milestone 3 (the ESP32 side and the menu page) passes host tests, and its first tests on one Chromatic passed on 2027-01-01 (Crystal 1.1 from the SD card; `docs/trade-partner.md` lists what was and was not tried). Milestones 4 and 5 are built together, at the owner's request, and pass host tests and the harness with the homebrew stand-in; they have not run with the real game or on a Chromatic.

## Why

Some Pokemon in Pokemon Crystal evolve only when traded, and a trade needs two consoles. The trade partner lets one Chromatic do it alone: the ESP32 plays the other end of the link cable, and the game sees an ordinary Gen 2 partner in the Trade Center. There is no second Game Boy core and no second ROM.

**Goals**

- Evolve your own trade-only Pokemon, including those that need a held item.
- Receive a Pokemon you describe in a menu: species, level, item, shininess, stats, trainer and moves.
- Receive a Pokemon from a `.pk2` file.
- Never harm a save. When anything is wrong, the partner cancels.

**Not in scope**

- Trading with another person over Wi-Fi (but the protocol library must not block it).
- Gold, Silver and Gen 1 games (later), non-English Crystal, and battles.
- Egg moves, and moves that come only from Gen 1 games or events (later, see Legitimate moves).

**This has failed if** it can duplicate or lose a Pokemon without the player choosing that, offers an impossible move set, or changes how a real link cable behaves while it is off.

## What you see

Settings > Wi-Fi & USB > **Trade partner**:

```
 TRADE PARTNER
 Partner        Waiting
 You receive    Created
 Pokemon        Haunter  >
 Safety copy    On
```

- **Partner**: Off, or what it is doing. It is off at every power-on and is never saved.
- **You receive**: `My own`, `Created` or `From file`. Saved.
- **Pokemon**: opens the creator or the file list. Greyed out for `My own`.
- **Safety copy**: saves the Pokemon you give away as a `.pk2` first. Saved, on by default, not used for `My own`.

The page opens with one line of help: "Back up your save first." It cannot be turned on while the wireless link or Wi-Fi Files is on, or while a core other than the Game Boy core is loaded, and those two cannot be turned on while it is.

Opening the menu is **not** assumed to pause the game. No code that pauses it was found, although the README says it does. The design works either way.

### My own

You trade a Pokemon and get the same one back, evolved if it can evolve.

1. Turn the partner on, talk to the Trade Center attendant and go in.
2. **First round.** Use the console. The partner shows a placeholder party of one, copies your party and refuses every trade. Choose Cancel. The status row says `Copied. Go again.`
3. **Second round.** Use the console again. There is no need to leave the room: the game exchanges both parties each time the console is used. The partner now shows the copy of your party. Pick a Pokemon to trade. The partner waits for your pick, then offers the same slot.

Every round refreshes the copy, so if your party changed, one more round is enough.

After a trade the game exchanges both parties again by itself. The partner predicts your new party (the traded Pokemon removed, the received one added last), so the others can be traded without another round.

### Created

One round is enough. You trade away any Pokemon and receive the one you made.

```
 CREATE                    MOVES
 Pokemon     Haunter >     1  Hypnosis     >
 Level            25       2  Lick         >
 Item      Everstone       3  Night Shade  >
 Shiny           Yes       4  Shadow Ball  >
 Stats        Random
 Trainer         You
 Moves             4 >
```

The list for one move shows where each comes from: `Mean Look  Lv 13`, `Psychic  TM`.

| Row | Choices |
|---|---|
| Pokemon | 251, by Pokedex number, with fast scrolling |
| Level | The species' lowest obtainable level (never below 5) to 100 |
| Item | None, Everstone, King's Rock, Metal Coat, Dragon Scale, Up-Grade |
| Shiny | No, Yes |
| Stats | Average, Random, Best. Shiny fixes some of these values, so Best and Shiny exclude each other |
| Trainer | Halcyon, You |
| Moves | Four slots on their own page. Only moves that fit together. At least one move |

- If it would evolve on arrival, the menu says so: "Evolves when received. Give it an Everstone to stop that."
- **Trainer: You** uses your trainer name and ID, so it obeys whatever your badges. The partner learns these in any round and remembers them. Until then the choice is greyed out: "Use the trade console once first." If the game that connects has a different trainer, the partner refuses, remembers the new one and asks you to go again.
- Friendship is always the game's starting value after a trade. The game sets this, in every mode.

### From file

A list of the `.pk2` files in `CHROMAGIC/TRADES` and its `GIVEN` folder on the SD card (or the internal store), ordered by Pokedex number: `#093 HAUNTER Lv 25`, using the nickname in the file. Files that fail validation are not listed; the page shows how many were skipped.

### Trading several in a row (Created and From file)

A choice is used once. After a trade the game loads both parties again, so the next one must be chosen during the trade animation. If it is not, the partner shows the placeholder, refuses trades, and says `Choose, then go again`. Cancel and use the console again. Changing the choice at any other time applies from the next exchange, never to a party already on screen.

## Safety rules

The game writes its save during a trade, so these rules matter most.

1. **Validate before confirming.** At the confirm step the game treats every answer except "cancel" as "yes". The partner sends "yes" only after every check below has passed, and otherwise sends cancel.
2. **My own never clones or loses.** The offered Pokemon must match the one in the picked slot in the party the game *just* sent: its data, original trainer, nickname, and mail if it holds any. If not, the partner refuses.
3. **Safety copy first.** In the other modes, with Safety copy on, the file is written, closed, read back and compared before the partner confirms. If that fails, it refuses: `Couldn't save a copy`. The game waits without a time limit at this step.
4. **Mail.** A `.pk2` has no room for a letter. With Safety copy on, a Pokemon holding mail is refused: `Take the mail off first`. The partner never offers mail in Created or From file. In My own, mail travels with its Pokemon.
5. **Turning off is a cancel.** Off during a round makes the partner cancel at the next step that allows it, then release the port.
6. **After "yes" there is no way back.** The game has already changed the party in memory, and moved mail in the save, before it saves. From the partner's "yes" until the game has its check byte there is no timeout, no cancel and no turning off. The row shows `Finishing`, however long the player takes over evolution and move prompts. If the ESP32 itself restarts there, the game waits for ever and must be switched off, as with a cable pulled at that moment: the party goes back to the last save, but mail may be out of place.
7. **A stalled game is not confirmed for.** Before "yes", loss of step, a reset or a timeout means no trade. The partner never guesses.
8. **Your last usable Pokemon.** The game refuses the trade only if you would be left with none able to battle, and it counts the one you receive. So a party of one healthy Pokemon works.

Switching the console off while the game saves is as risky as in any trade. The guide says to back up the save first and how.

## Approaches

| Approach | Trade-off |
|---|---|
| **A. New partner library over the existing link bridge (chosen)** | No FPGA change. Small. The bridge already serves the wireless link |
| B. A new FPGA mux and FIFO | Duplicates the bridge. The cores have 19 and 5 free logic blocks of 11,520 |
| C. A second Game Boy core running a second game | Does not fit, and needs a second ROM |

For My own, a **live echo** (returning the game's bytes as they arrive) would need one round. A rough model suggests it could work for the data blocks at a delay of one or two bytes, but it cannot validate anything before sending. Two passes is the owner's stated default.

For receiving, the owner chose creating Pokemon on the Chromatic over supplying 251 files.

## How it is built

```
 game <-> link.v (FPGA) <-> UART <-> link port owner <-> trade_partner.c <-> partner library
                                          |                    |
                                     wifi_link.c         creator / .pk2 files
```

| Part | Where | Job |
|---|---|---|
| Partner library | `mcu/components/trade/` | Portable C99. No ESP-IDF, no allocation, no file access |
| Creator and rules | same component, separate files | Builds a Pokemon, computes stats, decides which moves fit |
| Species data | same component, **one file of its own** | The only file with Pokemon data |
| ESP32 wrapper | `mcu/main/trade_partner.c` | Task, clock, FPGA commands, files, status |
| Port owner | `mcu/main/` | Decides whether the wireless link or the partner has the bridge |
| Menu | `mcu/components/osd/` | The page, creator and lists |
| Desktop harness | `mcu/tests/trade_harness/` | Runs the library against an emulator |

The **port owner** is needed because `WifiLink_OnFpgaEvent` today switches the bridge off whenever an event arrives while the wireless link is off. It must keep doing that when neither feature is on.

If the species data file is left out of the build, `Created` disappears and the other two modes still work.

### Library interface

Roughly: *a byte came in; what is the next byte out; time has passed*. The host supplies callbacks to offer a byte, withdraw it, answer a transfer the game started, and approve a trade. Approval may be answered later, which is how the safety copy is written while the game waits. Names and exact types are the builder's.

The library takes the partner's party as data. A later wireless trade can feed it a party from the network.

### Link behaviour

- **The partner is the clock.** It offers `0x01`, which makes the game the externally clocked side, and accepts the connection only if the byte shifted out was `0x02`.
- One byte is outstanding at a time. The next is offered only when the last one is reported done.
- The game also starts transfers itself: about once a frame while it looks for a partner, and again when leaving. The partner answers at once with a neutral byte, never `0x01` or `0x02`. These can cross the partner's own `0x01` offer, and the tests must cover that.
- Outside a data block, an offer the game does not take is withdrawn after a timeout. **Inside a block it is never withdrawn**, because a withdrawal can race with a completed byte and lose step.
- A message between the FPGA and the ESP32 can be lost. Outside a block the partner notices, because taking a byte back is confirmed only if the byte was still standing, and carries on. It never repeats a slot or a refusal, and sends each only once: the game may already be at its last question, where every value but "refuse" means yes. It then refuses trades until the player cancels.
- The game has no cancel inside a block, goes on by itself after about a second without a byte, and does not check the party it is sent. A gap of 0.4 s there counts as lost step. So the partner keeps clocking without gaps, and never sends a partial or unchecked party. If step is lost anyway (a corrupted UART message), it stops and the row says `Restart the game`. Nothing is being saved at that point, so a restart returns to the save the game made at the attendant or after the last trade.
- Estimated about 4 ms per byte and 4 seconds per full exchange. Unmeasured.

### States

Waiting > connected > (the game asks to save) > attendant check > room check > in the room.

Then, for each use of the console: link check > random numbers > party > patch lists > mail > choosing > confirming > animation > check byte > saving, and back to the link check. Cancel returns to *in the room*, where the player may use the console again or leave.

Every state from which the game can be cancelled has a cancel path. Every state has a timeout, except where the game waits without limit and after "yes" (rule 6). A room other than the Trade Center is refused.

### Protocol facts

Read from pret/pokecrystal at `cd787f9` and used as facts; no code is copied.

| Item | Value |
|---|---|
| Random numbers | 17 bytes: 7 x `FD`, 10 values below `FD` |
| Party block | 450 bytes: 6 x `FD`, name 11, count 1, species 6, end 1, ID 2, 6 x 48 data, 6 x 11 trainers, 6 x 11 nicknames, 3 padding |
| Patch lists | 200 bytes: 3 x `FD`, 7 x `00`, then two lists of 1-based offsets, each ended by `FF`, the second starting at +252. They cover the ID and the six Pokemon |
| Mail | 390 bytes: 5 x `20`, 6 x 33 message, 6 x 14 details, 103 patch bytes |
| Reserved bytes | `FE` means no data. In the party it is sent as `FF` and patched; in mail text it is sent as `21` |
| Attendant check | `61`: value `1`, sent with the `60` prefix because no room is set yet. A value of 0 would mean a Gen 1 partner |
| Room check | `D0` + room; Trade Center is `D1` |
| Trade Center steps | `70` + value: `5` then `6` link check, 0 to 5 slot, `F` cancel, `1` refuse, `2` accept |
| After a trade | `0`, or `1` if either Pokemon is Mew, else `2` if either is Celebi. For 1 and 2 the game repeats until both sides match. It compares the received Pokemon *after* evolution |

The repository's wiki page is wrong or silent on three points, and the disassembly is followed: the order inside a Pokemon's data (DVs 21-22, PP 23-26, happiness 27, Pokerus 28, caught data 29-30), the party block size (450, not 453), and the `F` cancel value.

### Validation of everything sent

Count 1 to 6; list and data species agree, or the entry is an egg; species 1 to 251; level 1 to 100 and consistent with experience (skipped if the species data file is left out); known moves, no duplicates, at least one; a known item; names ended correctly and in the English character set; current HP not above maximum; stats not zero.

A `.pk2` must also be exactly 73 bytes (the international form) with a count of 1. The stats in the file are used as they are, so a file without them is refused: `No stats in file`. Files holding mail are refused. The move rules below are **not** applied to files: they would reject genuine Pokemon with egg or event moves, including your own safety copies.

## Legitimate moves

The menu offers only sets that a real path in Crystal can produce. The rules:

- **Start.** The first form in the family, hatched at level 5 with the last four moves it learns by then. Species that cannot be bred start from a record of where they are caught: level and starting moves.
- **Levelling.** At each level after that it may learn the moves listed for exactly that level, for the form it has then.
- **Evolving.** It may evolve at any level the method allows, including later than the earliest. On evolving it may learn moves listed for the new form at exactly that level. Moves the new form lists for lower levels are missed.
- **TM, HM and move tutor.** At any point, by any form that can use them.
- **Forgetting.** Any move can be replaced or deleted. The game has a Move Deleter.

A set is allowed if at least one choice of evolution levels gives every move in it. After each choice the list is filtered again, so a move that no longer fits is not shown. Changing species or level resets the moves to the default: the last four learned on the earliest possible path, or on evolving at the chosen level for stones, trades and friendship.

This leaves out some legitimate sets, on purpose: egg moves, Gen 1 and event moves, moves only a wild-caught evolved form would know, and levels below 5.

**Species you cannot normally get in English Crystal** (Articuno, Zapdos, Moltres, Mewtwo, Mew, Celebi) are offered too, since the owner asked for all 251. Their moves follow the same rules from a start record: the level and moves they are caught with in Gen 1, or in Crystal's own event for Celebi. For the five from Gen 1, those starting moves are the one exception to leaving out Gen 1 moves. A record needs a named published source; without one, that species is not offered and the owner is told.

## Data in a public repository

The owner approved publishing species names, move names, base stats, growth rates, PP, evolution methods, level-up lists and TM lists. Conditions:

- One separate, removable file, estimated at 15 KB. The app slot has about 361 KB free.
- Written as facts in our own format, not copied from pokecrystal, for which no licence was found. Its source is recorded in the file.
- No artwork, sound, game text or game code. The feature is called "Trade partner".
- The docs carry the README's non-affiliation statement and add The Pokemon Company.

Never committed: ROMs, saves, `.pk2` files, personal data, local paths or session notes. `.gitignore` gains `*.pk2`, `*.srm`, save states and a local ROM folder. Test Pokemon are made up in code.

Trainer name and ID are stored only on the device. They are part of its settings, so they are also in an MCU backup.

## Milestones

Work stops after each one for the owner's review.

1. **Library.** Partner library and host tests against a model game: serialisation, patch lists (including `FE` at both ends of each part), every state, timeouts, and cancel at every stage. `.gitignore` rules.
2. **Desktop harness.** SameBoy's core (Expat licence), fetched at a pinned version and checksum and not committed. It runs as a program that takes ROM and save paths, or as one web page file that the owner opens and gives the two files; the page can not connect to anything. Either works on a **copy** of the save. English Crystal 1.0 and 1.1. A full trade, cancels at each step, and a reload of the save afterwards.
3. **ESP32 bridge.** Port owner, wrapper and menu page with the placeholder partner. A test command that writes a file at the confirm step, for the owner to try with an SD game. **No FPGA change.** The existing link tests must pass, including the comparison with the bridge off. Exact build, flash and recovery steps.
4. **My own.** Two rounds, the matching rule, and all ten trade evolutions in the harness: four without an item, six with one. Everstone, mail, eggs and several trades in a row.
5. **Created and From file.** 5a: `.pk2` reading, validation, list and safety copy. 5b: species data and move rules. 5c: the creator menu.

Each milestone adds a `CHANGES.md` line. A user guide, `docs/trade-partner.md`, starts at Milestone 3.

## Testing

Results are always reported in three separate groups: **host tests**, **emulator**, **hardware**. Only the owner can do the last.

- **Move rules:** checked for all 251 species against an independent, slower search in the test code, plus hand-written impossible sets.
- **Created Pokemon:** stats compared with the game's own calculation in the harness.
- **Off state:** no bridge command other than "off" is sent, and the physical port path is unchanged.
- **Memory:** no more than 12 KB while running, including the task stack, and 6 KB more while a list is open. Free heap is recorded, including in a large library folder.

## Unverified

- Byte timing, CPU load and free heap on a real Chromatic: trades work, but no console log has been taken.
- Whether the menu pauses the game, for SD games and for cartridges.
- How long SD access at the confirm step takes, and whether it delays the trade. That it is allowed is settled from the source (Milestone 3): the game runs from PSRAM, `virtual_cart.c` already autosaves to the card while it runs, and `sd_card.c` lets one user at the card at a time. The safety copy must wait for its turn inside the game's own time limit, or cancel.
- Save states made or loaded during a trade. The guide will say not to.
- Whether `.pk2` files exported from a PC box always contain stats.
- The ESP-IDF and FPGA simulation tools are not installed in the current build environment.

## Left to the builder

File and function names, exact timeouts, status wording within the row's width, list scrolling, table format, the placeholder's species and names, and the Halcyon trainer ID.
