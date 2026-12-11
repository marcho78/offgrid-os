#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include "lily/core/gps_types.hpp"

// Pure C++17 zero-dependency NMEA-0183 parser (RMC/GGA/GSA/GSV) & u-blox M10 UBX frame builder.

namespace lily::core::gnss {

namespace detail {

inline int hexDigit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
  if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
  return -1;
}

inline bool verifyNmeaChecksum(const char* line, size_t& bodyStart, size_t& bodyEnd) {
  if (line == nullptr) return false;
  const char* dollar = std::strchr(line, '$');
  if (dollar == nullptr) return false;
  const char* star = std::strchr(dollar + 1, '*');
  if (star == nullptr || star[1] == '\0' || star[2] == '\0') return false;

  const int hi = hexDigit(star[1]);
  const int lo = hexDigit(star[2]);
  if (hi < 0 || lo < 0) return false;
  const uint8_t expected = static_cast<uint8_t>((hi << 4) | lo);

  uint8_t calc = 0;
  for (const char* p = dollar + 1; p < star; ++p) {
    calc ^= static_cast<uint8_t>(*p);
  }
  if (calc != expected) return false;
  bodyStart = static_cast<size_t>((dollar + 1) - line);
  bodyEnd = static_cast<size_t>(star - line);
  return bodyEnd > bodyStart + 5;
}

inline size_t splitCsv(char* buf, char* fields[], size_t maxFields) {
  size_t count = 0;
  char* p = buf;
  while (count < maxFields) {
    fields[count++] = p;
    char* comma = std::strchr(p, ',');
    if (comma == nullptr) break;
    *comma = '\0';
    p = comma + 1;
  }
  return count;
}

inline bool parseUint(const char* s, uint32_t& out) {
  if (s == nullptr || s[0] == '\0') return false;
  uint32_t v = 0;
  bool any = false;
  for (const char* p = s; *p != '\0'; ++p) {
    if (*p < '0' || *p > '9') return false;
    v = v * 10U + static_cast<uint32_t>(*p - '0');
    any = true;
  }
  if (!any) return false;
  out = v;
  return true;
}

inline bool parseFloat(const char* s, float& out) {
  if (s == nullptr || s[0] == '\0') return false;
  char* end = nullptr;
  const float v = std::strtof(s, &end);
  if (end == s) return false;
  out = v;
  return true;
}

// Parse NMEA ddmm.mmmm or dddmm.mmmm -> int32_t E7 degrees
inline bool parseNmeaCoordE7(const char* val, const char* hemi, bool isLat, int32_t& outE7) {
  if (val == nullptr || hemi == nullptr || val[0] == '\0' || hemi[0] == '\0') return false;
  const char* dot = std::strchr(val, '.');
  const size_t intLen = (dot != nullptr) ? static_cast<size_t>(dot - val) : std::strlen(val);
  const size_t degDigits = isLat ? 2U : 3U;
  if (intLen < degDigits + 2U) return false;

  int32_t deg = 0;
  for (size_t i = 0; i < degDigits; ++i) {
    if (val[i] < '0' || val[i] > '9') return false;
    deg = deg * 10 + (val[i] - '0');
  }
  char* end = nullptr;
  const double mins = std::strtod(val + degDigits, &end);
  if (end == val + degDigits) return false;

  const double totalDeg = static_cast<double>(deg) + (mins / 60.0);
  int32_t e7 = static_cast<int32_t>(std::llround(totalDeg * 1e7));
  if (hemi[0] == 'S' || hemi[0] == 'W') {
    e7 = -e7;
  } else if (hemi[0] != 'N' && hemi[0] != 'E') {
    return false;
  }
  outE7 = e7;
  return true;
}

inline uint32_t civilToEpochSec(uint16_t year,
                                uint8_t month,
                                uint8_t day,
                                uint8_t hour,
                                uint8_t min,
                                uint8_t sec) {
  if (year < 1970 || month < 1 || month > 12 || day < 1 || day > 31) return 0;
  const int64_t y = static_cast<int64_t>(year) - (month <= 2 ? 1 : 0);
  const int64_t era = (y >= 0 ? y : y - 399) / 400;
  const int64_t yoe = y - era * 400;
  const int64_t mAdj = static_cast<int64_t>(month) + (month > 2 ? -3 : 9);
  const int64_t doy = (153 * mAdj + 2) / 5 + static_cast<int64_t>(day) - 1;
  const int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  const int64_t days = era * 146097 + doe - 719468;
  const int64_t totalSec = days * 86400LL + static_cast<int64_t>(hour) * 3600LL +
                           static_cast<int64_t>(min) * 60LL + static_cast<int64_t>(sec);
  return (totalSec > 0) ? static_cast<uint32_t>(totalSec) : 0U;
}

inline bool talkerToConstellation(const char* talker2, GnssConstellation& out) {
  if (talker2[0] == 'G' && talker2[1] == 'P') {
    out = GnssConstellation::Gps;
    return true;
  }
  if (talker2[0] == 'G' && talker2[1] == 'A') {
    out = GnssConstellation::Galileo;
    return true;
  }
  if (talker2[0] == 'G' && talker2[1] == 'L') {
    out = GnssConstellation::Glonass;
    return true;
  }
  if ((talker2[0] == 'G' && talker2[1] == 'B') || (talker2[0] == 'B' && talker2[1] == 'D')) {
    out = GnssConstellation::BeiDou;
    return true;
  }
  return false;
}

inline void writeUbxLe16(uint8_t* p, uint16_t v) {
  p[0] = static_cast<uint8_t>(v & 0xFFU);
  p[1] = static_cast<uint8_t>((v >> 8) & 0xFFU);
}

inline void writeUbxLe32(uint8_t* p, uint32_t v) {
  p[0] = static_cast<uint8_t>(v & 0xFFU);
  p[1] = static_cast<uint8_t>((v >> 8) & 0xFFU);
  p[2] = static_cast<uint8_t>((v >> 16) & 0xFFU);
  p[3] = static_cast<uint8_t>((v >> 24) & 0xFFU);
}

}  // namespace detail

