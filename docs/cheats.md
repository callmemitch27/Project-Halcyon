# Cheats

The **Cheats** screen applies per-game cheat packs, prepared separately, to **SD games**: Game Genie codes for Game Boy, Game Boy Color, Game Gear and NES, GameShark / Action Replay codes for Game Boy and Game Boy Color, and Action Replay codes for Game Gear.

In Games, choose a game and press **Select**. While a game runs, the quick menu's **Cheats** opens the running game's list. Up and Down move (hold to repeat), **A** turns a cheat on or off, and **B** goes back to the same game. The first row turns all of them off for that game. The selected cheat shows its whole name; a very long one scrolls. The note under the list counts how many are on, from the next start of the game.

Beside the selected game, **Cheats** means a readable cheat pack is on the card and **Cheats on** that at least one is chosen for the next start. That is read in the background from the pack's header and the saved settings, without reading the game; the full match with the game is checked when the list opens and when the game starts.

Launch the game again to apply changes. Automatic last-game startup uses the same selections. This is a restart, not a live toggle or a save-state resume. Turning a cheat off does not reverse changes already recorded in a normal game save. Physical cartridge games are unaffected.

All cheats default off. Selections are stored in MCU NVS settings per ROM CRC, with ROM size and cheat-pack checksum binding. Changing a pack defaults its selections off, preventing old selection indices from enabling different codes. No browsing writes or repeated writes for unchanged settings occur. Toggle settings are committed only after the pack read and SD cleanup succeed. NVS/SD errors are displayed rather than reported as successful toggles.

## Database source

No database or prebuilt cheat packs are bundled in this repository. Generate packs for your own ROMs using the compiler below. A missing match displays **NO CHEATS FOR THIS GAME**; coverage depends on your exact games and revisions.

The preparation workflow uses [libretro/libretro-database](https://github.com/libretro/libretro-database), revision `6099988fec4c52a4a7294a619795f4b983cf6bb1`. The compiler copies its license and writes attribution into the output directory; keep those files with any generated packs. Packs contain descriptions and sparse patches, not complete ROMs, saves, box art, or video.

The compiler uses exact normalized titles, region sets and revision tags from explicitly labeled Game Genie, GameShark and Action Replay files. It ignores only hardware-description tags (SGB Enhanced, GB Compatible, Rumble Version). It does not guess matches between USA/Europe/World releases or between revisions. It checks comparison bytes against the supplied ROM and binds the output to the ROM's size and full CRC32. This prevents applying a generated pack to a different ROM; it does not prove that every community-authored cheat works. Actual gameplay testing remains necessary.

**NES** packs use the NES core's own Game Genie engine (MiSTer's CODES, 16 codes per launch), like a real Game Genie: every CPU read of the code's address ($8000-$FFFF) is replaced, in any bank, and eight-letter codes only when the original byte matches their compare byte. Six- and eight-letter codes are supported (several per option, joined with +). The compiler checks that an eight-letter code's compare byte occurs at that address in the ROM's PRG (in some 8 KiB bank) and rejects the option otherwise. NES packs are CMCH version 3 and only load for `.nes` games; Game Gear packs (version 2) use the same kind of engine with nine-digit codes.

For Game Boy, six- and nine-digit Game Genie ROM codes are supported. Grouped codes remain one toggle. Each option is compiled to physical ROM byte patches; comparison-byte checks, header protection and bank mapping checks run during preparation. Codes needing live on/off switching, unsupported formats/mappers, large or multicart MBC1 arrangements, and ambiguous MBC5 bank-zero aliases are excluded. These exclusions are recorded in the preparation report.

**GameShark / Action Replay** (Game Boy and Game Boy Color; the same Datel code format, `TTVVLLHH`) keep a value at a RAM address while the game runs. They go to the Game Boy core's cheat engine, which replaces every CPU read of that address: up to **8 codes per launch** in all (the core has room for no more), counted across every enabled option. Type `01` codes and Game Boy Color work-RAM codes (`9x`) are supported; work-RAM codes for banks 2-7 at $D000-$DFFF are excluded, because the engine can't tell the banks apart. Codes whose value is a placeholder for you to choose (`01??...`, `XX`) are excluded. A code only reads as the value; some community codes (for example big jumps) can make a game hard to play.

