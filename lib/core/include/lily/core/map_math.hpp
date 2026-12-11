#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace lily::core::map {

inline constexpr double kPi = 3.14159265358979323846;
inline constexpr double kMaxMercatorLat = 85.05112878;
inline constexpr double kEarthRadiusM = 6371000.0;
inline constexpr int32_t kTileSizePx = 256;
inline constexpr uint8_t kMinZoom = 2;
inline constexpr uint8_t kMaxZoom = 17;

struct WorldPx {
  double x = 0.0;
  double y = 0.0;
};

struct LatLon {
  double latDeg = 0.0;
  double lonDeg = 0.0;
};

struct TileCoord {
  uint8_t z = 0;
  int32_t x = 0;
  int32_t y = 0;
};

struct ScaleBarInfo {
  int32_t widthPx = 40;
  char label[16] = "";
};

inline double clampLat(double latDeg) {
  if (latDeg > kMaxMercatorLat) return kMaxMercatorLat;
  if (latDeg < -kMaxMercatorLat) return -kMaxMercatorLat;
  return latDeg;
}

inline double wrapLon(double lonDeg) {
  while (lonDeg >= 180.0) lonDeg -= 360.0;
  while (lonDeg < -180.0) lonDeg += 360.0;
  return lonDeg;
}

inline int32_t tileCountAtZoom(uint8_t zoom) {
  if (zoom > kMaxZoom) zoom = kMaxZoom;
  return static_cast<int32_t>(1U << zoom);
}

inline int32_t wrapTileX(int32_t tx, uint8_t zoom) {
  const int32_t n = tileCountAtZoom(zoom);
  int32_t m = tx % n;
  if (m < 0) m += n;
  return m;
}

// Web Mercator (EPSG:3857) projection to global pixel coordinates at `zoom`
inline WorldPx latLonToWorldPx(double latDeg, double lonDeg, uint8_t zoom) {
  const double lat = clampLat(latDeg);
  const double lon = wrapLon(lonDeg);
  const double scale = static_cast<double>(tileCountAtZoom(zoom)) * static_cast<double>(kTileSizePx);
  const double x = (lon + 180.0) / 360.0 * scale;
  const double latRad = lat * (kPi / 180.0);
  const double mercY = std::log(std::tan(latRad) + 1.0 / std::cos(latRad));
  const double y = (1.0 - mercY / kPi) * 0.5 * scale;
  return WorldPx{x, y};
}

inline LatLon worldPxToLatLon(double worldX, double worldY, uint8_t zoom) {
  const double scale = static_cast<double>(tileCountAtZoom(zoom)) * static_cast<double>(kTileSizePx);
  const double lon = wrapLon((worldX / scale) * 360.0 - 180.0);
  const double n = kPi - (2.0 * kPi * worldY) / scale;
  const double lat = clampLat((180.0 / kPi) * std::atan(std::sinh(n)));
  return LatLon{lat, lon};
}

inline TileCoord latLonToTile(double latDeg, double lonDeg, uint8_t zoom) {
  const WorldPx p = latLonToWorldPx(latDeg, lonDeg, zoom);
  const int32_t maxIdx = tileCountAtZoom(zoom) - 1;
  int32_t tx = wrapTileX(static_cast<int32_t>(std::floor(p.x / static_cast<double>(kTileSizePx))), zoom);
  int32_t ty = static_cast<int32_t>(std::floor(p.y / static_cast<double>(kTileSizePx)));
  if (ty < 0) ty = 0;
  if (ty > maxIdx) ty = maxIdx;
  return TileCoord{zoom, tx, ty};
}

inline double metersPerPixel(double latDeg, uint8_t zoom) {
  const double latRad = clampLat(latDeg) * (kPi / 180.0);
  const double circum = 2.0 * kPi * kEarthRadiusM;
  const double totalPx = static_cast<double>(tileCountAtZoom(zoom)) * static_cast<double>(kTileSizePx);
  return (circum * std::cos(latRad)) / totalPx;
}