class NmeaParser {
 public:
  void reset() {
    snap_ = GpsSnapshot{};
    clearActivePrns();
    for (size_t c = 0; c < 4; ++c) {
      stagingCount_[c] = 0;
    }
  }

  bool feedLine(const char* line, uint32_t nowMs = 0) {
    size_t start = 0;
    size_t end = 0;
    if (!detail::verifyNmeaChecksum(line, start, end)) {
      return false;
    }

    const size_t bodyLen = end - start;
    if (bodyLen >= sizeof(scratch_)) return false;
    std::memcpy(scratch_, line + start, bodyLen);
    scratch_[bodyLen] = '\0';

    char* f[24]{};
    const size_t nf = detail::splitCsv(scratch_, f, 24);
    if (nf < 2 || std::strlen(f[0]) < 5) return false;

    const char* talker = f[0];
    const char* type = f[0] + 2;

    bool handled = false;
    if (std::strcmp(type, "RMC") == 0) {
      handled = parseRmc(f, nf);
    } else if (std::strcmp(type, "GGA") == 0) {
      handled = parseGga(f, nf);
    } else if (std::strcmp(type, "GSA") == 0) {
      handled = parseGsa(talker, f, nf);
    } else if (std::strcmp(type, "GSV") == 0) {
      handled = parseGsv(talker, f, nf);
    }

    if (handled) {
      ++snap_.sentenceCount;
      snap_.lastSentenceMs = nowMs;
    }
    return handled;
  }

  const GpsSnapshot& snapshot() const { return snap_; }

 private:
  static constexpr size_t kMaxActivePerConstellation = 12;
  static constexpr size_t kMaxStagePerConstellation = 16;

  void clearActivePrns() {
    for (size_t c = 0; c < 4; ++c) activeCount_[c] = 0;
  }

  bool isPrnActive(GnssConstellation c, uint16_t prn) const {
    const size_t ci = static_cast<size_t>(c);
    for (size_t i = 0; i < activeCount_[ci]; ++i) {
      if (activePrns_[ci][i] == prn) return true;
    }
    return false;
  }

  void refreshUsedFlags() {
    for (uint8_t i = 0; i < snap_.satCount; ++i) {
      snap_.sats[i].usedInFix = isPrnActive(snap_.sats[i].constellation, snap_.sats[i].prn);
    }
  }

  void parseUtcTime(const char* field) {
    if (field == nullptr || std::strlen(field) < 6) return;
    auto d2 = [](const char* p) -> int {
      if (p[0] < '0' || p[0] > '9' || p[1] < '0' || p[1] > '9') return -1;
      return (p[0] - '0') * 10 + (p[1] - '0');
    };
    const int hh = d2(field);
    const int mm = d2(field + 2);
    const int ss = d2(field + 4);
    if (hh >= 0 && hh <= 23 && mm >= 0 && mm <= 59 && ss >= 0 && ss <= 60) {
      snap_.utcHour = static_cast<uint8_t>(hh);
      snap_.utcMin = static_cast<uint8_t>(mm);
      snap_.utcSec = static_cast<uint8_t>(ss >= 60 ? 59 : ss);
      snap_.hasTime = true;
      if (snap_.utcYear >= 2020) {
        snap_.epochSec = detail::civilToEpochSec(snap_.utcYear, snap_.utcMonth, snap_.utcDay,
                                                 snap_.utcHour, snap_.utcMin, snap_.utcSec);
      }
    }
  }

