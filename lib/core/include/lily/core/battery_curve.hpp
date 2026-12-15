#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace lily::core {

struct VoltagePoint {
  uint16_t mv;
  uint8_t pct;
};

// T-Deck Plus single-cell Li-Po (3.7V nominal, 2000 mAh) under-load discharge table.
// Calibrated for ~150-250 mA operating load (~70-90 mV IR sag across cell/protection/JST),
// so a freshly unplugged full battery reading ~4.08-4.12V under load reports 98-100%.
inline constexpr VoltagePoint kLipoLut[] = {
    {3250, 0},
    {3400, 5},
    {3520, 12},
    {3620, 22},
    {3690, 35},
    {3750, 48},
    {3810, 62},
    {3880, 76},
    {3960, 88},
    {4040, 95},
    {4100, 100},
};

inline uint8_t batteryPercentFromMillivolts(uint16_t mv) {
  constexpr size_t kCount = sizeof(kLipoLut) / sizeof(kLipoLut[0]);
  if (mv <= kLipoLut[0].mv) {
    return 0;
  }
  if (mv >= kLipoLut[kCount - 1].mv) {
    return 100;
  }
  for (size_t i = 1; i < kCount; ++i) {
    if (mv <= kLipoLut[i].mv) {
      const VoltagePoint lo = kLipoLut[i - 1];
      const VoltagePoint hi = kLipoLut[i];
      const uint32_t spanMv = static_cast<uint32_t>(hi.mv - lo.mv);
      const uint32_t deltaMv = static_cast<uint32_t>(mv - lo.mv);
      const uint32_t spanPct = static_cast<uint32_t>(hi.pct - lo.pct);
      const uint32_t interpolated = lo.pct + (deltaMv * spanPct + spanMv / 2) / spanMv;
      return static_cast<uint8_t>(interpolated > 100 ? 100 : interpolated);
    }
  }
  return 100;
}

inline bool isLikelyCharging(uint16_t mv) {
  return mv >= 4220;
}

// Compute trimmed mean of 16 ADC readings: discard 4 lowest and 4 highest outliers,
// average the middle 8 readings with rounding. Strongly rejects RF/Wi-Fi switching spikes.
inline uint16_t trimmedMean16(const uint16_t samples[16]) {
  uint16_t sorted[16]{};
  for (size_t i = 0; i < 16; ++i) {
    sorted[i] = samples[i];
  }
  std::sort(sorted, sorted + 16);
  uint32_t sum = 0;
  for (size_t i = 4; i < 12; ++i) {
    sum += sorted[i];
  }
  return static_cast<uint16_t>((sum + 4U) / 8U);
}

template <typename T, size_t WindowSize = 5>
class MedianFilter {
 public:
  static_assert(WindowSize > 0, "WindowSize must be > 0");

  T push(T sample) {
    buf_[idx_] = sample;
    idx_ = (idx_ + 1) % WindowSize;
    if (filled_ < WindowSize) {
      ++filled_;
    }
    return value();
  }

  T value() const {
    if (filled_ == 0) {
      return T{};
    }
    T sorted[WindowSize]{};
    for (size_t i = 0; i < filled_; ++i) {
      sorted[i] = buf_[i];
    }
    std::sort(sorted, sorted + filled_);
    return sorted[filled_ / 2];
  }

  void reset() {
    idx_ = 0;
    filled_ = 0;
  }

 private:
  T buf_[WindowSize]{};
  size_t idx_ = 0;
  size_t filled_ = 0;
};

// Multi-stage Li-Po battery gauge estimator for noisy high-impedance ADC dividers
// (such as LILYGO T-Deck Plus 100k/100k VBAT divider sharing a rail with Wi-Fi & SX1262 LoRa).
// Stages:
//   1. Range glitch guard (reject impossible <2600 mV or >5200 mV ADC glitches)
//   2. 7-sample median filter (rejects 1-3 consecutive Wi-Fi/LoRa TX load sag spikes)
//   3. Slow fixed-point EMA (alpha = 1/8) with instant fast-track snap on >=250 mV step
//      (e.g., plugging or unplugging USB)
//   4. Charging state hysteresis (>=4240 mV on, <=4200 mV off)
//   5. Percentage deadband (+/-15 mV around last anchor) so display never chatters
struct BatteryEstimate {
  uint16_t millivolts = 0;
  uint8_t percent = 0;
  bool charging = false;
  bool valid = false;
};