inline double distanceMeters(double lat1Deg, double lon1Deg, double lat2Deg, double lon2Deg) {
  const double r1 = lat1Deg * (kPi / 180.0);
  const double r2 = lat2Deg * (kPi / 180.0);
  const double dLat = (lat2Deg - lat1Deg) * (kPi / 180.0);
  const double dLon = (lon2Deg - lon1Deg) * (kPi / 180.0);
  const double sLat = std::sin(dLat * 0.5);
  const double sLon = std::sin(dLon * 0.5);
  const double a = sLat * sLat + std::cos(r1) * std::cos(r2) * sLon * sLon;
  const double c = 2.0 * std::atan2(std::sqrt(a), std::sqrt(a < 1.0 ? 1.0 - a : 0.0));
  return kEarthRadiusM * c;
}

inline double bearingDeg(double lat1Deg, double lon1Deg, double lat2Deg, double lon2Deg) {
  const double r1 = lat1Deg * (kPi / 180.0);
  const double r2 = lat2Deg * (kPi / 180.0);
  const double dLon = (lon2Deg - lon1Deg) * (kPi / 180.0);
  const double y = std::sin(dLon) * std::cos(r2);
  const double x = std::cos(r1) * std::sin(r2) - std::sin(r1) * std::cos(r2) * std::cos(dLon);
  double deg = std::atan2(y, x) * (180.0 / kPi);
  if (deg < 0.0) deg += 360.0;
  return deg;
}

