#!/usr/bin/env bash
# Flash the ESP32-C6 co-processor over its own UART (header P1 on the board:
# 1=C6_U0TXD, 2=C6_U0RXD, 3=C6_IO9, 4=GND) when the ESP-Hosted OTA RPC is not
# available on the currently installed co-processor firmware.
#
# Procedure:
#   1. USB-TTL adapter (3.3 V): adapter RX <- P1.1, adapter TX -> P1.2, GND -> P1.4
#   2. Short P1.3 (C6_IO9) to GND and keep it shorted
#   3. Power-cycle the board (the ESP-Hosted host reset pulse also resets the C6)
#   4. Run this script, release P1.3 afterwards
set -euo pipefail

PORT="${1:?usage: flash_cp_uart.sh /dev/cu.usbserial-XXXX}"
PROJECT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
IDF="/Volumes/ExtSSD/idf-6.1.1"
CP_BUILD="$PROJECT_DIR/build_cp"

if [ ! -d "$CP_BUILD" ]; then
    echo "$CP_BUILD missing, run tools/build_cp_firmware.sh first" >&2
    exit 1
fi

# shellcheck disable=SC1091
. "$IDF/export.sh" >/dev/null
cd "$CP_BUILD"

idf.py -p "$PORT" -b 460800 flash
