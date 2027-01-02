#pragma once

#include <cstddef>
#include <cstdint>
#include "lily/core/radio_types.hpp"
#include "lily/core/rnode_protocol.hpp"
#include "lily/core/version.hpp"

namespace lily::core {

struct RegionInfo {
  RegionId id;
  const char* code;
  const char* label;
  uint32_t freqStartKhz;
  uint32_t freqEndKhz;
  int8_t maxPowerDbm;
  uint8_t dutyCyclePct;
};

struct PresetInfo {
  ModemPresetId id;
  RadioProfile profile;
  const char* shortName;
  const char* presetChannelName;  // Used for Meshtastic default slot hash
  uint8_t sf;
  uint32_t bwHz;
  uint8_t crDenom;
  uint16_t preambleLen;
  uint8_t syncWord;
  bool hasFixedRegionFreq;
  RegionId fixedRegion;
  uint32_t fixedFreqKhz;
};

namespace detail {

inline constexpr RegionInfo kRegions[] = {
    {RegionId::US, "US", "US 902-928 MHz", 902000U, 928000U, 30, 100},
    {RegionId::EU_868, "EU_868", "EU 869.4-869.65 MHz", 869400U, 869650U, 27, 10},
    {RegionId::EU_433, "EU_433", "EU 433-434 MHz", 433000U, 434000U, 12, 10},
    {RegionId::ANZ, "ANZ", "AU/NZ 915-928 MHz", 915000U, 928000U, 30, 100},
    {RegionId::NZ_865, "NZ_865", "NZ 864-868 MHz", 864000U, 868000U, 30, 100},
    {RegionId::JP, "JP", "JP 920.5-923.5 MHz", 920500U, 923500U, 13, 100},
    {RegionId::KR, "KR", "KR 920-923 MHz", 920000U, 923000U, 23, 100},
    {RegionId::TW, "TW", "TW 920-925 MHz", 920000U, 925000U, 27, 100},
    {RegionId::CN, "CN", "CN 470-510 MHz", 470000U, 510000U, 19, 100},
    {RegionId::IN, "IN", "IN 865-867 MHz", 865000U, 867000U, 30, 100},
    {RegionId::RU, "RU", "RU 868.7-869.2 MHz", 868700U, 869200U, 20, 100},
    {RegionId::TH, "TH", "TH 920-925 MHz", 920000U, 925000U, 16, 100},
    {RegionId::UA_433, "UA_433", "UA 433-434.7 MHz", 433000U, 434700U, 10, 10},
    {RegionId::UA_868, "UA_868", "UA 868-868.6 MHz", 868000U, 868600U, 14, 1},
    {RegionId::MY_433, "MY_433", "MY 433-435 MHz", 433000U, 435000U, 20, 100},
    {RegionId::MY_919, "MY_919", "MY 919-924 MHz", 919000U, 924000U, 27, 100},
    {RegionId::SG_923, "SG_923", "SG 917-925 MHz", 917000U, 925000U, 20, 100},
    {RegionId::PH_433, "PH_433", "PH 433-434.7 MHz", 433000U, 434700U, 10, 100},
    {RegionId::PH_868, "PH_868", "PH 868-869.4 MHz", 868000U, 869400U, 14, 100},
    {RegionId::PH_915, "PH_915", "PH 915-918 MHz", 915000U, 918000U, 27, 100},
    {RegionId::Wideband, "WIDE", "Wide 150-960 MHz", 150000U, 960000U, 30, 100},
};

inline constexpr PresetInfo kPresets[] = {
    // Meshtastic 9 presets
    {ModemPresetId::MeshLongFast, RadioProfile::Meshtastic, "LongFast", "LongFast", 11, 250000U, 5,
     16, 0x2B, false, RegionId::US, 0},
    {ModemPresetId::MeshLongModerate, RadioProfile::Meshtastic, "LongMod", "LongMod", 11, 125000U,
     8, 16, 0x2B, false, RegionId::US, 0},
    {ModemPresetId::MeshLongSlow, RadioProfile::Meshtastic, "LongSlow", "LongSlow", 12, 125000U, 8,
     16, 0x2B, false, RegionId::US, 0},
    {ModemPresetId::MeshVeryLongSlow, RadioProfile::Meshtastic, "VeryLong", "VLongSlow", 12,
     62500U, 8, 16, 0x2B, false, RegionId::US, 0},
    {ModemPresetId::MeshMediumFast, RadioProfile::Meshtastic, "MedFast", "MediumFast", 9, 250000U,
     5, 16, 0x2B, false, RegionId::US, 0},
    {ModemPresetId::MeshMediumSlow, RadioProfile::Meshtastic, "MedSlow", "MediumSlow", 10, 250000U,
     5, 16, 0x2B, false, RegionId::US, 0},
    {ModemPresetId::MeshShortFast, RadioProfile::Meshtastic, "ShortFast", "ShortFast", 7, 250000U,
     5, 16, 0x2B, false, RegionId::US, 0},
    {ModemPresetId::MeshShortSlow, RadioProfile::Meshtastic, "ShortSlow", "ShortSlow", 8, 250000U,
     5, 16, 0x2B, false, RegionId::US, 0},
    {ModemPresetId::MeshShortTurbo, RadioProfile::Meshtastic, "ShortTurbo", "ShortTurbo", 7,
     500000U, 5, 16, 0x2B, false, RegionId::US, 0},

    // MeshCore regional presets (official MeshCore v1.14+: preambleLen = 32 for SF <= 8, 16 for SF > 8)
    {ModemPresetId::MeshCoreUsCa, RadioProfile::MeshCore, "MC US/CA", "MeshCore", 7, 62500U, 5, 32,
     0x12, true, RegionId::US, 910525U},
    {ModemPresetId::MeshCoreEuUkNarrow, RadioProfile::MeshCore, "MC EU Nar", "MeshCore", 8, 62500U,
     8, 32, 0x12, true, RegionId::EU_868, 869618U},
    {ModemPresetId::MeshCoreEuUkLongRange, RadioProfile::MeshCore, "MC EU Long", "MeshCore", 11,
     250000U, 5, 16, 0x12, true, RegionId::EU_868, 869525U},
    {ModemPresetId::MeshCoreAuNz, RadioProfile::MeshCore, "MC AU/NZ", "MeshCore", 8, 62500U, 5, 32,
     0x12, true, RegionId::ANZ, 915800U},
    {ModemPresetId::MeshCoreNzNarrow, RadioProfile::MeshCore, "MC NZ Nar", "MeshCore", 8, 62500U, 5,
     32, 0x12, true, RegionId::ANZ, 917375U},

    // Raw LoRa quick presets
    {ModemPresetId::RawLongRange, RadioProfile::RawLoRa, "Long range", "Raw", 12, 125000U, 5, 8,
     0x12, false, RegionId::US, 0},
    {ModemPresetId::RawBalanced, RadioProfile::RawLoRa, "Balanced", "Raw", 9, 125000U, 5, 8, 0x12,
     false, RegionId::US, 0},
    {ModemPresetId::RawFast, RadioProfile::RawLoRa, "Fast", "Raw", 7, 250000U, 5, 8, 0x12, false,
     RegionId::US, 0},

    // Additional official & community regional presets
    {ModemPresetId::MeshLongTurbo, RadioProfile::Meshtastic, "LongTurbo", "LongTurbo", 11, 500000U,
     8, 16, 0x2B, false, RegionId::US, 0},
    {ModemPresetId::MeshCoreUsWest, RadioProfile::MeshCore, "MC US West", "MeshCore", 7, 62500U, 5,
     32, 0x12, true, RegionId::US, 927875U},

    {ModemPresetId::Custom, RadioProfile::RawLoRa, "Custom", "Custom", 9, 125000U, 5, 8, 0x12,
     false, RegionId::US, 0},

    // Reticulum RNode presets (sync 0x12, preamble 18)
    {ModemPresetId::ReticulumDefault, RadioProfile::Reticulum, "RNS Default", "Reticulum", 8,
     125000U, 5, 18, 0x12, false, RegionId::US, 0},
    {ModemPresetId::ReticulumColumbaUs, RadioProfile::Reticulum, "Columba US", "Reticulum", 11,
     250000U, 5, 18, 0x12, true, RegionId::US, 914625U},
    {ModemPresetId::ReticulumUsCommunity, RadioProfile::Reticulum, "US 914.875", "Reticulum", 8,
     125000U, 5, 18, 0x12, true, RegionId::US, 914875U},
};

inline uint32_t djb2Hash(const char* str) {
  uint32_t hash = 5381U;
  if (str == nullptr) {
    return hash;
  }
  while (*str != '\0') {
    hash = ((hash << 5) + hash) + static_cast<uint8_t>(*str);
    ++str;
  }
  return hash;
}

inline uint32_t snapBandwidthHz(uint32_t bwHz) {
  if (bwHz < 93750U) return 62500U;
  if (bwHz < 187500U) return 125000U;
  if (bwHz < 375000U) return 250000U;
  return 500000U;
}

}  // namespace detail

inline constexpr uint32_t kRadioMinFreqKhz = 150000U;
inline constexpr uint32_t kRadioMaxFreqKhz = 960000U;

inline constexpr size_t regionCount() {
  return sizeof(detail::kRegions) / sizeof(detail::kRegions[0]);
}

inline const RegionInfo& regionByIndex(size_t idx) {
  return detail::kRegions[idx < regionCount() ? idx : 0];
}

inline const RegionInfo& regionInfo(RegionId id) {
  const size_t idx = static_cast<size_t>(id);
  return regionByIndex(idx < regionCount() ? idx : 0);
}

inline bool isFrequencyInRegion(RegionId region, uint32_t freqKhz) {
  const RegionInfo& r = regionInfo(region);
  return freqKhz >= r.freqStartKhz && freqKhz <= r.freqEndKhz;
}

inline bool parseFrequencyKhz(const char* text, uint32_t& outKhz) {
  if (text == nullptr) {
    return false;
  }
  const char* p = text;
  while (*p == ' ' || *p == '\t') {
    ++p;
  }
  if (*p < '0' || *p > '9') {
    return false;
  }

  uint32_t mhz = 0;
  uint8_t intDigits = 0;
  while (*p >= '0' && *p <= '9') {
    if (intDigits >= 4) {
      return false;
    }
    mhz = mhz * 10U + static_cast<uint32_t>(*p - '0');
    ++intDigits;
    ++p;
  }

  uint32_t fracKhz = 0;
  if (*p == '.') {
    ++p;
    uint32_t weight = 100U;
    uint8_t fracDigits = 0;
    bool roundUp = false;
    while (*p >= '0' && *p <= '9') {
      const uint32_t d = static_cast<uint32_t>(*p - '0');
      if (weight >= 1U) {
        fracKhz += d * weight;
        weight /= 10U;
      } else if (fracDigits == 3U && d >= 5U) {
        roundUp = true;
      }
      ++fracDigits;
      ++p;
    }
    if (roundUp) {
      ++fracKhz;
    }
  }

  while (*p == ' ' || *p == '\t') {
    ++p;
  }
  if (*p != '\0') {
    return false;
  }

  const uint32_t totalKhz = mhz * 1000U + fracKhz;
  if (totalKhz < kRadioMinFreqKhz || totalKhz > kRadioMaxFreqKhz) {
    return false;
  }
  outKhz = totalKhz;
  return true;
}

inline constexpr size_t presetCount() {
  return sizeof(detail::kPresets) / sizeof(detail::kPresets[0]);
}

inline const PresetInfo& presetInfo(ModemPresetId id) {
  const size_t idx = static_cast<size_t>(id);
  return detail::kPresets[idx < presetCount() ? idx : 0];
}

inline uint16_t meshtasticSlotCount(RegionId region, uint32_t bwHz) {
  const RegionInfo& r = regionInfo(region);
  const uint32_t bwKhz = detail::snapBandwidthHz(bwHz) / 1000U;
  const uint32_t spanKhz = r.freqEndKhz - r.freqStartKhz;
  const uint32_t slots = (bwKhz > 0 && spanKhz >= bwKhz) ? (spanKhz / bwKhz) : 1U;
  return static_cast<uint16_t>(slots < 1U ? 1U : slots);
}

inline uint16_t defaultMeshtasticSlot(RegionId region,
                                      uint32_t bwHz,
                                      const char* channelName = "LongFast") {
  const uint16_t numSlots = meshtasticSlotCount(region, bwHz);
  const uint32_t zeroBased = detail::djb2Hash(channelName) % numSlots;
  return static_cast<uint16_t>(zeroBased + 1U);
}

inline uint32_t computeMeshtasticSlotFreqKhz(RegionId region,
                                             uint32_t bwHz,
                                             uint16_t oneBasedSlot,
                                             const char* channelName = "LongFast") {
  const RegionInfo& r = regionInfo(region);
  const uint32_t bwKhz = detail::snapBandwidthHz(bwHz) / 1000U;
  const uint16_t numSlots = meshtasticSlotCount(region, bwHz);

  uint16_t slot = oneBasedSlot;
  if (slot == 0) {
    slot = defaultMeshtasticSlot(region, bwHz, channelName);
  }
  if (slot > numSlots) {
    slot = numSlots;
  }

  // Exact Meshtastic center formula: freqStart + (bw/2) + (slot - 1) * bw
  const uint32_t halfBwKhz = bwKhz / 2U;
  uint32_t freqKhz = r.freqStartKhz + halfBwKhz + static_cast<uint32_t>(slot - 1U) * bwKhz;
  if (freqKhz > r.freqEndKhz) {
    freqKhz = r.freqStartKhz + (r.freqEndKhz - r.freqStartKhz) / 2U;
  }
  return freqKhz;
}

inline RadioConfig sanitizeRadioConfig(RadioConfig in,
                                       int8_t boardMaxPowerDbm = kMaxTxPowerDbm) {
  if (in.schemaVersion != kRadioConfigSchemaVersion) {
    return defaultRadioConfig();
  }
  RadioConfig out = in;
  if (static_cast<size_t>(out.region) >= regionCount()) {
    out.region = RegionId::US;
  }
  if (static_cast<size_t>(out.preset) >= presetCount()) {
    out.preset = ModemPresetId::Custom;
  }

  const RegionInfo& r = regionInfo(out.region);
  out.bwHz = (out.profile == RadioProfile::Reticulum) ? rnode::snapBandwidthHz(out.bwHz)
                                                      : detail::snapBandwidthHz(out.bwHz);
  if (out.sf < 5) out.sf = 5;
  if (out.sf > 12) out.sf = 12;
  if (out.crDenom < 5) out.crDenom = 5;
  if (out.crDenom > 8) out.crDenom = 8;
  const uint16_t maxPreamble = (out.profile == RadioProfile::Reticulum) ? 256U : 64U;
  if (out.preambleLen < 4) out.preambleLen = 4;
  if (out.preambleLen > maxPreamble) out.preambleLen = maxPreamble;

  if (boardMaxPowerDbm < 2) boardMaxPowerDbm = 2;
  if (boardMaxPowerDbm > 30) boardMaxPowerDbm = 30;
  if (out.txPowerDbm < -9) out.txPowerDbm = -9;
  if (out.txPowerDbm > r.maxPowerDbm) out.txPowerDbm = r.maxPowerDbm;
  if (out.txPowerDbm > boardMaxPowerDbm) out.txPowerDbm = boardMaxPowerDbm;

  if (out.freqKhz < r.freqStartKhz || out.freqKhz > r.freqEndKhz) {
    if (out.profile == RadioProfile::Reticulum) {
      if (out.freqKhz < kRadioMinFreqKhz || out.freqKhz > kRadioMaxFreqKhz) {
        out.freqKhz = (out.region == RegionId::US) ? 915000U
                                                   : (r.freqStartKhz + r.freqEndKhz) / 2U;
      } else {
        out.region = RegionId::Wideband;
      }
    } else {
      out.freqKhz = computeMeshtasticSlotFreqKhz(out.region, out.bwHz, 0, "LongFast");
    }
  }
  return out;
}

inline void applyPresetToConfig(RadioConfig& cfg, ModemPresetId presetId) {
  const PresetInfo& p = presetInfo(presetId);
  cfg.preset = p.id;
  cfg.profile = p.profile;
  cfg.sf = p.sf;
  cfg.bwHz = p.bwHz;
  cfg.crDenom = p.crDenom;
  cfg.preambleLen = p.preambleLen;
  cfg.syncWord = p.syncWord;
  cfg.crcEnabled = true;

  if (p.hasFixedRegionFreq) {
    cfg.region = p.fixedRegion;
    cfg.freqKhz = p.fixedFreqKhz;
  } else if (p.profile == RadioProfile::Meshtastic) {
    cfg.freqKhz = computeMeshtasticSlotFreqKhz(cfg.region, cfg.bwHz, cfg.channelSlot,
                                               p.presetChannelName);
  } else if (p.profile == RadioProfile::Reticulum) {
    const RegionInfo& r = regionInfo(cfg.region);
    if (cfg.region == RegionId::US) {
      cfg.freqKhz = 915000U;
    } else if (cfg.freqKhz < r.freqStartKhz || cfg.freqKhz > r.freqEndKhz) {
      cfg.freqKhz = (r.freqStartKhz + r.freqEndKhz) / 2U;
    }
  } else {
    const RegionInfo& r = regionInfo(cfg.region);
    if (cfg.freqKhz < r.freqStartKhz || cfg.freqKhz > r.freqEndKhz) {
      cfg.freqKhz = (r.freqStartKhz + r.freqEndKhz) / 2U;
    }
  }
  cfg = sanitizeRadioConfig(cfg);
}

inline ModemPresetId detectMatchingPreset(const RadioConfig& cfg) {
  ModemPresetId genericMatch = ModemPresetId::Custom;
  for (size_t i = 0; i < presetCount(); ++i) {
    const PresetInfo& p = detail::kPresets[i];
    if (p.id == ModemPresetId::Custom) {
      continue;
    }
    if (p.profile == cfg.profile && p.sf == cfg.sf && p.bwHz == cfg.bwHz &&
        p.crDenom == cfg.crDenom && p.syncWord == cfg.syncWord) {
      if (p.hasFixedRegionFreq) {
        if (p.fixedFreqKhz == cfg.freqKhz) {
          return p.id;
        }
      } else if (genericMatch == ModemPresetId::Custom) {
        genericMatch = p.id;
      }
    }
  }
  return genericMatch;
}

}  // namespace lily::core
