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
  // Returns filtered & rate-limited battery status (samples hardware at most once every 2s
  // unless forceSample is true, preventing Wi-Fi/BLE/HTTP callers from hammering the ADC).
  BatteryStatus readBattery(bool forceSample = false);
  bool peripheralsEnabled() const { return peripheralsOn_; }

 private:
  uint16_t sampleHardwareMillivolts();

  bool peripheralsOn_ = false;
  bool adcInitialized_ = false;
  bool adcCtrlActiveHigh_ = true;  // Auto-detected on Heltec V3.1 (LOW) vs V3.2 (HIGH)
  bool hasSample_ = false;
  uint32_t lastSampleMs_ = 0;
  BatteryStatus lastStatus_{};
  core::BatteryEstimator estimator_{};
};

}  // namespace lily::bsp
