#!/usr/bin/env bash
# Simulates flash_probe.sv against an SPI NOR model (needs Icarus Verilog).
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
out="$(mktemp -d)"; trap 'rm -rf "$out"' EXIT
iverilog -g2012 -o "$out/sim" "$here/../flash_probe.sv" "$here/flash_probe_tb.sv"
vvp -n "$out/sim" | tee "$out/log"
grep -q '^PASS' "$out/log" && ! grep -q '^FAIL' "$out/log"
