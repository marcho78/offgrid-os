#pragma once

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace lily::core::lua {

// ============================================================
// Permissions, Icons & App Manifest Model
// ============================================================

enum LuaPerm : uint8_t {
  kPermNone  = 0,
  kPermRadio = 1U << 0,
  kPermMesh  = 1U << 1,
  kPermGps   = 1U << 2,
  kPermAudio = 1U << 3,
  kPermFs    = 1U << 4,
};

enum class LuaAppIcon : uint8_t {
  Apps = 0,
  Radio,
  Messages,
  Gps,
  Sound,
  Note,
  Folder,
  Wifi,
  Bluetooth,
  Battery,
  Keyboard,
  Settings,
};

constexpr uint8_t kSupportedLuaApiVersion = 1;
constexpr size_t kMaxLuaApps = 24;
constexpr size_t kLuaDefaultMemLimitBytes = 256U * 1024U;
constexpr int kLuaWatchdogInstructionSlice = 50000;
constexpr uint32_t kLuaFrameTimeoutMs = 150;
constexpr uint32_t kLuaInitTimeoutMs = 500;
constexpr size_t kLuaMaxFileWriteBytes = 64U * 1024U;
constexpr int16_t kLuaCanvasWidth = 320;
constexpr int16_t kLuaCanvasHeight = 220;

struct LuaAppManifest {
  char slug[33] = "";
  char id[33] = "";
  char name[36] = "";
  char version[16] = "1.0.0";
  char author[28] = "Community";
  char description[64] = "";
  char category[16] = "utility";
  char entry[32] = "main.lua";
  uint8_t apiVersion = kSupportedLuaApiVersion;
  uint8_t permissions = kPermNone;
  LuaAppIcon icon = LuaAppIcon::Apps;
  bool fromLittleFs = false;
  bool valid = false;

  bool hasPerm(uint8_t permBit) const { return (permissions & permBit) != 0; }
};

// ============================================================
// Slug & Jailed Path Validation
// ============================================================

inline bool isValidAppSlug(const char* slug) {
  if (slug == nullptr || slug[0] == '\0') {
    return false;
  }
  const size_t len = strlen(slug);
  if (len == 0 || len > 32) {
    return false;
  }
  const unsigned char first = static_cast<unsigned char>(slug[0]);
  if (!((first >= 'a' && first <= 'z') || (first >= '0' && first <= '9'))) {
    return false;
  }
  for (size_t i = 0; i < len; ++i) {
    const unsigned char c = static_cast<unsigned char>(slug[i]);
    const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
    if (!ok) {
      return false;
    }
  }
  return true;
}

inline bool isSafeRelativePath(const char* rel, bool allowEmpty = false) {
  if (rel == nullptr) {
    return false;
  }
  const size_t len = strlen(rel);
  if (len == 0) {
    return allowEmpty;
  }
  if (len > 96 || rel[0] == '/' || rel[len - 1] == '/') {
    return false;
  }

  size_t segStart = 0;
  for (size_t i = 0; i <= len; ++i) {
    const unsigned char c = static_cast<unsigned char>(rel[i]);
    if (c == '/' || c == '\0') {
      const size_t segLen = i - segStart;
      if (segLen == 0) {
        return false;  // Disallow '//'
      }
      if ((segLen == 1 && rel[segStart] == '.') ||
          (segLen == 2 && rel[segStart] == '.' && rel[segStart + 1] == '.')) {
        return false;  // Disallow '.' and '..' traversal segments
      }
      segStart = i + 1;
    } else {
      if (c < 0x20 || c == 0x7F || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' ||
          c == '<' || c == '>' || c == '|') {
        return false;
      }
    }
  }
  return true;
}

inline bool endsWithCaseInsensitive(const char* str, const char* suffix) {
  if (str == nullptr || suffix == nullptr) {
    return false;
  }
  const size_t slen = strlen(str);
  const size_t flen = strlen(suffix);
  if (slen < flen) {
    return false;
  }
  for (size_t i = 0; i < flen; ++i) {
    const int a = std::tolower(static_cast<unsigned char>(str[slen - flen + i]));
    const int b = std::tolower(static_cast<unsigned char>(suffix[i]));
    if (a != b) {
      return false;
    }
  }
  return true;
}

inline bool resolveAppReadPath(const char* slug, const char* relPath, char* out, size_t outSize) {
  if (!isValidAppSlug(slug) || !isSafeRelativePath(relPath, false) || out == nullptr ||
      outSize < 16) {
    return false;
  }
  const int n = snprintf(out, outSize, "/apps/%s/%s", slug, relPath);
  return n > 0 && static_cast<size_t>(n) < outSize;
}

inline bool resolveAppDataPath(const char* slug, const char* relPath, char* out, size_t outSize) {
  if (!isValidAppSlug(slug) || !isSafeRelativePath(relPath, false) || out == nullptr ||
      outSize < 20) {
    return false;
  }
  const int n = snprintf(out, outSize, "/apps/%s/data/%s", slug, relPath);
  return n > 0 && static_cast<size_t>(n) < outSize;
}

inline bool resolveAppDataDir(const char* slug, const char* relDir, char* out, size_t outSize) {
  if (!isValidAppSlug(slug) || out == nullptr || outSize < 20) {
    return false;
  }
  if (relDir == nullptr || relDir[0] == '\0' || strcmp(relDir, ".") == 0) {
    const int n = snprintf(out, outSize, "/apps/%s/data", slug);
    return n > 0 && static_cast<size_t>(n) < outSize;
  }
  if (!isSafeRelativePath(relDir, false)) {
    return false;
  }
  const int n = snprintf(out, outSize, "/apps/%s/data/%s", slug, relDir);
  return n > 0 && static_cast<size_t>(n) < outSize;
}

inline bool resolveAppWavPath(const char* slug, const char* reqPath, char* out, size_t outSize) {
  if (!isValidAppSlug(slug) || reqPath == nullptr || reqPath[0] == '\0' || out == nullptr ||
      outSize < 20) {
    return false;
  }
  if (!endsWithCaseInsensitive(reqPath, ".wav")) {
    return false;
  }
  // Allow read-only access to /memos/<file>.wav or memos/<file>.wav
  if (strncmp(reqPath, "/memos/", 7) == 0) {
    const char* sub = reqPath + 7;
    if (!isSafeRelativePath(sub, false)) {
      return false;
    }
    const int n = snprintf(out, outSize, "/memos/%s", sub);
    return n > 0 && static_cast<size_t>(n) < outSize;
  }
  if (strncmp(reqPath, "memos/", 6) == 0) {
    const char* sub = reqPath + 6;
    if (!isSafeRelativePath(sub, false)) {
      return false;
    }
    const int n = snprintf(out, outSize, "/memos/%s", sub);
    return n > 0 && static_cast<size_t>(n) < outSize;
  }
  return resolveAppReadPath(slug, reqPath, out, outSize);
}

// ============================================================
// Token Parsers & Manifest JSON Parser (Zero-Heap)
// ============================================================

inline bool equalsIgnoreCase(const char* a, const char* b) {
  if (a == nullptr || b == nullptr) {
    return false;
  }
  while (*a != '\0' && *b != '\0') {
    if (std::tolower(static_cast<unsigned char>(*a)) !=
        std::tolower(static_cast<unsigned char>(*b))) {
      return false;
    }
    ++a;
    ++b;
  }
  return *a == '\0' && *b == '\0';
}

inline LuaAppIcon parseIconToken(const char* tok) {
  if (tok == nullptr) return LuaAppIcon::Apps;
  if (equalsIgnoreCase(tok, "radio")) return LuaAppIcon::Radio;
  if (equalsIgnoreCase(tok, "messages") || equalsIgnoreCase(tok, "chat")) return LuaAppIcon::Messages;
  if (equalsIgnoreCase(tok, "gps") || equalsIgnoreCase(tok, "map")) return LuaAppIcon::Gps;
  if (equalsIgnoreCase(tok, "sound") || equalsIgnoreCase(tok, "audio")) return LuaAppIcon::Sound;
  if (equalsIgnoreCase(tok, "note") || equalsIgnoreCase(tok, "calc")) return LuaAppIcon::Note;
  if (equalsIgnoreCase(tok, "folder") || equalsIgnoreCase(tok, "files")) return LuaAppIcon::Folder;
  if (equalsIgnoreCase(tok, "wifi")) return LuaAppIcon::Wifi;
  if (equalsIgnoreCase(tok, "bluetooth") || equalsIgnoreCase(tok, "ble")) return LuaAppIcon::Bluetooth;
  if (equalsIgnoreCase(tok, "battery") || equalsIgnoreCase(tok, "power")) return LuaAppIcon::Battery;
  if (equalsIgnoreCase(tok, "keyboard") || equalsIgnoreCase(tok, "input")) return LuaAppIcon::Keyboard;
  if (equalsIgnoreCase(tok, "settings") || equalsIgnoreCase(tok, "gear")) return LuaAppIcon::Settings;
  return LuaAppIcon::Apps;
}

inline uint8_t parsePermissionToken(const char* tok) {
  if (tok == nullptr) return kPermNone;
  if (equalsIgnoreCase(tok, "radio")) return kPermRadio;
  if (equalsIgnoreCase(tok, "mesh")) return kPermMesh;
  if (equalsIgnoreCase(tok, "gps")) return kPermGps;
  if (equalsIgnoreCase(tok, "audio")) return kPermAudio;
  if (equalsIgnoreCase(tok, "fs") || equalsIgnoreCase(tok, "storage")) return kPermFs;
  return kPermNone;
}

inline void formatPermissionsSummary(uint8_t perms, char* out, size_t outSize) {
  if (out == nullptr || outSize == 0) {
    return;
  }
  if (perms == kPermNone) {
    snprintf(out, outSize, "None (Sandbox)");
    return;
  }
  struct Entry {
    uint8_t bit;
    const char* label;
  };
  static constexpr Entry kEntries[] = {
      {kPermRadio, "Radio"},
      {kPermMesh, "Mesh"},
      {kPermGps, "GPS"},
      {kPermAudio, "Audio"},
      {kPermFs, "Storage"},
  };
  out[0] = '\0';
  size_t pos = 0;
  for (const auto& e : kEntries) {
    if ((perms & e.bit) == 0) continue;
    const int n = snprintf(out + pos, outSize - pos, "%s%s", pos > 0 ? ", " : "", e.label);
    if (n <= 0 || static_cast<size_t>(n) >= outSize - pos) {
      break;
    }
    pos += static_cast<size_t>(n);
  }
}

namespace detail {

inline void skipWs(const char*& p) {
  while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
    ++p;
  }
}

inline bool parseJsonString(const char*& p, char* out, size_t outSize) {
  skipWs(p);
  if (*p != '"') {
    return false;
  }
  ++p;
  size_t w = 0;
  while (*p != '\0' && *p != '"') {
    char ch = *p++;
    if (ch == '\\') {
      if (*p == '\0') {
        return false;
      }
      const char esc = *p++;
      switch (esc) {
        case '"':
          ch = '"';
          break;
        case '\\':
          ch = '\\';
          break;
        case '/':
          ch = '/';
          break;
        case 'n':
          ch = '\n';
          break;
        case 'r':
          ch = '\r';
          break;
        case 't':
          ch = '\t';
          break;
        default:
          ch = esc;
          break;
      }
    }
    if (out != nullptr && outSize > 1 && w + 1 < outSize) {
      out[w++] = ch;
    }
  }
  if (*p != '"') {
    return false;
  }
  ++p;
  if (out != nullptr && outSize > 0) {
    out[w] = '\0';
  }
  return true;
}

inline bool skipJsonValue(const char*& p, int depth = 0) {
  if (depth > 8) return false;
  skipWs(p);
  if (*p == '\0') return false;
  if (*p == '"') {
    return parseJsonString(p, nullptr, 0);
  }
  if (*p == '{') {
    ++p;
    skipWs(p);
    if (*p == '}') {
      ++p;
      return true;
    }
    while (*p != '\0') {
      if (!parseJsonString(p, nullptr, 0)) return false;
      skipWs(p);
      if (*p != ':') return false;
      ++p;
      if (!skipJsonValue(p, depth + 1)) return false;
      skipWs(p);
      if (*p == ',') {
        ++p;
        continue;
      }
      if (*p == '}') {
        ++p;
        return true;
      }
      return false;
    }
    return false;
  }
  if (*p == '[') {
    ++p;
    skipWs(p);
    if (*p == ']') {
      ++p;
      return true;
    }
    while (*p != '\0') {
      if (!skipJsonValue(p, depth + 1)) return false;
      skipWs(p);
      if (*p == ',') {
        ++p;
        continue;
      }
      if (*p == ']') {
        ++p;
        return true;
      }
      return false;
    }
    return false;
  }
  // Literal (number, true, false, null)
  const char* start = p;
  while (*p != '\0' && *p != ',' && *p != '}' && *p != ']' && *p != ' ' && *p != '\t' &&
         *p != '\r' && *p != '\n') {
    ++p;
  }
  return p > start;
}

}  // namespace detail