  bool parseRmc(char* f[], size_t nf) {
    if (nf < 10) return false;
    parseUtcTime(f[1]);

    // Date ddmmyy in field 9
    if (std::strlen(f[9]) >= 6) {
      uint32_t dmy = 0;
      if (detail::parseUint(f[9], dmy)) {
        const uint8_t dd = static_cast<uint8_t>(dmy / 10000U);
        const uint8_t mo = static_cast<uint8_t>((dmy / 100U) % 100U);
        const uint16_t yy = static_cast<uint16_t>(2000U + (dmy % 100U));
        if (dd >= 1 && dd <= 31 && mo >= 1 && mo <= 12) {
          snap_.utcDay = dd;
          snap_.utcMonth = mo;
          snap_.utcYear = yy;
          if (snap_.hasTime) {
            snap_.epochSec = detail::civilToEpochSec(snap_.utcYear, snap_.utcMonth, snap_.utcDay,
                                                     snap_.utcHour, snap_.utcMin, snap_.utcSec);
          }
        }
      }
    }

    const bool valid = (f[2][0] == 'A');
    snap_.hasFix = valid;
    if (!valid) {
      snap_.fixMode = GpsFixMode::NoFix;
      return true;
    }

    int32_t lat = 0;
    int32_t lon = 0;
    if (detail::parseNmeaCoordE7(f[3], f[4], true, lat) &&
        detail::parseNmeaCoordE7(f[5], f[6], false, lon)) {
      snap_.latE7 = lat;
      snap_.lonE7 = lon;
    }
    float knots = 0.0f;
    if (detail::parseFloat(f[7], knots)) {
      snap_.speedMps = knots * 0.514444f;
    }
    float course = 0.0f;
    if (detail::parseFloat(f[8], course)) {
      snap_.courseDeg = course;
    }
    return true;
  }

  bool parseGga(char* f[], size_t nf) {
    if (nf < 10) return false;
    parseUtcTime(f[1]);

    uint32_t qual = 0;
    if (detail::parseUint(f[6], qual)) {
      snap_.fixQuality = static_cast<uint8_t>(qual);
      snap_.hasFix = (qual > 0);
      if (qual == 0) {
        snap_.fixMode = GpsFixMode::NoFix;
      } else if (snap_.fixMode == GpsFixMode::NoFix) {
        snap_.fixMode = GpsFixMode::Fix3D;
      }
    }

    if (snap_.hasFix) {
      int32_t lat = 0;
      int32_t lon = 0;
      if (detail::parseNmeaCoordE7(f[2], f[3], true, lat) &&
          detail::parseNmeaCoordE7(f[4], f[5], false, lon)) {
        snap_.latE7 = lat;
        snap_.lonE7 = lon;
      }
    }

    uint32_t sats = 0;
    if (detail::parseUint(f[7], sats)) {
      snap_.satsUsed = static_cast<uint8_t>(sats > 99 ? 99 : sats);
    }
    float hdop = 0.0f;
    if (detail::parseFloat(f[8], hdop)) {
      snap_.hdop = hdop;
    }
    float alt = 0.0f;
    if (detail::parseFloat(f[9], alt)) {
      snap_.altitudeM = alt;
    }
    return true;
  }