**Game Gear Action Replay** codes (`00AA-AAVV`, RAM from $C000) go to the Game Gear core's engine with the Game Genie codes, without a compare byte, within its 32-code table.

## Install data

The easy way: the installer's SD card library. **GET CHEATS** builds a pack for every GB, GBC, GG and NES game on the card that the database lists, with the same converter as below (`installer/cheat_packs.py` calls `mcu/tools/prepare_cheats.py`), and **ADD GAMES** builds packs for the games it adds. The installer bundles only the list of cht file names at the database revision below (`installer/assets/cheat_files.json`; `python cheat_packs.py --make-index` rebuilds it), matches games to it with the same exact rules, downloads just the matching cht files and the license from GitHub, and writes `LICENSE.txt` and `ATTRIBUTION.txt` to `CHROMAGIC/CHEATS`. Only matched games are read from the card. Existing packs are kept unless REPLACE is ticked. A pack is written only when every cht file for the game downloaded.

To do it by hand: after building packs below, copy the generated **CHEATS** folder into the SD card's existing **CHROMAGIC** folder. Keep the matching directory tree, for example:

```
CHROMAGIC/BACKUPS/GB/S-Z/Super Mario Land (World).gb
CHROMAGIC/CHEATS/GB/S-Z/Super Mario Land (World).gb.cmc
```

Firmware alone does not include the database. Existing games, artwork and previews need no changes.

## Build packs for your library

Use an empty staging destination outside this repository. Obtain the database revision above and provide your own ROM collection. The database path must contain `LICENSE` and `cht/`; the ROM root must contain `GB/`, `GBC/`, `GG/` and/or `NES/` subfolders. For NES packs the database needs `cht/Nintendo - Nintendo Entertainment System`. Create the output folder first, including when no games match:

```sh
mkdir -p /path/to/staging/CHROMAGIC/CHEATS
python3 mcu/tools/prepare_cheats.py \
  --rom-root /path/to/CHROMAGIC/BACKUPS \
  --database /path/to/libretro-database \
  --output /path/to/staging/CHROMAGIC/CHEATS \
  --report /path/to/staging/cheat-report.json
```

The report lists exact source files, ROM and pack SHA-256 hashes, exclusions, and coverage. Keep this personal library report private; it is not needed on the SD card or in the public repository. Retain the database attribution/license with redistributions. CRC32 is an integrity/identity check, not a cryptographic signature; install packs from a trusted source.

## Implementation and validation

The background browser worker serializes cheat reads with cover/video requests and closes the preview stream before mounting the SD card. UI snapshots own their text; no LVGL work runs on the SD worker. Only three descriptions are held in the UI. Packs allow up to 2,048 options; a launch allows up to 512 physical byte patches, 8 Game Boy RAM codes, 32 Game Gear codes or 16 NES codes. Conflicting enabled replacements are rejected before saving selections.

Before changing the running game, the loader validates the selected pack and full ROM CRC and prepares a bounded patch plan. It patches transfer buffers while uploading to PSRAM; it never modifies the original ROM file or FPGA. It checks original bytes before changing each block. ROM checksum diagnostics continue to use original, unpatched bytes. Boot/header bytes are protected.

The 24-test host suite covers the compiler's known decoding vectors, bank comparison and ambiguity rejection, revision/region matching, live-toggle filtering, binary integrity, corrupted settings, persistence, conflicts, failed commits/unmounts, loader patching with unchanged source files, asynchronous worker cancellation, menu routing and rendering, and the real Select-button receive/edge path. Host tests do not establish every cheat's gameplay behavior.

An on-device art25 check confirmed the selector opens and **Invincible**
works in **Super Mario Land (World)**. The loader console confirms one ROM patch
and successful gameplay startup. This does not verify other database entries.
