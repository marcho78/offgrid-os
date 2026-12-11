#pragma once

#include <cstdint>
#include "lily/bsp/bus.hpp"
#include "lily/core/result.hpp"

namespace lily::bsp {

struct StorageStats {
  bool littlefsMounted = false;
  uint64_t littlefsTotalBytes = 0;
  uint64_t littlefsUsedBytes = 0;

  bool sdMounted = false;
  uint8_t sdCardType = 0;
  uint64_t sdTotalBytes = 0;
  uint64_t sdUsedBytes = 0;
  bool sdHasAppsDir = false;

  uint64_t sdFreeBytes() const {
    return sdTotalBytes >= sdUsedBytes ? (sdTotalBytes - sdUsedBytes) : 0;
  }
};

class Storage {
 public:
  core::Error init(SpiBus& spiBus);
  core::Error mountSd(bool formatIfNoFat = false);
  core::Error ensureAppsDir();
  core::Error verifySdReadWrite();
  void unmountSd();
  StorageStats stats();

  bool littlefsMounted() const { return littlefsMounted_; }
  bool sdMounted() const { return sdMounted_; }

 private:
  SpiBus* spi_ = nullptr;
  bool littlefsMounted_ = false;
  bool sdMounted_ = false;
};

}  // namespace lily::bsp
