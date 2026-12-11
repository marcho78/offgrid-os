#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "lily/core/event_bus.hpp"
#include "lily/core/map_math.hpp"

namespace lily::core::conn {

// ============================================================
// 1. Wi-Fi Saved Networks & NVS Config
// ============================================================

inline constexpr size_t kMaxSavedWifi = 4;
inline constexpr size_t kSsidMaxLen = 33;
inline constexpr size_t kPassMaxLen = 65;

struct WifiSavedNetwork {
  char ssid[kSsidMaxLen]{};
  char password[kPassMaxLen]{};
};

struct WifiConfig {
  static constexpr uint16_t kSchemaVersion = 1;

  uint16_t schemaVersion = kSchemaVersion;
  bool autoConnect = false;
  uint8_t savedCount = 0;
  WifiSavedNetwork saved[kMaxSavedWifi]{};
};

inline WifiConfig defaultWifiConfig() {
  return WifiConfig{};
}

namespace detail {

inline void copyCleanAscii(char* dst, size_t dstCap, const char* src) {
  if (dst == nullptr || dstCap == 0) return;
  size_t w = 0;
  if (src != nullptr) {
    for (size_t i = 0; src[i] != '\0' && w + 1 < dstCap; ++i) {
      const unsigned char c = static_cast<unsigned char>(src[i]);
      if (c >= 0x20 && c <= 0x7E) {
        dst[w++] = static_cast<char>(c);
      }
    }
  }
  dst[w] = '\0';
}

inline char toLowerAscii(char c) {
  return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
}

inline bool endsWithCaseInsensitive(const char* str, const char* suffix) {
  if (str == nullptr || suffix == nullptr) return false;
  const size_t sl = std::strlen(str);
  const size_t su = std::strlen(suffix);
  if (su > sl) return false;
  for (size_t i = 0; i < su; ++i) {
    if (toLowerAscii(str[sl - su + i]) != toLowerAscii(suffix[i])) return false;
  }
  return true;
}

}  // namespace detail

inline WifiConfig sanitizeWifiConfig(WifiConfig in) {
  if (in.schemaVersion != WifiConfig::kSchemaVersion) {
    return defaultWifiConfig();
  }
  WifiConfig out{};
  out.schemaVersion = WifiConfig::kSchemaVersion;
  out.autoConnect = in.autoConnect;
  const size_t limit = in.savedCount > kMaxSavedWifi ? kMaxSavedWifi : in.savedCount;
  for (size_t i = 0; i < limit; ++i) {
    char cleanSsid[kSsidMaxLen]{};
    detail::copyCleanAscii(cleanSsid, sizeof(cleanSsid), in.saved[i].ssid);
    if (cleanSsid[0] == '\0') continue;
    bool dup = false;
    for (size_t j = 0; j < out.savedCount; ++j) {
      if (std::strcmp(out.saved[j].ssid, cleanSsid) == 0) {
        dup = true;
        break;
      }
    }
    if (dup) continue;
    std::strcpy(out.saved[out.savedCount].ssid, cleanSsid);
    detail::copyCleanAscii(out.saved[out.savedCount].password, kPassMaxLen, in.saved[i].password);
    ++out.savedCount;
  }
  return out;
}

inline const char* findSavedPassword(const WifiConfig& cfg, const char* ssid) {
  if (ssid == nullptr || ssid[0] == '\0') return nullptr;
  const size_t count = cfg.savedCount > kMaxSavedWifi ? kMaxSavedWifi : cfg.savedCount;
  for (size_t i = 0; i < count; ++i) {
    if (std::strcmp(cfg.saved[i].ssid, ssid) == 0) {
      return cfg.saved[i].password;
    }
  }
  return nullptr;
}

// Inserts or moves `ssid` to slot 0 (most-recently-used), evicting oldest if full.
inline bool upsertSavedNetwork(WifiConfig& cfg, const char* ssid, const char* password) {
  if (ssid == nullptr || ssid[0] == '\0') return false;
  char cleanSsid[kSsidMaxLen]{};
  char cleanPass[kPassMaxLen]{};
  detail::copyCleanAscii(cleanSsid, sizeof(cleanSsid), ssid);
  detail::copyCleanAscii(cleanPass, sizeof(cleanPass), password != nullptr ? password : "");
  if (cleanSsid[0] == '\0') return false;

  WifiConfig next{};
  next.autoConnect = cfg.autoConnect;
  std::strcpy(next.saved[0].ssid, cleanSsid);
  std::strcpy(next.saved[0].password, cleanPass);
  next.savedCount = 1;

  const size_t oldCount = cfg.savedCount > kMaxSavedWifi ? kMaxSavedWifi : cfg.savedCount;
  for (size_t i = 0; i < oldCount && next.savedCount < kMaxSavedWifi; ++i) {
    if (std::strcmp(cfg.saved[i].ssid, cleanSsid) == 0) continue;
    next.saved[next.savedCount++] = cfg.saved[i];
  }
  cfg = next;
  return true;
}

inline bool forgetSavedNetwork(WifiConfig& cfg, const char* ssid) {
  if (ssid == nullptr || ssid[0] == '\0') return false;
  const size_t oldCount = cfg.savedCount > kMaxSavedWifi ? kMaxSavedWifi : cfg.savedCount;
  bool removed = false;
  size_t w = 0;
  for (size_t i = 0; i < oldCount; ++i) {
    if (std::strcmp(cfg.saved[i].ssid, ssid) == 0) {
      removed = true;
      continue;
    }
    if (w != i) {
      cfg.saved[w] = cfg.saved[i];
    }
    ++w;
  }
  for (size_t i = w; i < kMaxSavedWifi; ++i) {
    cfg.saved[i] = WifiSavedNetwork{};
  }
  cfg.savedCount = static_cast<uint8_t>(w);
  return removed;
}

// ============================================================
// 2. USB HID Keyboard Translation (BLE HID Wireless Keyboard)
// ============================================================

inline constexpr uint8_t kHidModLeftShift = 0x02U;
inline constexpr uint8_t kHidKeyEnter = 0x28U;
inline constexpr uint8_t kHidKeyEscape = 0x29U;
inline constexpr uint8_t kHidKeyBackspace = 0x2AU;
inline constexpr uint8_t kHidKeyTab = 0x2BU;
inline constexpr uint8_t kHidKeySpace = 0x2CU;
inline constexpr uint8_t kHidKeyRight = 0x4FU;
inline constexpr uint8_t kHidKeyLeft = 0x50U;
inline constexpr uint8_t kHidKeyDown = 0x51U;
inline constexpr uint8_t kHidKeyUp = 0x52U;

struct HidKeyReport {
  uint8_t modifiers = 0;
  uint8_t keycode = 0;
  bool valid = false;
};

inline HidKeyReport asciiToHidReport(uint8_t ascii) {
  HidKeyReport r{};
  if (ascii >= 'a' && ascii <= 'z') {
    r.keycode = static_cast<uint8_t>(0x04U + (ascii - 'a'));
    r.valid = true;
    return r;
  }
  if (ascii >= 'A' && ascii <= 'Z') {
    r.modifiers = kHidModLeftShift;
    r.keycode = static_cast<uint8_t>(0x04U + (ascii - 'A'));
    r.valid = true;
    return r;
  }
  if (ascii >= '1' && ascii <= '9') {
    r.keycode = static_cast<uint8_t>(0x1EU + (ascii - '1'));
    r.valid = true;
    return r;
  }
  if (ascii == '0') {
    r.keycode = 0x27U;
    r.valid = true;
    return r;
  }
  switch (ascii) {
    case '\r':
    case '\n':
      return {0, kHidKeyEnter, true};
    case 0x1B:
      return {0, kHidKeyEscape, true};
    case '\b':
    case 0x7F:
      return {0, kHidKeyBackspace, true};
    case '\t':
      return {0, kHidKeyTab, true};
    case ' ':
      return {0, kHidKeySpace, true};
    case '!':
      return {kHidModLeftShift, 0x1EU, true};
    case '@':
      return {kHidModLeftShift, 0x1FU, true};
    case '#':
      return {kHidModLeftShift, 0x20U, true};
    case '$':
      return {kHidModLeftShift, 0x21U, true};
    case '%':
      return {kHidModLeftShift, 0x22U, true};
    case '^':
      return {kHidModLeftShift, 0x23U, true};
    case '&':
      return {kHidModLeftShift, 0x24U, true};
    case '*':
      return {kHidModLeftShift, 0x25U, true};
    case '(':
      return {kHidModLeftShift, 0x26U, true};
    case ')':
      return {kHidModLeftShift, 0x27U, true};
    case '-':
      return {0, 0x2DU, true};
    case '_':
      return {kHidModLeftShift, 0x2DU, true};
    case '=':
      return {0, 0x2EU, true};
    case '+':
      return {kHidModLeftShift, 0x2EU, true};
    case '[':
      return {0, 0x2FU, true};
    case '{':
      return {kHidModLeftShift, 0x2FU, true};
    case ']':
      return {0, 0x30U, true};
    case '}':
      return {kHidModLeftShift, 0x30U, true};
    case '\\':
      return {0, 0x31U, true};
    case '|':
      return {kHidModLeftShift, 0x31U, true};
    case ';':
      return {0, 0x33U, true};
    case ':':
      return {kHidModLeftShift, 0x33U, true};
    case '\'':
      return {0, 0x34U, true};
    case '"':
      return {kHidModLeftShift, 0x34U, true};
    case '`':
      return {0, 0x35U, true};
    case '~':
      return {kHidModLeftShift, 0x35U, true};
    case ',':
      return {0, 0x36U, true};
    case '<':
      return {kHidModLeftShift, 0x36U, true};
    case '.':
      return {0, 0x37U, true};
    case '>':
      return {kHidModLeftShift, 0x37U, true};
    case '/':
      return {0, 0x38U, true};
    case '?':
      return {kHidModLeftShift, 0x38U, true};
    default:
      return r;
  }
}

inline HidKeyReport trackballToHidReport(TrackballAction action) {
  switch (action) {
    case TrackballAction::Up:
      return {0, kHidKeyUp, true};
    case TrackballAction::Down:
      return {0, kHidKeyDown, true};
    case TrackballAction::Left:
      return {0, kHidKeyLeft, true};
    case TrackballAction::Right:
      return {0, kHidKeyRight, true};
    case TrackballAction::Click:
      return {0, kHidKeyEnter, true};
    case TrackballAction::Hold:
      return {0, 0, false};
  }
  return {0, 0, false};
}

// ============================================================
// 3. Offline Map Downloader Planning, Geocoding & Dark Filter
// ============================================================

enum class MapStyleId : uint8_t {
  Dark = 0,
  Street = 1,
  Topo = 2,
  Sat = 3,
};

inline const char* mapStyleDirName(MapStyleId style) {
  switch (style) {
    case MapStyleId::Dark:
      return "dark";
    case MapStyleId::Street:
      return "street";
    case MapStyleId::Topo:
      return "topo";
    case MapStyleId::Sat:
      return "sat";
  }
  return "dark";
}

inline const char* mapStyleLabel(MapStyleId style) {
  switch (style) {
    case MapStyleId::Dark:
      return "Dark";
    case MapStyleId::Street:
      return "Street";
    case MapStyleId::Topo:
      return "Topo";
    case MapStyleId::Sat:
      return "Sat";
  }
  return "Dark";
}

// Free no-API-key Esri ArcGIS tile service name (native 256x256 JPEGs)
inline const char* mapStyleEsriService(MapStyleId style) {
  switch (style) {
    case MapStyleId::Dark:
    case MapStyleId::Street:
      return "World_Street_Map";
    case MapStyleId::Topo:
      return "World_Topo_Map";
    case MapStyleId::Sat:
      return "World_Imagery";
  }
  return "World_Street_Map";
}

// On-device downloader saves Esri Street tiles into "street" so existing pre-darkened
// /maps/dark/ tiles stay untouched while Dark mode auto-filters /maps/street/ cleanly.
inline const char* mapDownloadTargetDir(MapStyleId style) {
  return (style == MapStyleId::Dark) ? "street" : mapStyleDirName(style);
}

struct MapRegionPreset {
  const char* name;
  double latDeg;
  double lonDeg;
};

inline constexpr size_t kMapRegionPresetCount = 9;

inline const MapRegionPreset& mapRegionPreset(size_t index) {
  static constexpr MapRegionPreset kPresets[kMapRegionPresetCount] = {
      {"Los Angeles / SoCal", 34.0522, -118.2437},
      {"San Francisco Bay", 37.7749, -122.4194},
      {"New York City", 40.7128, -74.0060},
      {"Seattle", 47.6062, -122.3321},
      {"Chicago", 41.8781, -87.6298},
      {"Denver", 39.7392, -104.9903},
      {"Miami", 25.7617, -80.1918},
      {"London", 51.5074, -0.1278},
      {"Tokyo", 35.6762, 139.6503},
  };
  return kPresets[index < kMapRegionPresetCount ? index : 0];
}

struct MapDownloadPlan {
  double centerLatDeg = 34.0522;
  double centerLonDeg = -118.2437;
  uint16_t radiusKm = 15;
  uint8_t minZoom = 4;
  uint8_t maxZoom = 13;
  MapStyleId style = MapStyleId::Dark;
};

struct MapTileRange {
  int32_t xMin = 0;
  int32_t xMax = 0;
  int32_t yMin = 0;
  int32_t yMax = 0;
};

inline MapTileRange computeZoomTileRange(double latDeg,
                                         double lonDeg,
                                         uint16_t radiusKm,
                                         uint8_t zoom) {
  const int32_t maxIdx = (1 << zoom) - 1;
  const double clampedLat = map::clampLat(latDeg);
  const double dLat = static_cast<double>(radiusKm) / 111.0;
  double cosLat = std::cos(clampedLat * 3.14159265358979323846 / 180.0);
  if (cosLat < 0.15) cosLat = 0.15;
  const double dLon = static_cast<double>(radiusKm) / (111.0 * cosLat);

  // For overview zooms (Z4..Z8), always include at least +/-1 neighbor around center
  const auto nw = map::latLonToTile(map::clampLat(clampedLat + dLat), lonDeg - dLon, zoom);
  const auto se = map::latLonToTile(map::clampLat(clampedLat - dLat), lonDeg + dLon, zoom);
  const auto c = map::latLonToTile(clampedLat, lonDeg, zoom);

  MapTileRange r{};
  r.xMin = nw.x;
  r.xMax = se.x;
  r.yMin = nw.y;
  r.yMax = se.y;
  if (zoom <= 8U) {
    if (r.xMin > c.x - 1) r.xMin = c.x - 1;
    if (r.xMax < c.x + 1) r.xMax = c.x + 1;
    if (r.yMin > c.y - 1) r.yMin = c.y - 1;
    if (r.yMax < c.y + 1) r.yMax = c.y + 1;
  }
  if (r.xMin < 0) r.xMin = 0;
  if (r.yMin < 0) r.yMin = 0;
  if (r.xMax > maxIdx) r.xMax = maxIdx;
  if (r.yMax > maxIdx) r.yMax = maxIdx;
  if (r.xMax < r.xMin) r.xMax = r.xMin;
  if (r.yMax < r.yMin) r.yMax = r.yMin;
  return r;
}

struct MapDownloadEstimate {
  uint32_t tileCount = 0;
  uint32_t estKb = 0;
};

inline MapDownloadEstimate estimateMapDownload(const MapDownloadPlan& plan) {
  MapDownloadEstimate est{};
  const uint8_t zLo = plan.minZoom < map::kMinZoom ? map::kMinZoom : plan.minZoom;
  const uint8_t zHi = plan.maxZoom > map::kMaxZoom ? map::kMaxZoom : plan.maxZoom;
  if (zHi < zLo) return est;
  for (uint8_t z = zLo; z <= zHi; ++z) {
    const auto r = computeZoomTileRange(plan.centerLatDeg, plan.centerLonDeg, plan.radiusKm, z);
    const uint32_t nx = static_cast<uint32_t>(r.xMax - r.xMin + 1);
    const uint32_t ny = static_cast<uint32_t>(r.yMax - r.yMin + 1);
    est.tileCount += nx * ny;
  }
  // Average Esri 256x256 JPEG tile is ~14 KB (Satellite ~18 KB)
  const uint32_t kbPerTile = (plan.style == MapStyleId::Sat) ? 18U : 14U;
  est.estKb = est.tileCount * kbPerTile;
  return est;
}

inline bool parseLatLonInput(const char* text, double& outLat, double& outLon) {
  if (text == nullptr) return false;
  const char* p = text;
  while (*p == ' ' || *p == '\t') ++p;
  if (*p == '\0') return false;
  char* end1 = nullptr;
  const double lat = std::strtod(p, &end1);
  if (end1 == p || !std::isfinite(lat) || lat < -90.0 || lat > 90.0) return false;
  p = end1;
  while (*p == ' ' || *p == '\t' || *p == ',' || *p == ';') ++p;
  if (*p == '\0') return false;
  char* end2 = nullptr;
  const double lon = std::strtod(p, &end2);
  if (end2 == p || !std::isfinite(lon) || lon < -180.0 || lon > 180.0) return false;
  outLat = lat;
  outLon = lon;
  return true;
}

// Extracts "lat":"...", "lon":"...", and optional "display_name":"..." from Nominatim JSON.
inline bool parseNominatimLatLon(const char* json,
                                 double& outLat,
                                 double& outLon,
                                 char* outDisplayName = nullptr,
                                 size_t displayNameCap = 0) {
  if (json == nullptr) return false;
  auto extractStrField = [&](const char* key, char* buf, size_t cap) -> bool {
    const char* pos = std::strstr(json, key);
    if (pos == nullptr) return false;
    pos += std::strlen(key);
    while (*pos == ' ' || *pos == ':') ++pos;
    if (*pos != '"') return false;
    ++pos;
    size_t w = 0;
    while (*pos != '\0' && *pos != '"' && w + 1 < cap) {
      if (*pos == '\\' && pos[1] != '\0') {
        ++pos;
      }
      buf[w++] = *pos++;
    }
    buf[w] = '\0';
    return w > 0;
  };

  char latStr[24]{};
  char lonStr[24]{};
  if (!extractStrField("\"lat\"", latStr, sizeof(latStr)) ||
      !extractStrField("\"lon\"", lonStr, sizeof(lonStr))) {
    return false;
  }
  char* e1 = nullptr;
  char* e2 = nullptr;
  const double lat = std::strtod(latStr, &e1);
  const double lon = std::strtod(lonStr, &e2);
  if (e1 == latStr || e2 == lonStr || !std::isfinite(lat) || !std::isfinite(lon) || lat < -90.0 ||
      lat > 90.0 || lon < -180.0 || lon > 180.0) {
    return false;
  }
  outLat = lat;
  outLon = lon;
  if (outDisplayName != nullptr && displayNameCap > 0) {
    if (!extractStrField("\"display_name\"", outDisplayName, displayNameCap)) {
      outDisplayName[0] = '\0';
    }
  }
  return true;
}

// Fast on-device RGB565 Dark-Street filter for light daytime Esri Street JPEG tiles:
// Inverts luminance into cool dark-slate (#0B1115 background) while keeping labels crisp.
inline void applyDarkStreetFilterRgb565(uint16_t* pixels, size_t count) {
  if (pixels == nullptr) return;
  for (size_t i = 0; i < count; ++i) {
    const uint16_t p = pixels[i];
    const uint32_t r5 = (p >> 11) & 0x1FU;
    const uint32_t g6 = (p >> 5) & 0x3FU;
    const uint32_t b5 = p & 0x1FU;

    // Expand to 8-bit, invert + boost contrast slightly, tint slightly cool slate
    const uint32_t invR = 255U - ((r5 << 3) | (r5 >> 2));
    const uint32_t invG = 255U - ((g6 << 2) | (g6 >> 4));
    const uint32_t invB = 255U - ((b5 << 3) | (b5 >> 2));

    uint32_t outR = (invR * 210U) >> 8;
    uint32_t outG = (invG * 228U) >> 8;
    uint32_t outB = (invB * 245U) >> 8;
    // Lift deep blacks slightly to match LilyOS #0D1317 map ground
    outR = outR < 11U ? 11U : (outR > 240U ? 240U : outR);
    outG = outG < 16U ? 16U : (outG > 248U ? 248U : outG);
    outB = outB < 20U ? 20U : (outB > 255U ? 255U : outB);

    pixels[i] = static_cast<uint16_t>(((outR & 0xF8U) << 8) | ((outG & 0xFCU) << 3) | (outB >> 3));
  }
}

// ============================================================
// 4. Safe MicroSD Files & Notes Path Utilities
// ============================================================

inline bool joinSafePath(const char* baseDir, const char* name, char* out, size_t outCap) {
  if (baseDir == nullptr || name == nullptr || out == nullptr || outCap < 3) return false;
  if (baseDir[0] != '/' || name[0] == '\0') return false;
  if (std::strstr(baseDir, "..") != nullptr || std::strstr(name, "..") != nullptr) return false;
  for (size_t i = 0; name[i] != '\0'; ++i) {
    const unsigned char c = static_cast<unsigned char>(name[i]);
    if (c < 0x20 || c > 0x7E || c == '/' || c == '\\') return false;
  }
  const size_t baseLen = std::strlen(baseDir);
  const bool needSlash = (baseLen == 0 || baseDir[baseLen - 1] != '/');
  const int n = needSlash ? snprintf(out, outCap, "%s/%s", baseDir, name)
                          : snprintf(out, outCap, "%s%s", baseDir, name);
  return n > 0 && static_cast<size_t>(n) < outCap;
}

inline void parentDirPath(const char* path, char* out, size_t outCap) {
  if (out == nullptr || outCap < 2) return;
  if (path == nullptr || path[0] != '/' || path[1] == '\0') {
    out[0] = '/';
    out[1] = '\0';
    return;
  }
  size_t len = std::strlen(path);
  while (len > 1 && path[len - 1] == '/') --len;
  size_t slash = len;
  while (slash > 0 && path[slash - 1] != '/') --slash;
  if (slash <= 1) {
    out[0] = '/';
    out[1] = '\0';
    return;
  }
  const size_t copyLen = (slash - 1) < (outCap - 1) ? (slash - 1) : (outCap - 1);
  std::memcpy(out, path, copyLen);
  out[copyLen] = '\0';
}

inline void sanitizeNoteFilename(const char* rawTitle, char* outName, size_t outCap) {
  if (outName == nullptr || outCap < 9) return;
  char clean[32]{};
  size_t w = 0;
  if (rawTitle != nullptr) {
    for (size_t i = 0; rawTitle[i] != '\0' && w < 24; ++i) {
      const char c = rawTitle[i];
      if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
          c == '_' || c == '.') {
        clean[w++] = c;
      } else if (c == ' ') {
        if (w > 0 && clean[w - 1] != '_') clean[w++] = '_';
      }
    }
  }
  while (w > 0 && (clean[w - 1] == '.' || clean[w - 1] == '_')) --w;
  clean[w] = '\0';
  if (w == 0 || std::strstr(clean, "..") != nullptr) {
    std::strcpy(clean, "note");
  }
  if (detail::endsWithCaseInsensitive(clean, ".txt")) {
    snprintf(outName, outCap, "%s", clean);
  } else {
    snprintf(outName, outCap, "%s.txt", clean);
  }
}