  bool parseGsa(const char* talker, char* f[], size_t nf) {
    if (nf < 18) return false;

    uint32_t mode = 1;
    if (detail::parseUint(f[2], mode)) {
      if (mode == 3) {
        snap_.fixMode = GpsFixMode::Fix3D;
      } else if (mode == 2) {
        snap_.fixMode = GpsFixMode::Fix2D;
      } else {
        snap_.fixMode = GpsFixMode::NoFix;
      }
    }

    float pdop = 0.0f;
    if (detail::parseFloat(f[15], pdop)) snap_.pdop = pdop;
    float hdop = 0.0f;
    if (detail::parseFloat(f[16], hdop)) snap_.hdop = hdop;

    // Determine constellation for this GSA sentence (NMEA 4.11 field 18 systemId, else talker)
    GnssConstellation cons = GnssConstellation::Gps;
    bool haveCons = detail::talkerToConstellation(talker, cons);
    if (nf >= 19 && f[18][0] != '\0') {
      uint32_t sysId = 0;
      if (detail::parseUint(f[18], sysId)) {
        if (sysId == 1) {
          cons = GnssConstellation::Gps;
          haveCons = true;
        } else if (sysId == 2) {
          cons = GnssConstellation::Glonass;
          haveCons = true;
        } else if (sysId == 3) {
          cons = GnssConstellation::Galileo;
          haveCons = true;
        } else if (sysId == 4) {
          cons = GnssConstellation::BeiDou;
          haveCons = true;
        }
      }
    }

    if (haveCons) {
      const size_t ci = static_cast<size_t>(cons);
      activeCount_[ci] = 0;
      for (size_t i = 3; i <= 14; ++i) {
        uint32_t prn = 0;
        if (detail::parseUint(f[i], prn) && activeCount_[ci] < kMaxActivePerConstellation) {
          activePrns_[ci][activeCount_[ci]++] = static_cast<uint16_t>(prn);
        }
      }
      refreshUsedFlags();
    }
    return true;
  }

  bool parseGsv(const char* talker, char* f[], size_t nf) {
    if (nf < 4) return false;
    GnssConstellation cons = GnssConstellation::Gps;
    if (!detail::talkerToConstellation(talker, cons)) return false;

    uint32_t totalMsgs = 0;
    uint32_t msgNum = 0;
    if (!detail::parseUint(f[1], totalMsgs) || !detail::parseUint(f[2], msgNum) || totalMsgs == 0 ||
        msgNum == 0 || msgNum > totalMsgs) {
      return false;
    }

    const size_t ci = static_cast<size_t>(cons);
    if (msgNum == 1) {
      stagingCount_[ci] = 0;
    }

    // Up to 4 satellites per GSV sentence starting at field 4 (prn, elev, az, snr)
    for (size_t base = 4; base + 3 < nf; base += 4) {
      uint32_t prn = 0;
      if (!detail::parseUint(f[base], prn)) continue;
      uint32_t elev = 0;
      uint32_t az = 0;
      uint32_t snr = 0;
      detail::parseUint(f[base + 1], elev);
      detail::parseUint(f[base + 2], az);
      detail::parseUint(f[base + 3], snr);

      if (stagingCount_[ci] < kMaxStagePerConstellation) {
        SatelliteInfo si{};
        si.constellation = cons;
        si.prn = static_cast<uint16_t>(prn);
        si.elevationDeg = static_cast<uint8_t>(elev > 90 ? 90 : elev);
        si.azimuthDeg = static_cast<uint16_t>(az % 360U);
        si.snrDb = static_cast<uint8_t>(snr > 99 ? 99 : snr);
        si.usedInFix = isPrnActive(cons, si.prn);
        staging_[ci][stagingCount_[ci]++] = si;
      }
    }

    if (msgNum == totalMsgs) {
      commitConstellationSats(cons);
    }
    return true;
  }

  void commitConstellationSats(GnssConstellation cons) {
    // Keep satellites from other constellations, replace this constellation cleanly
    SatelliteInfo merged[GpsSnapshot::kMaxSats]{};
    uint8_t count = 0;
    for (uint8_t i = 0; i < snap_.satCount && count < GpsSnapshot::kMaxSats; ++i) {
      if (snap_.sats[i].constellation != cons) {
        merged[count++] = snap_.sats[i];
      }
    }
    const size_t ci = static_cast<size_t>(cons);
    for (size_t i = 0; i < stagingCount_[ci] && count < GpsSnapshot::kMaxSats; ++i) {
      merged[count++] = staging_[ci][i];
    }
    for (uint8_t i = 0; i < count; ++i) {
      snap_.sats[i] = merged[i];
    }
    snap_.satCount = count;
  }

  GpsSnapshot snap_{};
  uint16_t activePrns_[4][kMaxActivePerConstellation]{};
  size_t activeCount_[4]{};
  SatelliteInfo staging_[4][kMaxStagePerConstellation]{};
  size_t stagingCount_[4]{};
  char scratch_[128]{};
};

// ============================================================
// u-blox M10 UBX Binary Command Builders (RAM Layer)
// ============================================================

