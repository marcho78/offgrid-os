#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace lily::core::web {

inline constexpr uint16_t kWebConfigSchemaVersion = 2;
inline constexpr size_t kPinMaxLen = 8;
inline constexpr size_t kHostnameMaxLen = 24;
inline constexpr size_t kApPassMaxLen = 24;
inline constexpr size_t kSessionTokenLen = 32;

struct WebConsoleConfig {
  uint16_t schemaVersion = kWebConfigSchemaVersion;
  bool enabled = true;
  bool pinEnabled = false;
  bool mirrorEnabled = true;
  char pin[kPinMaxLen] = "2468";
  char hostname[kHostnameMaxLen] = "offgrid";
  char apPass[kApPassMaxLen] = "offgrid88";
};

inline WebConsoleConfig defaultWebConsoleConfig() {
  return WebConsoleConfig{};
}

inline bool isValidPin(const char* pin) {
  if (pin == nullptr) return false;
  const size_t len = std::strlen(pin);
  if (len < 4 || len > 6) return false;
  for (size_t i = 0; i < len; ++i) {
    if (pin[i] < '0' || pin[i] > '9') return false;
  }
  return true;
}

inline void sanitizeHostname(char (&out)[kHostnameMaxLen], const char* in) {
  char clean[kHostnameMaxLen]{};
  size_t w = 0;
  if (in != nullptr) {
    for (size_t i = 0; in[i] != '\0' && w + 1 < kHostnameMaxLen; ++i) {
      char c = in[i];
      if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
      const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || (c == '-' && w > 0);
      if (ok) {
        clean[w++] = c;
      }
    }
  }
  while (w > 0 && clean[w - 1] == '-') {
    --w;
  }
  clean[w] = '\0';
  if (w == 0) {
    std::strncpy(out, "offgrid", kHostnameMaxLen);
    out[kHostnameMaxLen - 1] = '\0';
  } else {
    std::memcpy(out, clean, kHostnameMaxLen);
  }
}

inline void sanitizeApPass(char (&out)[kApPassMaxLen], const char* in) {
  char clean[kApPassMaxLen]{};
  size_t w = 0;
  if (in != nullptr) {
    for (size_t i = 0; in[i] != '\0' && w + 1 < kApPassMaxLen; ++i) {
      const unsigned char c = static_cast<unsigned char>(in[i]);
      if (c >= 0x20 && c <= 0x7E) {
        clean[w++] = static_cast<char>(c);
      }
    }
  }
  clean[w] = '\0';
  // WPA2-PSK requires either empty (open AP) or 8..23 ASCII characters
  if (w > 0 && w < 8) {
    std::strncpy(out, "offgrid88", kApPassMaxLen);
    out[kApPassMaxLen - 1] = '\0';
  } else {
    std::memcpy(out, clean, kApPassMaxLen);
  }
}

inline WebConsoleConfig sanitizeWebConsoleConfig(WebConsoleConfig in) {
  if (in.schemaVersion != kWebConfigSchemaVersion) {
    return defaultWebConsoleConfig();
  }
  WebConsoleConfig out = in;
  out.pin[kPinMaxLen - 1] = '\0';
  if (!isValidPin(out.pin)) {
    std::strncpy(out.pin, "2468", kPinMaxLen);
    out.pin[kPinMaxLen - 1] = '\0';
  }
  sanitizeHostname(out.hostname, in.hostname);
  sanitizeApPass(out.apPass, in.apPass);
  return out;
}

inline bool verifyConstantTime(const char* a, const char* b) {
  if (a == nullptr || b == nullptr) return false;
  const size_t la = std::strlen(a);
  const size_t lb = std::strlen(b);
  const size_t maxL = (la > lb) ? la : lb;
  uint8_t diff = static_cast<uint8_t>(la ^ lb);
  for (size_t i = 0; i < maxL; ++i) {
    const uint8_t ca = (i < la) ? static_cast<uint8_t>(a[i]) : 0U;
    const uint8_t cb = (i < lb) ? static_cast<uint8_t>(b[i]) : 0U;
    diff |= static_cast<uint8_t>(ca ^ cb);
  }
  return diff == 0 && la > 0;
}