inline bool parseLuaManifestJson(const char* json, const char* folderSlug, LuaAppManifest& out) {
  out = LuaAppManifest{};
  if (json == nullptr || !isValidAppSlug(folderSlug)) {
    return false;
  }
  snprintf(out.slug, sizeof(out.slug), "%s", folderSlug);
  snprintf(out.id, sizeof(out.id), "%s", folderSlug);

  const char* p = json;
  detail::skipWs(p);
  if (*p != '{') {
    return false;
  }
  ++p;
  detail::skipWs(p);
  if (*p == '}') {
    return false;  // Empty object lacks required name
  }

  bool sawApiField = false;
  while (*p != '\0') {
    char key[24] = "";
    if (!detail::parseJsonString(p, key, sizeof(key))) {
      return false;
    }
    detail::skipWs(p);
    if (*p != ':') {
      return false;
    }
    ++p;
    detail::skipWs(p);

    if (strcmp(key, "id") == 0) {
      if (!detail::parseJsonString(p, out.id, sizeof(out.id))) return false;
    } else if (strcmp(key, "name") == 0) {
      if (!detail::parseJsonString(p, out.name, sizeof(out.name))) return false;
    } else if (strcmp(key, "version") == 0) {
      if (!detail::parseJsonString(p, out.version, sizeof(out.version))) return false;
    } else if (strcmp(key, "author") == 0) {
      if (!detail::parseJsonString(p, out.author, sizeof(out.author))) return false;
    } else if (strcmp(key, "description") == 0) {
      if (!detail::parseJsonString(p, out.description, sizeof(out.description))) return false;
    } else if (strcmp(key, "category") == 0) {
      if (!detail::parseJsonString(p, out.category, sizeof(out.category))) return false;
    } else if (strcmp(key, "entry") == 0) {
      if (!detail::parseJsonString(p, out.entry, sizeof(out.entry))) return false;
    } else if (strcmp(key, "icon") == 0) {
      char iconTok[20] = "";
      if (!detail::parseJsonString(p, iconTok, sizeof(iconTok))) return false;
      out.icon = parseIconToken(iconTok);
    } else if (strcmp(key, "api") == 0) {
      sawApiField = true;
      char* endPtr = nullptr;
      const long v = strtol(p, &endPtr, 10);
      if (endPtr == p || v < 0 || v > 255) return false;
      out.apiVersion = static_cast<uint8_t>(v);
      p = endPtr;
    } else if (strcmp(key, "permissions") == 0) {
      if (*p != '[') return false;
      ++p;
      detail::skipWs(p);
      if (*p != ']') {
        while (*p != '\0') {
          char permTok[20] = "";
          if (!detail::parseJsonString(p, permTok, sizeof(permTok))) return false;
          out.permissions |= parsePermissionToken(permTok);
          detail::skipWs(p);
          if (*p == ',') {
            ++p;
            continue;
          }
          if (*p == ']') break;
          return false;
        }
      }
      if (*p != ']') return false;
      ++p;
    } else {
      if (!detail::skipJsonValue(p)) return false;
    }

    detail::skipWs(p);
    if (*p == ',') {
      ++p;
      continue;
    }
    if (*p == '}') {
      ++p;
      break;
    }
    return false;
  }

  // Final strict validation
  if (out.name[0] == '\0') return false;
  if (!isValidAppSlug(out.id)) return false;
  if (!isSafeRelativePath(out.entry, false) || !endsWithCaseInsensitive(out.entry, ".lua")) {
    return false;
  }
  if (sawApiField && out.apiVersion != kSupportedLuaApiVersion) {
    return false;
  }
  if (out.version[0] == '\0') {
    snprintf(out.version, sizeof(out.version), "1.0.0");
  }
  if (out.author[0] == '\0') {
    snprintf(out.author, sizeof(out.author), "Community");
  }
  out.valid = true;
  return true;
}

