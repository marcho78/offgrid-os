#!/usr/bin/env bash
set -euo pipefail

# Off Grid OS — Ready-Made USB Firmware Flasher (LILYGO T-Deck Plus & Heltec V3)
# Usage:
#   ./tools/flash.sh --board tdeck_plus --release latest
#   ./tools/flash.sh --board heltec_v3  --release v0.18.0
#   ./tools/flash.sh --board tdeck_plus --file offgrid-os-v0.18.0-tdeck-plus-factory.bin

REPO="${OFFGRID_REPO:-marcho78/offgrid-os}"
BOARD=""
RELEASE=""
FILE=""
PORT=""
BAUD="921600"
ERASE="0"

usage() {
  cat <<'EOF'
Off Grid OS — USB Firmware Flasher

Usage:
  ./tools/flash.sh --board <tdeck_plus|heltec_v3|heltec_v4> (--release <latest|vX.Y.Z> | --file <factory.bin>) [options]

Required:
  --board <name>        Target hardware: tdeck_plus (aliases: tdeck, t-deck)
                                      or heltec_v3  (aliases: heltec, heltec-v3)
                                      or heltec_v4  (aliases: heltec-v4, v4)
  --release <tag>       Download prebuilt factory binary from GitHub Releases (e.g. latest or v0.18.0)
  --file <path>         Flash a local prebuilt *-factory.bin image instead of downloading

Options:
  --port <device>       Serial port (auto-detected if omitted, e.g. /dev/ttyACM0, /dev/ttyUSB0)
  --baud <rate>         Flash baud rate (default: 921600)
  --erase               Erase full flash before writing (factory wipe)
  --repo <owner/repo>   GitHub repository for --release downloads (default: marcho78/offgrid-os)
  -h, --help            Show this help

Examples:
  ./tools/flash.sh --board tdeck_plus --release latest
  ./tools/flash.sh --board heltec_v3  --release latest --port /dev/ttyUSB0
  ./tools/flash.sh --board tdeck_plus --file .pio/build/tdeck_plus/firmware.factory.bin
EOF
}

while [[ $# -gt 0 ]]; do
  case "$1" in
    --board|-b)   BOARD="${2:-}"; shift 2 ;;
    --release|-r) RELEASE="${2:-}"; shift 2 ;;
    --file|-f)    FILE="${2:-}"; shift 2 ;;
    --port|-p)    PORT="${2:-}"; shift 2 ;;
    --baud)       BAUD="${2:-}"; shift 2 ;;
    --repo)       REPO="${2:-}"; shift 2 ;;
    --erase)      ERASE="1"; shift ;;
    -h|--help)    usage; exit 0 ;;
    *)            echo "Unknown option: $1" >&2; usage; exit 1 ;;
  esac
done

case "${BOARD,,}" in
  tdeck_plus|tdeck-plus|tdeck|t-deck)
    BOARD_SLUG="tdeck-plus"
    BOARD_NAME="LILYGO T-Deck Plus (16 MB Flash / 8 MB PSRAM)"
    BOOT_HINT="Hold Trackball Center Click (GPIO 0) while tapping left-side RST."
    ;;
  heltec_v3|heltec-v3|heltec)
    BOARD_SLUG="heltec-v3"
    BOARD_NAME="Heltec WiFi LoRa 32 V3 (8 MB Flash / OLED)"
    BOOT_HINT="Hold PRG button (GPIO 0) while tapping RST."
    ;;
  heltec_v4|heltec-v4|v4)
    BOARD_SLUG="heltec-v4"
    BOARD_NAME="Heltec WiFi LoRa 32 V4 (16 MB Flash / 2 MB PSRAM / 28 dBm PA)"
    BOOT_HINT="Hold PRG button (GPIO 0) while tapping RST (native USB-C)."
    ;;
  *)
    echo "Error: --board must be tdeck_plus, heltec_v3, or heltec_v4." >&2
    usage
    exit 1
    ;;
esac

if [[ -z "$RELEASE" && -z "$FILE" ]]; then
  echo "Error: specify either --release <latest|vX.Y.Z> or --file <path-to-factory.bin>." >&2
  usage
  exit 1
fi

if [[ -n "$RELEASE" && -n "$FILE" ]]; then
  echo "Error: use either --release or --file, not both." >&2
  exit 1
fi

# Locate esptool
ESPTOOL_CMD=()
if command -v esptool >/dev/null 2>&1; then
  ESPTOOL_CMD=(esptool)
elif command -v esptool.py >/dev/null 2>&1; then
  ESPTOOL_CMD=(esptool.py)
elif python3 -c "import esptool" >/dev/null 2>&1; then
  ESPTOOL_CMD=(python3 -m esptool)
elif command -v uvx >/dev/null 2>&1; then
  ESPTOOL_CMD=(uvx esptool)
else
  echo "Error: esptool not found. Install with: pip install esptool  (or install uv for uvx esptool)" >&2
  exit 1
