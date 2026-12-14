#!/bin/bash
# Renders the demo (macOS, Xcode tools, CMake): render.sh <mcu folder> <icon.png>
# The mcu folder is the firmware to film (1.3.0 or later), with managed_components in it.
# Edit the session and captions in demo.c (main), the layout and end card in compose.swift.
set -euo pipefail
Here="$(cd "$(dirname "$0")" && pwd)"; Mcu="$(cd "$1" && pwd)"; Icon="$(cd "$(dirname "$2")" && pwd)/$(basename "$2")"
Work="$(mktemp -d)"; trap 'rm -rf "$Work"' EXIT
cmake -S "$Here" -B "$Work/build" -DCMAKE_BUILD_TYPE=Release -DFW_ROOT="$Mcu" >/dev/null
cmake --build "$Work/build" -j8 >/dev/null 2>&1
"$Work/build/demo" "$Here/covers.rgb" "$Work/frames.rgb" "$Work/track.tsv"
swiftc -O "$Here/compose.swift" -o "$Work/compose" 2>/dev/null
"$Work/compose" "$Work/frames.rgb" "$Work/track.tsv" "$Icon" "$Work/halcyon-demo.mp4" "$Work/halcyon-demo.gif"
mv "$Work/halcyon-demo.mp4" "$Work/halcyon-demo.gif" "$Here/.."