// ============================================================
// Memory-Budgeted Custom Lua 5.4 Allocator
// ============================================================

struct LuaAllocBudget {
  size_t limitBytes = kLuaDefaultMemLimitBytes;
  size_t usedBytes = 0;
  size_t peakBytes = 0;
  uint32_t allocFailures = 0;
  void* (*reallocFn)(void* ptr, size_t newSize) = nullptr;
  void (*freeFn)(void* ptr) = nullptr;

  void reset(size_t limit = kLuaDefaultMemLimitBytes) {
    limitBytes = limit;
    usedBytes = 0;
    peakBytes = 0;
    allocFailures = 0;
  }

  static void* defaultRealloc(void* ptr, size_t newSize) { return std::realloc(ptr, newSize); }
  static void defaultFree(void* ptr) { std::free(ptr); }

  static void* luaAllocThunk(void* ud, void* ptr, size_t osize, size_t nsize) {
    auto* b = static_cast<LuaAllocBudget*>(ud);
    if (b == nullptr) {
      return nullptr;
    }
    auto doRealloc = (b->reallocFn != nullptr) ? b->reallocFn : defaultRealloc;
    auto doFree = (b->freeFn != nullptr) ? b->freeFn : defaultFree;

    // Lua 5.4 contract: when ptr == NULL, osize encodes a type tag, NOT a size!
    const size_t oldBytes = (ptr == nullptr) ? 0U : osize;

    if (nsize == 0U) {
      if (ptr != nullptr) {
        doFree(ptr);
        b->usedBytes = (b->usedBytes >= oldBytes) ? (b->usedBytes - oldBytes) : 0U;
      }
      return nullptr;
    }

    if (nsize > oldBytes) {
      const size_t delta = nsize - oldBytes;
      if (b->usedBytes > b->limitBytes || delta > (b->limitBytes - b->usedBytes)) {
        ++b->allocFailures;
        return nullptr;
      }
    }

    void* next = doRealloc(ptr, nsize);
    if (next == nullptr) {
      ++b->allocFailures;
      return nullptr;
    }

    if (nsize >= oldBytes) {
      b->usedBytes += (nsize - oldBytes);
    } else {
      const size_t shrink = oldBytes - nsize;
      b->usedBytes = (b->usedBytes >= shrink) ? (b->usedBytes - shrink) : 0U;
    }
    if (b->usedBytes > b->peakBytes) {
      b->peakBytes = b->usedBytes;
    }
    return next;
  }
};

