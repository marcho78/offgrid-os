#pragma once

#include <cstdint>
#include "lily/core/input_processors.hpp"

namespace lily::bsp {

struct TrackballRawCounts {
  uint32_t up = 0;
  uint32_t down = 0;
  uint32_t left = 0;
  uint32_t right = 0;
  bool clickHeld = false;
};

class Trackball {
 public:
  void init(uint8_t speed = 3, bool accel = true, uint16_t holdMs = 500);
  void configure(uint8_t speed, bool accel, uint16_t holdMs);

  // Polls accumulated ISR pulses and button state; returns at most one event per call.
  core::TrackballOutput poll(uint32_t nowMs);

  // Raw cumulative pulse counters for hardware polarity diagnostics
  TrackballRawCounts rawCounts() const;

 private:
  core::TrackballProcessor processor_{};
  bool initialized_ = false;
};

}  // namespace lily::bsp
