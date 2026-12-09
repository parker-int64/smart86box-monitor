#!/usr/bin/env bash
set -euo pipefail

IDF_PATH="/Volumes/ExtSSD/idf-6.1.1"
PROJECT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
CP_SRC="$PROJECT_DIR/managed_components/espressif__esp_hosted/examples/ota/coprocessor_ota/cp"
WORK="${1:-$PROJECT_DIR/build_cp}"
OUT="$PROJECT_DIR/c6_fw.bin"

if [ ! -d "$CP_SRC" ]; then
    echo "esp_hosted coprocessor example not found, run 'idf.py reconfigure' first" >&2
    exit 1
fi

rm -rf "$WORK"
cp -R "$CP_SRC" "$WORK"


# shellcheck disable=SC1091
. "$IDF_PATH/export.sh" >/dev/null
cd "$WORK"

idf.py set-target esp32c6
idf.py build
cp "build/eh_cp_ota_coprocessor_ota.bin" "$OUT"
SIZE=$(stat -f%z "$OUT")
if [ "$SIZE" -gt 2097152 ]; then
    echo "image is $SIZE bytes, larger than the 2 MB c6_fw partition" >&2
    exit 1
fi

echo "co-processor image: $OUT ($SIZE bytes, built with $IDF_PATH)"
echo "flash it into the host c6_fw partition with:"
echo "  esptool.py --chip esp32p4 -p PORT write_flash 0x20000 $OUT"
