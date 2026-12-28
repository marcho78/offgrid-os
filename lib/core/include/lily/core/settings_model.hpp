#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace lily::core {

constexpr uint16_t kSettingsSchemaVersion = 1;
constexpr size_t kNodeNameMaxLen = 24;

struct SettingsModel {
  uint16_t schemaVersion = kSettingsSchemaVersion;
  uint8_t displayBrightnessPct = 70;
  uint16_t displayTimeoutSec = 30;
  uint8_t kbBrightnessPct = 60;
  uint16_t kbTimeoutSec = 15;
  bool kbAutoCap = true;
  bool kbDoubleSpacePeriod = true;
  uint8_t trackballSpeed = 3;
  bool trackballAccel = true;
  uint16_t trackballHoldMs = 500;
  uint8_t volumePct = 60;
  bool keyClicks = true;
  bool quietHours = false;
  char nodeName[kNodeNameMaxLen] = "TDK-NODE";
  bool showChatHops = true;  // Fits into existing trailing padding byte (sizeof == 44)
};

static_assert(sizeof(SettingsModel) == 44, "Keep SettingsModel ABI size fixed for cfg_v1 NVS");

inline SettingsModel defaultSettings() {
  return SettingsModel{};
}

namespace detail {

template <typename T>
constexpr T clampVal(T val, T lo, T hi) {
  return val < lo ? lo : (val > hi ? hi : val);
}

inline void sanitizeNodeName(char (&out)[kNodeNameMaxLen], const char (&in)[kNodeNameMaxLen]) {
  char clean[kNodeNameMaxLen]{};
  size_t w = 0;
  bool hasVisible = false;
  for (size_t i = 0; i < kNodeNameMaxLen - 1 && in[i] != '\0'; ++i) {
    const unsigned char c = static_cast<unsigned char>(in[i]);
    if (c >= 0x20 && c <= 0x7E) {
      clean[w++] = static_cast<char>(c);
      if (c != ' ') {
        hasVisible = true;
      }
    }
  }
  clean[w] = '\0';
  if (!hasVisible) {
    std::strncpy(out, "TDK-NODE", kNodeNameMaxLen);
    out[kNodeNameMaxLen - 1] = '\0';
    return;
  }
  std::memcpy(out, clean, kNodeNameMaxLen);
}

}  // namespace detail

inline SettingsModel sanitizeSettings(SettingsModel in) {
  if (in.schemaVersion != kSettingsSchemaVersion) {
    return defaultSettings();
  }

  SettingsModel out = in;
  out.displayBrightnessPct = detail::clampVal<uint8_t>(in.displayBrightnessPct, 10, 100);
  if (in.displayTimeoutSec != 0) {
    out.displayTimeoutSec = detail::clampVal<uint16_t>(in.displayTimeoutSec, 15, 600);
  }
  out.kbBrightnessPct = detail::clampVal<uint8_t>(in.kbBrightnessPct, 0, 100);
  if (in.kbTimeoutSec != 0) {
    out.kbTimeoutSec = detail::clampVal<uint16_t>(in.kbTimeoutSec, 5, 120);
  }
  out.trackballSpeed = detail::clampVal<uint8_t>(in.trackballSpeed, 1, 5);
  out.trackballHoldMs = detail::clampVal<uint16_t>(in.trackballHoldMs, 250, 1500);
  out.volumePct = detail::clampVal<uint8_t>(in.volumePct, 0, 100);
  detail::sanitizeNodeName(out.nodeName, in.nodeName);
  return out;
}

}  // namespace lily::core
