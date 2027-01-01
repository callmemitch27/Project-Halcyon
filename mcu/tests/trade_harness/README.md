# Trade partner harness

Runs your own copy of Pokemon Crystal in an emulator (SameBoy's core) with the Trade partner on its link port, and checks the party and the save after each of fourteen visits to the Trade Center. No game, save or emulator code is in this repository.

It says nothing about a real Chromatic: that is tested separately.

## What you need

- An unchanged ROM of **English Pokemon Crystal**, 1.0 or 1.1, from your own cartridge.
- A save (`.sav`, 32 KB or a little more) made **upstairs in a Pokemon Center**, after giving Professor Elm the Mystery Egg, with at least two Pokemon that are not eggs and have not fainted.

Both files are only read. Everything happens on copies in memory.

## The web page

```
python3 build.py web OUT_DIR
```

makes `OUT_DIR/trade-partner-test.html`. It needs [Emscripten](https://emscripten.org) (tested with 7.0.5). Open the file in a browser, choose the two files and press **Run the tests**. The page is blocked from making any connection.

## The command line

```
python3 build.py cli OUT_DIR
OUT_DIR/trade_harness ROM SAVE          # all fourteen
OUT_DIR/trade_harness ROM SAVE 1 5      # some
```

Tests 1 to 10 are the exchange itself. 11 to 14 are what the partner gives: a copy of the party, everything that evolves when traded (compared with the stats the game works out), an Everstone, and the player as its trainer. In 12 and 13 the stand-in below shows less than the real game, because it can't evolve anything.

If a test fails, the report shows the words on the game's screen, which can include names from your save.

## Testing the harness itself

`test_game/` is a homebrew program that behaves like the parts of the game the harness uses. It needs [GBDK](https://github.com/gbdk-2020/gbdk-2020) 4.3.

```
python3 build.py stand-in OUT_DIR
OUT_DIR/trade_harness --stand-in OUT_DIR/stand_in.gbc                       # all pass
STAND_IN_FAULT=1 OUT_DIR/trade_harness --stand-in OUT_DIR/stand_in.gbc 3    # must fail
```

Faults 2, 3 and 4 must make test 1 fail. To test the page with it, add `#stand-in` to its address and choose the stand-in ROM and any 32 KB file.

## Credits

SameBoy 1.0.2, Copyright (c) 2015-2025 Lior Halphon, Expat licence. `build.py` downloads it at a fixed version and checksum. Memory addresses are facts from the symbol files of pret/pokecrystal. Not affiliated with or endorsed by Nintendo, Game Freak, Creatures or The Pokemon Company.