inline const char* bearingToCardinal(double deg) {
  static constexpr const char* kDirs[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
  double norm = std::fmod(deg, 360.0);
  if (norm < 0.0) norm += 360.0;
  const int idx = static_cast<int>(std::floor((norm + 22.5) / 45.0)) % 8;
  return kDirs[idx];
}

inline void formatDistance(double meters, bool imperial, char* out, size_t cap) {
  if (out == nullptr || cap == 0) return;
  if (imperial) {
    const double feet = meters * 3.28084;
    if (feet < 1000.0) {
      snprintf(out, cap, "%ld ft", static_cast<long>(std::lround(feet)));
    } else {
      const double miles = meters / 1609.344;
      if (miles < 10.0) {
        snprintf(out, cap, "%.1f mi", miles);
      } else {
        snprintf(out, cap, "%.0f mi", miles);
      }
    }
  } else {
    if (meters < 1000.0) {
      snprintf(out, cap, "%ld m", static_cast<long>(std::lround(meters)));
    } else {
      const double km = meters / 1000.0;
      if (km < 10.0) {
        snprintf(out, cap, "%.1f km", km);
      } else {
        snprintf(out, cap, "%.0f km", km);
      }
    }
  }
}

inline ScaleBarInfo computeScaleBar(double latDeg,
                                    uint8_t zoom,
                                    int32_t maxBarPx,
                                    bool imperial) {
  ScaleBarInfo info{};
  const double mpp = metersPerPixel(latDeg, zoom);
  const double maxMeters = mpp * static_cast<double>(maxBarPx > 20 ? maxBarPx : 20);

  if (imperial) {
    static constexpr double kImpMeters[] = {
        15.24,     30.48,     60.96,     152.4,     304.8,     402.336,  804.672,
        1609.344,  3218.688,  8046.72,   16093.44,  32186.88,  80467.2,  160934.4,
        321868.8,  804672.0,  1609344.0,
    };
    static constexpr const char* kImpLabels[] = {
        "50 ft",  "100 ft", "200 ft", "500 ft", "1000 ft", "0.25 mi", "0.5 mi",
        "1 mi",   "2 mi",   "5 mi",   "10 mi",  "20 mi",   "50 mi",   "100 mi",
        "200 mi", "500 mi", "1000 mi",
    };
    size_t best = 0;
    for (size_t i = 0; i < sizeof(kImpMeters) / sizeof(kImpMeters[0]); ++i) {
      if (kImpMeters[i] <= maxMeters) {
        best = i;
      }
    }
    info.widthPx = static_cast<int32_t>(std::lround(kImpMeters[best] / mpp));
    if (info.widthPx < 16) info.widthPx = 16;
    if (info.widthPx > maxBarPx) info.widthPx = maxBarPx;
    snprintf(info.label, sizeof(info.label), "%s", kImpLabels[best]);
  } else {
    static constexpr double kMetMeters[] = {
        10.0,     20.0,     50.0,     100.0,    200.0,    500.0,
        1000.0,   2000.0,   5000.0,   10000.0,  20000.0,  50000.0,
        100000.0, 200000.0, 500000.0, 1000000.0, 2000000.0,
    };
    static constexpr const char* kMetLabels[] = {
        "10 m",  "20 m",  "50 m",  "100 m", "200 m", "500 m",
        "1 km",  "2 km",  "5 km",  "10 km", "20 km", "50 km",
        "100 km", "200 km", "500 km", "1000 km", "2000 km",
    };
    size_t best = 0;
    for (size_t i = 0; i < sizeof(kMetMeters) / sizeof(kMetMeters[0]); ++i) {
      if (kMetMeters[i] <= maxMeters) {
        best = i;
      }
    }
    info.widthPx = static_cast<int32_t>(std::lround(kMetMeters[best] / mpp));
    if (info.widthPx < 16) info.widthPx = 16;
    if (info.widthPx > maxBarPx) info.widthPx = maxBarPx;
    snprintf(info.label, sizeof(info.label), "%s", kMetLabels[best]);
  }
  return info;
}

// Pure C++17 LRU index manager for fixed-capacity PSRAM tile cache slots
struct TileKey {
  uint8_t styleIdx = 0;
  uint8_t z = 0;
  int32_t x = 0;
  int32_t y = 0;

  bool operator==(const TileKey& o) const {
    return styleIdx == o.styleIdx && z == o.z && x == o.x && y == o.y;
  }
};

template <size_t Capacity>
class TileCacheLru {
 public:
  void clear() {
    for (size_t i = 0; i < Capacity; ++i) {
      entries_[i].occupied = false;
      entries_[i].hasPixels = false;
      entries_[i].stamp = 0;
    }
    clock_ = 0;
  }

  // Returns slot index >= 0 on cache hit (updating LRU stamp), or -1 on miss
  int find(const TileKey& key, bool& outHasPixels) {
    for (size_t i = 0; i < Capacity; ++i) {
      if (entries_[i].occupied && entries_[i].key == key) {
        entries_[i].stamp = ++clock_;
        outHasPixels = entries_[i].hasPixels;
        return static_cast<int>(i);
      }
    }
    return -1;
  }

  // Allocates a free slot or evicts the least-recently-used slot for `key`
  size_t allocate(const TileKey& key, bool hasPixels) {
    // Reuse existing entry if already present
    for (size_t i = 0; i < Capacity; ++i) {
      if (entries_[i].occupied && entries_[i].key == key) {
        entries_[i].hasPixels = hasPixels;
        entries_[i].stamp = ++clock_;
        return i;
      }
    }
    // Use first empty slot
    for (size_t i = 0; i < Capacity; ++i) {
      if (!entries_[i].occupied) {
        entries_[i].occupied = true;
        entries_[i].key = key;
        entries_[i].hasPixels = hasPixels;
        entries_[i].stamp = ++clock_;
        return i;
      }
    }
    // Evict minimum stamp
    size_t victim = 0;
    for (size_t i = 1; i < Capacity; ++i) {
      if (entries_[i].stamp < entries_[victim].stamp) {
        victim = i;
      }
    }
    entries_[victim].key = key;
    entries_[victim].hasPixels = hasPixels;
    entries_[victim].stamp = ++clock_;
    return victim;
  }

 private:
  struct Entry {
    TileKey key{};
    uint32_t stamp = 0;
    bool occupied = false;
    bool hasPixels = false;
  };

  Entry entries_[Capacity]{};
  uint32_t clock_ = 0;
};

}  // namespace lily::core::map
