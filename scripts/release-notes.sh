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
- **New bridge**: use the [web installer](https://wouterjn.github.io/TreadmillBridge/) (Chrome or Edge, ESP32 on USB), or write `treadmill-bridge-full.bin` at address `0x0` with `esptool.py write_flash 0x0 treadmill-bridge-full.bin`.
- **Running bridge**: Bridge tab → Firmware → *Check now* → *Install*, the update entity in Home Assistant, or upload `treadmill-bridge-ota.bin` at `http://<bridge-ip>/update`.

| File | Use |
|---|---|
| `treadmill-bridge-full.bin` | First install over USB, at address `0x0` |
| `treadmill-bridge-ota.bin` | Update a running bridge over Wi-Fi |
| `SHA256SUMS.txt` | Checksums |

For a classic ESP32 with 4 MB flash (ESP32 DevKit, ESP32-PICO, …). See the [README](https://github.com/WouterJN/TreadmillBridge#readme) for setup.
MD
