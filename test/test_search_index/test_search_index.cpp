#include <unity.h>
#include "lily/core/search_index.hpp"

using namespace lily::core;

void setUp() {}
void tearDown() {}

static const SearchEntry kCatalog[] = {
    {ScreenId::Messages, "Messages", "LoRa chat direct channels", "App"},
    {ScreenId::Radio, "Radio", "LoRa SX1262 frequency SF BW TX RX", "App"},
    {ScreenId::RadioConfig, "Radio Config", "Preset Meshtastic MeshCore region", "Setting"},
    {ScreenId::Gps, "GPS", "GNSS satellites sky plot coordinates", "App"},
    {ScreenId::Sound, "Sound", "Volume tones quiet hours speaker mic", "App"},
    {ScreenId::KeyboardSettings, "Keyboard & trackball", "Backlight speed typing acceleration", "Setting"},
    {ScreenId::Apps, "Apps", "SD card Lua plugins tools", "App"},
    {ScreenId::Settings, "Settings", "Display battery storage about node", "App"},
};

void test_empty_query_returns_all_up_to_limit() {
  SearchResult out[4]{};
  const size_t n = searchCatalog(kCatalog, 8, "", out, 4);
  TEST_ASSERT_EQUAL_UINT32(4, n);
  TEST_ASSERT_EQUAL(ScreenId::Messages, out[0].entry->target);
}

void test_prefix_title_match_outranks_substring_and_keyword() {
  SearchResult out[8]{};
  const size_t n = searchCatalog(kCatalog, 8, "rad", out, 8);
  TEST_ASSERT_EQUAL_UINT32(2, n);
  TEST_ASSERT_EQUAL(ScreenId::Radio, out[0].entry->target);
  TEST_ASSERT_EQUAL(ScreenId::RadioConfig, out[1].entry->target);
}

void test_case_insensitive_keyword_match_finds_nested_settings() {
  SearchResult out[8]{};
  const size_t n = searchCatalog(kCatalog, 8, "TRACKBALL", out, 8);
  TEST_ASSERT_EQUAL_UINT32(1, n);
  TEST_ASSERT_EQUAL(ScreenId::KeyboardSettings, out[0].entry->target);

  const size_t luaHits = searchCatalog(kCatalog, 8, "lua", out, 8);
  TEST_ASSERT_EQUAL_UINT32(1, luaHits);
  TEST_ASSERT_EQUAL(ScreenId::Apps, out[0].entry->target);
}

void test_no_match_returns_zero() {
  SearchResult out[8]{};
  TEST_ASSERT_EQUAL_UINT32(0, searchCatalog(kCatalog, 8, "zzzzz", out, 8));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_empty_query_returns_all_up_to_limit);
  RUN_TEST(test_prefix_title_match_outranks_substring_and_keyword);
  RUN_TEST(test_case_insensitive_keyword_match_finds_nested_settings);
  RUN_TEST(test_no_match_returns_zero);
  return UNITY_END();
}
