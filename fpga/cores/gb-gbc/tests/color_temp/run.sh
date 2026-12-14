#!/bin/sh
# Colour temperature stages, simulated with Icarus Verilog. Each stage is cut
# out of the real vid_system_top.v; tb_color_temp.v checks it against Shiny
# Relay FPGA 18.33's classic stage and a model of Halcyon's night style.
#   gb-gbc: fpga/cores/gb-gbc/src/rtl/BSP/vid_system_top.v (the GB/GBC core's
#           own copy), enable read from the real top.v.
#   shared: fpga/esp32t/src/rtl/BSP/vid_system_top.v (Game Gear, NES, Lynx).
# Usage: fpga/cores/gb-gbc/tests/color_temp/run.sh
# CT_APPLY=gbc_mode run.sh tries another GB/GBC enable (gbc_mode, the old
# GBC-only wiring, must FAIL: Game Boy pixels are then never warmed).
set -eu
cd "$(dirname "$0")"
TOP=../../src/top.v
OUT=${TMPDIR:-/tmp}/halcyon_color_temp_$$
mkdir -p "$OUT"
trap 'rm -rf "$OUT"' EXIT
APPLY=${CT_APPLY:-$(sed -n 's/^ *\.colorTempApply(\(.*\)),.*$/\1/p' "$TOP")}
[ -n "$APPLY" ] || { echo "no .colorTempApply connection in $TOP" >&2; exit 1; }
# stage NAME FILE INPUT OUTPUT APPLY
stage() {
  {
    echo '`timescale 1ns/1ps'
    echo 'module halcyon_ct_stage(input [14:0] px_in, input [2:0] colorTempLevel, input colorTempNight, input gbc_mode, output [14:0] out_px);'
    echo "    wire colorTempApply = $5;"
    echo "    wire [14:0] $3 = px_in;"
    sed -n '/^ *function \[4:0\] sat_add5;/,/sat_add5(ct_r, ct_delta)};/p' "$2"
    echo "    assign out_px = $4;"
    echo 'endmodule'
  } > "$OUT/stage_$1.v"
  grep -q 'night_on' "$OUT/stage_$1.v" || { echo "$1: stage not found in $2" >&2; exit 1; }
  iverilog -g2012 -Wall -o "$OUT/tb_$1.vvp" tb_color_temp.v "$OUT/stage_$1.v"
  echo "== $1 ($2), enable: $5"
  vvp -n "$OUT/tb_$1.vvp" | tee "$OUT/log_$1.txt"
  grep -q '^TB_COLOR_TEMP PASS' "$OUT/log_$1.txt"
}
stage gb-gbc ../../src/rtl/BSP/vid_system_top.v gb_wr_data_in gb_wr_data "$APPLY"
stage shared ../../../../esp32t/src/rtl/BSP/vid_system_top.v gb_lcd_data_in gb_lcd_data "1'b1"
