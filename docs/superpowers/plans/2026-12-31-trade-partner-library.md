# Trade Partner, Milestone 1 (library) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A portable C library that plays the other end of the link cable in Pokemon Crystal's Trade Center, tested against a model of the game.

**Architecture:** `trade_wire.c` holds a party as data, checks it, and turns it into the four blocks the game exchanges and back. `trade_link.c` is the clock side of the cable: it decides the next byte from what the game last sent, and asks the host which party to show, which slot to offer and whether to go through with a trade. Neither knows about the ESP32, the FPGA, files or menus.

**Tech Stack:** C99, CMake/ctest host tests (each also builds with one `gcc` line).

**Spec:** `docs/superpowers/specs/2026-12-31-trade-partner-design.md`

**Later milestones** get a plan each, after the owner's review of the one before: 2 desktop harness, 3 ESP32 bridge, 4 My own, 5a files and safety copy, 5b species data and move rules, 5c creator.

## Global Constraints

- Portable C99: no ESP-IDF, no allocation, no file access.
- Never commit ROMs, saves, `.pk2` files, personal data, local paths or session notes. Test Pokemon are made up in code.
- Values come from pret/pokecrystal `cd787f9`, used as facts. No code is copied from it.
- No em dashes in code, docs or commits. A `CHANGES.md` line for the change.
- Results are host-test results only. Nothing here has run in an emulator or on a Chromatic.
- Push only to the work branch. No pull request.

## Review Focus

1. The player picks slot 3 (`72`) and the last answer is still in the game's receive byte at the confirm step, where `72` means yes: the game must not see an answer the partner did not give. (Task 2)
2. A name with leftover bytes after its end, one of them `FE`: the game drops `FE`, which would shift the whole party. The names must arrive intact. (Task 1)
3. Mew or Celebi: the game repeats its last check until both sides match. The trade must finish. (Task 2)
4. The game is reset after the partner said yes: the partner must not stay on "Finishing" for ever. It is ready again when the game next looks for a friend. (Task 3)
5. A busy ESP32: slow, uneven byte times and pauses of 100 ms must not lose step. (Task 3)

## Decisions

- Neutral byte `00`, for polling and for transfers the game starts.
- A step's answer is sent until the game sends `00` (it has moved on), then neutral again. **A slot or a refusal is sent once only**, then neutral after 50 ms. The game reads and clears it while it waits, so nothing that means "yes" is left behind if the ESP32 stops right there (found in review).
- A gap of 400 ms inside a block means step is lost: after about 1 s the game goes on by itself with a party that is not the one sent.
- A lost message is noticed in under 0.7 s, by taking the byte back: the bridge confirms that only if the byte was still standing. The partner then goes neutral. Most answers can be given again. A slot or a refusal can not, because the game may be at its last question by then, so every pick is refused until the player cancels (`doubt`).
- The check byte is answered with whatever the game sent, so the two always match.
- Three transfers of `01` started by the game, with none of its own steps in between, mean it is looking for a friend again: go back to waiting. This is the only way out after "yes" other than finishing.
- Off is immediate wherever the game times out by itself. While both parties are on screen the game waits without limit, so the partner refuses trades and lets go only when the player picks Cancel.
- A party that fails the check is never sent. The placeholder (one level 5 Ditto) goes instead and every trade is refused.
- The level against experience check needs the species data, so it comes with Milestone 5b.
- Waits: 8 ms between bytes outside a block, none inside; a byte not taken for 0.4 s is taken back and offered again; 3 s without the game taking any, or without the start of a block, ends the round.

---

### Task 1: Party data and wire format

**Files:**
- Create: `mcu/components/trade/trade_wire.h`, `mcu/components/trade/trade_wire.c`, `mcu/components/trade/CMakeLists.txt`
- Modify: `mcu/tests/host/CMakeLists.txt`
- Test: `mcu/tests/host/trade_wire_test.c`

**Interfaces (produces):**

```c
typedef struct { uint8_t listed, data[48], ot[11], nick[11], mail[47]; } TradeMon_t; // listed: species, or 0xFD for an egg
typedef struct { uint8_t name[11], id[2], count; TradeMon_t mon[6]; } TradeParty_t;
typedef struct { uint8_t party[450], patch[200], mail[390]; } TradeWire_t;
TradeCheck_t TradeMon_Check(const TradeMon_t *m);
TradeCheck_t TradeParty_Check(const TradeParty_t *p);   // kTradeCheck_Ok = 0
bool TradeMon_HoldsMail(const TradeMon_t *m);
void TradeParty_Placeholder(TradeParty_t *p);
bool TradeWire_Encode(const TradeParty_t *p, TradeWire_t *w);        // false: check failed or too many FE
bool TradeWire_Decode(const TradeWire_t *w, TradeParty_t *p);        // false: framing wrong
```

