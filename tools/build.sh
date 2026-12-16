#!/usr/bin/env bash
# Build the ATS25-X2 firmware with arduino-cli (pinned versions, as tested on the device).
#   tools/build.sh [output-dir]          default output: ./build
# Env: ARDUINO_DIR (default ./.arduino) holds core, libraries and downloads;
#      ARDUINO_DATA_DIR reuses an existing core installation (optional).
set -euo pipefail
cd "$(dirname "$0")/.."
AD="${ARDUINO_DIR:-$PWD/.arduino}"
DATA="${ARDUINO_DATA_DIR:-$AD/data}"
mkdir -p "$AD"
CFG="$AD/arduino-cli.yaml"
cat > "$CFG" <<YAML
board_manager:
  additional_urls:
    - https://raw.githubusercontent.com/espressif/arduino-esp32/gh-pages/package_esp32_index.json
directories:
  data: $DATA
  downloads: $AD/downloads
  user: $AD/user
YAML
A=(arduino-cli --config-file "$CFG")
"${A[@]}" core update-index
"${A[@]}" core install esp32:esp32@2.0.5            # ESP-IDF 4.4.2, like the original 5.3b
"${A[@]}" lib update-index
"${A[@]}" lib install "PU2CLR SI4735@2.1.1" "TFT_eSPI@2.3.70"   # newer TFT_eSPI does not build this sketch
cp firmware/tft_espi_setup/Setup1_ILI9341.h firmware/tft_espi_setup/User_Setup_Select.h "$AD/user/libraries/TFT_eSPI/"
OUT="${1:-$PWD/build}"
"${A[@]}" compile --fqbn esp32:esp32:esp32:PartitionScheme=default,FlashMode=dio,FlashFreq=80 \
  --output-dir "$OUT" firmware/ATS25_haus
echo "Firmware: $OUT/ATS25_haus.ino.bin  (OTA: curl -F update=@$OUT/ATS25_haus.ino.bin http://ats25.local/update)"