// Safe JSON string escaper (writes escaped contents without outer quotes; always NUL-terminates)
inline size_t jsonEscape(const char* src, char* dst, size_t dstCap) {
  if (dst == nullptr || dstCap == 0) return 0;
  if (src == nullptr) {
    dst[0] = '\0';
    return 0;
  }
  size_t w = 0;
  for (size_t i = 0; src[i] != '\0'; ++i) {
    const unsigned char c = static_cast<unsigned char>(src[i]);
    const char* esc = nullptr;
    switch (c) {
      case '"':
        esc = "\\\"";
        break;
      case '\\':
        esc = "\\\\";
        break;
      case '\b':
        esc = "\\b";
        break;
      case '\f':
        esc = "\\f";
        break;
      case '\n':
        esc = "\\n";
        break;
      case '\r':
        esc = "\\r";
        break;
      case '\t':
        esc = "\\t";
        break;
      default:
        break;
    }
    if (esc != nullptr) {
      if (w + 2 >= dstCap) break;
      dst[w++] = esc[0];
      dst[w++] = esc[1];
    } else if (c < 0x20) {
      if (w + 6 >= dstCap) break;
      snprintf(dst + w, dstCap - w, "\\u%04x", static_cast<unsigned>(c));
      w += 6;
    } else if (c < 0x80) {
      if (w + 1 >= dstCap) break;
      dst[w++] = static_cast<char>(c);
    } else {
      // Emit only complete, valid UTF-8 multi-byte sequences so JSON stays strictly UTF-8 valid.
      size_t seqLen = 0;
      if (c >= 0xC2 && c <= 0xDF) {
        seqLen = 2;
      } else if (c >= 0xE0 && c <= 0xEF) {
        seqLen = 3;
      } else if (c >= 0xF0 && c <= 0xF4) {
        seqLen = 4;
      } else {
        continue;
      }
      bool valid = true;
      for (size_t k = 1; k < seqLen; ++k) {
        const unsigned char bk = static_cast<unsigned char>(src[i + k]);
        if (bk == 0 || (bk & 0xC0) != 0x80) {
          valid = false;
          break;
        }
      }
      if (valid && seqLen == 3) {
        const unsigned char b1 = static_cast<unsigned char>(src[i + 1]);
        if ((c == 0xE0 && b1 < 0xA0) || (c == 0xED && b1 >= 0xA0)) valid = false;
      } else if (valid && seqLen == 4) {
        const unsigned char b1 = static_cast<unsigned char>(src[i + 1]);
        if ((c == 0xF0 && b1 < 0x90) || (c == 0xF4 && b1 >= 0x90)) valid = false;
      }
      if (!valid) continue;
      if (w + seqLen >= dstCap) break;
      for (size_t k = 0; k < seqLen; ++k) {
        dst[w++] = src[i + k];
      }
      i += seqLen - 1;
    }
  }
  dst[w] = '\0';
  return w;
}