- [x] **Step 1: Failing tests.** Round trip of a party of 1 and of 6; layout offsets (`party[17]` count, `party[25]` ID, `party[27]` first Pokemon); `FE` at patch offsets 1 and 252 of the first part, 1 and 38 of the second; no `FE` anywhere in the blocks; one extra leading `FD` and an inserted `FE` still decode; name leftovers cleaned; mail text with `FE`; mail details with `FE`; mail zeroed when the item is not mail; a patch offset past the end is refused; each check rule fails on its own; the placeholder passes.
- [x] **Step 2:** Build with empty functions; the assertions fail.
- [x] **Step 3:** Implement. Patch lists start at offset 10 and cover ID plus the six Pokemon (290 bytes, split 252 + 38).
- [x] **Step 4:** `trade_wire: all checks passed`, also with `-fsanitize=address,undefined`.
- [x] **Step 5:** Commit.

### Task 2: The link, from finding the game to a finished trade

**Files:**
- Create: `mcu/components/trade/trade_link.h`, `mcu/components/trade/trade_link.c`, `mcu/tests/host/trade_model_game.h`
- Test: `mcu/tests/host/trade_link_test.c`

**Interfaces (produces):**

```c
typedef struct {
    void *ctx;
    void (*offer)(void *ctx, uint8_t byte);
    void (*withdraw)(void *ctx);
    void (*master_reply)(void *ctx, uint8_t byte);
    bool (*next_party)(void *ctx, TradeParty_t *out);                    // false: nothing to offer
    void (*received)(void *ctx, const TradeParty_t *game);               // NULL: it could not be read
    uint8_t (*choose)(void *ctx, uint8_t game_slot);                     // 0-5, or kTradeSlot_Refuse
    TradeAnswer_t (*approve)(void *ctx, uint8_t game_slot, uint8_t my_slot); // Yes, No, Later
    void (*traded)(void *ctx, uint8_t game_slot, uint8_t my_slot);
} TradeLinkHost_t;
void TradeLink_Init(TradeLink_t *t, const TradeLinkHost_t *host);
void TradeLink_Start(TradeLink_t *t, uint32_t now_ms);
void TradeLink_OnTaken(TradeLink_t *t, uint8_t game_byte, uint32_t now_ms);
void TradeLink_OnWithdrawn(TradeLink_t *t, uint32_t now_ms);
void TradeLink_OnMaster(TradeLink_t *t, uint8_t game_byte, uint32_t now_ms);
void TradeLink_Poll(TradeLink_t *t, uint32_t now_ms);
void TradeLink_Approve(TradeLink_t *t, bool yes);
void TradeLink_Stop(TradeLink_t *t, uint32_t now_ms);
TradeLinkState_t TradeLink_State(const TradeLink_t *t);
```

The model game is ordinary blocking code. Each step of its time moves the simulated bridge, which calls the library. It reproduces, from the disassembly's behaviour: the double-buffered interrupt (a byte queued now goes out one transfer later, `FE` if none is queued), the receive byte that keeps its last value between steps, the search for a friend with its short listening window and transfers it starts itself, the preamble rules of each block, the 10 + 10 frames after each answer, and its time limits.

- [x] **Step 1: Failing tests.** Connect; attendant and room checks; both parties arrive intact on both sides; a full trade leaves the game with the offered Pokemon last and its own gone; a second trade follows by itself; picks of slots 1 to 6 against offers of slots 1 to 6 (Review Focus 1); Mew and Celebi (Review Focus 3); approval answered 5 s later.
- [x] **Step 2:** Run with empty functions: the game never finds a friend.
- [x] **Step 3:** Implement.
- [x] **Step 4:** `trade_link: all checks passed`.
- [x] **Step 5:** Commit.

### Task 3: Cancels, time limits and lost step

**Files:** Modify `trade_link.c`; test `trade_link_test.c`.

- [x] **Step 1: Failing tests.** The player cancels at the menu and uses the console again; the player refuses at the confirm step; the game refuses the trade itself; the partner refuses the slot and at confirm; the wrong room and the Time Capsule; a game reset at every step, then a full trade (Review Focus 4); Off at every step (never between "yes" and the check byte, and the game is never left hanging); a lost byte inside a block ends in `kTradeLink_Lost` and never in a trade; no withdrawal is ever sent inside a block; after "yes" a lost message or a busy game never makes the partner give up; the game never trades without an approval, whatever is lost; an invalid party is replaced and refused; random byte times and 100 ms pauses over many runs (Review Focus 5).
- [x] **Step 2:** Run and see them fail. **Step 3:** Implement. **Step 4:** All pass, also with sanitizers. **Step 5:** Commit.

### Task 4: Ignore rules, change log, full check

- [x] `.gitignore` gains `*.pk2`, `*.srm`, `*.ss[0-9]`, `*.state`, `*.sna`, `/roms/`; check each with `git check-ignore`, and that no tracked file is newly ignored.
- [x] `CHANGES.md` entry. Host tests registered in CMake.
- [x] Run the repository's host tests as far as this machine allows, and report what could not run.
- [x] One fresh reviewer reads the whole branch. Fix, commit, push, stop for the owner's review.
