#if !defined(LILYOS_TARGET_HELTEC_V3)
#include "lily/bsp/keyboard.hpp"

#include <Arduino.h>
#include "lily/bsp/pins.hpp"

namespace lily::bsp {

namespace {
constexpr uint8_t kCmdSetBacklight = 0x01;
constexpr uint32_t kPostWriteDelayMs = 6;
}  // namespace

core::Error Keyboard::init(I2cBus& i2cBus, uint8_t backlightPct, uint16_t timeoutSec) {
  if (initialized_) {
    return core::Error::Ok;
  }
  if (!i2cBus.isInitialized()) {
    return core::Error::NotInitialized;
  }
  i2c_ = &i2cBus;

  {
    I2cGuard guard(*i2c_, 100);
    if (!guard.acquired()) {
      return core::Error::BusBusy;
    }
    if (!i2c_->probeUnlocked(pins::kI2cAddrKeyboard)) {
      return core::Error::NotFound;
    }
  }

  targetBrightnessPct_ = backlightPct > 100 ? 100 : backlightPct;
  timer_.setTimeoutSec(timeoutSec);
  timer_.onActivity(millis());
  initialized_ = true;

  applyHardwareBacklight(targetBrightnessPct_);
  backlightOn_ = targetBrightnessPct_ > 0;
  return core::Error::Ok;
}

core::Result<uint8_t> Keyboard::pollChar(uint32_t nowMs) {
  if (!initialized_ || i2c_ == nullptr) {
    return core::Result<uint8_t>::fail(core::Error::NotInitialized);
  }
  // ESP32-C3 I2C slave needs a brief settling window after backlight writes
  if ((nowMs - lastWriteMs_) < kPostWriteDelayMs) {
    return core::Result<uint8_t>::success(0);
  }

  uint8_t ch = 0;
  {
    I2cGuard guard(*i2c_, 15);
    if (!guard.acquired()) {
      return core::Result<uint8_t>::fail(core::Error::BusBusy);
    }

    const core::Error err = i2c_->readUnlocked(pins::kI2cAddrKeyboard, &ch, 1);
    if (err != core::Error::Ok) {
      return core::Result<uint8_t>::fail(err);
    }
  }
  if (ch != 0) {
    timer_.onActivity(nowMs);
    if (!forceOff_ && !backlightOn_ && targetBrightnessPct_ > 0) {
      applyHardwareBacklight(targetBrightnessPct_);
      backlightOn_ = true;
    }
  }
  return core::Result<uint8_t>::success(ch);
}

core::Error Keyboard::setBacklight(uint8_t pct) {
  targetBrightnessPct_ = pct > 100 ? 100 : pct;
  if (!initialized_) {
    return core::Error::NotInitialized;
  }
  timer_.onActivity(millis());
  if (forceOff_) {
    backlightOn_ = false;
    return core::Error::Ok;
  }
  const core::Error err = applyHardwareBacklight(targetBrightnessPct_);
  if (err == core::Error::Ok) {
    backlightOn_ = targetBrightnessPct_ > 0;
  }
  return err;
}

void Keyboard::setBacklightTimeout(uint16_t timeoutSec) {
  timer_.setTimeoutSec(timeoutSec);
}

void Keyboard::setForceOff(bool off, uint32_t nowMs) {
  if (!initialized_) {
    forceOff_ = off;
    return;
  }
  if (off == forceOff_) {
    return;
  }
  forceOff_ = off;
  if (off) {
    if (backlightOn_) {
      if (applyHardwareBacklight(0) == core::Error::Ok) {
        backlightOn_ = false;
      }
    }
  } else {
    timer_.onActivity(nowMs != 0 ? nowMs : millis());
    if (targetBrightnessPct_ > 0 && !backlightOn_) {
      if (applyHardwareBacklight(targetBrightnessPct_) == core::Error::Ok) {
        backlightOn_ = true;
      }
    }
  }
}

void Keyboard::updateBacklightTimer(uint32_t nowMs) {
  if (!initialized_ || targetBrightnessPct_ == 0 || forceOff_) {
    return;
  }
  const bool shouldBeOn = timer_.isActive(nowMs);
  if (shouldBeOn != backlightOn_) {
    if (applyHardwareBacklight(shouldBeOn ? targetBrightnessPct_ : 0) == core::Error::Ok) {
      backlightOn_ = shouldBeOn;
    }
  }
}

core::Error Keyboard::applyHardwareBacklight(uint8_t pct) {
  if (i2c_ == nullptr) {
    return core::Error::NotInitialized;
  }
  I2cGuard guard(*i2c_, 30);
  if (!guard.acquired()) {
    return core::Error::BusBusy;
  }
  const uint8_t duty = static_cast<uint8_t>((static_cast<uint16_t>(pct) * 255U) / 100U);
  const uint8_t cmd[2] = {kCmdSetBacklight, duty};
  // Per LilyGO T-Deck ESP32-C3 keyboard quirk, slave may not ACK write transfers
  const core::Error err = i2c_->writeUnlocked(pins::kI2cAddrKeyboard, cmd, 2, /*ignoreAck=*/true);
  lastWriteMs_ = millis();
  return err;
}

}  // namespace lily::bsp
#endif
