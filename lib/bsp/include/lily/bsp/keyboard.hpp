#pragma once

#include <cstdint>
#include "lily/bsp/bus.hpp"
#include "lily/core/input_processors.hpp"
#include "lily/core/result.hpp"

namespace lily::bsp {

class Keyboard {
 public:
  core::Error init(I2cBus& i2cBus, uint8_t backlightPct = 60, uint16_t timeoutSec = 15);

  // Returns 0 when no key is buffered, otherwise ASCII keycode.
  core::Result<uint8_t> pollChar(uint32_t nowMs);

  // Drives ESP32-C3 keyboard backlight (0..100%).
  core::Error setBacklight(uint8_t pct);
  void setBacklightTimeout(uint16_t timeoutSec);
  void updateBacklightTimer(uint32_t nowMs);
  // Temporarily force keyboard LEDs off during display sleep without losing targetBrightnessPct_.
  void setForceOff(bool off, uint32_t nowMs = 0);

  uint8_t configuredBacklightPct() const { return targetBrightnessPct_; }
  bool backlightActive() const { return backlightOn_; }
  bool isInitialized() const { return initialized_; }

 private:
  core::Error applyHardwareBacklight(uint8_t pct);

  I2cBus* i2c_ = nullptr;
  core::BacklightTimer timer_{};
  uint8_t targetBrightnessPct_ = 60;
  bool backlightOn_ = false;
  bool forceOff_ = false;
  uint32_t lastWriteMs_ = 0;
  bool initialized_ = false;
};

}  // namespace lily::bsp
