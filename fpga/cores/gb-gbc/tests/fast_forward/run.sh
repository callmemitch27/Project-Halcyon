#!/usr/bin/env bash
# Fast forward retimer simulation (Icarus Verilog).
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
core="$(cd "$here/../.." && pwd)"
out="$(mktemp -d)"
trap 'rm -rf "$out"' EXIT
iverilog -g2012 -Wall -o "$out/ff.vvp" \
  "$core/src/rtl/BSP/ff_video_retimer.v" "$here/ff_retimer_tb.v"
vvp -n "$out/ff.vvp" | tee "$out/log"
grep -q '^PASS ff_retimer' "$out/log"