// ============================================================
// Portable RGB565 2D Canvas Rasterizer + Compact 5x7 Font
// ============================================================

inline uint16_t rgb888ToRgb565(uint32_t rgb) {
  const uint16_t r = static_cast<uint16_t>((rgb >> 16) & 0xFFU);
  const uint16_t g = static_cast<uint16_t>((rgb >> 8) & 0xFFU);
  const uint16_t b = static_cast<uint16_t>(rgb & 0xFFU);
  return static_cast<uint16_t>(((r & 0xF8U) << 8) | ((g & 0xFCU) << 3) | (b >> 3));
}

// Crisp 5x7 column-major ASCII font for glyphs 0x20 (' ') .. 0x7E ('~') (95 glyphs * 5 bytes = 475 B)
inline const uint8_t* glyph5x7(char c) {
  static constexpr uint8_t kFont[95][5] = {
      {0x00, 0x00, 0x00, 0x00, 0x00},  // ' '
      {0x00, 0x00, 0x5F, 0x00, 0x00},  // '!'
      {0x00, 0x07, 0x00, 0x07, 0x00},  // '"'
      {0x14, 0x7F, 0x14, 0x7F, 0x14},  // '#'
      {0x24, 0x2A, 0x7F, 0x2A, 0x12},  // '$'
      {0x23, 0x13, 0x08, 0x64, 0x62},  // '%'
      {0x36, 0x49, 0x55, 0x22, 0x50},  // '&'
      {0x00, 0x05, 0x03, 0x00, 0x00},  // '\''
      {0x00, 0x1C, 0x22, 0x41, 0x00},  // '('
      {0x00, 0x41, 0x22, 0x1C, 0x00},  // ')'
      {0x14, 0x08, 0x3E, 0x08, 0x14},  // '*'
      {0x08, 0x08, 0x3E, 0x08, 0x08},  // '+'
      {0x00, 0x50, 0x30, 0x00, 0x00},  // ','
      {0x08, 0x08, 0x08, 0x08, 0x08},  // '-'
      {0x00, 0x60, 0x60, 0x00, 0x00},  // '.'
      {0x20, 0x10, 0x08, 0x04, 0x02},  // '/'
      {0x3E, 0x51, 0x49, 0x45, 0x3E},  // '0'
      {0x00, 0x42, 0x7F, 0x40, 0x00},  // '1'
      {0x42, 0x61, 0x51, 0x49, 0x46},  // '2'
      {0x21, 0x41, 0x45, 0x4B, 0x31},  // '3'
      {0x18, 0x14, 0x12, 0x7F, 0x10},  // '4'
      {0x27, 0x45, 0x45, 0x45, 0x39},  // '5'
      {0x3C, 0x4A, 0x49, 0x49, 0x30},  // '6'
      {0x01, 0x71, 0x09, 0x05, 0x03},  // '7'
      {0x36, 0x49, 0x49, 0x49, 0x36},  // '8'
      {0x06, 0x49, 0x49, 0x29, 0x1E},  // '9'
      {0x00, 0x36, 0x36, 0x00, 0x00},  // ':'
      {0x00, 0x56, 0x36, 0x00, 0x00},  // ';'
      {0x08, 0x14, 0x22, 0x41, 0x00},  // '<'
      {0x14, 0x14, 0x14, 0x14, 0x14},  // '='
      {0x00, 0x41, 0x22, 0x14, 0x08},  // '>'
      {0x02, 0x01, 0x51, 0x09, 0x06},  // '?'
      {0x32, 0x49, 0x79, 0x41, 0x3E},  // '@'
      {0x7E, 0x11, 0x11, 0x11, 0x7E},  // 'A'
      {0x7F, 0x49, 0x49, 0x49, 0x36},  // 'B'
      {0x3E, 0x41, 0x41, 0x41, 0x22},  // 'C'
      {0x7F, 0x41, 0x41, 0x22, 0x1C},  // 'D'
      {0x7F, 0x49, 0x49, 0x49, 0x41},  // 'E'
      {0x7F, 0x09, 0x09, 0x09, 0x01},  // 'F'
      {0x3E, 0x41, 0x49, 0x49, 0x7A},  // 'G'
      {0x7F, 0x08, 0x08, 0x08, 0x7F},  // 'H'
      {0x00, 0x41, 0x7F, 0x41, 0x00},  // 'I'
      {0x20, 0x40, 0x41, 0x3F, 0x01},  // 'J'
      {0x7F, 0x08, 0x14, 0x22, 0x41},  // 'K'
      {0x7F, 0x40, 0x40, 0x40, 0x40},  // 'L'
      {0x7F, 0x02, 0x0C, 0x02, 0x7F},  // 'M'
      {0x7F, 0x04, 0x08, 0x10, 0x7F},  // 'N'
      {0x3E, 0x41, 0x41, 0x41, 0x3E},  // 'O'
      {0x7F, 0x09, 0x09, 0x09, 0x06},  // 'P'
      {0x3E, 0x41, 0x51, 0x21, 0x5E},  // 'Q'
      {0x7F, 0x09, 0x19, 0x29, 0x46},  // 'R'
      {0x46, 0x49, 0x49, 0x49, 0x31},  // 'S'
      {0x01, 0x01, 0x7F, 0x01, 0x01},  // 'T'
      {0x3F, 0x40, 0x40, 0x40, 0x3F},  // 'U'
      {0x1F, 0x20, 0x40, 0x20, 0x1F},  // 'V'
      {0x3F, 0x40, 0x38, 0x40, 0x3F},  // 'W'
      {0x63, 0x14, 0x08, 0x14, 0x63},  // 'X'
      {0x07, 0x08, 0x70, 0x08, 0x07},  // 'Y'
      {0x61, 0x51, 0x49, 0x45, 0x43},  // 'Z'
      {0x00, 0x7F, 0x41, 0x41, 0x00},  // '['
      {0x02, 0x04, 0x08, 0x10, 0x20},  // '\\'
      {0x00, 0x41, 0x41, 0x7F, 0x00},  // ']'
      {0x04, 0x02, 0x01, 0x02, 0x04},  // '^'
      {0x40, 0x40, 0x40, 0x40, 0x40},  // '_'
      {0x00, 0x01, 0x02, 0x04, 0x00},  // '`'
      {0x20, 0x54, 0x54, 0x54, 0x78},  // 'a'
      {0x7F, 0x48, 0x44, 0x44, 0x38},  // 'b'
      {0x38, 0x44, 0x44, 0x44, 0x20},  // 'c'
      {0x38, 0x44, 0x44, 0x48, 0x7F},  // 'd'
      {0x38, 0x54, 0x54, 0x54, 0x18},  // 'e'
      {0x08, 0x7E, 0x09, 0x01, 0x02},  // 'f'
      {0x0C, 0x52, 0x52, 0x52, 0x3E},  // 'g'
      {0x7F, 0x08, 0x04, 0x04, 0x78},  // 'h'
      {0x00, 0x44, 0x7D, 0x40, 0x00},  // 'i'
      {0x20, 0x40, 0x44, 0x3D, 0x00},  // 'j'
      {0x7F, 0x10, 0x28, 0x44, 0x00},  // 'k'
      {0x00, 0x41, 0x7F, 0x40, 0x00},  // 'l'
      {0x7C, 0x04, 0x18, 0x04, 0x78},  // 'm'
      {0x7C, 0x08, 0x04, 0x04, 0x78},  // 'n'
      {0x38, 0x44, 0x44, 0x44, 0x38},  // 'o'
      {0x7C, 0x14, 0x14, 0x14, 0x08},  // 'p'
      {0x08, 0x14, 0x14, 0x18, 0x7C},  // 'q'
      {0x7C, 0x08, 0x04, 0x04, 0x08},  // 'r'
      {0x48, 0x54, 0x54, 0x54, 0x20},  // 's'
      {0x04, 0x3F, 0x44, 0x40, 0x20},  // 't'
      {0x3C, 0x40, 0x40, 0x20, 0x7C},  // 'u'
      {0x1C, 0x20, 0x40, 0x20, 0x1C},  // 'v'
      {0x3C, 0x40, 0x30, 0x40, 0x3C},  // 'w'
      {0x44, 0x28, 0x10, 0x28, 0x44},  // 'x'
      {0x0C, 0x50, 0x50, 0x50, 0x3C},  // 'y'
      {0x44, 0x64, 0x54, 0x4C, 0x44},  // 'z'
      {0x00, 0x08, 0x36, 0x41, 0x00},  // '{'
      {0x00, 0x00, 0x7F, 0x00, 0x00},  // '|'
      {0x00, 0x41, 0x36, 0x08, 0x00},  // '}'
      {0x10, 0x08, 0x08, 0x10, 0x08},  // '~'
  };
  const unsigned char uc = static_cast<unsigned char>(c);
  if (uc < 0x20U || uc > 0x7EU) {
    return kFont['?' - 0x20];
  }
  return kFont[uc - 0x20U];
}

