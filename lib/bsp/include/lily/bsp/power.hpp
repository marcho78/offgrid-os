#pragma once

#include <cstdint>
#include "lily/core/battery_curve.hpp"

namespace lily::bsp {

struct BatteryStatus {
  uint16_t millivolts = 0;
  uint8_t percent = 0;
  bool chargingGuess = false;
};

class BoardPower {
 public:
  void enablePeripherals(bool on);
  void initBatteryAdc();
  BatteryStatus readBattery();
  bool peripheralsEnabled() const { return peripheralsOn_; }

 private:
  bool peripheralsOn_ = false;
  bool adcInitialized_ = false;
  core::MedianFilter<uint16_t, 5> filter_{};
};

}  // namespace lily::bsp
