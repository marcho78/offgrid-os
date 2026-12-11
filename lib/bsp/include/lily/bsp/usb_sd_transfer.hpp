#pragma once

#include <cstdint>
#include "lily/bsp/bsp.hpp"

namespace lily::bsp {

struct UsbGpsInfo {
  bool hasFix = false;
  int32_t latE7 = 0;
  int32_t lonE7 = 0;
};

using UsbGpsQueryFn = UsbGpsInfo (*)(void* ctx);

// Handles framed STX (0x02) binary SD transfer commands arriving over ESP32-S3 USB-CDC Serial.
// Protocol:
//   \x02G\n                     -> "GPS <fix> <latE7> <lonE7>\n"
//   \x02S <path>\n              -> "SZ <bytes>\n" (-1 if missing)
//   \x02W <path> <len> <crc>\n  + <len> raw bytes -> "OK\n" or "ERR <reason>\n"
class UsbSdTransfer {
 public:
  void init(Bsp& bsp, UsbGpsQueryFn gpsFn = nullptr, void* gpsCtx = nullptr) {
    bsp_ = &bsp;
    gpsFn_ = gpsFn;
    gpsCtx_ = gpsCtx;
  }

  // Call when STX (0x02) byte has been read from Serial. Handles one framed command cleanly.
  void handleCommand();

 private:
  bool readLine(char* out, size_t cap, uint32_t timeoutMs);
  bool readExact(uint8_t* out, size_t len, uint32_t timeoutMs);
  static uint32_t crc32(const uint8_t* data, size_t len);
  static bool ensureParentDirsLocked(const char* path);
  static bool removeRecursiveLocked(const char* path);

  Bsp* bsp_ = nullptr;
  UsbGpsQueryFn gpsFn_ = nullptr;
  void* gpsCtx_ = nullptr;
};

}  // namespace lily::bsp