class BatteryEstimator {
 public:
  static constexpr uint16_t kMinValidMv = 2600;
  static constexpr uint16_t kMaxValidMv = 5200;
  static constexpr uint16_t kFastSnapDeltaMv = 250;
  static constexpr uint16_t kChargeOnMv = 4240;
  static constexpr uint16_t kChargeOffMv = 4200;
  static constexpr uint16_t kPercentDeadbandMv = 10;

  BatteryEstimate update(uint16_t sampleMv) {
    if (sampleMv < kMinValidMv || sampleMv > kMaxValidMv) {
      if (state_.valid) {
        return state_;
      }
      sampleMv = (sampleMv < kMinValidMv) ? kMinValidMv : kMaxValidMv;
    }

    const uint16_t medMv = median_.push(sampleMv);
    if (!state_.valid) {
      emaMvX16_ = static_cast<uint32_t>(medMv) * 16U;
      anchorMv_ = medMv;
      state_.millivolts = medMv;
      state_.charging = (medMv >= kChargeOnMv) || isLikelyCharging(medMv);
      state_.percent = batteryPercentFromMillivolts(medMv);
      state_.valid = true;
      return state_;
    }

    const uint16_t prevEmaMv = static_cast<uint16_t>((emaMvX16_ + 8U) / 16U);
    const uint16_t stepDiff = (medMv >= prevEmaMv) ? static_cast<uint16_t>(medMv - prevEmaMv)
                                                   : static_cast<uint16_t>(prevEmaMv - medMv);
    if (stepDiff >= kFastSnapDeltaMv) {
      // Sustained real step (confirmed by 7-sample median): USB plugged or unplugged
      emaMvX16_ = static_cast<uint32_t>(medMv) * 16U;
    } else {
      // Slow EMA: new = (7 * old + 1 * med) / 8 in x16 fixed-point
      emaMvX16_ = (emaMvX16_ * 7U + static_cast<uint32_t>(medMv) * 16U + 4U) / 8U;
    }

    const uint16_t filteredMv = static_cast<uint16_t>((emaMvX16_ + 8U) / 16U);
    state_.millivolts = filteredMv;

    const bool prevCharging = state_.charging;
    if (!state_.charging && filteredMv >= kChargeOnMv) {
      state_.charging = true;
    } else if (state_.charging && filteredMv <= kChargeOffMv) {
      state_.charging = false;
    }

    const uint8_t candPct = batteryPercentFromMillivolts(filteredMv);
    const uint16_t anchorDiff = (filteredMv >= anchorMv_)
                                    ? static_cast<uint16_t>(filteredMv - anchorMv_)
                                    : static_cast<uint16_t>(anchorMv_ - filteredMv);
    const uint8_t pctDiff = (candPct >= state_.percent)
                                ? static_cast<uint8_t>(candPct - state_.percent)
                                : static_cast<uint8_t>(state_.percent - candPct);
    if (anchorDiff >= kPercentDeadbandMv || state_.charging != prevCharging ||
        candPct == 0 || candPct == 100 || pctDiff >= 3U) {
      state_.percent = candPct;
      anchorMv_ = filteredMv;
    }

    return state_;
  }

  BatteryEstimate current() const { return state_; }

  void reset() {
    median_.reset();
    emaMvX16_ = 0;
    anchorMv_ = 0;
    state_ = BatteryEstimate{};
  }

 private:
  MedianFilter<uint16_t, 7> median_{};
  uint32_t emaMvX16_ = 0;
  uint16_t anchorMv_ = 0;
  BatteryEstimate state_{};
};

}  // namespace lily::core
