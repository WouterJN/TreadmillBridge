#!/usr/bin/env bash
# Builds the web installer (GitHub Pages) into <out dir>: site/index.html, manifest.json and the full firmware
# files from <dir with *-full.bin>. ESP Web Tools picks the build for the connected chip by itself.
# S3 boards with octal PSRAM get their own button and manifest-s3-octal.json (if the release has that file).
set -euo pipefail
VERSION=${1:?usage: scripts/site.sh <version> <dir with treadmill-bridge*-full.bin> <out dir>}
SRC=${2:?}
OUT=${3:?}
ROOT=$(cd "$(dirname "$0")/.." && pwd)
mkdir -p "$OUT"
cp "$ROOT/site/index.html" "$OUT/index.html"
cp "$ROOT/docs/how-it-works.svg" "$OUT/"  # the graph of the README
sed -i "s/{{VERSION}}/$VERSION/g" "$OUT/index.html"
BUILDS=""
for spec in "treadmill-bridge-full.bin ESP32" "treadmill-bridge-esp32s3-full.bin ESP32-S3" \
            "treadmill-bridge-esp32c3-full.bin ESP32-C3"; do
  read -r FILE FAMILY <<<"$spec"
  [ -f "$SRC/$FILE" ] || continue
  cp "$SRC/$FILE" "$OUT/$FILE"
  [ -n "$BUILDS" ] && BUILDS="$BUILDS,"
  BUILDS="$BUILDS
    { \"chipFamily\": \"$FAMILY\", \"parts\": [{ \"path\": \"$FILE\", \"offset\": 0 }] }"
done
[ -n "$BUILDS" ] || { echo "no *-full.bin in $SRC" >&2; exit 1; }
OCT=treadmill-bridge-esp32s3-octal-full.bin
if [ -f "$SRC/$OCT" ]; then
  cp "$SRC/$OCT" "$OUT/$OCT"
  cat > "$OUT/manifest-s3-octal.json" <<JSON
{
  "name": "Treadmill Bridge (ESP32-S3, octal PSRAM)",
  "version": "$VERSION",
  "new_install_prompt_erase": true,
  "new_install_improv_wait_time": 25,
  "builds": [
    { "chipFamily": "ESP32-S3", "parts": [{ "path": "$OCT", "offset": 0 }] }
  ]
}
JSON
  sed -i '/<!--OCTAL-->/d; /<!--\/OCTAL-->/d' "$OUT/index.html"
else
  sed -i '/<!--OCTAL-->/,/<!--\/OCTAL-->/d' "$OUT/index.html"
fi
cat > "$OUT/manifest.json" <<JSON
{
  "name": "Treadmill Bridge",
  "version": "$VERSION",
  "new_install_prompt_erase": true,
  "new_install_improv_wait_time": 25,
  "builds": [$BUILDS
  ]
}
JSON
