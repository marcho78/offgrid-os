#!/usr/bin/env bash
set -euo pipefail

# Usage: bash scripts/gen_fonts.sh <ttf_dir>
# Generates 4-bit anti-aliased LVGL 9 bitmap C fonts in lib/ui_kit/src/fonts/.

TTF_DIR="${1:?Pass directory containing instantiated Inter/JetBrainsMono TTF files}"
OUT_DIR="lib/ui_kit/src/fonts"
mkdir -p "$OUT_DIR"

export PATH="$HOME/.local/share/mise/shims:$HOME/.local/share/mise/installs/node/26.13.0/bin:$HOME/.local/share/mise/installs/pnpm/10.33.0:$PATH"

if command -v lv_font_conv >/dev/null 2>&1; then
  CONV=(lv_font_conv)
elif command -v pnpm >/dev/null 2>&1; then
  CONV=(pnpm dlx lv_font_conv)
else
  CONV=(npx --yes lv_font_conv)
fi

RANGE_UI="0x20-0x7E,0xB0,0xB1,0xB7,0x2013,0x2026,0x2212"
RANGE_READOUT="0x20-0x7E,0xB0,0xB1,0xB7,0x2212"

gen() {
  local ttf="$1"
  local size="$2"
  local name="$3"
  local range="$4"
  echo "Generating ${name} (${size}px)..."
  "${CONV[@]}" \
    --bpp 4 \
    --size "$size" \
    --no-compress \
    --font "${TTF_DIR}/${ttf}" \
    -r "$range" \
    --format lvgl \
    --lv-include "lvgl.h" \
    -o "${OUT_DIR}/${name}.c"
}

gen "Inter-Bold-700.ttf"       9  "lily_font_inter_9_bold"   "$RANGE_UI"
gen "Inter-SemiBold-600.ttf"   10 "lily_font_inter_10_semi"  "$RANGE_UI"
gen "Inter-Regular-400.ttf"    11 "lily_font_inter_11_reg"   "$RANGE_UI"
gen "Inter-Medium-500.ttf"     12 "lily_font_inter_12_med"   "$RANGE_UI"
gen "Inter-Medium-500.ttf"     13 "lily_font_inter_13_med"   "$RANGE_UI"
gen "Inter-SemiBold-600.ttf"   15 "lily_font_inter_15_semi"  "$RANGE_UI"
gen "Inter-Bold-700.ttf"       20 "lily_font_inter_20_bold"  "$RANGE_UI"
gen "Inter-Bold-700.ttf"       22 "lily_font_inter_22_bold"  "$RANGE_UI"
gen "Inter-Light-300.ttf"      30 "lily_font_inter_30_light" "$RANGE_READOUT"
gen "JetBrainsMono-Medium.ttf" 12 "lily_font_jbmono_12_med"  "$RANGE_UI"

echo "Done! Generated $(ls -1 "${OUT_DIR}"/*.c | wc -l) fonts in ${OUT_DIR}."
