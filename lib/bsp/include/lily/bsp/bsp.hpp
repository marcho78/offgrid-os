#pragma once

#include <cstdint>
#include "lily/bsp/bus.hpp"
#include "lily/bsp/power.hpp"
#include "lily/bsp/settings_nvs.hpp"
#include "lily/bsp/storage.hpp"
#include "lily/core/event_bus.hpp"
#include "lily/core/settings_model.hpp"
#if defined(LILYOS_TARGET_HELTEC_V3)
#include "lily/bsp/oled_display.hpp"
#else
#include "lily/bsp/display.hpp"
#include "lily/bsp/keyboard.hpp"
#include "lily/bsp/touch.hpp"
#include "lily/bsp/trackball.hpp"
#endif

namespace lily::bsp {

#if defined(LILYOS_TARGET_HELTEC_V3)
using Display = HeltecOled;

class Keyboard {
 public:
  core::Error setBacklight(uint8_t) { return core::Error::Ok; }
  void setBacklightTimeout(uint16_t) {}
  void setForceOff(bool, uint32_t = 0) {}
  void updateBacklightTimer(uint32_t) {}
  uint8_t configuredBacklightPct() const { return 0; }
  bool backlightActive() const { return false; }
  bool isInitialized() const { return false; }
};

class Trackball {
 public:
  void configure(uint8_t, bool, uint16_t) {}
  bool isInitialized() const { return false; }
};
#endif

struct Sx1262ProbeResult {
  bool responsive = false;
  uint8_t statusByte = 0;
  uint16_t syncWordReg = 0;
};

struct GpsProbeResult {
  bool detected = false;
  uint32_t baudRate = 0;
  uint32_t bytesSeen = 0;
  char sampleSentence[48] = "";
};

struct BspDiagReport {
  bool psramOk = false;
  uint32_t psramBytes = 0;
  uint32_t flashBytes = 0;
  I2cScanResult i2c{};
  bool displayOk = false;
  bool touchOk = false;
  bool keyboardOk = false;
  StorageStats storage{};
  BatteryStatus battery{};
  Sx1262ProbeResult sx1262{};
  GpsProbeResult gps{};
};

class Bsp {
 public:
  BspDiagReport init();

  BoardPower& power() { return power_; }
  SpiBus& spi() { return spi_; }
  I2cBus& i2c() { return i2c_; }
  Display& display() { return display_; }
#if !defined(LILYOS_TARGET_HELTEC_V3)
  Touch& touch() { return touch_; }
#endif
  Keyboard& keyboard() { return keyboard_; }
  Trackball& trackball() { return trackball_; }
  Storage& storage() { return storage_; }
  SettingsNvs& settingsStore() { return settingsNvs_; }
  core::SettingsModel& settings() { return settings_; }
  core::EventBus<32, 16>& events() { return eventBus_; }

  Sx1262ProbeResult probeSx1262();
  GpsProbeResult probeGps();

 private:
  BoardPower power_{};
  SpiBus spi_{};
  I2cBus i2c_{};
  Display display_{};
#if !defined(LILYOS_TARGET_HELTEC_V3)
  Touch touch_{};
#endif
  Keyboard keyboard_{};
  Trackball trackball_{};
  Storage storage_{};
  SettingsNvs settingsNvs_{};
  core::SettingsModel settings_{};
  core::EventBus<32, 16> eventBus_{};
};

}  // namespace lily::bsp