// ============================================================================
// Portable Zero-Heap Flat JSON Object Parser for Validated API Boundaries
// ============================================================================
namespace detail {

inline void skipWs(const char* s, size_t len, size_t& pos) {
  while (pos < len && (s[pos] == ' ' || s[pos] == '\t' || s[pos] == '\r' || s[pos] == '\n')) {
    ++pos;
  }
}

inline bool skipJsonString(const char* s, size_t len, size_t& pos) {
  if (pos >= len || s[pos] != '"') return false;
  ++pos;
  while (pos < len) {
    if (s[pos] == '\\') {
      pos += 2;
      continue;
    }
    if (s[pos] == '"') {
      ++pos;
      return true;
    }
    ++pos;
  }
  return false;
}

inline bool skipJsonValue(const char* s, size_t len, size_t& pos) {
  skipWs(s, len, pos);
  if (pos >= len) return false;
  if (s[pos] == '"') return skipJsonString(s, len, pos);
  if (s[pos] == '{' || s[pos] == '[') {
    const char openC = s[pos];
    const char closeC = (openC == '{') ? '}' : ']';
    int depth = 1;
    ++pos;
    while (pos < len && depth > 0) {
      if (s[pos] == '"') {
        if (!skipJsonString(s, len, pos)) return false;
      } else if (s[pos] == openC) {
        ++depth;
        ++pos;
      } else if (s[pos] == closeC) {
        --depth;
        ++pos;
      } else {
        ++pos;
      }
    }
    return depth == 0;
  }
  // Primitive (number, true, false, null)
  const size_t start = pos;
  while (pos < len && s[pos] != ',' && s[pos] != '}' && s[pos] != ']' && s[pos] != ' ' &&
         s[pos] != '\t' && s[pos] != '\r' && s[pos] != '\n') {
    ++pos;
  }
  return pos > start;
}

// Finds a top-level key in a JSON object and returns the start/end offset of its raw value
inline bool findJsonKeyValue(const char* json,
                             size_t jsonLen,
                             const char* key,
                             size_t& valStart,
                             size_t& valEnd) {
  if (json == nullptr || key == nullptr || jsonLen == 0) return false;
  const size_t keyLen = std::strlen(key);
  size_t pos = 0;
  skipWs(json, jsonLen, pos);
  if (pos >= jsonLen || json[pos] != '{') return false;
  ++pos;

  while (pos < jsonLen) {
    skipWs(json, jsonLen, pos);
    if (pos >= jsonLen || json[pos] == '}') return false;
    if (json[pos] != '"') return false;

    const size_t kStart = pos + 1;
    if (!skipJsonString(json, jsonLen, pos)) return false;
    const size_t kEnd = pos - 1;

    skipWs(json, jsonLen, pos);
    if (pos >= jsonLen || json[pos] != ':') return false;
    ++pos;
    skipWs(json, jsonLen, pos);

    const size_t vStart = pos;
    if (!skipJsonValue(json, jsonLen, pos)) return false;
    const size_t vEnd = pos;

    if ((kEnd - kStart) == keyLen && std::memcmp(json + kStart, key, keyLen) == 0) {
      valStart = vStart;
      valEnd = vEnd;
      return true;
    }

    skipWs(json, jsonLen, pos);
    if (pos < jsonLen && json[pos] == ',') {
      ++pos;
    } else {
      break;
    }
  }
  return false;
}

}  // namespace detail

inline bool jsonHasKey(const char* json, size_t jsonLen, const char* key) {
  size_t vs = 0, ve = 0;
  return detail::findJsonKeyValue(json, jsonLen, key, vs, ve);
}

inline bool jsonGetString(const char* json,
                          size_t jsonLen,
                          const char* key,
                          char* out,
                          size_t outCap) {
  if (out == nullptr || outCap == 0) return false;
  size_t vs = 0, ve = 0;
  if (!detail::findJsonKeyValue(json, jsonLen, key, vs, ve)) return false;
  if (ve < vs + 2 || json[vs] != '"' || json[ve - 1] != '"') return false;

  size_t w = 0;
  for (size_t i = vs + 1; i + 1 < ve && w + 1 < outCap; ++i) {
    if (json[i] == '\\' && i + 2 < ve) {
      ++i;
      switch (json[i]) {
        case '"':
          out[w++] = '"';
          break;
        case '\\':
          out[w++] = '\\';
          break;
        case '/':
          out[w++] = '/';
          break;
        case 'n':
          out[w++] = '\n';
          break;
        case 'r':
          out[w++] = '\r';
          break;
        case 't':
          out[w++] = '\t';
          break;
        default:
          out[w++] = json[i];
          break;
      }
    } else {
      out[w++] = json[i];
    }
  }
  out[w] = '\0';
  return true;
}

