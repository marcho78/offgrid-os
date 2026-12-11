#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>

namespace lily::core {

enum class GnssConstellation : uint8_t {
  Gps = 0,
  Galileo = 1,
  Glonass = 2,
  BeiDou = 3,
};

inline constexpr uint8_t kConstellationGps = 0x01;
inline constexpr uint8_t kConstellationGalileo = 0x02;
inline constexpr uint8_t kConstellationGlonass = 0x04;
inline constexpr uint8_t kConstellationBeiDou = 0x08;
inline constexpr uint8_t kConstellationAll = 0x0F;

enum class GpsFixMode : uint8_t {
  NoFix = 0,
  Fix2D = 2,
  Fix3D = 3,
};

enum class GpsPowerMode : uint8_t {
  Full = 0,
  Balanced = 1,
  Saver = 2,
};

enum class CoordFormat : uint8_t {
  Decimal = 0,
  Ddm = 1,
  Dms = 2,
};

struct GpsConfig {
  static constexpr uint16_t kSchemaVersion = 1;

  uint16_t schemaVersion = kSchemaVersion;
  bool enabled = true;
  uint8_t constellationMask = kConstellationAll;
  GpsPowerMode powerMode = GpsPowerMode::Balanced;
  uint8_t updateRateSec = 1;  // 1, 2, or 5
  bool broadcastPosition = false;
  uint8_t broadcastIntervalMin = 15;  // 5, 15, 30, or 60
  bool preciseLocation = false;
  CoordFormat coordFormat = CoordFormat::Decimal;
  bool imperialUnits = false;
  bool syncClockFromGps = true;
  int16_t tzOffsetMinutes = -480;  // Default PST (UTC-8), steps of 30 min
};

inline GpsConfig defaultGpsConfig() {
  return GpsConfig{};
}

inline GpsConfig sanitizeGpsConfig(GpsConfig cfg) {
  if (cfg.schemaVersion != GpsConfig::kSchemaVersion) {
    return defaultGpsConfig();
  }
  cfg.constellationMask &= kConstellationAll;
  if (cfg.constellationMask == 0) {
    cfg.constellationMask = kConstellationGps;
  }
  if (static_cast<uint8_t>(cfg.powerMode) > static_cast<uint8_t>(GpsPowerMode::Saver)) {
    cfg.powerMode = GpsPowerMode::Balanced;
  }
  if (cfg.updateRateSec != 1 && cfg.updateRateSec != 2 && cfg.updateRateSec != 5) {
    cfg.updateRateSec = 1;
  }
  if (cfg.broadcastIntervalMin != 5 && cfg.broadcastIntervalMin != 15 &&
      cfg.broadcastIntervalMin != 30 && cfg.broadcastIntervalMin != 60) {
    cfg.broadcastIntervalMin = 15;
  }
  if (static_cast<uint8_t>(cfg.coordFormat) > static_cast<uint8_t>(CoordFormat::Dms)) {
    cfg.coordFormat = CoordFormat::Decimal;
  }
  if (cfg.tzOffsetMinutes < -720) cfg.tzOffsetMinutes = -720;
  if (cfg.tzOffsetMinutes > 840) cfg.tzOffsetMinutes = 840;
  return cfg;
}

struct SatelliteInfo {
  GnssConstellation constellation = GnssConstellation::Gps;
  uint16_t prn = 0;
  uint8_t elevationDeg = 0;   // 0..90
  uint16_t azimuthDeg = 0;    // 0..359
  uint8_t snrDb = 0;          // 0..99
  bool usedInFix = false;
};

struct GpsSnapshot {
  static constexpr size_t kMaxSats = 32;

  bool hasFix = false;
  GpsFixMode fixMode = GpsFixMode::NoFix;
  uint8_t fixQuality = 0;
  int32_t latE7 = 0;
  int32_t lonE7 = 0;
  float altitudeM = 0.0f;
  float hdop = 99.9f;
  float pdop = 99.9f;
  float speedMps = 0.0f;
  float courseDeg = 0.0f;
  uint8_t satsUsed = 0;

  bool hasTime = false;
  uint16_t utcYear = 0;
  uint8_t utcMonth = 0;
  uint8_t utcDay = 0;
  uint8_t utcHour = 0;
  uint8_t utcMin = 0;
  uint8_t utcSec = 0;
  uint32_t epochSec = 0;

  SatelliteInfo sats[kMaxSats]{};
  uint8_t satCount = 0;
  uint32_t sentenceCount = 0;
  uint32_t lastSentenceMs = 0;

