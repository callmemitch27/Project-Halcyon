#!/usr/bin/env bash
# Fast forward simulations:
#  1. video retimer (Icarus Verilog)
#  2. GB CPU with a wait state on every access, as in double speed fast
#     forward (GHDL)
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
core="$(cd "$here/../.." && pwd)"
esp="$core/../../esp32t/src"
out="$(mktemp -d)"
trap 'rm -rf "$out"' EXIT
iverilog -g2012 -Wall -o "$out/ff.vvp" \
  "$core/src/rtl/BSP/ff_video_retimer.v" "$here/ff_retimer_tb.v"
vvp -n "$out/ff.vvp" | tee "$out/log"
grep -q '^PASS ff_retimer' "$out/log"

ghdl_flags=(--std=08 -frelaxed -fsynopsys "--workdir=$out")
for f in \
  "$esp/rtl/EMU/CORE/bus_savestates.vhd" \
  "$esp/Gameboy_MiSTer/rtl/reg_savestates.vhd" \
  "$esp/Gameboy_MiSTer/rtl/T80/T80_Pack.vhd" \
  "$esp/Gameboy_MiSTer/rtl/T80/T80_ALU.vhd" \
  "$esp/rtl/EMU/CORE/T80/T80_MCode.vhd" \
  "$esp/Gameboy_MiSTer/rtl/T80/T80_Reg.vhd" \
  "$core/src/Gameboy_MiSTer/rtl/T80/T80.vhd" \
  "$esp/rtl/EMU/CORE/T80/GBse.vhd" \
  "$here/cpu_wait_tb.vhd"; do
  ghdl -a "${ghdl_flags[@]}" "$f"
done
ghdl --elab-run "${ghdl_flags[@]}" cpu_wait_tb 2>&1 |
  grep -v 'NUMERIC_STD\|metavalue' | tee "$out/cpu_log" || true
grep -q 'PASS cpu_wait' "$out/cpu_log"
