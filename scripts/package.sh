#!/usr/bin/env bash
# Builds the release files from firmware/.pio/build/esp32dev into <out dir>:
#   treadmill-bridge-full.bin  (bootloader + partitions + app, write at 0x0)
#   treadmill-bridge-ota.bin   (app only, for updates over Wi-Fi)
#   SHA256SUMS.txt
set -euo pipefail
OUT=${1:?usage: scripts/package.sh <out dir>}
ROOT=$(cd "$(dirname "$0")/.." && pwd)
B="$ROOT/firmware/.pio/build/esp32dev"
BOOT_APP0="$HOME/.platformio/packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin"
mkdir -p "$OUT"
cd "$ROOT/firmware"
pio pkg exec -p tool-esptoolpy -- esptool.py --chip esp32 merge_bin -o "$OUT/treadmill-bridge-full.bin" \
  --flash_mode dio --flash_freq 40m --flash_size 4MB \
  0x1000 "$B/bootloader.bin" 0x8000 "$B/partitions.bin" 0xe000 "$BOOT_APP0" 0x10000 "$B/firmware.bin"
cp "$B/firmware.bin" "$OUT/treadmill-bridge-ota.bin"
cd "$OUT"
sha256sum treadmill-bridge-full.bin treadmill-bridge-ota.bin > SHA256SUMS.txt
cat SHA256SUMS.txt
