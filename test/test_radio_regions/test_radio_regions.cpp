#include <unity.h>

#include "lily/core/lora_fem.hpp"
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
    TEST_ASSERT_TRUE(r.maxPowerDbm >= 10 && r.maxPowerDbm <= 30);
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

  applyPresetToConfig(cfg, ModemPresetId::MeshCoreUsWest);
  TEST_ASSERT_EQUAL(RadioProfile::MeshCore, cfg.profile);
  TEST_ASSERT_EQUAL(RegionId::US, cfg.region);
  TEST_ASSERT_EQUAL_UINT32(927875U, cfg.freqKhz);
  TEST_ASSERT_EQUAL_UINT32(62500U, cfg.bwHz);
  TEST_ASSERT_EQUAL_UINT8(7, cfg.sf);
  TEST_ASSERT_EQUAL_UINT8(5, cfg.crDenom);
  TEST_ASSERT_EQUAL_UINT8(32, cfg.preambleLen);
  TEST_ASSERT_EQUAL_HEX8(0x12, cfg.syncWord);
  TEST_ASSERT_EQUAL(ModemPresetId::MeshCoreUsWest, detectMatchingPreset(cfg));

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

  // Meshtastic LongTurbo (SoCal Mesh): US slot 14 -> 908.750 MHz, SF11, BW 500 kHz, CR 4/8
  TEST_ASSERT_EQUAL_UINT16(14, defaultMeshtasticSlot(RegionId::US, 500000U, "LongTurbo"));
  applyPresetToConfig(cfg, ModemPresetId::MeshLongTurbo);
  TEST_ASSERT_EQUAL(RadioProfile::Meshtastic, cfg.profile);
  TEST_ASSERT_EQUAL_HEX8(0x2B, cfg.syncWord);
  TEST_ASSERT_EQUAL_UINT8(16, cfg.preambleLen);
  TEST_ASSERT_EQUAL_UINT8(11, cfg.sf);
  TEST_ASSERT_EQUAL_UINT32(500000U, cfg.bwHz);
  TEST_ASSERT_EQUAL_UINT8(8, cfg.crDenom);
  TEST_ASSERT_EQUAL_UINT32(908750U, cfg.freqKhz);
  TEST_ASSERT_EQUAL(ModemPresetId::MeshLongTurbo, detectMatchingPreset(cfg));

  applyPresetToConfig(cfg, ModemPresetId::MeshShortTurbo);
  TEST_ASSERT_EQUAL_UINT8(7, cfg.sf);
  TEST_ASSERT_EQUAL_UINT32(500000U, cfg.bwHz);
  TEST_ASSERT_EQUAL_HEX8(0x2B, cfg.syncWord);
}

