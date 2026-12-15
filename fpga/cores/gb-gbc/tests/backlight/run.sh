#!/bin/sh
# Backlight PWM (docs/brightness-curve.md), simulated with Icarus Verilog.
# The PWM is cut out of the real system_monitor.sv (shared by gb-gbc and
# gb-gbc-next); tb_backlight.v measures period and on-time for all 16 levels.
# The period comes from top.v's secondCounter, so the script also checks that
# top.v still feeds it in and that it still wraps at 2^23 (8388607 to 0).
# Usage: fpga/cores/gb-gbc/tests/backlight/run.sh (checks both forms of the table)
set -eu
cd "$(dirname "$0")"
SRC=../../src/rtl/BSP/system_monitor.sv
TOP=../../src/top.v
OUT=${TMPDIR:-/tmp}/halcyon_backlight_$$
mkdir -p "$OUT"
trap 'rm -rf "$OUT"' EXIT
grep -q '\.bl_count(secondCounter\[12:0\])' "$TOP" || { echo "top.v: bl_count not fed from secondCounter[12:0]" >&2; exit 1; }
grep -q 'reg \[22:0\] secondCounter' "$TOP" && grep -q 'secondCounter == 8388607' "$TOP" \
  || { echo "top.v: secondCounter no longer a 23-bit counter wrapping at 8388607" >&2; exit 1; }
{
  echo '`timescale 1ns/1ps'
  echo 'module halcyon_bl_stage(input clk, input [12:0] bl_count, input [3:0] brightness, input appear_off, input LCD_INIT_DONE, input LCD_BACKLIGHT_INIT, output LCD_PWM);'
  sed -n '/^ *reg \[3:0\] bl_level/,/LCD_BACKLIGHT_INIT ? bl_on : 1.d0;/p' "$SRC"
  echo 'endmodule'
} > "$OUT/stage.v"
grep -q 'lcd_on' "$OUT/stage.v" || { echo "PWM not found in $SRC" >&2; exit 1; }
# Both forms of the table: gb-gbc's lookup, and gb-gbc-next's (HALCYON_BL_FROM_LEVEL).
echo "== gb-gbc (lookup table)"
iverilog -g2012 -o "$OUT/tb" tb_backlight.v "$OUT/stage.v"
vvp -n "$OUT/tb"
echo "== gb-gbc-next (HALCYON_BL_FROM_LEVEL)"
grep -q 'HALCYON_BL_FROM_LEVEL' "$OUT/stage.v" || { echo "HALCYON_BL_FROM_LEVEL form not found in $SRC" >&2; exit 1; }
iverilog -g2012 -DHALCYON_BL_FROM_LEVEL -o "$OUT/tb_next" tb_backlight.v "$OUT/stage.v"
vvp -n "$OUT/tb_next"
