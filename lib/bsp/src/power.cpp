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
  pinMode(pins::kBatAdc, ANALOG);
  analogReadResolution(12);
  analogSetAttenuation(ADC_11db);
  analogSetPinAttenuation(pins::kBatAdc, ADC_11db);
  adcInitialized_ = true;
}

uint16_t BoardPower::sampleHardwareMillivolts() {
  // T-Deck Plus uses a high-impedance 2:1 voltage divider (100k/100k) on GPIO 4.
  // Take 1 dummy read to pre-charge the ADC S&H capacitor, then 16 spaced readings
  // (~1 ms total) and compute a trimmed mean to reject RF/switching spikes.
  (void)analogReadMilliVolts(pins::kBatAdc);
  delayMicroseconds(60);

  uint16_t rawSamples[16]{};
  for (size_t i = 0; i < 16; ++i) {
    rawSamples[i] = static_cast<uint16_t>(analogReadMilliVolts(pins::kBatAdc));
    if (i + 1 < 16) {
      delayMicroseconds(60);
    }
  }
  const uint16_t dividerMv = core::trimmedMean16(rawSamples);
  return static_cast<uint16_t>(dividerMv * 2U);
}

BatteryStatus BoardPower::readBattery(bool forceSample) {
  if (!adcInitialized_) {
    initBatteryAdc();
  }
  const uint32_t nowMs = millis();
  constexpr uint32_t kMinSampleIntervalMs = 2000U;
  if (!forceSample && hasSample_ && (nowMs - lastSampleMs_) < kMinSampleIntervalMs) {
    return lastStatus_;
  }

  const uint16_t batMv = sampleHardwareMillivolts();
  const auto est = estimator_.update(batMv);

  lastStatus_.millivolts = est.millivolts;
  lastStatus_.percent = est.percent;
  lastStatus_.chargingGuess = est.charging;
  lastSampleMs_ = nowMs;
  hasSample_ = true;
  return lastStatus_;
}

}  // namespace lily::bsp
