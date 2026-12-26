#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "lily/core/companion_protocol.hpp"
#include "lily/core/crypto_primitives.hpp"
#include "lily/core/meshtastic_codec.hpp"
#include "lily/core/radio_regions.hpp"

// Official Meshtastic ChannelSet URL Codec (apponly.proto):
// - Format: https://meshtastic.org/e/#<base64url(ChannelSet)>
//           https://meshtastic.org/e/?add=true#<base64url(ChannelSet)>
// - ChannelSet:
//     repeated ChannelSettings settings = 1;  (psk=2, name=3, uplink=5, downlink=6)
//     Config.LoRaConfig lora_config = 2;      (use_preset=1, modem_preset=2, bw=3, sf=4, cr=5,
//                                              region=7, hop_limit=8, tx_enabled=9, tx_power=10,
//                                              channel_num=11, boosted_rx=13, override_freq=14)

namespace lily::core::meshtastic {

struct ChannelUrlEntry {
  char name[24]{};
  uint8_t psk[32]{};
  size_t pskLen = 0;  // Expanded (0, 16, or 32)
  bool uplinkEnabled = false;
  bool downlinkEnabled = false;
};

struct ChannelUrlDecoded {
  bool addMode = false;
  ChannelUrlEntry channels[8]{};
  size_t channelCount = 0;

