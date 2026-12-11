#include <cmath>
#include <cstring>
#include <unity.h>
#include "lily/core/connectivity_types.hpp"

using namespace lily::core;
using namespace lily::core::conn;

void test_wifi_config_upsert_forget_and_sanitize() {
  WifiConfig cfg = defaultWifiConfig();
  TEST_ASSERT_FALSE(cfg.autoConnect);
  TEST_ASSERT_EQUAL_UINT8(0, cfg.savedCount);

  TEST_ASSERT_TRUE(upsertSavedNetwork(cfg, "HomeNet", "secret123"));
  TEST_ASSERT_TRUE(upsertSavedNetwork(cfg, "OfficeWiFi", "pass456"));
  TEST_ASSERT_TRUE(upsertSavedNetwork(cfg, "CafeGuest", ""));
  TEST_ASSERT_TRUE(upsertSavedNetwork(cfg, "FieldAP", "mesh999"));
  TEST_ASSERT_EQUAL_UINT8(4, cfg.savedCount);
  TEST_ASSERT_EQUAL_STRING("FieldAP", cfg.saved[0].ssid);
  TEST_ASSERT_EQUAL_STRING("secret123", findSavedPassword(cfg, "HomeNet"));

  // Adding a 5th evicts oldest ("HomeNet") and moves new to MRU slot 0
  TEST_ASSERT_TRUE(upsertSavedNetwork(cfg, "FifthNet", "five"));
  TEST_ASSERT_EQUAL_UINT8(4, cfg.savedCount);
  TEST_ASSERT_EQUAL_STRING("FifthNet", cfg.saved[0].ssid);
  TEST_ASSERT_NULL(findSavedPassword(cfg, "HomeNet"));

  // Updating existing SSID moves it to MRU slot 0 with new password
  TEST_ASSERT_TRUE(upsertSavedNetwork(cfg, "OfficeWiFi", "newpass"));
  TEST_ASSERT_EQUAL_UINT8(4, cfg.savedCount);
  TEST_ASSERT_EQUAL_STRING("OfficeWiFi", cfg.saved[0].ssid);
  TEST_ASSERT_EQUAL_STRING("newpass", findSavedPassword(cfg, "OfficeWiFi"));

  // Forget removes cleanly
  TEST_ASSERT_TRUE(forgetSavedNetwork(cfg, "CafeGuest"));
  TEST_ASSERT_EQUAL_UINT8(3, cfg.savedCount);
  TEST_ASSERT_NULL(findSavedPassword(cfg, "CafeGuest"));

  // Sanitize resets unknown schema & strips control chars
  WifiConfig corrupt = cfg;
  corrupt.schemaVersion = 99;
  const WifiConfig reset = sanitizeWifiConfig(corrupt);
  TEST_ASSERT_EQUAL_UINT16(WifiConfig::kSchemaVersion, reset.schemaVersion);
  TEST_ASSERT_EQUAL_UINT8(0, reset.savedCount);
}

void test_hid_keyboard_and_trackball_mapping() {
  const auto a = asciiToHidReport('a');
  TEST_ASSERT_TRUE(a.valid);
  TEST_ASSERT_EQUAL_UINT8(0, a.modifiers);
  TEST_ASSERT_EQUAL_UINT8(0x04, a.keycode);

  const auto capZ = asciiToHidReport('Z');
  TEST_ASSERT_TRUE(capZ.valid);
  TEST_ASSERT_EQUAL_UINT8(kHidModLeftShift, capZ.modifiers);
  TEST_ASSERT_EQUAL_UINT8(0x1D, capZ.keycode);

  const auto atSign = asciiToHidReport('@');
  TEST_ASSERT_TRUE(atSign.valid);
  TEST_ASSERT_EQUAL_UINT8(kHidModLeftShift, atSign.modifiers);
  TEST_ASSERT_EQUAL_UINT8(0x1F, atSign.keycode);

  const auto enter = asciiToHidReport('\n');
  TEST_ASSERT_TRUE(enter.valid);
  TEST_ASSERT_EQUAL_UINT8(kHidKeyEnter, enter.keycode);

  const auto bs = asciiToHidReport('\b');
  TEST_ASSERT_TRUE(bs.valid);
  TEST_ASSERT_EQUAL_UINT8(kHidKeyBackspace, bs.keycode);

  TEST_ASSERT_FALSE(asciiToHidReport(0x01).valid);

  TEST_ASSERT_EQUAL_UINT8(kHidKeyUp, trackballToHidReport(TrackballAction::Up).keycode);
  TEST_ASSERT_EQUAL_UINT8(kHidKeyDown, trackballToHidReport(TrackballAction::Down).keycode);
  TEST_ASSERT_EQUAL_UINT8(kHidKeyLeft, trackballToHidReport(TrackballAction::Left).keycode);
  TEST_ASSERT_EQUAL_UINT8(kHidKeyRight, trackballToHidReport(TrackballAction::Right).keycode);
  TEST_ASSERT_EQUAL_UINT8(kHidKeyEnter, trackballToHidReport(TrackballAction::Click).keycode);
  TEST_ASSERT_FALSE(trackballToHidReport(TrackballAction::Hold).valid);
}