class CanvasRgb565 {
 public:
  CanvasRgb565() = default;
  CanvasRgb565(uint16_t* buf, int16_t w, int16_t h) : buf_(buf), w_(w), h_(h) {}

  void attach(uint16_t* buf, int16_t w, int16_t h) {
    buf_ = buf;
    w_ = w;
    h_ = h;
  }

  void detach() {
    buf_ = nullptr;
    w_ = 0;
    h_ = 0;
  }

  bool valid() const { return buf_ != nullptr && w_ > 0 && h_ > 0; }
  int16_t width() const { return w_; }
  int16_t height() const { return h_; }
  uint16_t* data() const { return buf_; }

  void clear(uint32_t rgb888) {
    if (!valid()) return;
    const uint16_t c = rgb888ToRgb565(rgb888);
    const size_t total = static_cast<size_t>(w_) * static_cast<size_t>(h_);
    for (size_t i = 0; i < total; ++i) {
      buf_[i] = c;
    }
  }

  void pixel(int32_t x, int32_t y, uint32_t rgb888) {
    if (!valid() || x < 0 || y < 0 || x >= w_ || y >= h_) return;
    buf_[static_cast<size_t>(y) * static_cast<size_t>(w_) + static_cast<size_t>(x)] =
        rgb888ToRgb565(rgb888);
  }