void test_sanitize_and_staged_diff_counter() {
  TEST_ASSERT_EQUAL_INT8(22, defaultRadioConfig().txPowerDbm);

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

void test_parse_frequency_khz_handles_exact_khz_and_rejects_invalid() {
  uint32_t khz = 0;
  TEST_ASSERT_TRUE(parseFrequencyKhz("908.750", khz));
  TEST_ASSERT_EQUAL_UINT32(908750U, khz);
  TEST_ASSERT_TRUE(isFrequencyInRegion(RegionId::US, khz));

  TEST_ASSERT_TRUE(parseFrequencyKhz("908.75", khz));
  TEST_ASSERT_EQUAL_UINT32(908750U, khz);

  TEST_ASSERT_TRUE(parseFrequencyKhz("908.7", khz));
  TEST_ASSERT_EQUAL_UINT32(908700U, khz);

  TEST_ASSERT_TRUE(parseFrequencyKhz("915", khz));
  TEST_ASSERT_EQUAL_UINT32(915000U, khz);

  TEST_ASSERT_TRUE(parseFrequencyKhz(" 869.618 ", khz));
  TEST_ASSERT_EQUAL_UINT32(869618U, khz);
  TEST_ASSERT_TRUE(isFrequencyInRegion(RegionId::EU_868, khz));
  TEST_ASSERT_FALSE(isFrequencyInRegion(RegionId::US, khz));
  TEST_ASSERT_TRUE(isFrequencyInRegion(RegionId::Wideband, khz));

  TEST_ASSERT_TRUE(parseFrequencyKhz("433.92", khz));
  TEST_ASSERT_EQUAL_UINT32(433920U, khz);

  // Sub-kHz rounding & carry
  TEST_ASSERT_TRUE(parseFrequencyKhz("908.7506", khz));
  TEST_ASSERT_EQUAL_UINT32(908751U, khz);
  TEST_ASSERT_TRUE(parseFrequencyKhz("908.9996", khz));
  TEST_ASSERT_EQUAL_UINT32(909000U, khz);

  // Hardware bounds (150-960 MHz)
  TEST_ASSERT_TRUE(parseFrequencyKhz("150.000", khz));
  TEST_ASSERT_EQUAL_UINT32(150000U, khz);
  TEST_ASSERT_TRUE(parseFrequencyKhz("960.000", khz));
  TEST_ASSERT_EQUAL_UINT32(960000U, khz);
  TEST_ASSERT_FALSE(parseFrequencyKhz("149.999", khz));
  TEST_ASSERT_FALSE(parseFrequencyKhz("960.001", khz));

  // Malformed strings
  TEST_ASSERT_FALSE(parseFrequencyKhz(nullptr, khz));
  TEST_ASSERT_FALSE(parseFrequencyKhz("", khz));
  TEST_ASSERT_FALSE(parseFrequencyKhz(".750", khz));
  TEST_ASSERT_FALSE(parseFrequencyKhz("908.7.5", khz));
  TEST_ASSERT_FALSE(parseFrequencyKhz("908abc", khz));
  TEST_ASSERT_FALSE(parseFrequencyKhz("-908.750", khz));
}

void test_lora_fem_power_conversion_and_board_tx_caps() {
  // Bare SX1262 (T-Deck Plus / Heltec V3): pass-through clamped to -9..22 dBm
  TEST_ASSERT_EQUAL_INT8(22, loraFemMaxOutputDbm(LoraFemType::None));
  TEST_ASSERT_EQUAL_INT8(22, femConvertTxPowerDbm(LoraFemType::None, 28));
  TEST_ASSERT_EQUAL_INT8(14, femConvertTxPowerDbm(LoraFemType::None, 14));
  TEST_ASSERT_EQUAL_INT8(-9, femConvertTxPowerDbm(LoraFemType::None, -20));

  // Heltec V4.0/V4.2 GC1109 FEM: calibrated gain table up to 28 dBm (max 21 dBm SX1262 drive)
  TEST_ASSERT_EQUAL_INT8(28, loraFemMaxOutputDbm(LoraFemType::Gc1109));
  TEST_ASSERT_EQUAL_INT8(21, femConvertTxPowerDbm(LoraFemType::Gc1109, 28));
  TEST_ASSERT_EQUAL_INT8(21, femConvertTxPowerDbm(LoraFemType::Gc1109, 30));  // clamped safely
  TEST_ASSERT_EQUAL_INT8(11, femConvertTxPowerDbm(LoraFemType::Gc1109, 22));
  TEST_ASSERT_EQUAL_INT8(16, femConvertTxPowerDbm(LoraFemType::Gc1109, 26));
  TEST_ASSERT_EQUAL_INT8(-1, femConvertTxPowerDbm(LoraFemType::Gc1109, 10));

  // Heltec V4.3 KCT8103L FEM: higher small-signal gain (13 dB) tapering to 7 dB at 28 dBm
  TEST_ASSERT_EQUAL_INT8(28, loraFemMaxOutputDbm(LoraFemType::Kct8103l));
  TEST_ASSERT_EQUAL_INT8(21, femConvertTxPowerDbm(LoraFemType::Kct8103l, 28));
  TEST_ASSERT_EQUAL_INT8(9, femConvertTxPowerDbm(LoraFemType::Kct8103l, 22));

  // Board ceiling + regional legal cap interaction:
  RadioConfig usHigh = defaultRadioConfig();
  usHigh.region = RegionId::US;
  usHigh.txPowerDbm = 28;
  TEST_ASSERT_EQUAL_INT8(22, sanitizeRadioConfig(usHigh, 22).txPowerDbm);  // V3/T-Deck cap
  TEST_ASSERT_EQUAL_INT8(28, sanitizeRadioConfig(usHigh, 28).txPowerDbm);  // Heltec V4 allowed

  RadioConfig euHigh = defaultRadioConfig();
  euHigh.region = RegionId::EU_868;
  euHigh.txPowerDbm = 28;
  TEST_ASSERT_EQUAL_INT8(27, sanitizeRadioConfig(euHigh, 28).txPowerDbm);  // EU_868 500 mW ERP cap

  RadioConfig jpHigh = defaultRadioConfig();
  jpHigh.region = RegionId::JP;
  jpHigh.txPowerDbm = 28;
  TEST_ASSERT_EQUAL_INT8(13, sanitizeRadioConfig(jpHigh, 28).txPowerDbm);  // JP legal cap enforced
}

void test_reticulum_presets_and_exact_detection() {
  RadioConfig cfg = defaultRadioConfig();
  cfg.region = RegionId::US;

  applyPresetToConfig(cfg, ModemPresetId::ReticulumDefault);
  TEST_ASSERT_EQUAL(RadioProfile::Reticulum, cfg.profile);
  TEST_ASSERT_EQUAL_UINT32(915000U, cfg.freqKhz);
  TEST_ASSERT_EQUAL_UINT32(125000U, cfg.bwHz);
  TEST_ASSERT_EQUAL_UINT8(8, cfg.sf);
  TEST_ASSERT_EQUAL_UINT8(5, cfg.crDenom);
  TEST_ASSERT_EQUAL_UINT16(18, cfg.preambleLen);
  TEST_ASSERT_EQUAL_HEX8(0x12, cfg.syncWord);
  TEST_ASSERT_EQUAL(ModemPresetId::ReticulumDefault, detectMatchingPreset(cfg));

  applyPresetToConfig(cfg, ModemPresetId::ReticulumColumbaUs);
  TEST_ASSERT_EQUAL(RadioProfile::Reticulum, cfg.profile);
  TEST_ASSERT_EQUAL(RegionId::US, cfg.region);
  TEST_ASSERT_EQUAL_UINT32(914625U, cfg.freqKhz);
  TEST_ASSERT_EQUAL_UINT32(250000U, cfg.bwHz);
  TEST_ASSERT_EQUAL_UINT8(11, cfg.sf);
  TEST_ASSERT_EQUAL_UINT8(5, cfg.crDenom);
  TEST_ASSERT_EQUAL(ModemPresetId::ReticulumColumbaUs, detectMatchingPreset(cfg));

  // US Community (914.875 / 125 / SF8) must disambiguate cleanly from generic ReticulumDefault
  applyPresetToConfig(cfg, ModemPresetId::ReticulumUsCommunity);
  TEST_ASSERT_EQUAL(RadioProfile::Reticulum, cfg.profile);
  TEST_ASSERT_EQUAL(RegionId::US, cfg.region);
  TEST_ASSERT_EQUAL_UINT32(914875U, cfg.freqKhz);
  TEST_ASSERT_EQUAL_UINT32(125000U, cfg.bwHz);
  TEST_ASSERT_EQUAL_UINT8(8, cfg.sf);
  TEST_ASSERT_EQUAL(ModemPresetId::ReticulumUsCommunity, detectMatchingPreset(cfg));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_all_21_regions_have_valid_bounds_and_codes);
  RUN_TEST(test_meshtastic_default_slot_frequencies_match_official_spec);
  RUN_TEST(test_meshcore_presets_configure_narrow_bw_and_private_syncword);
  RUN_TEST(test_meshtastic_presets_use_0x2b_syncword_and_exact_modulation);
  RUN_TEST(test_sanitize_and_staged_diff_counter);
  RUN_TEST(test_parse_frequency_khz_handles_exact_khz_and_rejects_invalid);
  RUN_TEST(test_lora_fem_power_conversion_and_board_tx_caps);
  RUN_TEST(test_reticulum_presets_and_exact_detection);
  return UNITY_END();
}
