#pragma once

#include <cstddef>
#include <cstdint>
#include <lvgl.h>
#include "lily/core/theme_model.hpp"
#include "lily/ui/fonts.hpp"

namespace lily::bsp {
class Bsp;
}

namespace lily::ui {

namespace colors {

// Dynamic Tonal Surfaces (updated live by Theme::applyConfig)
inline uint32_t kGround = 0x0A0E10U;
inline uint32_t kGroup = 0x151B1EU;
inline uint32_t kTile = 0x1C2327U;
inline uint32_t kTrack = 0x283136U;
inline uint32_t kDivider = 0x263034U;
inline uint32_t kRowDivider = 0x1E272BU;
inline uint32_t kSheetBackdrop = 0x05080AU;
inline uint32_t kSheet = 0x10161AU;
inline uint32_t kFloatingBar = 0x1F282CU;
inline uint32_t kFloatingBorder = 0x2F3A3FU;
inline uint32_t kControlOff = 0x232B2FU;
inline uint32_t kControlBorder = 0x4A585EU;
inline uint32_t kChipBorder = 0x3A464BU;
inline uint32_t kDisabledBg = 0x12181AU;

// Dynamic Accent
inline uint32_t kPrimary = 0x5AD7F0U;
inline uint32_t kOnPrimary = 0x00313BU;
inline uint32_t kContainer = 0x0F4652U;
inline uint32_t kOnContainer = 0xBDEFFFU;
inline uint32_t kChipBg = 0x1E3F47U;
inline uint32_t kChipFg = 0xCFF3FCU;
inline uint32_t kFocusBg = 0x17363EU;

// Dynamic Typography
inline uint32_t kTextPrimary = 0xECF1F3U;
inline uint32_t kTextSecondary = 0x9DAEB4U;
inline uint32_t kTextMuted = 0x7D8E94U;
inline constexpr uint32_t kWhite = 0xFFFFFFU;

// Semantic Signal States (kRx follows active accent)
inline uint32_t kRx = 0x5AD7F0U;
inline constexpr uint32_t kTx = 0xFFA43AU;
inline constexpr uint32_t kTxBg = 0x46290CU;
inline constexpr uint32_t kTxFg = 0xFFB870U;
inline constexpr uint32_t kGpsFix = 0x4CD964U;
inline constexpr uint32_t kGpsBg = 0x0F3D1FU;
inline constexpr uint32_t kGpsFg = 0x7FE3A0U;
inline constexpr uint32_t kAlert = 0xD92D20U;

struct IconHue {
  uint32_t bg;
  uint32_t fg;
};

inline constexpr IconHue kHueMessages{0x12335AU, 0x8CC2FFU};
inline constexpr IconHue kHueRadio{0x46290CU, 0xFFB870U};
inline constexpr IconHue kHueGps{0x0F3D1FU, 0x7FE3A0U};
inline constexpr IconHue kHueSound{0x4A1A2DU, 0xFF9EC0U};
inline constexpr IconHue kHueKeyboard{0x2C2858U, 0xB9B2FFU};
inline constexpr IconHue kHueDisplay{0x3F3409U, 0xFFD866U};
inline constexpr IconHue kHueApps{0x0F4652U, 0xBDEFFFU};
inline constexpr IconHue kHueSystem{0x2A3236U, 0xC9D4D8U};

}  // namespace colors

namespace layout {
inline constexpr int32_t kScreenW = 320;
inline constexpr int32_t kScreenH = 240;
inline constexpr int32_t kMargin = 10;
inline constexpr int32_t kStatusBarH = 20;
inline constexpr int32_t kHeaderH = 34;
inline constexpr int32_t kRowH = 36;
inline constexpr int32_t kTwoLineRowH = 44;
inline constexpr int32_t kTileH = 74;
}  // namespace layout

class Theme {
 public:
  static constexpr size_t kWallpaperBytes =
      static_cast<size_t>(layout::kScreenW) * static_cast<size_t>(layout::kScreenH) * 2U;

  static void init();
  static bool initialized();

  // Persistent theme config (NVS key "theme_v1") & live palette / wallpaper updates
  static void loadFromNvs();
  static void saveToNvs();
  static void applyConfig(const core::ThemeConfig& cfg, bool save = false);
  static const core::ThemeConfig& config();
  static uint32_t revision();

  // T-Deck 320x240 RGB565 PSRAM wallpaper loader (SD /wallpapers/<slug>.rgb565 or LittleFS /ui/bg.rgb565)
  static bool reloadWallpaper(bsp::Bsp& bsp);
  static void releaseWallpaper();
  static bool hasWallpaperLoaded();
  static const lv_image_dsc_t* wallpaperDsc();
  static size_t listWallpapers(bsp::Bsp& bsp, char outNames[][32], size_t maxOut);

  static const lv_style_t* screenStyle();
  static const lv_style_t* groupCardStyle();
  static const lv_style_t* tileStyle();
  static const lv_style_t* tileFocusStyle();
  static const lv_style_t* rowFocusStyle();
  static const lv_style_t* pressedStyle();
  static const lv_style_t* keycapStyle();
  static const lv_style_t* primaryBtnStyle();
  static const lv_style_t* containerBtnStyle();

  static const lv_font_t* fontKeycap9() { return &lily_font_inter_9_bold; }
  static const lv_font_t* fontLabel10() { return &lily_font_inter_10_semi; }
  static const lv_font_t* fontSecondary11() { return &lily_font_inter_11_reg; }
  static const lv_font_t* fontBody12() { return &lily_font_inter_12_med; }
  static const lv_font_t* fontBody13() { return &lily_font_inter_13_med; }
  static const lv_font_t* fontTitle15() { return &lily_font_inter_15_semi; }
  static const lv_font_t* fontHeader20() { return &lily_font_inter_20_bold; }
  static const lv_font_t* fontLargeTitle22() { return &lily_font_inter_22_bold; }
  static const lv_font_t* fontReadout30() { return &lily_font_inter_30_light; }
  static const lv_font_t* fontMono12() { return &lily_font_jbmono_12_med; }
};

}  // namespace lily::ui
