#if !defined(LILYOS_TARGET_HELTEC_V3)
#include "lily/bsp/usb_sd_transfer.hpp"

#include <Arduino.h>
#include <SD.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <esp_heap_caps.h>

namespace lily::bsp {

namespace {
constexpr size_t kMaxUploadBytes = 256 * 1024;  // 256 KB per file (tiles, Lua apps, small WAVs)
}

uint32_t UsbSdTransfer::crc32(const uint8_t* data, size_t len) {
  uint32_t crc = 0xFFFFFFFFU;
  for (size_t i = 0; i < len; ++i) {
    crc ^= data[i];
    for (int b = 0; b < 8; ++b) {
      crc = (crc >> 1) ^ (0xEDB88320U & (-(crc & 1U)));
    }
  }
  return ~crc;
}

bool UsbSdTransfer::readLine(char* out, size_t cap, uint32_t timeoutMs) {
  const uint32_t start = millis();
  size_t pos = 0;
  while ((millis() - start) < timeoutMs) {
    while (Serial.available() > 0) {
      const int ch = Serial.read();
      if (ch < 0) break;
      if (ch == '\r') continue;
      if (ch == '\n') {
        out[pos] = '\0';
        return true;
      }
      if (pos + 1 < cap) {
        out[pos++] = static_cast<char>(ch);
      }
    }
    delay(1);
  }
  out[pos] = '\0';
  return false;
}

bool UsbSdTransfer::readExact(uint8_t* out, size_t len, uint32_t timeoutMs) {
  constexpr size_t kChunk = 200;  // Fits safely inside ESP32-S3 HWCDC 256-byte RX ring buffer
  size_t got = 0;
  while (got < len) {
    const size_t want = (len - got) < kChunk ? (len - got) : kChunk;
    size_t chunkGot = 0;
    const uint32_t start = millis();
    while (chunkGot < want) {
      const int avail = Serial.available();
      if (avail > 0) {
        const size_t rem = want - chunkGot;
        const size_t take = static_cast<size_t>(avail) < rem ? static_cast<size_t>(avail) : rem;
        for (size_t i = 0; i < take; ++i) {
          const int b = Serial.read();
          if (b < 0) break;
          out[got + chunkGot++] = static_cast<uint8_t>(b);
        }
      } else {
        if ((millis() - start) >= timeoutMs) {
          return false;
        }
        delayMicroseconds(150);
      }
    }
    got += chunkGot;
    // Send 1-byte flow-control ACK after each 200-byte chunk so host never overflows HWCDC RX
    Serial.write('+');
    Serial.flush();
  }
  return true;
}

bool UsbSdTransfer::ensureParentDirsLocked(const char* path) {
  if (path == nullptr || path[0] != '/') return false;
  char tmp[128];
  const size_t len = std::strlen(path);
  if (len >= sizeof(tmp)) return false;
  std::memcpy(tmp, path, len + 1);

  for (size_t i = 1; i < len; ++i) {
    if (tmp[i] == '/') {
      tmp[i] = '\0';
      if (!SD.exists(tmp)) {
        if (!SD.mkdir(tmp)) return false;
      }
      tmp[i] = '/';
    }
  }
  return true;
}

bool UsbSdTransfer::removeRecursiveLocked(const char* path) {
  if (path == nullptr || path[0] != '/' || std::strlen(path) <= 1 ||
      std::strstr(path, "..") != nullptr) {
    return false;
  }
  if (!SD.exists(path)) return true;
  File f = SD.open(path);
  if (!f) return false;
  if (!f.isDirectory()) {
    f.close();
    return SD.remove(path);
  }
  File child = f.openNextFile();
  while (child) {
    char childPath[160];
    const char* cname = child.name();
    if (cname[0] == '/') {
      snprintf(childPath, sizeof(childPath), "%s", cname);
    } else {
      snprintf(childPath, sizeof(childPath), "%s/%s", path, cname);
    }
    const bool isDir = child.isDirectory();
    child.close();
    if (isDir) {
      removeRecursiveLocked(childPath);
    } else {
      SD.remove(childPath);
    }
    child = f.openNextFile();
  }
  f.close();
  return SD.rmdir(path);
}

void UsbSdTransfer::handleCommand() {
  if (bsp_ == nullptr) {
    Serial.println("ERR NOT_INIT");
    return;
  }

  char hdr[192]{};
  if (!readLine(hdr, sizeof(hdr), 2000)) {
    Serial.println("ERR HDR_TIMEOUT");
    return;
  }

  const char cmd = hdr[0];
  if (cmd == 'G') {
    UsbGpsInfo info{};
    if (gpsFn_ != nullptr) {
      info = gpsFn_(gpsCtx_);
    }
    Serial.printf("GPS %d %ld %ld\n", info.hasFix ? 1 : 0, static_cast<long>(info.latE7),
                  static_cast<long>(info.lonE7));
    return;
  }

  if (cmd == 'X' && hdr[1] == ' ') {
    const char* path = hdr + 2;
    if (!bsp_->storage().sdMounted() || path[0] != '/' || std::strlen(path) <= 1 ||
        std::strstr(path, "..") != nullptr) {
      Serial.println("ERR BAD_PATH");
      return;
    }
    bool ok = false;
    {
      SpiGuard guard(bsp_->spi(), 500);
      if (guard.acquired()) {
        ok = removeRecursiveLocked(path);
      }
    }
    Serial.println(ok ? "OK" : "ERR RM");
    return;
  }

  if (cmd == 'S' && hdr[1] == ' ') {
    const char* path = hdr + 2;
    if (!bsp_->storage().sdMounted() || path[0] != '/') {
      Serial.println("SZ -1");
      return;
    }
    SpiGuard guard(bsp_->spi(), 300);
    if (!guard.acquired() || !SD.exists(path)) {
      Serial.println("SZ -1");
      return;
    }
    File f = SD.open(path, FILE_READ);
    if (!f || f.isDirectory()) {
      if (f) f.close();
      Serial.println("SZ -1");
      return;
    }
    const long sz = static_cast<long>(f.size());
    f.close();
    Serial.printf("SZ %ld\n", sz);
    return;
  }

  if (cmd == 'W' && hdr[1] == ' ') {
    if (!bsp_->storage().sdMounted()) {
      Serial.println("ERR NO_SD");
      return;
    }
    // Format: W <path> <len> <crcHex>
    char path[128]{};
    unsigned long fileLen = 0;
    unsigned long expectedCrc = 0;
    if (sscanf(hdr + 2, "%127s %lu %lx", path, &fileLen, &expectedCrc) != 3 || path[0] != '/' ||
        std::strstr(path, "..") != nullptr || fileLen == 0 || fileLen > kMaxUploadBytes) {
      Serial.println("ERR BAD_ARGS");
      return;
    }

    uint8_t* buf = static_cast<uint8_t*>(
        heap_caps_malloc(fileLen, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (buf == nullptr) {
      buf = static_cast<uint8_t*>(heap_caps_malloc(fileLen, MALLOC_CAP_8BIT));
    }
    if (buf == nullptr) {
      Serial.println("ERR OOM");
      return;
    }

    Serial.println("READY");
    Serial.flush();
    const bool gotAll = readExact(buf, fileLen, 1500);
    if (!gotAll) {
      heap_caps_free(buf);
      Serial.println("ERR DATA_TIMEOUT");
      return;
    }

    const uint32_t actualCrc = crc32(buf, fileLen);
    if (actualCrc != static_cast<uint32_t>(expectedCrc)) {
      heap_caps_free(buf);
      Serial.printf("ERR CRC got=%08lx exp=%08lx\n", static_cast<unsigned long>(actualCrc),
                    expectedCrc);
      return;
    }

    bool wroteOk = false;
    {
      SpiGuard guard(bsp_->spi(), 500);
      if (guard.acquired() && ensureParentDirsLocked(path)) {
        File f = SD.open(path, FILE_WRITE);
        if (f) {
          const size_t n = f.write(buf, fileLen);
          f.close();
          wroteOk = (n == fileLen);
        }
      }
    }

    heap_caps_free(buf);
    Serial.println(wroteOk ? "OK" : "ERR SD_WRITE");
    return;
  }

  Serial.println("ERR UNKNOWN_CMD");
}

}  // namespace lily::bsp
#endif