  float estimatedAccuracyM() const {
    if (!hasFix || hdop > 50.0f) return 999.0f;
    return hdop * 2.5f;
  }

  uint8_t countInView(GnssConstellation c) const {
    uint8_t n = 0;
    for (uint8_t i = 0; i < satCount; ++i) {
      if (sats[i].constellation == c) ++n;
    }
    return n;
  }

  uint8_t countUsed(GnssConstellation c) const {
    uint8_t n = 0;
    for (uint8_t i = 0; i < satCount; ++i) {
      if (sats[i].constellation == c && sats[i].usedInFix) ++n;
    }
    return n;
  }
};

namespace gnss {

// Privacy fuzzing when Precise location is OFF (~0.01 deg ~ 1.1 km grid)
inline int32_t applyLocationPrecision(int32_t coordE7, bool precise) {
  if (precise) return coordE7;
  constexpr int32_t kGridE7 = 100000;  // 0.0100 degrees (~1.11 km)
  const int32_t half = (coordE7 >= 0) ? (kGridE7 / 2) : -(kGridE7 / 2);
  return ((coordE7 + half) / kGridE7) * kGridE7;
}

inline void formatCoordinate(int32_t coordE7,
                             bool isLat,
                             CoordFormat fmt,
                             char* out,
                             size_t cap) {
  if (out == nullptr || cap == 0) return;
  const char hemi = isLat ? (coordE7 >= 0 ? 'N' : 'S') : (coordE7 >= 0 ? 'E' : 'W');
  const double absDeg = std::fabs(static_cast<double>(coordE7)) / 1e7;

  if (fmt == CoordFormat::Decimal) {
    snprintf(out, cap, "%.4f° %c", absDeg, hemi);
  } else if (fmt == CoordFormat::Ddm) {
    const int deg = static_cast<int>(absDeg);
    const double mins = (absDeg - static_cast<double>(deg)) * 60.0;
    snprintf(out, cap, "%d°%05.2f' %c", deg, mins, hemi);
  } else {
    const int deg = static_cast<int>(absDeg);
    const double remMin = (absDeg - static_cast<double>(deg)) * 60.0;
    const int mins = static_cast<int>(remMin);
    const int secs = static_cast<int>(std::lround((remMin - static_cast<double>(mins)) * 60.0));
    snprintf(out, cap, "%d°%02d'%02d\" %c", deg, mins, secs >= 60 ? 59 : secs, hemi);
  }
}

inline void formatAltitude(float altM, bool imperial, char* out, size_t cap) {
  if (out == nullptr || cap == 0) return;
  if (imperial) {
    snprintf(out, cap, "%ld ft", static_cast<long>(std::lround(altM * 3.28084f)));
  } else {
    snprintf(out, cap, "%ld m", static_cast<long>(std::lround(altM)));
  }
}

inline void formatAccuracy(float accM, bool imperial, char* out, size_t cap) {
  if (out == nullptr || cap == 0) return;
  if (imperial) {
    snprintf(out, cap, "±%.0f ft", static_cast<double>(accM * 3.28084f));
  } else {
    snprintf(out, cap, "±%.1f m", static_cast<double>(accM));
  }
}

inline void formatLocalClock(uint8_t utcHour,
                             uint8_t utcMin,
                             int16_t tzOffsetMin,
                             char* out,
                             size_t cap) {
  if (out == nullptr || cap == 0) return;
  int32_t mins = static_cast<int32_t>(utcHour) * 60 + static_cast<int32_t>(utcMin) +
                 static_cast<int32_t>(tzOffsetMin);
  mins %= 1440;
  if (mins < 0) mins += 1440;
  snprintf(out, cap, "%02ld:%02ld", static_cast<long>(mins / 60), static_cast<long>(mins % 60));
}

inline void projectSkyPlot(uint8_t elevationDeg,
                           uint16_t azimuthDeg,
                           int32_t cx,
                           int32_t cy,
                           int32_t radiusPx,
                           int32_t& outX,
                           int32_t& outY) {
  const double elev = (elevationDeg > 90U) ? 90.0 : static_cast<double>(elevationDeg);
  const double azRad = static_cast<double>(azimuthDeg % 360U) * (3.14159265358979323846 / 180.0);
  const double r = static_cast<double>(radiusPx) * (90.0 - elev) / 90.0;
  outX = cx + static_cast<int32_t>(std::lround(r * std::sin(azRad)));
  outY = cy - static_cast<int32_t>(std::lround(r * std::cos(azRad)));
}

}  // namespace gnss

}  // namespace lily::core