inline bool jsonGetBool(const char* json, size_t jsonLen, const char* key, bool& out) {
  size_t vs = 0, ve = 0;
  if (!detail::findJsonKeyValue(json, jsonLen, key, vs, ve)) return false;
  const size_t n = ve - vs;
  if (n == 4 && std::memcmp(json + vs, "true", 4) == 0) {
    out = true;
    return true;
  }
  if (n == 5 && std::memcmp(json + vs, "false", 5) == 0) {
    out = false;
    return true;
  }
  if (n == 1 && (json[vs] == '1' || json[vs] == '0')) {
    out = (json[vs] == '1');
    return true;
  }
  return false;
}

inline bool jsonGetInt(const char* json, size_t jsonLen, const char* key, int64_t& out) {
  size_t vs = 0, ve = 0;
  if (!detail::findJsonKeyValue(json, jsonLen, key, vs, ve)) return false;
  const size_t n = ve - vs;
  if (n == 0 || n >= 24) return false;
  char tmp[24]{};
  std::memcpy(tmp, json + vs, n);
  tmp[n] = '\0';
  char* endPtr = nullptr;
  const long long v = std::strtoll(tmp, &endPtr, 10);
  if (endPtr == tmp || *endPtr != '\0') return false;
  out = static_cast<int64_t>(v);
  return true;
}

inline bool jsonGetDouble(const char* json, size_t jsonLen, const char* key, double& out) {
  size_t vs = 0, ve = 0;
  if (!detail::findJsonKeyValue(json, jsonLen, key, vs, ve)) return false;
  const size_t n = ve - vs;
  if (n == 0 || n >= 32) return false;
  char tmp[32]{};
  std::memcpy(tmp, json + vs, n);
  tmp[n] = '\0';
  char* endPtr = nullptr;
  const double v = std::strtod(tmp, &endPtr);
  if (endPtr == tmp || *endPtr != '\0' || !std::isfinite(v)) return false;
  out = v;
  return true;
}

// Extracts session token from HTTP Cookie header ("offgrid_sid=<token>")
inline bool extractCookieToken(const char* cookieHdr, char* out, size_t outCap) {
  if (cookieHdr == nullptr || out == nullptr || outCap == 0) return false;
  static constexpr const char* kName = "offgrid_sid=";
  const size_t nameLen = 12;
  const char* p = std::strstr(cookieHdr, kName);
  if (p == nullptr) return false;
  p += nameLen;
  size_t w = 0;
  while (p[w] != '\0' && p[w] != ';' && p[w] != ' ' && p[w] != '\r' && p[w] != '\n' &&
         w + 1 < outCap) {
    out[w] = p[w];
    ++w;
  }
  out[w] = '\0';
  return w > 0;
}

// Validates safe SD path (must start with '/', no "..", no control chars)
inline bool isSafeSdPath(const char* path) {
  if (path == nullptr || path[0] != '/') return false;
  for (size_t i = 0; path[i] != '\0'; ++i) {
    const unsigned char c = static_cast<unsigned char>(path[i]);
    if (c < 0x20 || c == '\\') return false;
    if (path[i] == '.' && path[i + 1] == '.') return false;
  }
  return true;
}

// Validates safe alphanumeric slug / map style directory name (1..24 chars of [A-Za-z0-9_-])
inline bool isSafeSlug(const char* s) {
  if (s == nullptr || s[0] == '\0') return false;
  size_t len = 0;
  for (; s[len] != '\0'; ++len) {
    if (len >= 24) return false;
    const char c = s[len];
    const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                    (c >= '0' && c <= '9') || c == '-' || c == '_';
    if (!ok) return false;
  }
  return len > 0;
}

