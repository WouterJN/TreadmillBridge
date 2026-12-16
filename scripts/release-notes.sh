#!/usr/bin/env bash
# Prints the release notes for <version>: its section from CHANGELOG.md plus the table of release files.
set -euo pipefail
VERSION=${1:?usage: scripts/release-notes.sh <version>}
ROOT=$(cd "$(dirname "$0")/.." && pwd)
NOTES=$(awk -v v="$VERSION" '
  /^## / { if (found) exit; if (index($0, "[" v "]")) { found = 1; next } }
  found { print }' "$ROOT/CHANGELOG.md")
if [ -z "${NOTES//[[:space:]]/}" ]; then
  echo "CHANGELOG.md has no section for $VERSION" >&2
  exit 1
fi
printf '%s\n\n' "$NOTES"
cat <<'MD'
### Install or update
- **New bridge**: use the [web installer](https://wouterjn.github.io/TreadmillBridge/) (Chrome or Edge, ESP32 on USB; it picks the right file for your chip), or write the `-full.bin` for your chip at address `0x0` with `esptool.py write_flash 0x0 <file>`.
- **Running bridge**: Bridge tab → Firmware → *Check now* → *Install*, the update entity in Home Assistant, or upload the `-ota.bin` for your chip at `http://<bridge-ip>/update`.

| File | Use |
|---|---|
| `treadmill-bridge-full.bin` / `treadmill-bridge-ota.bin` | Classic ESP32 (ESP32 DevKit, ESP32-PICO, …) |
| `treadmill-bridge-esp32s3-full.bin` / `-ota.bin` | ESP32-S3 boards |
| `treadmill-bridge-esp32s3-octal-full.bin` / `-ota.bin` | ESP32-S3 boards with 8 MB octal PSRAM (N8R8, N16R8, XIAO ESP32S3) |
| `treadmill-bridge-esp32c3-full.bin` / `-ota.bin` | ESP32-C3 boards |
| `SHA256SUMS.txt` | Checksums |

`-full.bin`: first install over USB, at address `0x0`. `-ota.bin`: update a running bridge over Wi-Fi.
All boards need at least 4 MB flash. See the [README](https://github.com/WouterJN/TreadmillBridge#readme) for setup.
MD