inline void appendUbxChecksum(uint8_t* frame, size_t payloadLen) {
  uint8_t ckA = 0;
  uint8_t ckB = 0;
  for (size_t i = 2; i < 6U + static_cast<size_t>(payloadLen); ++i) {
    ckA = static_cast<uint8_t>(ckA + frame[i]);
    ckB = static_cast<uint8_t>(ckB + ckA);
  }
  frame[6 + payloadLen] = ckA;
  frame[7 + payloadLen] = ckB;
}

inline bool verifyUbxChecksum(const uint8_t* frame, size_t len) {
  if (frame == nullptr || len < 8 || frame[0] != 0xB5 || frame[1] != 0x62) return false;
  const uint16_t payloadLen =
      static_cast<uint16_t>(frame[4]) | static_cast<uint16_t>(static_cast<uint16_t>(frame[5]) << 8);
  if (len != static_cast<size_t>(payloadLen) + 8U) return false;
  uint8_t ckA = 0;
  uint8_t ckB = 0;
  for (size_t i = 2; i < 6U + static_cast<size_t>(payloadLen); ++i) {
    ckA = static_cast<uint8_t>(ckA + frame[i]);
    ckB = static_cast<uint8_t>(ckB + ckA);
  }
  return frame[6 + payloadLen] == ckA && frame[7 + payloadLen] == ckB;
}

// Builds UBX-CFG-VALSET (RAM layer) configuring M10 constellations + measurement period (ms)
inline size_t buildUbxConfigFrame(uint8_t constellationMask,
                                  uint16_t measRateMs,
                                  uint8_t* out,
                                  size_t outCap) {
  constexpr uint16_t kPayloadLen = 30;  // 4B hdr + 4*(4B key + 1B val) + (4B key + 2B val)
  if (out == nullptr || outCap < kPayloadLen + 8U) return 0;

  out[0] = 0xB5;
  out[1] = 0x62;
  out[2] = 0x06;  // CFG
  out[3] = 0x8A;  // VALSET
  detail::writeUbxLe16(out + 4, kPayloadLen);

  size_t p = 6;
  out[p++] = 0x00;  // version 0
  out[p++] = 0x01;  // layers = RAM only (volatile, fast)
  out[p++] = 0x00;  // reserved
  out[p++] = 0x00;

  // Official u-blox M10 key IDs
  detail::writeUbxLe32(out + p, 0x1031001FU);  // CFG-SIGNAL-GPS_ENA
  p += 4;
  out[p++] = (constellationMask & kConstellationGps) ? 1U : 0U;

  detail::writeUbxLe32(out + p, 0x10310021U);  // CFG-SIGNAL-GAL_ENA
  p += 4;
  out[p++] = (constellationMask & kConstellationGalileo) ? 1U : 0U;

  detail::writeUbxLe32(out + p, 0x10310025U);  // CFG-SIGNAL-GLO_ENA
  p += 4;
  out[p++] = (constellationMask & kConstellationGlonass) ? 1U : 0U;

  detail::writeUbxLe32(out + p, 0x10310022U);  // CFG-SIGNAL-BDS_ENA
  p += 4;
  out[p++] = (constellationMask & kConstellationBeiDou) ? 1U : 0U;

  detail::writeUbxLe32(out + p, 0x30210001U);  // CFG-RATE-MEAS (U2 ms)
  p += 4;
  detail::writeUbxLe16(out + p, measRateMs < 200U ? 200U : measRateMs);
  p += 2;

  appendUbxChecksum(out, kPayloadLen);
  return kPayloadLen + 8U;
}

// Builds UBX-RXM-PMREQ (16-byte indefinite backup mode until UART RX wake byte)
inline size_t buildUbxSleepFrame(uint8_t* out, size_t outCap) {
  constexpr uint16_t kPayloadLen = 16;
  if (out == nullptr || outCap < kPayloadLen + 8U) return 0;

  out[0] = 0xB5;
  out[1] = 0x62;
  out[2] = 0x02;  // RXM
  out[3] = 0x41;  // PMREQ
  detail::writeUbxLe16(out + 4, kPayloadLen);
  std::memset(out + 6, 0, kPayloadLen);
  out[6] = 0x00;  // version 0
  // duration = 0 (indefinite) at offset 10..13
  // flags = 0x02 (backup) at offset 14..17
  detail::writeUbxLe32(out + 14, 0x00000002U);
  // wakeupSources = 0x08 (UART RX) at offset 18..21
  detail::writeUbxLe32(out + 18, 0x00000008U);

  appendUbxChecksum(out, kPayloadLen);
  return kPayloadLen + 8U;
}

}  // namespace lily::core::gnss
