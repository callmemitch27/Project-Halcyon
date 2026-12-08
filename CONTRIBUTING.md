# Contributing to Project Halcyon

Thanks for helping.

## Hard rules

- **No ROMs, BIOS files, cover packs or video packs**, and no links to them, in issues, pull requests, discussions or commits. They are closed or removed without discussion.
- **No personal saves** from commercial games in bug reports. Describe the steps instead, or use a homebrew or test ROM.
- **GPL-3.0.** Anything you contribute is released under GPL-3.0. Code ported from other GPL projects keeps its notices and is credited in [CHANGES.md](CHANGES.md).

## Bug reports

Include:

- Halcyon version (System menu) and how you installed it
- Chromatic board (original or revised) and SD card size
- Game name and region as printed in the file name, and whether it runs from SD or a cartridge
- What you expected and what happened, and whether stock or Magic Trick behaves the same

## Pull requests

- One change per pull request, with a line in `CHANGES.md`: date, area (FPGA, MCU, installer), what changed and why, and the upstream commit or project if it is a port.
- FPGA changes: attach the utilisation and timing summary (0 setup / 0 hold violations required) and which test ROMs and games you ran.
- MCU changes: run the host tests (`mcu/tools/build_wifi.sh` runs them) and note free heap before and after if you allocate memory.
- Changes that would help every Magic Trick user should also be offered to [Magic Trick](https://github.com/agentichunter-blip/magic-trick).
