#!/bin/sh
# Backlight PWM (docs/brightness-curve.md), simulated with Icarus Verilog.
# The PWM is cut out of each core's real system_monitor.sv; tb_backlight.v
# measures period and on-time for all 16 levels. The period comes from each
# core's top.v secondCounter, so the script also checks that top.v still feeds
# it in and that it still wraps at 2^23 (8388607 to 0).
# gb-gbc-next shares gb-gbc's system_monitor.sv and builds the other form of
# the table (HALCYON_BL_FROM_LEVEL); a core whose own src/rtl/halcyon_defines.v
# defines that macro is simulated in that form.
# Usage: fpga/cores/gb-gbc/tests/backlight/run.sh [core]   (default: every core)
set -eu
cd "$(dirname "$0")"
CORES_DIR=../../..
CORES=${1:-"gb-gbc game-gear nes lynx gb-gbc-next"}
OUT=${TMPDIR:-/tmp}/halcyon_backlight_$$
mkdir -p "$OUT"
trap 'rm -rf "$OUT"' EXIT

check() {   # core, system_monitor.sv, top.v, defines file (may be absent)
  core=$1 src=$2 top=$3 defines=$4
  echo "== $core"
  grep -q '\.bl_count(secondCounter\[12:0\])' "$top" || { echo "$core top.v: bl_count not fed from secondCounter[12:0]" >&2; exit 1; }
  grep -q 'reg \[22:0\] secondCounter' "$top" && grep -q 'secondCounter == 8388607' "$top" \
    || { echo "$core top.v: secondCounter no longer a 23-bit counter wrapping at 8388607" >&2; exit 1; }
  {
    echo '`timescale 1ns/1ps'
    echo 'module halcyon_bl_stage(input clk, input [12:0] bl_count, input [3:0] brightness, input appear_off, input LCD_INIT_DONE, input LCD_BACKLIGHT_INIT, output LCD_PWM);'
    sed -n '/^ *reg \[3:0\] bl_level/,/LCD_BACKLIGHT_INIT ? bl_on : 1.d0;/p' "$src"
    echo 'endmodule'
  } > "$OUT/$core.v"
  grep -q 'lcd_on' "$OUT/$core.v" || { echo "$core: PWM not found in $src" >&2; exit 1; }
  def=
  if [ -f "$defines" ] && grep -q '^ *`define HALCYON_BL_FROM_LEVEL' "$defines"; then
    grep -q 'HALCYON_BL_FROM_LEVEL' "$OUT/$core.v" || { echo "$core: HALCYON_BL_FROM_LEVEL form not found in $src" >&2; exit 1; }
    def=-DHALCYON_BL_FROM_LEVEL
    echo "   (HALCYON_BL_FROM_LEVEL)"
  fi
  iverilog -g2012 $def -o "$OUT/$core.tb" tb_backlight.v "$OUT/$core.v"
  vvp -n "$OUT/$core.tb" | tee "$OUT/$core.log"
  grep -q '^PASS:' "$OUT/$core.log" || { echo "$core: backlight checks failed" >&2; exit 1; }
}

for core in $CORES; do
  if [ "$core" = gb-gbc-next ]; then   # gb-gbc's sources, its own defines
    check "$core" "$CORES_DIR/gb-gbc/src/rtl/BSP/system_monitor.sv" "$CORES_DIR/gb-gbc/src/top.v" \
      "$CORES_DIR/gb-gbc-next/src/rtl/halcyon_defines.v"
  else
    check "$core" "$CORES_DIR/$core/src/rtl/BSP/system_monitor.sv" "$CORES_DIR/$core/src/top.v" \
      "$CORES_DIR/$core/src/rtl/halcyon_defines.v"
  fi
done
