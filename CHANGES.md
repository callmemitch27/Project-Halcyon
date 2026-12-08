# Changes in Project Halcyon

Every change against the base, newest first. Base: Magic Trick `2ab9774c6d631f43ab5c763e54584b68abb9746b` (2026-12-05), itself based on ChroMagic and ModRetro's Chromatic MCU and FPGA releases. Upstream source pins are in `SOURCE_SNAPSHOT.json`.

## 2026-12-08

- **Installer:** `Target.write()` (`installer/library.py`) updates its cached folder listing after a write instead of discarding it. Over Wi-Fi, discarding it made every cover or cheat pack re-read the whole `CHROMAGIC/ART/<system>` folder from the Chromatic, which slowed down with every file and stalled the transfer about 40 covers in. Found while loading about 1,600 covers onto a real card.
- **Project:** forked as Project Halcyon. New README, ROADMAP, CONTRIBUTING and this file. Magic Trick's README moved to `docs/MAGIC_TRICK_README.md`. Magic Trick's `FUNDING.yml` removed (it pointed to the upstream author). NOTICE records the modification. No firmware changes yet.
