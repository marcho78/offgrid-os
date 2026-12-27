#include <unity.h>

#include <cstring>
#include "lily/core/theme_model.hpp"

using namespace lily::core;

void setUp() {}
void tearDown() {}

void test_theme_defaults_and_presets() {
  const auto def = defaultThemeConfig();
  TEST_ASSERT_EQUAL(ThemePresetId::OffGridCyan, def.preset);
  TEST_ASSERT_FALSE(def.lightMode);
  TEST_ASSERT_EQUAL_HEX32(0x0A0E10U, def.bgColor);
  TEST_ASSERT_EQUAL_HEX32(0x151B1EU, def.surfaceColor);
  TEST_ASSERT_EQUAL_HEX32(0x5AD7F0U, def.accentColor);
  TEST_ASSERT_FALSE(def.wallpaperEnabled);
  TEST_ASSERT_EQUAL_UINT8(45, def.wallpaperDimPct);
  TEST_ASSERT_EQUAL_UINT8(86, def.cardOpacityPct);

  // Default cyan preset preserves exact original hand-tuned palette
  const auto palDef = resolveThemePalette(def);
  TEST_ASSERT_EQUAL_HEX32(0x0A0E10U, palDef.ground);
  TEST_ASSERT_EQUAL_HEX32(0x151B1EU, palDef.group);
  TEST_ASSERT_EQUAL_HEX32(0x1C2327U, palDef.tile);
  TEST_ASSERT_EQUAL_HEX32(0x5AD7F0U, palDef.primary);
  TEST_ASSERT_EQUAL_HEX32(0x00313BU, palDef.onPrimary);
  TEST_ASSERT_EQUAL_HEX32(0xECF1F3U, palDef.textPrimary);

  // Tactical Amber preset resolves warm dark surfaces + dark ink on bright amber accent
  const auto amber = themeConfigFromPreset(ThemePresetId::TacticalAmber);
  TEST_ASSERT_EQUAL_STRING("Tactical Amber", themePresetName(amber.preset));
  const auto palAmber = resolveThemePalette(amber);
  TEST_ASSERT_EQUAL_HEX32(0xF5A623U, palAmber.primary);
  TEST_ASSERT_LESS_THAN_UINT8(90, theme_detail::rgbLuma(palAmber.onPrimary));
  TEST_ASSERT_GREATER_THAN_UINT8(200, theme_detail::rgbLuma(palAmber.textPrimary));

  // Alpine Light preset resolves light background + dark text + white ink on deep blue accent
  const auto light = themeConfigFromPreset(ThemePresetId::AlpineLight);
  TEST_ASSERT_TRUE(light.lightMode);
  const auto palLight = resolveThemePalette(light);
  TEST_ASSERT_TRUE(palLight.lightMode);
  TEST_ASSERT_LESS_THAN_UINT8(60, theme_detail::rgbLuma(palLight.textPrimary));
  TEST_ASSERT_EQUAL_HEX32(0xFFFFFFU, palLight.onPrimary);

  // Night Red NVG preset resolves crimson accent with white ink
  const auto nvg = themeConfigFromPreset(ThemePresetId::NightRed);
  const auto palNvg = resolveThemePalette(nvg);
  TEST_ASSERT_EQUAL_HEX32(0xFF453AU, palNvg.primary);
  TEST_ASSERT_EQUAL_HEX32(0xFFFFFFU, palNvg.onPrimary);
}

void test_hex_color_parse_format_and_sanitize() {
  uint32_t rgb = 0;
  TEST_ASSERT_TRUE(parseHexColor("#5AD7F0", rgb));
  TEST_ASSERT_EQUAL_HEX32(0x5AD7F0U, rgb);
  TEST_ASSERT_TRUE(parseHexColor("ff453a", rgb));
  TEST_ASSERT_EQUAL_HEX32(0xFF453AU, rgb);
  TEST_ASSERT_FALSE(parseHexColor("#12345", rgb));
  TEST_ASSERT_FALSE(parseHexColor("#GGGGGG", rgb));
  TEST_ASSERT_FALSE(parseHexColor("", rgb));

  char hex[8]{};
  formatHexColor(0x0A0E10U, hex);
  TEST_ASSERT_EQUAL_STRING("#0a0e10", hex);

  ThemeConfig dirty{};
  dirty.wallpaperDimPct = 150;
  dirty.wallpaperBlurPx = 99;
  dirty.cardOpacityPct = 10;
  std::strcpy(dirty.wallpaperName, "../My Photo! 2026");
  const auto clean = sanitizeThemeConfig(dirty);
  TEST_ASSERT_EQUAL_UINT8(90, clean.wallpaperDimPct);
  TEST_ASSERT_EQUAL_UINT8(20, clean.wallpaperBlurPx);
  TEST_ASSERT_EQUAL_UINT8(55, clean.cardOpacityPct);
  TEST_ASSERT_EQUAL_STRING("myphoto2026", clean.wallpaperName);

  // Unknown schema resets cleanly
  dirty.schemaVersion = 99;
  const auto reset = sanitizeThemeConfig(dirty);
  TEST_ASSERT_EQUAL(ThemePresetId::OffGridCyan, reset.preset);
  TEST_ASSERT_EQUAL_UINT8(45, reset.wallpaperDimPct);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_theme_defaults_and_presets);
  RUN_TEST(test_hex_color_parse_format_and_sanitize);
  return UNITY_END();
}
