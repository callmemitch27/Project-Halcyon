# Flash probe (test build)

A test image that answers one question before anyone designs on-device core swapping: **can a running core reach the FPGA's own configuration flash, and is any of it write-protected?**

The probe only reads. It can send just five opcodes, fixed in `flash_probe.sv`: `9F` (JEDEC ID), `05`/`35`/`15` (status registers 1–3) and `03` (read 4 bytes). It has no Write Enable (`06`), so it cannot program, erase or change a status register, whatever the MCU sends it.

## What is in the normal build

Nothing. The probe is compiled in only when `HALCYON_FLASH_PROBE` is defined, and only `build_flash_probe.tcl` defines it. Without the define, `src/top.v` and `src/rtl/BSP/system_monitor.sv` preprocess to exactly what is on `main` (checked with `iverilog -E`). `build.tcl` is unchanged.

The MCU side (`fpgaflash` console command, `FPGA_Tx_FlashProbe`, `FPGA_FLASH` log line) is in every build. On a normal core the FPGA ignores packet `0x13`, so the command prints only its request line.

## How it works

| Direction | Packet | Payload |
|---|---|---|
| MCU → FPGA | `0x13` | 4 bytes: `00`, then the 24-bit flash address, high byte first |
| FPGA → MCU | `0x0E` (channel 14) | 10 bytes: JEDEC ID (3), SR1, SR2, SR3, 4 data bytes |

- SPI mode 0 at about 1 MHz (`gClk` / 8). CS# idles high; WP# and HOLD# are held high.
- Pins: `FLASH_MCLK` H1, `FLASH_MCSN` D2, `FLASH_MOSI` C1, `FLASH_MISO` H2, `FLASH_MD2` E8, `FLASH_MD3` F8. They come from the commented-out lines in `src/board/evt1_x2/evt1_x2.cst` and are added by `flash_probe.cst`. All the cores already build with `-use_mspi_as_gpio 1`, which frees these pins for user logic.
- Size (Yosys `synth_gowin`, probe alone): about 135 LUTs, 23 ALUs and 200 flip-flops.

## Running the test

1. **Build** on a machine with Gowin EDA V1.9.12.04, from `fpga/cores/gb-gbc`:
   ```sh
   gw_sh build_flash_probe.tcl
   ```
   The image is `impl/pnr/halcyon_gb_flash_probe.fs`. The build writes to the same `impl/` folder as `build.tcl`. Check the synthesis report lists `u_flash_probe`: if it doesn't, the define file was not picked up.
2. **Load it into FPGA SRAM over JTAG, not flash.** For example `openFPGALoader --cable gwu2x impl/pnr/halcyon_gb_flash_probe.fs`, **without** `--write-flash`. Flash is not touched, and switching the Chromatic off and on brings back the installed GB core.
3. **Ask the MCU**, from its USB serial console, with the Chromatic on the menu (not in a game):
   ```
   fpgaflash            (slot 1 + 0x18)
   fpgaflash 18         (slot 0 + 0x18)
   fpgaflash 1004c0     (slot 1, a word that differs per core)
   ```
   Each command prints `FPGA_FLASH request ...`, then the probe's answer:
   ```
   FPGA_FLASH jedec=ef4016 sr1=00 sr2=02 sr3=60 data=dededede
   ```

## Reading the result

- **`jedec` is `ffffff` or `000000`:** the core does not reach the flash. Either the pins aren't free in user mode or the constraints are wrong. If so, on-device swapping through the FPGA is not possible this way.
- **A real JEDEC ID** (for example `ef....` Winbond, `c8....` GigaDevice, `20....` XMC/Micron) **and `data=dededede` at slot + 0x18:** the read path works end to end.
- **Write protection:** in SR1, bits 2–4 (BP0–BP2), bit 5 (TB) and bit 6 (SEC) set a protected range, and bit 7 (SRP0) locks the status register. In SR2, bit 0 is SRP1 and bit 6 is CMP. All of these zero means nothing is protected. Check the datasheet for the part the ID names.
- **Which core is in a slot:** the word at `slot + 0x4c0` differs for each shipped Magic Trick image: GB/GBC `2000009c`, Game Gear `2000003d`, NES `200000d6`, Lynx `000000c8`, ChroMagic `20000077`. Images built here will have their own values.

## Not checked yet

- That the flash bank is 3.3 V (`flash_probe.cst` assumes LVCMOS33, like the neighbouring ESP32 pins). Check the schematic before loading.
- That Gowin's synthesizer carries the `define` from `flash_probe_define.v` into the later files. The build is set up for that, but it hasn't been confirmed.
- How `-bg_programming userlogic` and the flash's own state after configuration interact with user-mode SPI.

Simulation: `flash_probe/tests/run.sh` (Icarus Verilog), against an SPI NOR model that fails on any opcode outside the five reads.
