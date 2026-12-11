#pragma once

#include <cstdint>
#include "lily/bsp/bus.hpp"
#include "lily/core/result.hpp"

namespace lily::bsp {

struct TouchPoint {
  bool pressed = false;
  int16_t x = 0;
  int16_t y = 0;
  int16_t rawX = 0;
  int16_t rawY = 0;
};

struct TouchTransform {
  bool swapXY = true;
  bool invertX = false;
  bool invertY = true;
};

class Touch {
 public:
  core::Error init(I2cBus& i2cBus);
  core::Result<TouchPoint> poll();

  void setTransform(const TouchTransform& t) { transform_ = t; }
  uint8_t address() const { return addr_; }
  uint16_t panelMaxX() const { return maxX_; }
  uint16_t panelMaxY() const { return maxY_; }
  const char* productId() const { return productId_; }
  bool isInitialized() const { return initialized_; }

 private:
  I2cBus* i2c_ = nullptr;
  uint8_t addr_ = 0;
  uint16_t maxX_ = 240;
  uint16_t maxY_ = 320;
  char productId_[5] = "";
  TouchTransform transform_{};
  TouchPoint last_{};
  bool initialized_ = false;
};

}  // namespace lily::bsp