fi

# Auto-detect serial port if omitted
if [[ -z "$PORT" ]]; then
  CANDIDATES=()
  if [[ "$BOARD_SLUG" == "tdeck-plus" || "$BOARD_SLUG" == "heltec-v4" ]]; then
    for p in /dev/ttyACM* /dev/cu.usbmodem* /dev/ttyUSB* /dev/cu.usbserial*; do
      [[ -e "$p" ]] && CANDIDATES+=("$p")
    done
  else
    for p in /dev/ttyUSB* /dev/cu.usbserial* /dev/cu.SLAB_USBtoUART* /dev/ttyACM* /dev/cu.usbmodem*; do
      [[ -e "$p" ]] && CANDIDATES+=("$p")
    done
  fi
  if [[ ${#CANDIDATES[@]} -eq 0 ]]; then
    echo "Error: no ESP32-S3 USB serial port detected." >&2
    echo "Plug in your ${BOARD_NAME} via USB data cable." >&2
    echo "Bootloader tip: ${BOOT_HINT}" >&2
    exit 1
  elif [[ ${#CANDIDATES[@]} -gt 1 ]]; then
    echo "Multiple serial ports detected:" >&2
    printf '  %s\n' "${CANDIDATES[@]}" >&2
    echo "Re-run with --port <device> to pick the exact board." >&2
    exit 1
  fi
  PORT="${CANDIDATES[0]}"
fi

TMPDIR_CLEANUP=""
cleanup() {
  if [[ -n "$TMPDIR_CLEANUP" && -d "$TMPDIR_CLEANUP" ]]; then
    rm -rf "$TMPDIR_CLEANUP"
  fi
}
trap cleanup EXIT

if [[ -n "$RELEASE" ]]; then
  TMPDIR_CLEANUP="$(mktemp -d)"
  TAG="$RELEASE"
  if [[ "$TAG" == "latest" ]]; then
    echo "Resolving latest release from https://github.com/${REPO} ..."
    if command -v gh >/dev/null 2>&1 && gh auth status >/dev/null 2>&1; then
      TAG="$(gh release view --repo "$REPO" --json tagName -q .tagName)"
    else
      TAG="$(curl -fsSL "https://api.github.com/repos/${REPO}/releases/latest" | python3 -c "import sys,json; print(json.load(sys.stdin)['tag_name'])")"
    fi
  fi
  if [[ -z "$TAG" ]]; then
    echo "Error: could not resolve release tag." >&2
    exit 1
  fi
  ASSET="offgrid-os-${TAG}-${BOARD_SLUG}-factory.bin"
  FILE="${TMPDIR_CLEANUP}/${ASSET}"
  SUMS="${TMPDIR_CLEANUP}/SHA256SUMS.txt"

  echo "Downloading ${ASSET} (${TAG})..."
  if command -v gh >/dev/null 2>&1 && gh auth status >/dev/null 2>&1; then
    gh release download "$TAG" --repo "$REPO" --pattern "$ASSET" --pattern "SHA256SUMS.txt" --dir "$TMPDIR_CLEANUP"
  else
    BASE="https://github.com/${REPO}/releases/download/${TAG}"
    curl -fSL -o "$FILE" "${BASE}/${ASSET}"
    curl -fSL -o "$SUMS" "${BASE}/SHA256SUMS.txt" || true
  fi

  if [[ -f "$SUMS" ]]; then
    echo "Verifying SHA-256 checksum..."
    (cd "$TMPDIR_CLEANUP" && grep "  ${ASSET}\$" SHA256SUMS.txt | sha256sum -c -)
  fi
fi

if [[ ! -f "$FILE" ]]; then
  echo "Error: firmware file not found: $FILE" >&2
  exit 1
fi

if [[ "$FILE" == *"-ota.bin" ]]; then
  echo "WARNING: '$(basename "$FILE")' looks like an app-only OTA image, not a factory.bin!" >&2
  echo "For first-time USB flashing at 0x0, use '*-factory.bin' instead (or upload *-ota.bin via Web Console)." >&2
  exit 1
fi

echo "============================================================"
echo " Off Grid OS USB Flasher"
echo " Board:  ${BOARD_NAME}"
echo " Image:  ${FILE}"
echo " Port:   ${PORT} @ ${BAUD} baud"
echo "============================================================"
echo "REMINDER: Make sure a tuned LoRa antenna is attached before powering on!"
echo ""

if [[ "$ERASE" == "1" ]]; then
  echo "Erasing full flash..."
  "${ESPTOOL_CMD[@]}" --chip esp32s3 --port "$PORT" erase-flash
fi

echo "Flashing factory image at 0x0..."
"${ESPTOOL_CMD[@]}" --chip esp32s3 --port "$PORT" --baud "$BAUD" \
  --before default-reset --after hard-reset \
  write-flash -z 0x0 "$FILE"

echo ""
echo "Done! ${BOARD_NAME} is rebooting into Off Grid OS."
