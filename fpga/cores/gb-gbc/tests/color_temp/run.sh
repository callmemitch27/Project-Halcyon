#!/bin/sh
# Color temperature stage of the GB/GBC core, simulated with Icarus Verilog.
# The stage is cut out of the real shared vid_system_top.v, and its enable is
# the expression top.v really connects to .colorTempApply, so the bench follows
# the source. tb_color_temp.v checks it against Shiny Relay FPGA 18.33's stage.
# Usage: fpga/cores/gb-gbc/tests/color_temp/run.sh
# CT_APPLY=gbc_mode run.sh tries another enable (gbc_mode, the old GBC-only
# wiring, must FAIL: Game Boy pixels are then never warmed).
set -eu
cd "$(dirname "$0")"
VID=../../../../esp32t/src/rtl/BSP/vid_system_top.v
TOP=../../src/top.v
OUT=${TMPDIR:-/tmp}/halcyon_color_temp_$$
mkdir -p "$OUT"
trap 'rm -rf "$OUT"' EXIT
APPLY=${CT_APPLY:-$(sed -n 's/^ *\.colorTempApply(\(.*\)),.*$/\1/p' "$TOP")}
[ -n "$APPLY" ] || { echo "no .colorTempApply connection in $TOP" >&2; exit 1; }
echo "top.v: .colorTempApply($APPLY)"
{
  echo '`timescale 1ns/1ps'
  echo 'module halcyon_ct_stage(input [14:0] gb_lcd_data_in, input [2:0] colorTempLevel, input gbc_mode, output [14:0] out_px);'
  echo "    wire colorTempApply = $APPLY;"
  sed -n '/^ *function \[4:0\] sat_add5;/,/: gb_lcd_data_in;$/p' "$VID"
  echo '    assign out_px = gb_lcd_data;'
  echo 'endmodule'
} > "$OUT/stage.v"
iverilog -g2012 -Wall -o "$OUT/tb.vvp" tb_color_temp.v "$OUT/stage.v"
vvp -n "$OUT/tb.vvp" | tee "$OUT/log.txt"
grep -q '^TB_COLOR_TEMP PASS' "$OUT/log.txt"
