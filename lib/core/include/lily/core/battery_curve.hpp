#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace lily::core {

struct VoltagePoint {
  uint16_t mv;
  uint8_t pct;
};

// Standard single-cell Li-Po (3.7V nominal, 2000 mAh) discharge lookup table
inline constexpr VoltagePoint kLipoLut[] = {
    {3250, 0},
    {3400, 5},
    {3550, 12},
    {3650, 22},
    {3720, 35},
    {3780, 48},
    {3840, 60},
    {3920, 74},
    {4020, 86},
    {4100, 94},
    {4180, 100},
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

}  // namespace lily::core