// Extracts raw JSON sub-object slice for a given top-level key (for nested config restore)
inline bool jsonGetObject(const char* json,
                          size_t jsonLen,
                          const char* key,
                          const char*& outPtr,
                          size_t& outLen) {
  size_t vs = 0, ve = 0;
  if (!detail::findJsonKeyValue(json, jsonLen, key, vs, ve)) return false;
  if (ve < vs + 2 || json[vs] != '{' || json[ve - 1] != '}') return false;
  outPtr = json + vs;
  outLen = ve - vs;
  return true;
}

// Fast RGB565 frame RLE encoder for Screen Mirror streaming.
// Format:
//   8-byte header: ['O','G','F','1' (RLE) | '0' (raw), wLo, wHi, hLo, hHi]
//   If RLE ('1'): sequence of [runLen(1..255), pxLo, pxHi] (3 bytes per run)
//   If raw ('0'): raw little-endian uint16_t pixels (fallback when RLE would exceed cap/raw)
inline size_t encodeMirrorFrameRgb565(const uint16_t* pixels,
                                      uint16_t width,
                                      uint16_t height,
                                      uint8_t* out,
                                      size_t outCap) {
  const size_t totalPx = static_cast<size_t>(width) * static_cast<size_t>(height);
  const size_t rawBytes = totalPx * 2U;
  if (pixels == nullptr || out == nullptr || totalPx == 0 || outCap < 8U + rawBytes) {
    return 0;
  }

  out[0] = 'O';
  out[1] = 'G';
  out[2] = 'F';
  out[3] = '1';
  out[4] = static_cast<uint8_t>(width & 0xFFU);
  out[5] = static_cast<uint8_t>((width >> 8) & 0xFFU);
  out[6] = static_cast<uint8_t>(height & 0xFFU);
  out[7] = static_cast<uint8_t>((height >> 8) & 0xFFU);

  size_t w = 8U;
  const size_t rleLimit = 8U + rawBytes;
  size_t i = 0;
  while (i < totalPx) {
    const uint16_t px = pixels[i];
    uint8_t run = 1;
    while (i + run < totalPx && run < 255U && pixels[i + run] == px) {
      ++run;
    }
    if (w + 3U >= rleLimit) {
      // Fallback to raw uncompressed RGB565
      out[3] = '0';
      std::memcpy(out + 8U, pixels, rawBytes);
      return 8U + rawBytes;
    }
    out[w++] = run;
    out[w++] = static_cast<uint8_t>(px & 0xFFU);
    out[w++] = static_cast<uint8_t>((px >> 8) & 0xFFU);
    i += run;
  }
  return w;
}

// Wrap-safe inactivity timeout check for Screen Mirror PSRAM buffer auto-release.
// Signed delta guarantees that activity recorded slightly after an earlier tick timestamp
// (nowMs < lastActivityMs) never underflows uint32_t and spuriously expires the session.
inline bool isMirrorSessionIdle(uint32_t nowMs, uint32_t lastActivityMs, uint32_t timeoutMs) {
  const int32_t elapsed = static_cast<int32_t>(nowMs - lastActivityMs);
  return elapsed >= static_cast<int32_t>(timeoutMs);
}

// ============================================================================
// ESP32-S3 Firmware OTA Image Header & Integrity Validation Helpers
// ============================================================================
inline constexpr size_t kOtaMinImageBytes = 64U * 1024U;
inline constexpr size_t kOtaMaxImageBytes = 6U * 1024U * 1024U;
inline constexpr size_t kOtaHeaderProbeBytes = 288U;  // 24B img hdr + 8B seg hdr + 256B app_desc
inline constexpr uint8_t kEspImageMagic = 0xE9U;
inline constexpr uint16_t kEspChipIdEsp32S3 = 0x0009U;
inline constexpr uint32_t kEspAppDescMagic = 0xABCD5432U;