void test_map_download_estimate_geocoding_and_dark_filter() {
  MapDownloadPlan plan{};
  plan.centerLatDeg = 34.0522;
  plan.centerLonDeg = -118.2437;
  plan.radiusKm = 15;
  plan.minZoom = 4;
  plan.maxZoom = 12;
  plan.style = MapStyleId::Dark;

  const auto est = estimateMapDownload(plan);
  TEST_ASSERT_TRUE(est.tileCount > 20U);
  TEST_ASSERT_TRUE(est.tileCount < 600U);
  TEST_ASSERT_EQUAL_UINT32(est.tileCount * 14U, est.estKb);
  TEST_ASSERT_EQUAL_STRING("street", mapDownloadTargetDir(MapStyleId::Dark));
  TEST_ASSERT_EQUAL_STRING("topo", mapDownloadTargetDir(MapStyleId::Topo));

  double lat = 0.0;
  double lon = 0.0;
  TEST_ASSERT_TRUE(parseLatLonInput("37.7749, -122.4194", lat, lon));
  TEST_ASSERT_TRUE(std::fabs(lat - 37.7749) < 1e-4);
  TEST_ASSERT_TRUE(std::fabs(lon - (-122.4194)) < 1e-4);
  TEST_ASSERT_FALSE(parseLatLonInput("95.0, 10.0", lat, lon));
  TEST_ASSERT_FALSE(parseLatLonInput("San Diego", lat, lon));

  const char* sampleJson =
      "[{\"place_id\":123,\"lat\":\"32.715736\",\"lon\":\"-117.161087\","
      "\"display_name\":\"San Diego, California, USA\"}]";
  char place[48]{};
  TEST_ASSERT_TRUE(parseNominatimLatLon(sampleJson, lat, lon, place, sizeof(place)));
  TEST_ASSERT_TRUE(std::fabs(lat - 32.715736) < 1e-4);
  TEST_ASSERT_TRUE(std::fabs(lon - (-117.161087)) < 1e-4);
  TEST_ASSERT_EQUAL_STRING("San Diego, California, USA", place);

  // Dark street filter should invert pure white (0xFFFF) to dark slate, and black (0x0000) to light
  uint16_t px[2] = {0xFFFFU, 0x0000U};
  applyDarkStreetFilterRgb565(px, 2);
  const uint32_t darkLuma = ((px[0] >> 11) & 0x1FU) + ((px[0] >> 6) & 0x1FU) + (px[0] & 0x1FU);
  const uint32_t lightLuma = ((px[1] >> 11) & 0x1FU) + ((px[1] >> 6) & 0x1FU) + (px[1] & 0x1FU);
  TEST_ASSERT_TRUE(darkLuma < 12U);
  TEST_ASSERT_TRUE(lightLuma > 65U);
}

void test_safe_paths_notes_and_size_formatting() {
  char buf[64]{};
  TEST_ASSERT_TRUE(joinSafePath("/", "notes", buf, sizeof(buf)));
  TEST_ASSERT_EQUAL_STRING("/notes", buf);
  TEST_ASSERT_TRUE(joinSafePath("/maps", "dark", buf, sizeof(buf)));
  TEST_ASSERT_EQUAL_STRING("/maps/dark", buf);
  TEST_ASSERT_FALSE(joinSafePath("/maps", "../etc", buf, sizeof(buf)));
  TEST_ASSERT_FALSE(joinSafePath("/maps", "a/b", buf, sizeof(buf)));

  parentDirPath("/maps/dark", buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("/maps", buf);
  parentDirPath("/maps", buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("/", buf);
  parentDirPath("/", buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("/", buf);

  sanitizeNoteFilename("Field Log #1!", buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("Field_Log_1.txt", buf);
  sanitizeNoteFilename("already.txt", buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("already.txt", buf);
  sanitizeNoteFilename("   ", buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("note.txt", buf);

  TEST_ASSERT_TRUE(isTextViewableExt("main.lua"));
  TEST_ASSERT_TRUE(isTextViewableExt("README.MD"));
  TEST_ASSERT_FALSE(isTextViewableExt("tile.jpg"));
  TEST_ASSERT_TRUE(isWavExt("memo_0001.WAV"));

  formatByteSize(512, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("512 B", buf);
  formatByteSize(1536, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("1.5 KB", buf);
  formatByteSize(5ULL * 1024ULL * 1024ULL, buf, sizeof(buf));
  TEST_ASSERT_EQUAL_STRING("5.0 MB", buf);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_wifi_config_upsert_forget_and_sanitize);
  RUN_TEST(test_hid_keyboard_and_trackball_mapping);
  RUN_TEST(test_map_download_estimate_geocoding_and_dark_filter);
  RUN_TEST(test_safe_paths_notes_and_size_formatting);
  return UNITY_END();
}