inline bool isTextViewableExt(const char* name) {
  return detail::endsWithCaseInsensitive(name, ".txt") ||
         detail::endsWithCaseInsensitive(name, ".md") ||
         detail::endsWithCaseInsensitive(name, ".json") ||
         detail::endsWithCaseInsensitive(name, ".lua") ||
         detail::endsWithCaseInsensitive(name, ".log") ||
         detail::endsWithCaseInsensitive(name, ".csv") ||
         detail::endsWithCaseInsensitive(name, ".ini") ||
         detail::endsWithCaseInsensitive(name, ".cfg");
}

inline bool isWavExt(const char* name) {
  return detail::endsWithCaseInsensitive(name, ".wav");
}

inline void formatByteSize(uint64_t bytes, char* out, size_t outCap) {
  if (out == nullptr || outCap == 0) return;
  if (bytes < 1024ULL) {
    snprintf(out, outCap, "%llu B", static_cast<unsigned long long>(bytes));
  } else if (bytes < 1024ULL * 1024ULL) {
    const uint64_t tenths = (bytes * 10ULL) / 1024ULL;
    snprintf(out, outCap, "%llu.%llu KB", static_cast<unsigned long long>(tenths / 10ULL),
             static_cast<unsigned long long>(tenths % 10ULL));
  } else if (bytes < 1024ULL * 1024ULL * 1024ULL) {
    const uint64_t tenths = (bytes * 10ULL) / (1024ULL * 1024ULL);
    snprintf(out, outCap, "%llu.%llu MB", static_cast<unsigned long long>(tenths / 10ULL),
             static_cast<unsigned long long>(tenths % 10ULL));
  } else {
    const uint64_t tenths = (bytes * 10ULL) / (1024ULL * 1024ULL * 1024ULL);
    snprintf(out, outCap, "%llu.%llu GB", static_cast<unsigned long long>(tenths / 10ULL),
             static_cast<unsigned long long>(tenths % 10ULL));
  }
}

}  // namespace lily::core::conn