  void hline(int32_t x, int32_t y, int32_t len, uint16_t c565) {
    if (!valid() || y < 0 || y >= h_ || len <= 0) return;
    int32_t x0 = std::max<int32_t>(0, x);
    int32_t x1 = std::min<int32_t>(w_, x + len);
    if (x0 >= x1) return;
    uint16_t* row = buf_ + static_cast<size_t>(y) * static_cast<size_t>(w_);
    for (int32_t cx = x0; cx < x1; ++cx) {
      row[cx] = c565;
    }
  }

  void line(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t rgb888) {
    if (!valid()) return;
    const uint16_t c = rgb888ToRgb565(rgb888);
    int32_t dx = std::abs(x1 - x0);
    int32_t sx = (x0 < x1) ? 1 : -1;
    int32_t dy = -std::abs(y1 - y0);
    int32_t sy = (y0 < y1) ? 1 : -1;
    int32_t err = dx + dy;
    int32_t steps = 0;
    const int32_t maxSteps = static_cast<int32_t>(w_ + h_) * 4 + 16;
    while (steps++ < maxSteps) {
      if (x0 >= 0 && y0 >= 0 && x0 < w_ && y0 < h_) {
        buf_[static_cast<size_t>(y0) * static_cast<size_t>(w_) + static_cast<size_t>(x0)] = c;
      }
      if (x0 == x1 && y0 == y1) break;
      const int32_t e2 = 2 * err;
      if (e2 >= dy) {
        err += dy;
        x0 += sx;
      }
      if (e2 <= dx) {
        err += dx;
        y0 += sy;
      }
    }
  }