struct Esp32ImageProbe {
  bool valid = false;
  uint8_t magic = 0;
  uint8_t segmentCount = 0;
  uint16_t chipId = 0;
  uint32_t appDescMagic = 0;
  char appVersion[32]{};
  char idfVersion[32]{};
  char error[64]{};
};

// Inspects the first >=288 bytes of an ESP-IDF firmware binary to verify it is a genuine
// ESP32-S3 application image before erasing any flash partition sectors.
inline Esp32ImageProbe probeEsp32S3FirmwareHeader(const uint8_t* data, size_t len) {
  Esp32ImageProbe out{};
  if (data == nullptr || len < kOtaHeaderProbeBytes) {
    std::strncpy(out.error, "Firmware header truncated (<288 bytes)", sizeof(out.error) - 1);
    return out;
  }

  out.magic = data[0];
  out.segmentCount = data[1];
  out.chipId = static_cast<uint16_t>(data[12]) | (static_cast<uint16_t>(data[13]) << 8);
  out.appDescMagic = static_cast<uint32_t>(data[32]) |
                     (static_cast<uint32_t>(data[33]) << 8) |
                     (static_cast<uint32_t>(data[34]) << 16) |
                     (static_cast<uint32_t>(data[35]) << 24);

  if (out.magic != kEspImageMagic) {
    snprintf(out.error, sizeof(out.error), "Invalid ESP image magic (0x%02X)", out.magic);
    return out;
  }
  if (out.segmentCount == 0 || out.segmentCount > 16U) {
    snprintf(out.error, sizeof(out.error), "Invalid segment count (%u)", out.segmentCount);
    return out;
  }
  if (out.chipId != kEspChipIdEsp32S3) {
    snprintf(out.error, sizeof(out.error), "Wrong target chip (0x%04X, need ESP32-S3)", out.chipId);
    return out;
  }
  if (out.appDescMagic != kEspAppDescMagic) {
    std::strncpy(out.error, "Missing ESP-IDF app descriptor (not an app image)",
                 sizeof(out.error) - 1);
    return out;
  }

  auto copySafeStr = [](char (&dst)[32], const uint8_t* src) {
    size_t w = 0;
    for (size_t i = 0; i < 31 && src[i] != 0; ++i) {
      const unsigned char c = src[i];
      if (c >= 0x20 && c <= 0x7E) {
        dst[w++] = static_cast<char>(c);
      }
    }
    dst[w] = '\0';
  };
  copySafeStr(out.appVersion, data + 48);
  copySafeStr(out.idfVersion, data + 144);
  out.valid = true;
  return out;
}

inline bool isValidSha256Hex(const char* hex) {
  if (hex == nullptr) return false;
  size_t i = 0;
  for (; hex[i] != '\0'; ++i) {
    if (i >= 64U) return false;
    const char c = hex[i];
    const bool ok =
        (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
    if (!ok) return false;
  }
  return i == 64U;
}

inline bool sha256HexEqualCaseInsensitive(const char* a, const char* b) {
  if (!isValidSha256Hex(a) || !isValidSha256Hex(b)) return false;
  uint8_t diff = 0;
  for (size_t i = 0; i < 64U; ++i) {
    char ca = a[i];
    char cb = b[i];
    if (ca >= 'A' && ca <= 'F') ca = static_cast<char>(ca - 'A' + 'a');
    if (cb >= 'A' && cb <= 'F') cb = static_cast<char>(cb - 'A' + 'a');
    diff |= static_cast<uint8_t>(ca ^ cb);
  }
  return diff == 0;
}

inline bool isSafeOtaBinPath(const char* path) {
  if (!isSafeSdPath(path)) return false;
  const size_t len = std::strlen(path);
  if (len < 6U || len > 120U) return false;  // At least "/a.bin"
  auto lower = [](char c) -> char {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
  };
  return path[len - 4] == '.' && lower(path[len - 3]) == 'b' && lower(path[len - 2]) == 'i' &&
         lower(path[len - 1]) == 'n';
}

}  // namespace lily::core::web
