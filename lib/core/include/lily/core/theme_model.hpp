#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace lily::core {

inline constexpr uint16_t kThemeSchemaVersion = 1;
inline constexpr size_t kWallpaperNameMaxLen = 32;

enum class ThemePresetId : uint8_t {
  OffGridCyan = 0,
  TacticalAmber = 1,
  NightRed = 2,
  PhosphorGreen = 3,
  StealthObsidian = 4,
  AlpineLight = 5,
  Custom = 6,
};

struct ThemePresetInfo {
  ThemePresetId id;
  const char* slug;
  const char* label;
  bool lightMode;
  uint32_t bgColor;
  uint32_t surfaceColor;
  uint32_t accentColor;
};

struct ThemeConfig {
  uint16_t schemaVersion = kThemeSchemaVersion;
  ThemePresetId preset = ThemePresetId::OffGridCyan;
  bool lightMode = false;
  uint32_t bgColor = 0x0A0E10U;
  uint32_t surfaceColor = 0x151B1EU;
  uint32_t accentColor = 0x5AD7F0U;
  bool wallpaperEnabled = false;
  uint8_t wallpaperDimPct = 45;   // 0..90% overlay darkness/tint
  uint8_t wallpaperBlurPx = 0;    // 0..20 px CSS blur (Web Console & /chat)
  uint8_t cardOpacityPct = 86;    // 55..100% card glass opacity when wallpaper is on
  char wallpaperName[kWallpaperNameMaxLen] = "";
};

struct ResolvedPalette {
  bool lightMode = false;
  uint32_t ground = 0x0A0E10U;
  uint32_t group = 0x151B1EU;
  uint32_t tile = 0x1C2327U;
  uint32_t track = 0x283136U;
  uint32_t divider = 0x263034U;
  uint32_t rowDivider = 0x1E272BU;
  uint32_t sheetBackdrop = 0x05080AU;
  uint32_t sheet = 0x10161AU;
  uint32_t floatingBar = 0x1F282CU;
  uint32_t floatingBorder = 0x2F3A3FU;
  uint32_t controlOff = 0x232B2FU;
  uint32_t controlBorder = 0x4A585EU;
  uint32_t chipBorder = 0x3A464BU;
  uint32_t disabledBg = 0x12181AU;

  uint32_t primary = 0x5AD7F0U;
  uint32_t onPrimary = 0x00313BU;
  uint32_t container = 0x0F4652U;
  uint32_t onContainer = 0xBDEFFFU;
  uint32_t chipBg = 0x1E3F47U;
  uint32_t chipFg = 0xCFF3FCU;
  uint32_t focusBg = 0x17363EU;

  uint32_t textPrimary = 0xECF1F3U;
  uint32_t textSecondary = 0x9DAEB4U;
  uint32_t textMuted = 0x7D8E94U;
};

