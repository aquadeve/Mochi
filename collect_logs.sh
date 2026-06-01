#!/bin/bash
set -euo pipefail

OUT="${1:-logs/mirage-solo-$(date +%Y%m%d-%H%M%S).log}"
mkdir -p "$(dirname "$OUT")"
adb logcat -d -v threadtime > "$OUT"
echo "Saved logcat: $OUT"