  void rect(int32_t x, int32_t y, int32_t rw, int32_t rh, uint32_t rgb888, bool filled) {
    if (!valid() || rw <= 0 || rh <= 0) return;
    const uint16_t c = rgb888ToRgb565(rgb888);
    if (filled) {
      const int32_t y0 = std::max<int32_t>(0, y);
      const int32_t y1 = std::min<int32_t>(h_, y + rh);
      for (int32_t cy = y0; cy < y1; ++cy) {
        hline(x, cy, rw, c);
      }
      return;
    }
    hline(x, y, rw, c);
    hline(x, y + rh - 1, rw, c);
    for (int32_t cy = y; cy < y + rh; ++cy) {
      if (cy >= 0 && cy < h_) {
        if (x >= 0 && x < w_) {
          buf_[static_cast<size_t>(cy) * static_cast<size_t>(w_) + static_cast<size_t>(x)] = c;
        }
        const int32_t rx = x + rw - 1;
        if (rx >= 0 && rx < w_) {
          buf_[static_cast<size_t>(cy) * static_cast<size_t>(w_) + static_cast<size_t>(rx)] = c;
        }
      }
    }
  }

  void circle(int32_t cx, int32_t cy, int32_t r, uint32_t rgb888, bool filled) {
    if (!valid() || r < 0) return;
    if (r == 0) {
      pixel(cx, cy, rgb888);
      return;
    }
    const uint16_t c = rgb888ToRgb565(rgb888);
    int32_t x = r;
    int32_t y = 0;
    int32_t err = 1 - r;
    while (x >= y) {
      if (filled) {
        hline(cx - x, cy + y, 2 * x + 1, c);
        hline(cx - x, cy - y, 2 * x + 1, c);
        hline(cx - y, cy + x, 2 * y + 1, c);
        hline(cx - y, cy - x, 2 * y + 1, c);
      } else {
        auto plot = [&](int32_t px, int32_t py) {
          if (px >= 0 && py >= 0 && px < w_ && py < h_) {
            buf_[static_cast<size_t>(py) * static_cast<size_t>(w_) + static_cast<size_t>(px)] = c;
          }
        };
        plot(cx + x, cy + y);
        plot(cx - x, cy + y);
        plot(cx + x, cy - y);
        plot(cx - x, cy - y);
        plot(cx + y, cy + x);
        plot(cx - y, cy + x);
        plot(cx + y, cy - x);
        plot(cx - y, cy - x);
      }
      ++y;
      if (err < 0) {
        err += 2 * y + 1;
      } else {
        --x;
        err += 2 * (y - x) + 1;
      }
    }
  }