  bool hasLora = false;
  bool usePreset = true;
  uint8_t modemPreset = 0;
  uint32_t bandwidthKhz = 0;
  uint8_t spreadFactor = 0;
  uint8_t codingRate = 0;
  RegionId region = RegionId::US;
  bool hasRegion = false;
  uint16_t channelNum = 0;
  int8_t txPowerDbm = 0;
  bool hasTxPower = false;
  float overrideFreqMhz = 0.0f;
};

namespace url_detail {

inline int base64UrlVal(char c) {
  if (c >= 'A' && c <= 'Z') return c - 'A';
  if (c >= 'a' && c <= 'z') return c - 'a' + 26;
  if (c >= '0' && c <= '9') return c - '0' + 52;
  if (c == '+' || c == '-') return 62;
  if (c == '/' || c == '_') return 63;
  return -1;
}

inline bool base64UrlDecode(const char* str, size_t strLen, uint8_t* out, size_t maxOut, size_t& outLen) {
  outLen = 0;
  if (str == nullptr || out == nullptr) return false;
  uint32_t acc = 0;
  int bits = 0;
  for (size_t i = 0; i < strLen; ++i) {
    const char c = str[i];
    if (c == '=' || c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
    const int v = base64UrlVal(c);
    if (v < 0) return false;
    acc = (acc << 6) | static_cast<uint32_t>(v);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      if (outLen >= maxOut) return false;
      out[outLen++] = static_cast<uint8_t>((acc >> bits) & 0xFFU);
    }
  }
  return outLen > 0;
}

inline size_t base64UrlEncodeNoPad(const uint8_t* data, size_t len, char* out, size_t outCap) {
  static constexpr char kTab[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
  if (data == nullptr || out == nullptr || outCap == 0) return 0;
  size_t w = 0;
  for (size_t i = 0; i < len; i += 3) {
    const uint32_t b0 = data[i];
    const uint32_t b1 = (i + 1 < len) ? data[i + 1] : 0U;
    const uint32_t b2 = (i + 2 < len) ? data[i + 2] : 0U;
    const uint32_t tri = (b0 << 16) | (b1 << 8) | b2;
    if (w + 1 >= outCap) return 0;
    out[w++] = kTab[(tri >> 18) & 0x3FU];
    if (w + 1 >= outCap) return 0;
    out[w++] = kTab[(tri >> 12) & 0x3FU];
    if (i + 1 < len) {
      if (w + 1 >= outCap) return 0;
      out[w++] = kTab[(tri >> 6) & 0x3FU];
    }
    if (i + 2 < len) {
      if (w + 1 >= outCap) return 0;
      out[w++] = kTab[tri & 0x3FU];
    }
  }
  out[w] = '\0';
  return w;
}

inline bool parseChannelSettingsPb(const uint8_t* buf, size_t len, ChannelUrlEntry& out) {
  out = ChannelUrlEntry{};
  size_t pos = 0;
  uint8_t rawPsk[32]{};
  size_t rawPskLen = 0;
  bool hasPskField = false;

  while (pos < len) {
    uint64_t tag = 0;
    if (!detail::pbReadVarint(buf, len, pos, tag)) return false;
    const uint32_t field = static_cast<uint32_t>(tag >> 3);
    const uint8_t wt = static_cast<uint8_t>(tag & 0x07U);

    if (field == 2U && wt == 2U) {
      uint64_t n = 0;
      if (!detail::pbReadVarint(buf, len, pos, n) || n > len - pos) return false;
      rawPskLen = (n > sizeof(rawPsk)) ? sizeof(rawPsk) : static_cast<size_t>(n);
      if (rawPskLen > 0) std::memcpy(rawPsk, buf + pos, rawPskLen);
      hasPskField = true;
      pos += static_cast<size_t>(n);
    } else if (field == 3U && wt == 2U) {
      uint64_t n = 0;
      if (!detail::pbReadVarint(buf, len, pos, n) || n > len - pos) return false;
      const size_t copy =
          (n < sizeof(out.name) - 1U) ? static_cast<size_t>(n) : (sizeof(out.name) - 1U);
      if (copy > 0) std::memcpy(out.name, buf + pos, copy);
      out.name[copy] = '\0';
      pos += static_cast<size_t>(n);
    } else if (field == 5U && wt == 0U) {
      uint64_t v = 0;
      if (!detail::pbReadVarint(buf, len, pos, v)) return false;
      out.uplinkEnabled = (v != 0U);
    } else if (field == 6U && wt == 0U) {
      uint64_t v = 0;
      if (!detail::pbReadVarint(buf, len, pos, v)) return false;
      out.downlinkEnabled = (v != 0U);
    } else {
      if (!detail::pbSkipField(buf, len, pos, wt)) return false;
    }
  }

  if (hasPskField) {
    uint8_t expLen = 0;
    expandPsk(rawPsk, rawPskLen, out.psk, expLen);
    out.pskLen = expLen;
  } else {
    out.pskLen = 0;
  }
  return true;
}

inline bool parseLoRaConfigPb(const uint8_t* buf, size_t len, ChannelUrlDecoded& out) {
  out.hasLora = true;
  out.usePreset = true;  // Proto3 default if omitted in official URLs when preset is set
  bool sawUsePreset = false;
  size_t pos = 0;
  while (pos < len) {
    uint64_t tag = 0;
    if (!detail::pbReadVarint(buf, len, pos, tag)) return false;
    const uint32_t field = static_cast<uint32_t>(tag >> 3);
    const uint8_t wt = static_cast<uint8_t>(tag & 0x07U);

    if (field == 1U && wt == 0U) {
      uint64_t v = 0;
      if (!detail::pbReadVarint(buf, len, pos, v)) return false;
      out.usePreset = (v != 0U);
      sawUsePreset = true;
    } else if (field == 2U && wt == 0U) {
      uint64_t v = 0;
      if (!detail::pbReadVarint(buf, len, pos, v)) return false;
      out.modemPreset = static_cast<uint8_t>(v);
    } else if (field == 3U && wt == 0U) {
      uint64_t v = 0;
      if (!detail::pbReadVarint(buf, len, pos, v)) return false;
      out.bandwidthKhz = static_cast<uint32_t>(v);
    } else if (field == 4U && wt == 0U) {
      uint64_t v = 0;
      if (!detail::pbReadVarint(buf, len, pos, v)) return false;
      out.spreadFactor = static_cast<uint8_t>(v);
    } else if (field == 5U && wt == 0U) {
      uint64_t v = 0;
      if (!detail::pbReadVarint(buf, len, pos, v)) return false;
      out.codingRate = static_cast<uint8_t>(v);
    } else if (field == 7U && wt == 0U) {
      uint64_t v = 0;
      if (!detail::pbReadVarint(buf, len, pos, v)) return false;
      if (v > 0U) {
        out.region = companion::meshtastic::meshtasticEnumToRegionId(static_cast<uint32_t>(v));
        out.hasRegion = true;
      }
    } else if (field == 10U && wt == 0U) {
      uint64_t v = 0;
      if (!detail::pbReadVarint(buf, len, pos, v)) return false;
      out.txPowerDbm = static_cast<int8_t>(v);
      out.hasTxPower = true;
    } else if (field == 11U && wt == 0U) {
      uint64_t v = 0;
      if (!detail::pbReadVarint(buf, len, pos, v)) return false;
      out.channelNum = static_cast<uint16_t>(v);
    } else if (field == 14U && wt == 5U) {
      if (pos + 4 > len) return false;
      const uint32_t bits = detail::readLe32(buf + pos);
      pos += 4;
      float f = 0.0f;
      std::memcpy(&f, &bits, sizeof(f));
      out.overrideFreqMhz = f;
    } else {
      if (!detail::pbSkipField(buf, len, pos, wt)) return false;
    }
  }
  if (!sawUsePreset && out.bandwidthKhz > 0 && out.spreadFactor >= 5) {
    out.usePreset = false;
  }
  return true;
}

}  // namespace url_detail

// Decodes a Meshtastic Channel URL ("https://meshtastic.org/e/#...", "?add=true#...", or raw base64url)
inline bool decodeChannelUrl(const char* url, ChannelUrlDecoded& out) {
  out = ChannelUrlDecoded{};
  if (url == nullptr) return false;

  while (*url == ' ' || *url == '\t' || *url == '\r' || *url == '\n') ++url;
  if (*url == '\0') return false;

  const char* hashPos = std::strchr(url, '#');
  const char* b64Start = url;
  if (hashPos != nullptr) {
    // Check for ?add=true or &add=true before '#'
    const char* p = url;
    while (p < hashPos) {
      if ((p + 8 <= hashPos) && std::strncmp(p, "add=true", 8) == 0) {
        out.addMode = true;
        break;
      }
      ++p;
    }
    b64Start = hashPos + 1;
  }

  size_t b64Len = std::strlen(b64Start);
  while (b64Len > 0 && (b64Start[b64Len - 1] == ' ' || b64Start[b64Len - 1] == '\t' ||
                        b64Start[b64Len - 1] == '\r' || b64Start[b64Len - 1] == '\n')) {
    --b64Len;
  }
  if (b64Len == 0) return false;

  uint8_t pb[512]{};
  size_t pbLen = 0;
  if (!url_detail::base64UrlDecode(b64Start, b64Len, pb, sizeof(pb), pbLen)) return false;

  size_t pos = 0;
  while (pos < pbLen) {
    uint64_t tag = 0;
    if (!detail::pbReadVarint(pb, pbLen, pos, tag)) return false;
    const uint32_t field = static_cast<uint32_t>(tag >> 3);
    const uint8_t wt = static_cast<uint8_t>(tag & 0x07U);

    if (field == 1U && wt == 2U) {
      uint64_t n = 0;
      if (!detail::pbReadVarint(pb, pbLen, pos, n) || n > pbLen - pos) return false;
      if (out.channelCount < 8U) {
        ChannelUrlEntry ent{};
        if (!url_detail::parseChannelSettingsPb(pb + pos, static_cast<size_t>(n), ent)) {
          return false;
        }
        out.channels[out.channelCount++] = ent;
      }
      pos += static_cast<size_t>(n);
    } else if (field == 2U && wt == 2U) {
      uint64_t n = 0;
      if (!detail::pbReadVarint(pb, pbLen, pos, n) || n > pbLen - pos) return false;
      if (!url_detail::parseLoRaConfigPb(pb + pos, static_cast<size_t>(n), out)) return false;
      pos += static_cast<size_t>(n);
    } else {
      if (!detail::pbSkipField(pb, pbLen, pos, wt)) return false;
    }
  }
  return out.channelCount > 0 || out.hasLora;
}

// Encodes Meshtastic channels + current LoRa radio config into an official shareable URL
inline size_t encodeChannelUrl(const MeshChannel* channels,
                               size_t channelCount,
                               const RadioConfig& radioCfg,
                               bool addMode,
                               char* outUrl,
                               size_t outCap) {
  if (outUrl == nullptr || outCap < 36U) return 0;

  uint8_t pb[512]{};
  size_t pos = 0;
  size_t emitted = 0;

  for (size_t i = 0; i < channelCount && emitted < 8U; ++i) {
    if (channels[i].protocol != MeshProtocol::Meshtastic) continue;
    uint8_t setBuf[72]{};
    size_t spos = 0;
    if (channels[i].pskLen == 16U && std::memcmp(channels[i].psk, kDefaultPsk, 16U) == 0) {
      const uint8_t sh = 0x01U;
      detail::pbWriteBytesField(setBuf, sizeof(setBuf), spos, 2U, &sh, 1U);
    } else if (channels[i].pskLen > 0U && channels[i].pskLen <= 32U) {
      detail::pbWriteBytesField(setBuf, sizeof(setBuf), spos, 2U, channels[i].psk,
                                channels[i].pskLen);
    }
    // Primary default preset channel uses empty name in official Meshtastic URLs unless custom
    if (!channels[i].isDefault && channels[i].name[0] != '\0') {
      detail::pbWriteStringField(setBuf, sizeof(setBuf), spos, 3U, channels[i].name);
    } else if (channels[i].isDefault && channels[i].name[0] != '\0') {
      // Check if name differs from preset default name
      const char* presetDef = presetInfo(radioCfg.preset).presetChannelName;
      if (presetDef == nullptr || std::strcmp(channels[i].name, presetDef) != 0) {
        detail::pbWriteStringField(setBuf, sizeof(setBuf), spos, 3U, channels[i].name);
      }
    }
    if (!detail::pbWriteBytesField(pb, sizeof(pb), pos, 1U, setBuf, spos)) return 0;
    ++emitted;
  }

  // Embed Config.LoRaConfig (field 2)
  uint8_t loraBuf[80]{};
  const float freqMhz = static_cast<float>(radioCfg.freqKhz) / 1000.0f;
  const uint32_t bwKhz = radioCfg.bwHz / 1000U;
  const size_t lpos = companion::meshtastic::encodeLoRaConfigInner(
      radioCfg.region, radioCfg.sf, bwKhz, radioCfg.crDenom, freqMhz, radioCfg.txPowerDbm, true,
      radioCfg.channelSlot, false, loraBuf, sizeof(loraBuf), true);
  if (lpos > 0) {
    if (!detail::pbWriteBytesField(pb, sizeof(pb), pos, 2U, loraBuf, lpos)) return 0;
  }

  const char* prefix =
      addMode ? "https://meshtastic.org/e/?add=true#" : "https://meshtastic.org/e/#";
  const size_t prefLen = std::strlen(prefix);
  if (prefLen + 2 >= outCap) return 0;
  std::memcpy(outUrl, prefix, prefLen);
  const size_t b64Len =
      url_detail::base64UrlEncodeNoPad(pb, pos, outUrl + prefLen, outCap - prefLen);
  if (b64Len == 0) return 0;
  return prefLen + b64Len;
}

// Applies decoded LoRaConfig fields onto a RadioConfig cleanly
inline void applyUrlLoraToRadioConfig(const ChannelUrlDecoded& dec, RadioConfig& cfg) {
  if (!dec.hasLora) return;
  cfg.profile = RadioProfile::Meshtastic;
  if (dec.hasRegion) {
    cfg.region = dec.region;
  }
  if (dec.usePreset) {
    const ModemPresetId pid =
        companion::meshtastic::meshtasticModemPresetToId(dec.modemPreset);
    applyPresetToConfig(cfg, pid);
  } else {
    if (dec.bandwidthKhz > 0) cfg.bwHz = dec.bandwidthKhz * 1000U;
    if (dec.spreadFactor >= 5 && dec.spreadFactor <= 12) cfg.sf = dec.spreadFactor;
    if (dec.codingRate >= 5 && dec.codingRate <= 8) cfg.crDenom = dec.codingRate;
  }
  if (dec.channelNum > 0 && dec.channelNum <= 104U) {
    cfg.channelSlot = dec.channelNum;
    const char* primaryName = (dec.channelCount > 0 && dec.channels[0].name[0] != '\0')
                                  ? dec.channels[0].name
                                  : presetInfo(cfg.preset).presetChannelName;
    cfg.freqKhz = computeMeshtasticSlotFreqKhz(cfg.region, cfg.bwHz, cfg.channelSlot, primaryName);
  } else {
    const char* primaryName = (dec.channelCount > 0 && dec.channels[0].name[0] != '\0')
                                  ? dec.channels[0].name
                                  : presetInfo(cfg.preset).presetChannelName;
    cfg.channelSlot = 0;
    cfg.freqKhz = computeMeshtasticSlotFreqKhz(cfg.region, cfg.bwHz, 0, primaryName);
  }
  if (dec.overrideFreqMhz >= 150.0f && dec.overrideFreqMhz <= 960.0f) {
    cfg.freqKhz = static_cast<uint32_t>(dec.overrideFreqMhz * 1000.0f + 0.5f);
  }
  if (dec.hasTxPower && dec.txPowerDbm >= -9 && dec.txPowerDbm <= 22) {
    cfg.txPowerDbm = dec.txPowerDbm;
  }
  cfg = sanitizeRadioConfig(cfg);
}

}  // namespace lily::core::meshtastic