namespace theme_detail {

inline constexpr ThemePresetInfo kPresets[] = {
    {ThemePresetId::OffGridCyan, "cyan", "Off Grid Cyan", false, 0x0A0E10U, 0x151B1EU, 0x5AD7F0U},
    {ThemePresetId::TacticalAmber, "amber", "Tactical Amber", false, 0x0E0C08U, 0x1C1810U,
     0xF5A623U},
    {ThemePresetId::NightRed, "nvg-red", "Night Red", false, 0x0A0506U, 0x190C0EU, 0xFF453AU},
    {ThemePresetId::PhosphorGreen, "green", "Phosphor Green", false, 0x060F09U, 0x102016U,
     0x34D399U},
    {ThemePresetId::StealthObsidian, "obsidian", "Stealth Obsidian", false, 0x050608U, 0x13161CU,
     0xE2E8F0U},
    {ThemePresetId::AlpineLight, "light", "Alpine Light", true, 0xEEF2F7U, 0xFFFFFFU, 0x0284C7U},
};

inline uint8_t chanR(uint32_t c) { return static_cast<uint8_t>((c >> 16) & 0xFFU); }
inline uint8_t chanG(uint32_t c) { return static_cast<uint8_t>((c >> 8) & 0xFFU); }
inline uint8_t chanB(uint32_t c) { return static_cast<uint8_t>(c & 0xFFU); }

inline uint32_t makeRgb(uint8_t r, uint8_t g, uint8_t b) {
  return (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) |
         static_cast<uint32_t>(b);
}

// Blend `a` toward `b` by `alpha255 / 255`
inline uint32_t blendRgb(uint32_t a, uint32_t b, uint8_t alpha255) {
  const uint32_t inv = 255U - alpha255;
  const uint8_t r = static_cast<uint8_t>((chanR(a) * inv + chanR(b) * alpha255 + 127U) / 255U);
  const uint8_t g = static_cast<uint8_t>((chanG(a) * inv + chanG(b) * alpha255 + 127U) / 255U);
  const uint8_t bl = static_cast<uint8_t>((chanB(a) * inv + chanB(b) * alpha255 + 127U) / 255U);
  return makeRgb(r, g, bl);
}

// Perceptual luma 0..255
inline uint8_t rgbLuma(uint32_t c) {
  const uint32_t l = (static_cast<uint32_t>(chanR(c)) * 299U +
                      static_cast<uint32_t>(chanG(c)) * 587U +
                      static_cast<uint32_t>(chanB(c)) * 114U) /
                     1000U;
  return static_cast<uint8_t>(l > 255U ? 255U : l);
}

inline int hexNib(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

inline void sanitizeWallpaperName(char (&out)[kWallpaperNameMaxLen], const char* in) {
  char clean[kWallpaperNameMaxLen]{};
  size_t w = 0;
  if (in != nullptr) {
    for (size_t i = 0; in[i] != '\0' && w + 1 < kWallpaperNameMaxLen; ++i) {
      const char c = in[i];
      if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
          c == '-' || c == '_') {
        clean[w++] = (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
      }
    }
  }
  clean[w] = '\0';
  std::memcpy(out, clean, kWallpaperNameMaxLen);
}

}  // namespace theme_detail

inline constexpr size_t themePresetCount() {
  return sizeof(theme_detail::kPresets) / sizeof(theme_detail::kPresets[0]);
}

inline const ThemePresetInfo& themePresetInfo(ThemePresetId id) {
  const size_t idx = static_cast<size_t>(id);
  return theme_detail::kPresets[idx < themePresetCount() ? idx : 0];
}

inline const char* themePresetName(ThemePresetId id) {
  if (id == ThemePresetId::Custom) return "Custom";
  return themePresetInfo(id).label;
}

inline ThemeConfig defaultThemeConfig() {
  return ThemeConfig{};
}

inline ThemeConfig themeConfigFromPreset(ThemePresetId id) {
  ThemeConfig cfg = defaultThemeConfig();
  if (id == ThemePresetId::Custom) {
    cfg.preset = ThemePresetId::Custom;
    return cfg;
  }
  const auto& p = themePresetInfo(id);
  cfg.preset = p.id;
  cfg.lightMode = p.lightMode;
  cfg.bgColor = p.bgColor;
  cfg.surfaceColor = p.surfaceColor;
  cfg.accentColor = p.accentColor;
  return cfg;
}

inline ThemeConfig sanitizeThemeConfig(ThemeConfig cfg) {
  if (cfg.schemaVersion != kThemeSchemaVersion) {
    return defaultThemeConfig();
  }
  if (static_cast<uint8_t>(cfg.preset) > static_cast<uint8_t>(ThemePresetId::Custom)) {
    cfg.preset = ThemePresetId::OffGridCyan;
  }
  cfg.bgColor &= 0xFFFFFFU;
  cfg.surfaceColor &= 0xFFFFFFU;
  cfg.accentColor &= 0xFFFFFFU;
  if (cfg.wallpaperDimPct > 90U) cfg.wallpaperDimPct = 90U;
  if (cfg.wallpaperBlurPx > 20U) cfg.wallpaperBlurPx = 20U;
  if (cfg.cardOpacityPct < 55U) cfg.cardOpacityPct = 55U;
  if (cfg.cardOpacityPct > 100U) cfg.cardOpacityPct = 100U;
  char clean[kWallpaperNameMaxLen]{};
  theme_detail::sanitizeWallpaperName(clean, cfg.wallpaperName);
  std::memcpy(cfg.wallpaperName, clean, kWallpaperNameMaxLen);
  return cfg;
}

inline bool parseHexColor(const char* str, uint32_t& outRgb) {
  if (str == nullptr) return false;
  while (*str == ' ' || *str == '\t') ++str;
  if (*str == '#') ++str;
  uint32_t val = 0;
  for (int i = 0; i < 6; ++i) {
    const int n = theme_detail::hexNib(str[i]);
    if (n < 0) return false;
    val = (val << 4) | static_cast<uint32_t>(n);
  }
  if (str[6] != '\0' && str[6] != ' ' && str[6] != '\t') return false;
  outRgb = val & 0xFFFFFFU;
  return true;
}

inline void formatHexColor(uint32_t rgb, char out[8]) {
  snprintf(out, 8, "#%06lx", static_cast<unsigned long>(rgb & 0xFFFFFFU));
}

inline ResolvedPalette resolveThemePalette(const ThemeConfig& rawCfg) {
  const ThemeConfig cfg = sanitizeThemeConfig(rawCfg);
  ResolvedPalette p{};
  p.lightMode = cfg.lightMode;
  p.ground = cfg.bgColor;
  p.group = cfg.surfaceColor;
  p.primary = cfg.accentColor;

  // Keep default OffGridCyan byte-exact to original hand-tuned tokens
  if (cfg.preset == ThemePresetId::OffGridCyan && !cfg.lightMode && cfg.bgColor == 0x0A0E10U &&
      cfg.surfaceColor == 0x151B1EU && cfg.accentColor == 0x5AD7F0U) {
    return p;
  }

  using theme_detail::blendRgb;
  using theme_detail::rgbLuma;

  const uint8_t accentLuma = rgbLuma(p.primary);
  p.onPrimary = (accentLuma >= 145U) ? blendRgb(p.primary, 0x000000U, 215U) : 0xFFFFFFU;

  if (cfg.lightMode) {
    p.tile = blendRgb(p.group, p.ground, 52U);
    p.track = blendRgb(p.ground, 0x0F172AU, 36U);
    p.divider = blendRgb(p.ground, 0x0F172AU, 42U);
    p.rowDivider = blendRgb(p.group, 0x0F172AU, 24U);
    p.sheetBackdrop = 0x05080AU;
    p.sheet = p.group;
    p.floatingBar = p.group;
    p.floatingBorder = blendRgb(p.group, 0x0F172AU, 46U);
    p.controlOff = blendRgb(p.ground, 0x0F172AU, 32U);
    p.controlBorder = blendRgb(p.ground, 0x0F172AU, 88U);
    p.chipBorder = blendRgb(p.primary, p.ground, 140U);
    p.disabledBg = blendRgb(p.ground, 0x0F172AU, 18U);

    p.container = blendRgb(p.group, p.primary, 42U);
    p.onContainer = blendRgb(p.primary, 0x000000U, 100U);
    p.chipBg = blendRgb(p.group, p.primary, 36U);
    p.chipFg = blendRgb(p.primary, 0x000000U, 90U);
    p.focusBg = blendRgb(p.group, p.primary, 32U);

    p.textPrimary = 0x0F172AU;
    p.textSecondary = 0x475569U;
    p.textMuted = 0x64748BU;
  } else {
    p.tile = blendRgb(p.group, 0xFFFFFFU, 14U);
    p.track = blendRgb(p.group, 0xFFFFFFU, 34U);
    p.divider = blendRgb(p.group, 0xFFFFFFU, 30U);
    p.rowDivider = blendRgb(p.group, 0xFFFFFFU, 18U);
    p.sheetBackdrop = 0x05080AU;
    p.sheet = blendRgb(p.ground, p.group, 155U);
    p.floatingBar = blendRgb(p.group, 0xFFFFFFU, 20U);
    p.floatingBorder = blendRgb(p.group, 0xFFFFFFU, 42U);
    p.controlOff = blendRgb(p.group, 0xFFFFFFU, 26U);
    p.controlBorder = blendRgb(p.group, 0xFFFFFFU, 78U);
    p.chipBorder = blendRgb(p.group, p.primary, 65U);
    p.disabledBg = blendRgb(p.ground, p.group, 110U);

    p.container = blendRgb(p.ground, p.primary, 62U);
    p.onContainer = blendRgb(p.primary, 0xFFFFFFU, 150U);
    p.chipBg = blendRgb(p.ground, p.primary, 54U);
    p.chipFg = blendRgb(p.primary, 0xFFFFFFU, 175U);
    p.focusBg = blendRgb(p.group, p.primary, 40U);

    p.textPrimary = 0xECF1F3U;
    p.textSecondary = blendRgb(0xECF1F3U, p.ground, 90U);
    p.textMuted = blendRgb(0xECF1F3U, p.ground, 130U);
  }
  return p;
}

}  // namespace lily::core
