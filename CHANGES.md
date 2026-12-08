# Changes in Project Halcyon

Every change against the base, newest first. Base: Magic Trick `2ab9774c6d631f43ab5c763e54584b68abb9746b` (2026-12-05), itself based on ChroMagic and ModRetro's Chromatic MCU and FPGA releases. Upstream source pins are in `SOURCE_SNAPSHOT.json`.

## 2026-12-08

- **Game browser (MCU):** in a game folder, Left/Right now jump to the first game of the previous or next letter group (0-9, A to Z, #), skipping subfolders and wrapping at both ends. Before, Left/Right switched menu tabs from inside a game list. Tabs still switch at the library root, so B then Left/Right does what it used to. The hint line reads `<>:A-Z A:PLAY` (or `A:PREVIEW`). Logic in `RomBrowserScroll_JumpLetter` (`rom_browser_scroll.c`), wired in `RomBrowserUI_HandleHorizontal`. Host tests: `browser_scroll_test` (group edges, wrap, folders, empty lists) and `osd_test` (jump, root still switches tabs). Not yet run on hardware.
- **Installer:** `Target.write()` (`installer/library.py`) updates its cached folder listing after a write instead of discarding it. Over Wi-Fi, discarding it made every cover or cheat pack re-read the whole `CHROMAGIC/ART/<system>` folder from the Chromatic, which slowed down with every file and stalled the transfer about 40 covers in. Found while loading about 1,600 covers onto a real card.
- **Project:** forked as Project Halcyon. New README, ROADMAP, CONTRIBUTING and this file. Magic Trick's README moved to `docs/MAGIC_TRICK_README.md`. Magic Trick's `FUNDING.yml` removed (it pointed to the upstream author). NOTICE records the modification. No firmware changes yet.
