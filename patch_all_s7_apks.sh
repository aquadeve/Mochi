#!/usr/bin/env bash
set -u

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
INPUT_DIR="${1:-$ROOT_DIR/GalaxyS7_apks}"
OUTPUT_DIR="${2:-$ROOT_DIR/poc/out/s7-patched}"
PATCHER="$ROOT_DIR/poc/patch_apk.py"
JAVA_SRC="$ROOT_DIR/poc/shim/java"

if [[ ! -d "$INPUT_DIR" ]]; then
  echo "Input directory not found: $INPUT_DIR" >&2
  exit 1
fi

mkdir -p "$OUTPUT_DIR"

mapfile -d '' APKS < <(find "$INPUT_DIR" -maxdepth 1 -type f -iname '*.apk' -print0 | sort -z)
if (( ${#APKS[@]} == 0 )); then
  echo "No APKs found in: $INPUT_DIR" >&2
  exit 1
fi

patched=0
failed=0
failed_names=()

echo "Patching ${#APKS[@]} Galaxy S7 APKs into: $OUTPUT_DIR"
for apk in "${APKS[@]}"; do
  name="$(basename "$apk" .apk)"
  safe_name="${name// /_}"
  output="$OUTPUT_DIR/${safe_name}-gvr-poc.apk"

  echo
  echo "==> $name"
  if python3 "$PATCHER" "$apk" "$output" \
      --java-src "$JAVA_SRC" \
      --isolated-java-helper \
      --sign; then
    ((patched += 1))
  else
    ((failed += 1))
    failed_names+=("$name")
    echo "FAILED: $name" >&2
  fi
done

echo
echo "Patched: $patched"
echo "Failed:  $failed"
if (( failed > 0 )); then
  printf '  - %s\n' "${failed_names[@]}"
  exit 1
fi

