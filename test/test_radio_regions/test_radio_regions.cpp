#include <unity.h>

#include "lily/core/radio_regions.hpp"
#include "lily/core/radio_types.hpp"

using namespace lily::core;

void test_all_21_regions_have_valid_bounds_and_codes() {
  TEST_ASSERT_EQUAL_UINT32(21, regionCount());
  for (size_t i = 0; i < regionCount(); ++i) {
    const RegionInfo& r = regionByIndex(i);
    TEST_ASSERT_NOT_NULL(r.code);
    TEST_ASSERT_NOT_NULL(r.label);
    TEST_ASSERT_TRUE(r.freqStartKhz >= 150000U);
    TEST_ASSERT_TRUE(r.freqEndKhz <= 960000U);
    TEST_ASSERT_TRUE(r.freqEndKhz > r.freqStartKhz);
    TEST_ASSERT_TRUE(r.maxPowerDbm >= 10 && r.maxPowerDbm <= 22);
  }
}

void test_meshtastic_default_slot_frequencies_match_official_spec() {
  // US LongFast (250 kHz): slot 20 -> 906.875 MHz
  TEST_ASSERT_EQUAL_UINT16(20, defaultMeshtasticSlot(RegionId::US, 250000U, "LongFast"));
  TEST_ASSERT_EQUAL_UINT32(906875U, computeMeshtasticSlotFreqKhz(RegionId::US, 250000U, 0, "LongFast"));
  TEST_ASSERT_EQUAL_UINT32(906875U, computeMeshtasticSlotFreqKhz(RegionId::US, 250000U, 20, "LongFast"));

  // EU_868 LongFast (250 kHz): slot 1 -> 869.525 MHz
  TEST_ASSERT_EQUAL_UINT32(869525U, computeMeshtasticSlotFreqKhz(RegionId::EU_868, 250000U, 0, "LongFast"));

  // EU_433 LongFast (250 kHz): slot 4 -> 433.875 MHz
  TEST_ASSERT_EQUAL_UINT32(433875U, computeMeshtasticSlotFreqKhz(RegionId::EU_433, 250000U, 0, "LongFast"));

  // ANZ LongFast (250 kHz): slot 20 -> 919.875 MHz
  TEST_ASSERT_EQUAL_UINT32(919875U, computeMeshtasticSlotFreqKhz(RegionId::ANZ, 250000U, 0, "LongFast"));
}

void test_meshcore_presets_configure_narrow_bw_and_private_syncword() {
  RadioConfig cfg = defaultRadioConfig();

  applyPresetToConfig(cfg, ModemPresetId::MeshCoreUsCa);
  TEST_ASSERT_EQUAL(RadioProfile::MeshCore, cfg.profile);
  TEST_ASSERT_EQUAL(RegionId::US, cfg.region);
  TEST_ASSERT_EQUAL_UINT32(910525U, cfg.freqKhz);
  TEST_ASSERT_EQUAL_UINT32(62500U, cfg.bwHz);
  TEST_ASSERT_EQUAL_UINT8(7, cfg.sf);
  TEST_ASSERT_EQUAL_UINT8(5, cfg.crDenom);
  TEST_ASSERT_EQUAL_HEX8(0x12, cfg.syncWord);

  applyPresetToConfig(cfg, ModemPresetId::MeshCoreEuUkNarrow);
  TEST_ASSERT_EQUAL(RegionId::EU_868, cfg.region);
  TEST_ASSERT_EQUAL_UINT32(869618U, cfg.freqKhz);
  TEST_ASSERT_EQUAL_UINT32(62500U, cfg.bwHz);
  TEST_ASSERT_EQUAL_UINT8(8, cfg.sf);
  TEST_ASSERT_EQUAL_UINT8(8, cfg.crDenom);
  TEST_ASSERT_EQUAL_HEX8(0x12, cfg.syncWord);

  applyPresetToConfig(cfg, ModemPresetId::MeshCoreAuNz);
  TEST_ASSERT_EQUAL(RegionId::ANZ, cfg.region);
  TEST_ASSERT_EQUAL_UINT32(915800U, cfg.freqKhz);
  TEST_ASSERT_EQUAL_HEX8(0x12, cfg.syncWord);
}

void test_meshtastic_presets_use_0x2b_syncword_and_exact_modulation() {
  RadioConfig cfg = defaultRadioConfig();
  cfg.region = RegionId::US;
  applyPresetToConfig(cfg, ModemPresetId::MeshLongFast);
  TEST_ASSERT_EQUAL(RadioProfile::Meshtastic, cfg.profile);
  TEST_ASSERT_EQUAL_HEX8(0x2B, cfg.syncWord);
  TEST_ASSERT_EQUAL_UINT8(16, cfg.preambleLen);
  TEST_ASSERT_EQUAL_UINT8(11, cfg.sf);
  TEST_ASSERT_EQUAL_UINT32(250000U, cfg.bwHz);
  TEST_ASSERT_EQUAL_UINT8(5, cfg.crDenom);
  TEST_ASSERT_EQUAL_UINT32(906875U, cfg.freqKhz);

  applyPresetToConfig(cfg, ModemPresetId::MeshShortTurbo);
  TEST_ASSERT_EQUAL_UINT8(7, cfg.sf);
  TEST_ASSERT_EQUAL_UINT32(500000U, cfg.bwHz);
  TEST_ASSERT_EQUAL_HEX8(0x2B, cfg.syncWord);
}

void test_sanitize_and_staged_diff_counter() {
  RadioConfig bad{};
  bad.schemaVersion = kRadioConfigSchemaVersion;
  bad.region = RegionId::EU_433;
  bad.freqKhz = 999999U;   // way above EU_433
  bad.txPowerDbm = 22;     // above EU_433 max 12 dBm
  bad.sf = 15;             // invalid
  bad.bwHz = 100000U;      // snaps to nearest valid BW
  bad.crDenom = 9;         // clamps to 8

  const RadioConfig clean = sanitizeRadioConfig(bad);
  TEST_ASSERT_TRUE(clean.freqKhz >= 433000U && clean.freqKhz <= 434000U);
  TEST_ASSERT_EQUAL_INT8(12, clean.txPowerDbm);
  TEST_ASSERT_EQUAL_UINT8(12, clean.sf);
  TEST_ASSERT_EQUAL_UINT32(125000U, clean.bwHz);
  TEST_ASSERT_EQUAL_UINT8(8, clean.crDenom);

  RadioConfig staged = clean;
  TEST_ASSERT_EQUAL_UINT8(0, countRadioConfigDiffs(staged, clean));
  staged.sf = 9;
  staged.crcEnabled = !clean.crcEnabled;
  TEST_ASSERT_EQUAL_UINT8(2, countRadioConfigDiffs(staged, clean));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_all_21_regions_have_valid_bounds_and_codes);
  RUN_TEST(test_meshtastic_default_slot_frequencies_match_official_spec);
  RUN_TEST(test_meshcore_presets_configure_narrow_bw_and_private_syncword);
  RUN_TEST(test_meshtastic_presets_use_0x2b_syncword_and_exact_modulation);
  RUN_TEST(test_sanitize_and_staged_diff_counter);
  return UNITY_END();
}
