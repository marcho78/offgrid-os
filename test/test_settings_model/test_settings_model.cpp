#include <cstring>
#include <unity.h>
#include "lily/core/settings_model.hpp"

using namespace lily::core;

void setUp() {}
void tearDown() {}

void test_defaults_match_design_spec() {
  SettingsModel s = defaultSettings();
  TEST_ASSERT_EQUAL_UINT16(kSettingsSchemaVersion, s.schemaVersion);
  TEST_ASSERT_EQUAL_UINT8(70, s.displayBrightnessPct);
  TEST_ASSERT_EQUAL_UINT16(30, s.displayTimeoutSec);
  TEST_ASSERT_EQUAL_UINT8(60, s.kbBrightnessPct);
  TEST_ASSERT_EQUAL_UINT16(15, s.kbTimeoutSec);
  TEST_ASSERT_TRUE(s.kbAutoCap);
  TEST_ASSERT_TRUE(s.kbDoubleSpacePeriod);
  TEST_ASSERT_EQUAL_UINT8(3, s.trackballSpeed);
  TEST_ASSERT_TRUE(s.trackballAccel);
  TEST_ASSERT_EQUAL_UINT16(500, s.trackballHoldMs);
  TEST_ASSERT_EQUAL_UINT8(60, s.volumePct);
  TEST_ASSERT_EQUAL_STRING("TDK-NODE", s.nodeName);
  TEST_ASSERT_TRUE(s.showChatHops);
  TEST_ASSERT_EQUAL_UINT32(44, sizeof(SettingsModel));
}

void test_sanitize_clamps_out_of_range_values() {
  SettingsModel s = defaultSettings();
  s.displayBrightnessPct = 0;    // min 10 so screen never goes unreadable black
  s.displayTimeoutSec = 9999;    // max 600
  s.kbBrightnessPct = 200;       // max 100
  s.kbTimeoutSec = 3;            // non-zero min 5
  s.trackballSpeed = 9;          // 1..5
  s.trackballHoldMs = 100;       // 250..1500
  s.volumePct = 150;             // 0..100

  SettingsModel clean = sanitizeSettings(s);
  TEST_ASSERT_EQUAL_UINT8(10, clean.displayBrightnessPct);
  TEST_ASSERT_EQUAL_UINT16(600, clean.displayTimeoutSec);
  TEST_ASSERT_EQUAL_UINT8(100, clean.kbBrightnessPct);
  TEST_ASSERT_EQUAL_UINT16(5, clean.kbTimeoutSec);
  TEST_ASSERT_EQUAL_UINT8(5, clean.trackballSpeed);
  TEST_ASSERT_EQUAL_UINT16(250, clean.trackballHoldMs);
  TEST_ASSERT_EQUAL_UINT8(100, clean.volumePct);
}

void test_zero_timeout_means_never_and_is_preserved() {
  SettingsModel s = defaultSettings();
  s.displayTimeoutSec = 0;
  s.kbTimeoutSec = 0;

  SettingsModel clean = sanitizeSettings(s);
  TEST_ASSERT_EQUAL_UINT16(0, clean.displayTimeoutSec);
  TEST_ASSERT_EQUAL_UINT16(0, clean.kbTimeoutSec);
}

void test_unknown_schema_version_resets_to_defaults() {
  SettingsModel corrupt{};
  corrupt.schemaVersion = 999;
  corrupt.displayBrightnessPct = 12;
  std::strcpy(corrupt.nodeName, "BROKEN");

  SettingsModel clean = sanitizeSettings(corrupt);
  TEST_ASSERT_EQUAL_UINT16(kSettingsSchemaVersion, clean.schemaVersion);
  TEST_ASSERT_EQUAL_UINT8(70, clean.displayBrightnessPct);
  TEST_ASSERT_EQUAL_STRING("TDK-NODE", clean.nodeName);
}

void test_node_name_strips_control_chars_and_rejects_blank() {
  SettingsModel blank = defaultSettings();
  std::strcpy(blank.nodeName, "   ");
  TEST_ASSERT_EQUAL_STRING("TDK-NODE", sanitizeSettings(blank).nodeName);

  SettingsModel dirty = defaultSettings();
  std::strcpy(dirty.nodeName, "TDK\x01-7F3A\n");
  TEST_ASSERT_EQUAL_STRING("TDK-7F3A", sanitizeSettings(dirty).nodeName);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_defaults_match_design_spec);
  RUN_TEST(test_sanitize_clamps_out_of_range_values);
  RUN_TEST(test_zero_timeout_means_never_and_is_preserved);
  RUN_TEST(test_unknown_schema_version_resets_to_defaults);
  RUN_TEST(test_node_name_strips_control_chars_and_rejects_blank);
  return UNITY_END();
}
