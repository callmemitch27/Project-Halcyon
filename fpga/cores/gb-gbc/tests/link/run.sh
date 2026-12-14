#!/usr/bin/env bash
# Simulates the wireless link cable bridge (link.v + link_net_cdc.v) with Icarus
# Verilog, lints it with Verilator and synthesizes it with Yosys for a rough
# size. Needs iverilog, verilator and yosys (Homebrew: icarus-verilog,
# verilator, yosys). Not a substitute for a Gowin build.
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
core="$here/../.."
shared="$core/../../esp32t/src/rtl/EMU/CORE/link.v"
out="$(mktemp -d)"
trap 'rm -rf "$out"' EXIT

# PROCASSINIT: registers have both an initial value and a reset, on purpose.
lint=(verilator --lint-only --quiet -Wall -Wno-DECLFILENAME -Wno-UNUSEDSIGNAL -Wno-PROCASSINIT)
"${lint[@]}" --top-module link_net_cdc "$core/src/rtl/BSP/link_net_cdc.v"
# WIDTHTRUNC: the upstream `!serial_clk_div`; UNUSEDPARAM: the stub.
"${lint[@]}" -Wno-WIDTHTRUNC -Wno-UNUSEDPARAM --top-module link \
  "$core/src/rtl/EMU/CORE/link.v" "$here/eReg_SavestateV_stub.v"
echo "verilator lint: link.v, link_net_cdc.v clean"

iverilog -g2012 -Wall -Wno-timescale -o "$out/tb_link_net" "$here/tb_link_net.v" \
  "$core/src/rtl/EMU/CORE/link.v" "$core/src/rtl/BSP/link_net_cdc.v" "$here/eReg_SavestateV_stub.v"
vvp -n "$out/tb_link_net" > "$out/net.log"
grep -v '^ok:' "$out/net.log" || true
echo "tb_link_net: $(grep -c '^ok:' "$out/net.log") checks passed"
grep -q '^ALL PASSED' "$out/net.log"

sed 's/^module link #/module link_orig #/' "$shared" > "$out/link_orig.v"
iverilog -g2012 -o "$out/tb_link_equiv" "$here/tb_link_equiv.v" \
  "$core/src/rtl/EMU/CORE/link.v" "$out/link_orig.v" "$here/eReg_SavestateV_stub.v"
vvp -n "$out/tb_link_equiv" | tee "$out/equiv.log"
grep -q '^ALL PASSED' "$out/equiv.log"

if [[ "${LINK_SIZE:-1}" == 1 ]]; then
  # Generic 4-input LUTs and flip-flops: a rough guide, not Gowin's numbers.
  cp "$core/src/rtl/EMU/CORE/link.v" "$out/link_new.v"
  cp "$core/src/rtl/BSP/link_net_cdc.v" "$out/link_net_cdc.v"
  cp "$here/eReg_SavestateV_stub.v" "$out/stub.v"
  for top in link_orig link link_net_cdc; do
    case "$top" in
      link) file="$out/link_new.v" ;;
      link_orig) file="$out/link_orig.v" ;;
      link_net_cdc) file="$out/link_net_cdc.v" ;;
    esac
    yosys -q -p "read_verilog -sv $file $out/stub.v; synth -flatten -top $top -lut 4; tee -q -o $out/$top.stat stat" >/dev/null
    printf 'yosys %-13s LUT4 %4s  FF %4s\n' "$top" \
      "$(awk '$2 == "$lut" {n += $1} END {print n + 0}' "$out/$top.stat")" \
      "$(awk '$2 ~ /DFF/ {n += $1} END {print n + 0}' "$out/$top.stat")"
  done
fi
