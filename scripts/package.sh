#!/usr/bin/env bash
# Builds the release files from firmware/.pio/build/<env> into <out dir>, for every chip that was built:
#   classic ESP32: treadmill-bridge-full.bin / treadmill-bridge-ota.bin   (names kept for older bridges)
#   ESP32-S3/C3:   treadmill-bridge-esp32s3-full.bin / -ota.bin, treadmill-bridge-esp32c3-…
#   ESP32-S3 with octal PSRAM (N8R8, N16R8): treadmill-bridge-esp32s3-octal-…
#   -full.bin = bootloader + partitions + app (write at 0x0), -ota.bin = app only (updates over Wi-Fi)
#   SHA256SUMS.txt
set -euo pipefail
OUT=${1:?usage: scripts/package.sh <out dir>}
ROOT=$(cd "$(dirname "$0")/.." && pwd)
BOOT_APP0="$HOME/.platformio/packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin"
mkdir -p "$OUT"
cd "$ROOT/firmware"
# env chip bootloader-offset file-prefix
for spec in "esp32dev esp32 0x1000 treadmill-bridge" "esp32s3 esp32s3 0x0 treadmill-bridge-esp32s3" \
            "esp32s3-octal esp32s3 0x0 treadmill-bridge-esp32s3-octal" \
            "esp32c3 esp32c3 0x0 treadmill-bridge-esp32c3"; do
  read -r ENV CHIP BOOT NAME <<<"$spec"
  B="$ROOT/firmware/.pio/build/$ENV"
  [ -f "$B/firmware.bin" ] || { echo "skip $ENV (not built)"; continue; }
  pio pkg exec -p tool-esptoolpy -- esptool.py --chip "$CHIP" merge_bin -o "$OUT/$NAME-full.bin" \
    --flash_mode keep --flash_freq keep --flash_size keep \
    "$BOOT" "$B/bootloader.bin" 0x8000 "$B/partitions.bin" 0xe000 "$BOOT_APP0" 0x10000 "$B/firmware.bin"
  cp "$B/firmware.bin" "$OUT/$NAME-ota.bin"
done
cd "$OUT"
sha256sum treadmill-bridge*.bin > SHA256SUMS.txt
cat SHA256SUMS.txt
