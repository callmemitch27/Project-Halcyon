# Build and test

Run commands from the repository root. The documented build environment is macOS/Linux with Bash, Python 3.12, CMake 3.22+, Ninja, FFmpeg (with libx264), and **ESP-IDF v5.3 / 5.3.0** with its ESP32 toolchain. `mcu/dependencies.lock` pins LVGL 8.4.0. ESP-IDF downloads managed components on the first build, so internet access is required then.

Install ESP-IDF v5.3 and its ESP32 tools using [Espressif's Linux/macOS setup instructions](https://docs.espressif.com/projects/esp-idf/en/v5.3/esp32/get-started/linux-macos-setup.html). Select the exact `v5.3` tag, not the latest release. Activate that installation's `export.sh` before building. Other ESP-IDF versions are rejected by the helper script.

Create a separate Python environment for the media tools and host tests:

```sh
python3 -m venv .venv-media
.venv-media/bin/python -m pip install -r mcu/tools/requirements-box-art.txt
```

After activating ESP-IDF, build firmware and run the host tests:

```sh
CHROMAGIC_HOST_PYTHON="$PWD/.venv-media/bin/python" \
  bash mcu/tools/build_box_art.sh
```

CMake, Ninja, and FFmpeg must be on PATH. The helper builds and tests only; it does not connect to a device. Output: `mcu/build/mcu_fw.bin` (`mcu/build-wifi/mcu_fw.bin` from `build_wifi.sh`). Use the application-only installation steps in the root README.

Use a fresh source directory for reproducible builds. A pre-existing `mcu/sdkconfig` overrides `sdkconfig.defaults`; do not carry configuration from another revision into this build. The defaults identify art31 and use 16-bit RGB565 without byte swapping.

## Versions

Builds are named `halcyon-MAJOR.MINOR.PATCH` (the ESP-IDF app version, shown on the Status screen as `vhalcyon-0.3.0` under firmware `Halcyon 0.3.0`). The three lines in `mcu/sdkconfig.wifi.defaults` change together; the firmware name keeps `(ChroMagic)` so ChroMagician still manages the SD card. `build_wifi.sh` also copies the app to `mcu/build-wifi/halcyon-<version>-mcu.bin`.

## Install your build on a Chromatic (app only)

For a Chromatic that already runs Magic Trick 1.0.0-beta.28 (installed with its installer) or a Halcyon build. That install put the partition table and FPGA cores in place; a Halcyon build only replaces the MCU app at `0x260000`.

```sh
bash mcu/tools/build_wifi.sh            # with ESP-IDF v5.3 activated
python3 -m venv .venv-installer
.venv-installer/bin/pip install esptool==4.13.0
.venv-installer/bin/python installer/halcyon_mcu.py mcu/build-wifi/halcyon-0.3.0-mcu.bin
```

Switch the Chromatic on, stay in its menu (no game running) and connect USB. `halcyon_mcu.py` checks the image (a Halcyon `mcu_fw` app, or Magic Trick's, that fits the slot), checks that the Chromatic runs Magic Trick or Halcyon with Magic Trick's partition layout, saves and verifies a full 4 MiB MCU backup in `~/Documents/Halcyon-backup-<time>/mcu-backup.bin`, then writes and verifies the app and waits for the Chromatic to report its version. `--no-backup` skips the backup when you already have a recent one. It never runs the FPGA programmer and never writes the bootloader or partition table.

**Going back to Magic Trick:** run the same command with `installer/firmware/magic-trick-1.0.0-beta.17-mcu.bin`. The Magic Trick installer refuses to update or uninstall while a Halcyon build runs, and its Restore backup only takes the backup from your first install (stock layout), not the ones saved here. Once Magic Trick is back, its installer works as before, including going back to stock.

## Host tests only

Run an ESP-IDF build first to resolve LVGL. With ESP-IDF still activated, set the SDK path on macOS (the build helper already does this automatically):

```sh
if [ "$(uname -s)" = Darwin ]; then
  export SDKROOT="$(xcrun --sdk macosx --show-sdk-path)"
fi
```

Then configure and run the host tests:

```sh
cmake -S mcu/tests/host -B mcu/build-host -G Ninja \
  -DPython3_EXECUTABLE="$PWD/.venv-media/bin/python"
cmake --build mcu/build-host
ctest --test-dir mcu/build-host --output-on-failure
```

Tests include generated fixtures and real FFmpeg conversion; no commercial games or downloaded media are needed. The library tools accept user-provided files separately.

For address/undefined-behavior sanitizers with Clang or GCC:

```sh
cmake -S mcu/tests/host -B mcu/build-host-sanitize -G Ninja \
  -DPython3_EXECUTABLE="$PWD/.venv-media/bin/python" \
  -DCMAKE_C_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address,undefined"
cmake --build mcu/build-host-sanitize
ctest --test-dir mcu/build-host-sanitize --output-on-failure
```

Optional UI renders:

```sh
mkdir -p mcu/tests/host/evidence
CHROMATIC_TEST_RENDER_DIR="$PWD/mcu/tests/host/evidence" mcu/build-host/ui_games_test
```

Generated fonts are checked in, so their generators are not required for normal builds.
