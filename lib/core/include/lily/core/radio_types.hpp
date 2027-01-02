#pragma once

#include <cstddef>
#include <cstdint>

namespace lily::core {

constexpr uint16_t kRadioConfigSchemaVersion = 1;

enum class RadioProfile : uint8_t {
  Meshtastic = 0,
  MeshCore,
  RawLoRa,
  Reticulum,
};

enum class RegionId : uint8_t {
  US = 0,
  EU_868,
  EU_433,
  ANZ,
  NZ_865,
  JP,
  KR,
  TW,
  CN,
  IN,
  RU,
  TH,
  UA_433,
  UA_868,
  MY_433,
  MY_919,
  SG_923,
  PH_433,
  PH_868,
  PH_915,
  Wideband,
  Count,
};

enum class ModemPresetId : uint8_t {
  // Meshtastic 9 official presets (sync 0x2B, preamble 16)
  MeshLongFast = 0,
  MeshLongModerate,
  MeshLongSlow,
  MeshVeryLongSlow,
  MeshMediumFast,
  MeshMediumSlow,
  MeshShortFast,
  MeshShortSlow,
  MeshShortTurbo,

  // MeshCore regional presets (sync 0x12, preamble 16)
  MeshCoreUsCa,
  MeshCoreEuUkNarrow,
  MeshCoreEuUkLongRange,
  MeshCoreAuNz,
  MeshCoreNzNarrow,

  // Raw LoRa quick presets (matching UI concept)
  RawLongRange,
  RawBalanced,
  RawFast,

  // Additional regional/community presets
  MeshLongTurbo,   // Official Meshtastic LongTurbo (SF11, BW 500, CR 4/8, US slot 14 = 908.750 MHz)
  MeshCoreUsWest,  // West Coast / SoCal MeshCore (927.875 MHz, SF7, BW 62.5, CR 4/5)

  Custom,
  ReticulumDefault,      // Appended after Custom to preserve existing NVS enum values
  ReticulumColumbaUs,    // Columba US Slot 50: 914.625 MHz, SF11, BW 250 kHz, CR 4/5
  ReticulumUsCommunity,  // US Community RNode: 914.875 MHz, SF8, BW 125 kHz, CR 4/5
  Count,
};

struct RadioConfig {
  uint16_t schemaVersion = kRadioConfigSchemaVersion;
  RadioProfile profile = RadioProfile::Meshtastic;
  RegionId region = RegionId::US;
  ModemPresetId preset = ModemPresetId::MeshLongFast;

  uint32_t freqKhz = 906875U;
  uint32_t bwHz = 250000U;
  uint8_t sf = 11;
  uint8_t crDenom = 5;  // 5..8 -> CR 4/5..4/8
  int8_t txPowerDbm = 22;
  uint16_t preambleLen = 16;
  uint8_t syncWord = 0x2B;
  uint16_t channelSlot = 0;  // 0 = auto-hash default slot for Meshtastic

  bool crcEnabled = true;
  bool invertIq = false;
  bool boostedRxGain = true;
  bool powerSaveRx = false;
};

inline RadioConfig defaultRadioConfig() {
  return RadioConfig{};
}

inline uint8_t countRadioConfigDiffs(const RadioConfig& a, const RadioConfig& b) {
  uint8_t diffs = 0;
  if (a.profile != b.profile) ++diffs;
  if (a.region != b.region) ++diffs;
  if (a.freqKhz != b.freqKhz) ++diffs;
  if (a.bwHz != b.bwHz) ++diffs;
  if (a.sf != b.sf) ++diffs;
  if (a.crDenom != b.crDenom) ++diffs;
  if (a.txPowerDbm != b.txPowerDbm) ++diffs;
  if (a.preambleLen != b.preambleLen) ++diffs;
  if (a.syncWord != b.syncWord) ++diffs;
  if (a.crcEnabled != b.crcEnabled) ++diffs;
  if (a.invertIq != b.invertIq) ++diffs;
  if (a.boostedRxGain != b.boostedRxGain) ++diffs;
  if (a.powerSaveRx != b.powerSaveRx) ++diffs;
  return diffs;
}

inline const char* profileName(RadioProfile p) {
  switch (p) {
    case RadioProfile::Meshtastic:
      return "Meshtastic";
    case RadioProfile::MeshCore:
      return "MeshCore";
    case RadioProfile::RawLoRa:
      return "Raw LoRa";
    case RadioProfile::Reticulum:
      return "Reticulum";
  }
  return "LoRa";
}

inline const char* syncWordLabel(uint8_t sw) {
  if (sw == 0x2B) {
    return "0x2B · Meshtastic";
  }
  if (sw == 0x12) {
    return "0x12 · MeshCore/Priv";
  }
  if (sw == 0x34) {
    return "0x34 · LoRaWAN Pub";
  }
  return "Custom";
}

}  // namespace lily::core
