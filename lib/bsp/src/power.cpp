#include "lily/bsp/power.hpp"

#include <Arduino.h>
#include "lily/bsp/pins.hpp"

namespace lily::bsp {

void BoardPower::enablePeripherals(bool on) {
  pinMode(pins::kPowerOn, OUTPUT);
  const int level = pins::kPowerOnActiveLow ? (on ? LOW : HIGH) : (on ? HIGH : LOW);
  digitalWrite(pins::kPowerOn, level);
  peripheralsOn_ = on;
  if (on) {
    // Allow peripheral rail (T-Deck ESP32-C3 keyboard / Heltec Vext OLED) to stabilize
    delay(pins::kPowerOnActiveLow ? 50 : 250);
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

  // Auto-detect Heltec V3.1 (active LOW) vs V3.2 (active HIGH) VBAT divider MOSFET polarity
  if (pins::kBatAdcCtrl >= 0) {
    pinMode(pins::kBatAdcCtrl, OUTPUT);
    digitalWrite(pins::kBatAdcCtrl, LOW);
    delay(6);
    (void)analogReadMilliVolts(pins::kBatAdc);
    delayMicroseconds(100);
    const uint32_t mvLow = analogReadMilliVolts(pins::kBatAdc);

    digitalWrite(pins::kBatAdcCtrl, HIGH);
    delay(6);
    (void)analogReadMilliVolts(pins::kBatAdc);
    delayMicroseconds(100);
    const uint32_t mvHigh = analogReadMilliVolts(pins::kBatAdc);

    adcCtrlActiveHigh_ = (mvHigh >= mvLow);
    // Turn divider MOSFET OFF between reads to prevent parasitic battery drain
    digitalWrite(pins::kBatAdcCtrl, adcCtrlActiveHigh_ ? LOW : HIGH);
  }
  adcInitialized_ = true;
}

uint16_t BoardPower::sampleHardwareMillivolts() {
  if (pins::kBatAdcCtrl >= 0) {
    digitalWrite(pins::kBatAdcCtrl, adcCtrlActiveHigh_ ? HIGH : LOW);
    delay(4);
  }

  // Dummy read pre-charges ADC S&H capacitor through high-impedance divider,
  // then 16 spaced readings (~1 ms) + trimmed mean reject RF/switching spikes.
  (void)analogReadMilliVolts(pins::kBatAdc);
  delayMicroseconds(60);

  uint16_t rawSamples[16]{};
  for (size_t i = 0; i < 16; ++i) {
    rawSamples[i] = static_cast<uint16_t>(analogReadMilliVolts(pins::kBatAdc));
    if (i + 1 < 16) {
      delayMicroseconds(60);
    }
  }

  if (pins::kBatAdcCtrl >= 0) {
    digitalWrite(pins::kBatAdcCtrl, adcCtrlActiveHigh_ ? LOW : HIGH);
  }

  const uint16_t dividerMv = core::trimmedMean16(rawSamples);
#if defined(LILYOS_TARGET_HELTEC_V3)
  // Heltec V3 uses a 390k / 100k divider: multiplier = 490 / 100 = 4.90
  return static_cast<uint16_t>((static_cast<uint32_t>(dividerMv) * 490U + 50U) / 100U);
#else
  // T-Deck Plus uses a 100k / 100k divider: multiplier = 2.0
  return static_cast<uint16_t>(dividerMv * 2U);
#endif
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
