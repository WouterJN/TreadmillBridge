#!/usr/bin/env bash
# Builds the web installer (GitHub Pages) into <out dir>: site/index.html, manifest.json and the full firmware.
set -euo pipefail
VERSION=${1:?usage: scripts/site.sh <version> <treadmill-bridge-full.bin> <out dir>}
FULL=${2:?}
OUT=${3:?}
ROOT=$(cd "$(dirname "$0")/.." && pwd)
mkdir -p "$OUT"
cp "$ROOT/site/index.html" "$OUT/index.html"
cp "$FULL" "$OUT/treadmill-bridge-full.bin"
sed -i "s/{{VERSION}}/$VERSION/g" "$OUT/index.html"
cat > "$OUT/manifest.json" <<JSON
{
  "name": "Treadmill Bridge",
  "version": "$VERSION",
  "new_install_prompt_erase": true,
  "new_install_improv_wait_time": 25,
  "builds": [
    { "chipFamily": "ESP32", "parts": [{ "path": "treadmill-bridge-full.bin", "offset": 0 }] }
  ]
}
JSON
