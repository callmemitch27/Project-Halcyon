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

## Result on hardware (2026-12-11)

One Chromatic (original board revision, Halcyon 0.1.0, FPGA 50.1). Probe image built with Gowin V1.9.12.04 (SHA-256 `4b262e92cbe3c7f68e88e3ee237f0acd8b46440f1f89ddf485287599f12fc224`), loaded into SRAM only.

| Command | jedec | sr1 | sr2 | sr3 | data |
|---|---|---|---|---|---|
| `fpgaflash` (0x100018) | `ef4016` | `00` | `02` | `60` | `dededede` |
| `fpgaflash 18` | `ef4016` | `00` | `02` | `60` | `dededede` |
| `fpgaflash 1004c0` | `ef4016` | `00` | `02` | `60` | `2000003d` |

- **Reachable:** yes. A running core reads the configuration flash through the user-mode MSPI pins.
- **Part:** Winbond W25Q32 (`EFh`, device ID `4016h` in SPI mode), 32 Mbit, 2.7 to 3.6 V. The ID alone does not tell the W25Q32FV from the W25Q32JV-IQ; both report `4016h`.
- **Protection:** none. SR1 `00`: BP0-BP2, TB, SEC and SRP0 clear. SR2 `02`: only QE set (factory default for "IQ" quad-enabled parts); SRP1, LB1-LB3 and CMP clear. SR3 `60`: DRV1/DRV0 = 25% drive (default), WPS clear, so only the (clear) SR1 bits would protect anything.
- **Slots:** `dededede` at +0x18 in slot 0 and slot 1, so both hold an image. Slot 1's word at +0x4c0 is `2000003d`: Game Gear.
- **Afterwards:** a power cycle brought back the installed GB core (user code `0xA4B9` again, no `FPGA_FLASH` answer, versions unchanged).

Confirmed by the build, no longer open: the flash bank is 3.3 V (the owner checked; the probe's LVCMOS33 constraints match the part), and Gowin carries the `define` into the later files (`u_flash_probe` is in the synthesis report). To fit, the probe image leaves out the PSRAM self-test (`mem_system_top.sv`, under `HALCYON_FLASH_PROBE` only) and uses placement option 1.

How it was run on Windows, without openFPGALoader: Gowin's `programmer_cli --device GW5A-25A --run 2 --fsFile ... --cable-index 0` (operation 2 is SRAM Program; cable index 0 is the GWU2X). The Chromatic's GWU2X bridge needs Gowin's USB cable driver first (`Programmer/driver/GowinUSBCableDriverV5_for_win7+.exe`); without it the cable is listed but fails to open. Open the MCU console with DTR and RTS off: with them on, the MCU restarts into its ROM loader and only a power cycle brings it back.

## Not checked yet

- How `-bg_programming userlogic` and the flash's own state interact with user-mode SPI when the core boots from flash at power-on. This test loaded the probe over JTAG.
- Writes. The probe cannot write, so nothing here shows whether a core can program the flash safely.

Simulation: `flash_probe/tests/run.sh` (Icarus Verilog), against an SPI NOR model that fails on any opcode outside the five reads.
