#!/usr/bin/env bash
set -euo pipefail

PORT="${1:-/dev/cu.wchusbserial5B610405291}"
PROJECT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
IDF="/Volumes/ExtSSD/idf-6.1.1"
CP_IMAGE="$PROJECT_DIR/c6_fw.bin"
CP_OFFSET="0x20000"

# shellcheck disable=SC1091
. "$IDF/export.sh" >/dev/null
cd "$PROJECT_DIR"

echo "== host firmware (bootloader, partition table, app)"
idf.py -p "$PORT" flash

if [ -f "$CP_IMAGE" ]; then
    echo "== co-processor image into c6_fw @ $CP_OFFSET"
    esptool --chip esp32p4 -p "$PORT" -b 460800 write_flash "$CP_OFFSET" "$CP_IMAGE"
else
    echo "== $CP_IMAGE missing, run tools/build_cp_firmware.sh first"
fi

echo "== monitor"
idf.py -p "$PORT" monitor
