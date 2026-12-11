#pragma once

#include <cstddef>
#include <cstdint>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include "lily/core/result.hpp"

namespace lily::bsp {

class SpiBus {
 public:
  core::Error init();
  void deselectAll() const;
  bool lock(uint32_t timeoutMs);
  void unlock();
  bool isInitialized() const { return initialized_; }

 private:
  SemaphoreHandle_t mutex_ = nullptr;
  bool initialized_ = false;
};

class SpiGuard {
 public:
  SpiGuard(SpiBus& bus, uint32_t timeoutMs = 100);
  ~SpiGuard();

  SpiGuard(const SpiGuard&) = delete;
  SpiGuard& operator=(const SpiGuard&) = delete;

  bool acquired() const { return locked_; }

 private:
  SpiBus& bus_;
  bool locked_ = false;
};

struct I2cScanResult {
  uint8_t addresses[16]{};
  size_t count = 0;

  bool contains(uint8_t addr) const {
    for (size_t i = 0; i < count; ++i) {
      if (addresses[i] == addr) {
        return true;
      }
    }
    return false;
  }
};

class I2cBus {
 public:
  core::Error init(uint32_t freqHz = 400000);
  bool lock(uint32_t timeoutMs);
  void unlock();

  // Caller must hold I2cGuard before invoking raw transfer methods.
  bool probeUnlocked(uint8_t addr);
  core::Error writeUnlocked(uint8_t addr, const uint8_t* data, size_t len, bool ignoreAck = false);
  core::Error readUnlocked(uint8_t addr, uint8_t* out, size_t len);
  core::Error writeReadUnlocked(uint8_t addr,
                                const uint8_t* tx,
                                size_t txLen,
                                uint8_t* rx,
                                size_t rxLen);

  core::Result<I2cScanResult> scan(uint32_t timeoutMs = 200);
  bool isInitialized() const { return initialized_; }

 private:
  SemaphoreHandle_t mutex_ = nullptr;
  bool initialized_ = false;
};

class I2cGuard {
 public:
  I2cGuard(I2cBus& bus, uint32_t timeoutMs = 50);
  ~I2cGuard();

  I2cGuard(const I2cGuard&) = delete;
  I2cGuard& operator=(const I2cGuard&) = delete;

  bool acquired() const { return locked_; }

 private:
  I2cBus& bus_;
  bool locked_ = false;
};

}  // namespace lily::bsp
