#include "lily/bsp/bus.hpp"

#include <Arduino.h>
#include <SPI.h>
#include <Wire.h>
#include "lily/bsp/pins.hpp"

namespace lily::bsp {

core::Error SpiBus::init() {
  if (initialized_) {
    return core::Error::Ok;
  }

  // Pull all shared SPI Chip Select pins HIGH (inactive) before bus init
  if (pins::kTftCs >= 0) pinMode(pins::kTftCs, OUTPUT);
  if (pins::kRadioCs >= 0) pinMode(pins::kRadioCs, OUTPUT);
  if (pins::kSdCs >= 0) pinMode(pins::kSdCs, OUTPUT);
  deselectAll();

  mutex_ = xSemaphoreCreateRecursiveMutex();
  if (mutex_ == nullptr) {
    return core::Error::OutOfMemory;
  }

  SPI.begin(pins::kSpiSck, pins::kSpiMiso, pins::kSpiMosi);
  initialized_ = true;
  return core::Error::Ok;
}

void SpiBus::deselectAll() const {
  if (pins::kTftCs >= 0) digitalWrite(pins::kTftCs, HIGH);
  if (pins::kRadioCs >= 0) digitalWrite(pins::kRadioCs, HIGH);
  if (pins::kSdCs >= 0) digitalWrite(pins::kSdCs, HIGH);
}

bool SpiBus::lock(uint32_t timeoutMs) {
  if (mutex_ == nullptr) {
    return false;
  }
  return xSemaphoreTakeRecursive(mutex_, pdMS_TO_TICKS(timeoutMs)) == pdTRUE;
}

void SpiBus::unlock() {
  if (mutex_ != nullptr) {
    deselectAll();
    xSemaphoreGiveRecursive(mutex_);
  }
}

SpiGuard::SpiGuard(SpiBus& bus, uint32_t timeoutMs) : bus_(bus) {
  locked_ = bus_.lock(timeoutMs);
}

SpiGuard::~SpiGuard() {
  if (locked_) {
    bus_.unlock();
  }
}

core::Error I2cBus::init(uint32_t freqHz) {
  if (initialized_) {
    return core::Error::Ok;
  }

  mutex_ = xSemaphoreCreateMutex();
  if (mutex_ == nullptr) {
    return core::Error::OutOfMemory;
  }

  if (!Wire.begin(pins::kI2cSda, pins::kI2cScl, freqHz)) {
    return core::Error::HardwareFault;
  }
  Wire.setTimeOut(25);
  initialized_ = true;
  return core::Error::Ok;
}

bool I2cBus::lock(uint32_t timeoutMs) {
  if (mutex_ == nullptr) {
    return false;
  }
  return xSemaphoreTake(mutex_, pdMS_TO_TICKS(timeoutMs)) == pdTRUE;
}

void I2cBus::unlock() {
  if (mutex_ != nullptr) {
    xSemaphoreGive(mutex_);
  }
}

bool I2cBus::probeUnlocked(uint8_t addr) {
  Wire.beginTransmission(addr);
  return Wire.endTransmission(true) == 0;
}

core::Error I2cBus::writeUnlocked(uint8_t addr,
                                  const uint8_t* data,
                                  size_t len,
                                  bool ignoreAck) {
  Wire.beginTransmission(addr);
  if (len > 0 && data != nullptr) {
    Wire.write(data, len);
  }
  const uint8_t res = Wire.endTransmission(true);
  if (ignoreAck || res == 0) {
    return core::Error::Ok;
  }
  return core::Error::HardwareFault;
}

core::Error I2cBus::readUnlocked(uint8_t addr, uint8_t* out, size_t len) {
  if (out == nullptr || len == 0) {
    return core::Error::InvalidArg;
  }
  const size_t got = Wire.requestFrom(static_cast<int>(addr), static_cast<int>(len), 1);
  if (got != len) {
    while (Wire.available()) {
      Wire.read();
    }
    return core::Error::HardwareFault;
  }
  for (size_t i = 0; i < len; ++i) {
    out[i] = static_cast<uint8_t>(Wire.read());
  }
  return core::Error::Ok;
}

core::Error I2cBus::writeReadUnlocked(uint8_t addr,
                                      const uint8_t* tx,
                                      size_t txLen,
                                      uint8_t* rx,
                                      size_t rxLen) {
  Wire.beginTransmission(addr);
  if (txLen > 0 && tx != nullptr) {
    Wire.write(tx, txLen);
  }
  if (Wire.endTransmission(false) != 0) {
    return core::Error::HardwareFault;
  }
  return readUnlocked(addr, rx, rxLen);
}

core::Result<I2cScanResult> I2cBus::scan(uint32_t timeoutMs) {
  if (!initialized_) {
    return core::Result<I2cScanResult>::fail(core::Error::NotInitialized);
  }
  I2cGuard guard(*this, timeoutMs);
  if (!guard.acquired()) {
    return core::Result<I2cScanResult>::fail(core::Error::BusBusy);
  }

  I2cScanResult result{};
  for (uint8_t addr = 0x08; addr <= 0x77; ++addr) {
    if (probeUnlocked(addr) && result.count < 16) {
      result.addresses[result.count++] = addr;
    }
  }
  return core::Result<I2cScanResult>::success(result);
}

I2cGuard::I2cGuard(I2cBus& bus, uint32_t timeoutMs) : bus_(bus) {
  locked_ = bus_.lock(timeoutMs);
}

I2cGuard::~I2cGuard() {
  if (locked_) {
    bus_.unlock();
  }
}

}  // namespace lily::bsp