  void roundRect(int32_t x,
                 int32_t y,
                 int32_t rw,
                 int32_t rh,
                 int32_t radius,
                 uint32_t rgb888,
                 bool filled) {
    if (!valid() || rw <= 0 || rh <= 0) return;
    int32_t r = std::max<int32_t>(0, std::min<int32_t>(radius, std::min(rw, rh) / 2));
    if (r == 0) {
      rect(x, y, rw, rh, rgb888, filled);
      return;
    }
    const uint16_t c = rgb888ToRgb565(rgb888);
    if (filled) {
      // Center vertical band
      for (int32_t cy = y + r; cy < y + rh - r; ++cy) {
        hline(x, cy, rw, c);
      }
      // Rounded top & bottom bands
      for (int32_t dy = 0; dy < r; ++dy) {
        const int32_t ry = r - dy;
        const int32_t inset =
            r - static_cast<int32_t>(std::sqrt(static_cast<double>(r * r - ry * ry)) + 0.5);
        const int32_t span = rw - 2 * inset;
        hline(x + inset, y + dy, span, c);
        hline(x + inset, y + rh - 1 - dy, span, c);
      }
      return;
    }
    // Outline: straight edges + corner arcs
    hline(x + r, y, rw - 2 * r, c);
    hline(x + r, y + rh - 1, rw - 2 * r, c);
    for (int32_t cy = y + r; cy < y + rh - r; ++cy) {
      if (cy >= 0 && cy < h_) {
        if (x >= 0 && x < w_) {
          buf_[static_cast<size_t>(cy) * static_cast<size_t>(w_) + static_cast<size_t>(x)] = c;
        }
        const int32_t rx = x + rw - 1;
        if (rx >= 0 && rx < w_) {
          buf_[static_cast<size_t>(cy) * static_cast<size_t>(w_) + static_cast<size_t>(rx)] = c;
        }
      }
    }
    int32_t cx = r;
    int32_t cy = 0;
    int32_t err = 1 - r;
    auto plot = [&](int32_t px, int32_t py) {
      if (px >= 0 && py >= 0 && px < w_ && py < h_) {
        buf_[static_cast<size_t>(py) * static_cast<size_t>(w_) + static_cast<size_t>(px)] = c;
      }
    };
    const int32_t lx = x + r;
    const int32_t rx = x + rw - 1 - r;
    const int32_t ty = y + r;
    const int32_t by = y + rh - 1 - r;
    while (cx >= cy) {
      plot(lx - cx, ty - cy);
      plot(lx - cy, ty - cx);
      plot(rx + cx, ty - cy);
      plot(rx + cy, ty - cx);
      plot(lx - cx, by + cy);
      plot(lx - cy, by + cx);
      plot(rx + cx, by + cy);
      plot(rx + cy, by + cx);
      ++cy;
      if (err < 0) {
        err += 2 * cy + 1;
      } else {
        --cx;
        err += 2 * (cy - cx) + 1;
      }
    }
  }

  void text(int32_t x, int32_t y, const char* str, uint32_t rgb888, int32_t scale = 1) {
    if (!valid() || str == nullptr) return;
    if (scale < 1) scale = 1;
    if (scale > 4) scale = 4;
    const uint16_t c = rgb888ToRgb565(rgb888);
    int32_t curX = x;
    int32_t curY = y;
    for (const char* p = str; *p != '\0'; ++p) {
      if (*p == '\n') {
        curX = x;
        curY += 8 * scale;
        continue;
      }
      const uint8_t* cols = glyph5x7(*p);
      for (int col = 0; col < 5; ++col) {
        const uint8_t bits = cols[col];
        for (int row = 0; row < 7; ++row) {
          if ((bits & (1U << row)) != 0) {
            if (scale == 1) {
              const int32_t px = curX + col;
              const int32_t py = curY + row;
              if (px >= 0 && py >= 0 && px < w_ && py < h_) {
                buf_[static_cast<size_t>(py) * static_cast<size_t>(w_) + static_cast<size_t>(px)] =
                    c;
              }
            } else {
              for (int sy = 0; sy < scale; ++sy) {
                hline(curX + col * scale, curY + row * scale + sy, scale, c);
              }
            }
          }
        }
      }
      curX += 6 * scale;
      if (curX >= w_) {
        // Skip remaining chars on this line until newline
        while (*(p + 1) != '\0' && *(p + 1) != '\n') {
          ++p;
        }
      }
    }
  }

 private:
  uint16_t* buf_ = nullptr;
  int16_t w_ = 0;
  int16_t h_ = 0;
};

// ============================================================
// Great-Circle Distance & Bearing Helpers (Shared by Lua GPS)
// ============================================================

inline double haversineDistanceM(double lat1Deg, double lon1Deg, double lat2Deg, double lon2Deg) {
  constexpr double kPi = 3.14159265358979323846;
  constexpr double kEarthR = 6371000.0;
  const double dLat = (lat2Deg - lat1Deg) * (kPi / 180.0);
  const double dLon = (lon2Deg - lon1Deg) * (kPi / 180.0);
  const double rLat1 = lat1Deg * (kPi / 180.0);
  const double rLat2 = lat2Deg * (kPi / 180.0);
  const double sinLat = std::sin(dLat * 0.5);
  const double sinLon = std::sin(dLon * 0.5);
  const double a = sinLat * sinLat + std::cos(rLat1) * std::cos(rLat2) * sinLon * sinLon;
  const double clamped = std::min(1.0, std::max(0.0, a));
  return 2.0 * kEarthR * std::atan2(std::sqrt(clamped), std::sqrt(1.0 - clamped));
}

inline double initialBearingDeg(double lat1Deg, double lon1Deg, double lat2Deg, double lon2Deg) {
  constexpr double kPi = 3.14159265358979323846;
  const double rLat1 = lat1Deg * (kPi / 180.0);
  const double rLat2 = lat2Deg * (kPi / 180.0);
  const double dLon = (lon2Deg - lon1Deg) * (kPi / 180.0);
  const double y = std::sin(dLon) * std::cos(rLat2);
  const double x =
      std::cos(rLat1) * std::sin(rLat2) - std::sin(rLat1) * std::cos(rLat2) * std::cos(dLon);
  double deg = std::atan2(y, x) * (180.0 / kPi);
  if (deg < 0.0) deg += 360.0;
  return deg;
}

}  // namespace lily::core::lua
