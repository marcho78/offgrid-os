#if !defined(LILYOS_TARGET_HELTEC_V3)
#include "lily/bsp/touch.hpp"

#include <Arduino.h>
#include "lily/bsp/pins.hpp"

namespace lily::bsp {

namespace {

constexpr uint8_t kRegProductId[2] = {0x81, 0x40};
constexpr uint8_t kRegConfigRes[2] = {0x80, 0x48};
constexpr uint8_t kRegStatus[2] = {0x81, 0x4E};
constexpr uint8_t kRegPoint1[2] = {0x81, 0x50};

int16_t clampCoord(int32_t v, int16_t hi) {
  if (v < 0) {
    return 0;
  }
  if (v > hi) {
    return hi;
  }
  return static_cast<int16_t>(v);
}

}  // namespace

core::Error Touch::init(I2cBus& i2cBus) {
  if (initialized_) {
    return core::Error::Ok;
  }
  if (!i2cBus.isInitialized()) {
    return core::Error::NotInitialized;
  }
  i2c_ = &i2cBus;
  pinMode(pins::kTouchInt, INPUT);

  I2cGuard guard(*i2c_, 100);
  if (!guard.acquired()) {
    return core::Error::BusBusy;
  }

  if (i2c_->probeUnlocked(pins::kI2cAddrTouchPrimary)) {
    addr_ = pins::kI2cAddrTouchPrimary;
  } else if (i2c_->probeUnlocked(pins::kI2cAddrTouchAlt)) {
    addr_ = pins::kI2cAddrTouchAlt;
  } else {
    return core::Error::NotFound;
  }

  uint8_t idBuf[4]{};
  if (i2c_->writeReadUnlocked(addr_, kRegProductId, 2, idBuf, 4) == core::Error::Ok) {
    for (int i = 0; i < 4; ++i) {
      productId_[i] = (idBuf[i] >= 0x20 && idBuf[i] <= 0x7E) ? static_cast<char>(idBuf[i]) : '\0';
    }
    productId_[4] = '\0';
  }

  uint8_t resBuf[4]{};
  if (i2c_->writeReadUnlocked(addr_, kRegConfigRes, 2, resBuf, 4) == core::Error::Ok) {
    const uint16_t rx = static_cast<uint16_t>(resBuf[0] | (resBuf[1] << 8));
    const uint16_t ry = static_cast<uint16_t>(resBuf[2] | (resBuf[3] << 8));
    if (rx >= 100 && rx <= 1024 && ry >= 100 && ry <= 1024) {
      maxX_ = rx;
      maxY_ = ry;
    }
  }

  // If GT911 natively reports landscape (320x240), disable portrait->landscape swap
  if (maxX_ > maxY_) {
    transform_.swapXY = false;
    transform_.invertX = false;
    transform_.invertY = false;
  } else {
    transform_.swapXY = true;
    transform_.invertX = false;
    transform_.invertY = true;
  }

  // Clear any stale touch ready status
  const uint8_t clearCmd[3] = {kRegStatus[0], kRegStatus[1], 0x00};
  i2c_->writeUnlocked(addr_, clearCmd, 3);

  initialized_ = true;
  return core::Error::Ok;
}

core::Result<TouchPoint> Touch::poll() {
  if (!initialized_ || i2c_ == nullptr) {
    return core::Result<TouchPoint>::fail(core::Error::NotInitialized);
  }

  I2cGuard guard(*i2c_, 20);
  if (!guard.acquired()) {
    return core::Result<TouchPoint>::fail(core::Error::BusBusy);
  }

  uint8_t status = 0;
  const core::Error stErr = i2c_->writeReadUnlocked(addr_, kRegStatus, 2, &status, 1);
  if (stErr != core::Error::Ok) {
    return core::Result<TouchPoint>::fail(stErr);
  }

  if ((status & 0x80U) == 0) {
    return core::Result<TouchPoint>::success(last_);
  }

  const uint8_t touches = status & 0x0FU;
  TouchPoint pt = last_;
  pt.pressed = false;

  if (touches > 0 && touches <= 5) {
    uint8_t data[6]{};
    if (i2c_->writeReadUnlocked(addr_, kRegPoint1, 2, data, 6) == core::Error::Ok) {
      const int16_t rawX = static_cast<int16_t>(data[0] | (data[1] << 8));
      const int16_t rawY = static_cast<int16_t>(data[2] | (data[3] << 8));
      pt.rawX = rawX;
      pt.rawY = rawY;

      int32_t sx = transform_.swapXY ? rawY : rawX;
      int32_t sy = transform_.swapXY ? rawX : rawY;
      const int32_t denomX = transform_.swapXY ? maxY_ : maxX_;
      const int32_t denomY = transform_.swapXY ? maxX_ : maxY_;

      if (denomX > 0) {
        sx = (sx * pins::kDisplayWidth) / denomX;
      }
      if (denomY > 0) {
        sy = (sy * pins::kDisplayHeight) / denomY;
      }
      if (transform_.invertX) {
        sx = (pins::kDisplayWidth - 1) - sx;
      }
      if (transform_.invertY) {
        sy = (pins::kDisplayHeight - 1) - sy;
      }

      pt.x = clampCoord(sx, pins::kDisplayWidth - 1);
      pt.y = clampCoord(sy, pins::kDisplayHeight - 1);
      pt.pressed = true;
    }
  }

  // Always clear GT911 buffer ready flag so subsequent touches are latched
  const uint8_t clearCmd[3] = {kRegStatus[0], kRegStatus[1], 0x00};
  i2c_->writeUnlocked(addr_, clearCmd, 3);

  last_ = pt;
  return core::Result<TouchPoint>::success(pt);
}

}  // namespace lily::bsp
#endif
