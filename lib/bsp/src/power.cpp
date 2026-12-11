#include "lily/bsp/power.hpp"

#include <Arduino.h>
#include "lily/bsp/pins.hpp"

namespace lily::bsp {

void BoardPower::enablePeripherals(bool on) {
  pinMode(pins::kPowerOn, OUTPUT);
  digitalWrite(pins::kPowerOn, on ? HIGH : LOW);
  peripheralsOn_ = on;
  if (on) {
    // Allow peripheral rail & ESP32-C3 keyboard coprocessor to stabilize
    delay(250);
  }
}

void BoardPower::initBatteryAdc() {
  if (adcInitialized_) {
    return;
  }
  analogReadResolution(12);
  analogSetPinAttenuation(pins::kBatAdc, ADC_11db);
  adcInitialized_ = true;
}

BatteryStatus BoardPower::readBattery() {
  if (!adcInitialized_) {
    initBatteryAdc();
  }
  // T-Deck Plus uses a 2:1 voltage divider (100k/100k) on GPIO 4
  const uint32_t rawMv = analogReadMilliVolts(pins::kBatAdc);
  const uint16_t batMv = static_cast<uint16_t>(rawMv * 2U);
  const uint16_t filteredMv = filter_.push(batMv);

  BatteryStatus status{};
  status.millivolts = filteredMv;
  status.percent = core::batteryPercentFromMillivolts(filteredMv);
  status.chargingGuess = core::isLikelyCharging(filteredMv);
  return status;
}

}  // namespace lily::bsp
