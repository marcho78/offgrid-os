#include "lily/gps/gps_service.hpp"

#include <Arduino.h>
#include <Preferences.h>
#include <cmath>
#include <ctime>
#include <sys/time.h>
#include "lily/bsp/pins.hpp"
#include "lily/core/map_math.hpp"

namespace lily::gps {

namespace {

constexpr const char* kNvsNs = "lilyos";
constexpr const char* kNvsGpsKey = "gps_v1";

}  // namespace

core::Error GpsService::init(bsp::Bsp& bsp, uint32_t detectedBaud, bool detected) {
  if (initialized_) return core::Error::Ok;
  bsp_ = &bsp;
  detected_ = detected;
  baudRate_ = (detected && detectedBaud > 0)
                  ? detectedBaud
                  : (bsp::pins::kGpsEn >= 0 ? 9600U : 38400U);

  loadConfigFromNvs();
  parser_.reset();
  linePos_ = 0;

  // On boards with an optional plug-in GNSS socket (Heltec V4), keep the rail
  // powered down when no GPS module was detected at boot.
  if (bsp::pins::kGpsEn >= 0 && !detected_) {
    sendHardwareSleep();
    initialized_ = true;
    ++revision_;
    return core::Error::Ok;
  }

  Serial1.end();
  Serial1.setRxBufferSize(1024);
  Serial1.begin(baudRate_, SERIAL_8N1, bsp::pins::kGpsRx, bsp::pins::kGpsTx);

  if (config_.enabled) {
    sendHardwareWake();
    pushHardwareConfig();
  } else {
    sendHardwareSleep();
  }

  initialized_ = true;
  ++revision_;
  return core::Error::Ok;
}

void GpsService::loadConfigFromNvs() {
  Preferences prefs;
  if (!prefs.begin(kNvsNs, false)) {
    config_ = core::defaultGpsConfig();
    return;
  }
  core::GpsConfig raw{};
  if (prefs.isKey(kNvsGpsKey) && prefs.getBytes(kNvsGpsKey, &raw, sizeof(raw)) == sizeof(raw)) {
    config_ = core::sanitizeGpsConfig(raw);
  } else {
    config_ = core::defaultGpsConfig();
    prefs.putBytes(kNvsGpsKey, &config_, sizeof(config_));
  }
  prefs.end();
}

void GpsService::saveConfigToNvs() const {
  Preferences prefs;
  if (!prefs.begin(kNvsNs, false)) return;
  prefs.putBytes(kNvsGpsKey, &config_, sizeof(config_));
  prefs.end();
}

void GpsService::sendHardwareWake() {
  if (bsp::pins::kGpsEn >= 0) {
    pinMode(bsp::pins::kGpsEn, OUTPUT);
    digitalWrite(bsp::pins::kGpsEn, bsp::pins::kGpsEnActiveLow ? LOW : HIGH);
    if (bsp::pins::kGpsStandby >= 0) {
      pinMode(bsp::pins::kGpsStandby, OUTPUT);
      digitalWrite(bsp::pins::kGpsStandby, HIGH);
    }
    return;
  }
  if (!isUbloxM10()) return;
  // Wake MIA-M10Q from backup mode via dummy byte on UART RX
  const uint8_t wake[4] = {0xFF, 0xFF, 0xFF, 0xFF};
  Serial1.write(wake, sizeof(wake));
  Serial1.flush();
}

void GpsService::sendHardwareSleep() {
  if (bsp::pins::kGpsEn >= 0) {
    pinMode(bsp::pins::kGpsEn, OUTPUT);
    digitalWrite(bsp::pins::kGpsEn, bsp::pins::kGpsEnActiveLow ? HIGH : LOW);
    if (bsp::pins::kGpsStandby >= 0) {
      pinMode(bsp::pins::kGpsStandby, OUTPUT);
      digitalWrite(bsp::pins::kGpsStandby, LOW);
    }
    return;
  }
  if (!isUbloxM10()) return;
  uint8_t frame[32]{};
  const size_t n = core::gnss::buildUbxSleepFrame(frame, sizeof(frame));
  if (n > 0) {
    Serial1.write(frame, n);
    Serial1.flush();
  }
}

void GpsService::pushHardwareConfig() {
  if (!isUbloxM10()) return;
  uint16_t rateMs = static_cast<uint16_t>(config_.updateRateSec) * 1000U;
  if (config_.powerMode == core::GpsPowerMode::Full) {
    rateMs = 1000U;
  } else if (config_.powerMode == core::GpsPowerMode::Saver && rateMs < 5000U) {
    rateMs = 5000U;
  }
  uint8_t frame[64]{};
  const size_t n =
      core::gnss::buildUbxConfigFrame(config_.constellationMask, rateMs, frame, sizeof(frame));
  if (n > 0) {
    Serial1.write(frame, n);
  }
}

core::Error GpsService::applyConfig(const core::GpsConfig& cfg, bool saveToNvs) {
  const bool wasEnabled = config_.enabled;
  config_ = core::sanitizeGpsConfig(cfg);
  if (saveToNvs) {
    saveConfigToNvs();
  }
  if (initialized_) {
    if (!config_.enabled) {
      parser_.reset();
      sendHardwareSleep();
    } else {
      if (!wasEnabled) {
        sendHardwareWake();
        delay(20);
      }
      pushHardwareConfig();
    }
  }
  ++revision_;
  return core::Error::Ok;
}

core::Error GpsService::setEnabled(bool on) {
  if (config_.enabled == on) return core::Error::Ok;
  core::GpsConfig next = config_;
  next.enabled = on;
  return applyConfig(next, true);
}

core::Error GpsService::broadcastPositionNow() {
  if (!initialized_ || broadcastFn_ == nullptr) return core::Error::NotInitialized;
  const auto& snap = parser_.snapshot();
  if (!config_.enabled || !snap.hasFix) return core::Error::NotFound;

  const int32_t lat = core::gnss::applyLocationPrecision(snap.latE7, config_.preciseLocation);
  const int32_t lon = core::gnss::applyLocationPrecision(snap.lonE7, config_.preciseLocation);
  const int32_t alt = static_cast<int32_t>(std::lround(snap.altitudeM));
  const core::Error err = broadcastFn_(lat, lon, alt, snap.epochSec, broadcastCtx_);
  if (err == core::Error::Ok) {
    lastBroadcastMs_ = millis();
  }
  return err;
}

bool GpsService::provideMeshPosition(core::PositionSample& out, void* ctx) {
  auto* self = static_cast<GpsService*>(ctx);
  if (self == nullptr || !self->initialized_ || !self->config_.enabled) return false;
  const auto& snap = self->parser_.snapshot();
  out.epochSec = snap.epochSec;
  if (!snap.hasFix) {
    out.valid = false;
    return snap.hasTime;
  }
  out.valid = true;
  out.latE7 = core::gnss::applyLocationPrecision(snap.latE7, self->config_.preciseLocation);
  out.lonE7 = core::gnss::applyLocationPrecision(snap.lonE7, self->config_.preciseLocation);
  out.altMeters = static_cast<int32_t>(std::lround(snap.altitudeM));
  return true;
}

bool GpsService::formatDisplayClock(char out[8]) const {
  if (!initialized_ || !config_.syncClockFromGps) return false;
  const auto& snap = parser_.snapshot();
  if (!snap.hasTime) return false;
  core::gnss::formatLocalClock(snap.utcHour, snap.utcMin, config_.tzOffsetMinutes, out, 8);
  return true;
}

void GpsService::tick(uint32_t nowMs) {
  if (!initialized_) return;

  if (!config_.enabled) {
    // Drain any stray bytes without parsing
    int drop = 0;
    while (Serial1.available() > 0 && drop < 128) {
      Serial1.read();
      ++drop;
    }
    return;
  }

  int readCount = 0;
  bool parsedAny = false;
  while (Serial1.available() > 0 && readCount < 512) {
    const int ch = Serial1.read();
    if (ch < 0) break;
    ++readCount;

    if (ch == '\r') continue;
    if (ch == '\n') {
      if (linePos_ > 6) {
        lineBuf_[linePos_] = '\0';
        if (parser_.feedLine(lineBuf_, nowMs)) {
          detected_ = true;
          parsedAny = true;
        }
      }
      linePos_ = 0;
    } else if (linePos_ + 1 < sizeof(lineBuf_)) {
      lineBuf_[linePos_++] = static_cast<char>(ch);
    } else {
      linePos_ = 0;  // Overflow safety reset
    }
  }

  if (parsedAny) {
    const auto& snap = parser_.snapshot();
    if (config_.syncClockFromGps && snap.hasTime && snap.epochSec >= 1700000000U &&
        std::time(nullptr) < 1700000000L) {
      struct timeval tv{};
      tv.tv_sec = static_cast<time_t>(snap.epochSec);
      tv.tv_usec = 0;
      settimeofday(&tv, nullptr);
    }
    maybeRecordTrackPoint();
    ++revision_;
  }

  // Periodic mesh position sharing when enabled and 2D/3D fix is active
  if (config_.broadcastPosition && broadcastFn_ != nullptr && parser_.snapshot().hasFix) {
    const uint32_t intervalMs = static_cast<uint32_t>(config_.broadcastIntervalMin) * 60000U;
    if (lastBroadcastMs_ == 0 || (nowMs - lastBroadcastMs_) >= intervalMs) {
      lastBroadcastMs_ = nowMs;
      broadcastPositionNow();
    }
  }
}

TrackPoint GpsService::trackPointAt(size_t idx) const {
  if (idx >= trackCount_) return TrackPoint{};
  const size_t oldest =
      (trackCount_ < kMaxTrackPoints) ? 0U : (trackHead_ % kMaxTrackPoints);
  return track_[(oldest + idx) % kMaxTrackPoints];
}

void GpsService::maybeRecordTrackPoint() {
  const auto& snap = parser_.snapshot();
  if (!snap.hasFix || (snap.latE7 == 0 && snap.lonE7 == 0)) return;
  if (trackCount_ > 0) {
    const size_t lastIdx = (trackHead_ + kMaxTrackPoints - 1U) % kMaxTrackPoints;
    const TrackPoint& prev = track_[lastIdx];
    const double d = core::map::distanceMeters(
        static_cast<double>(prev.latE7) / 1e7, static_cast<double>(prev.lonE7) / 1e7,
        static_cast<double>(snap.latE7) / 1e7, static_cast<double>(snap.lonE7) / 1e7);
    if (d < 15.0) return;  // Ignore sub-15m GPS jitter
  }
  track_[trackHead_] = TrackPoint{snap.latE7, snap.lonE7};
  trackHead_ = (trackHead_ + 1U) % kMaxTrackPoints;
  if (trackCount_ < kMaxTrackPoints) {
    ++trackCount_;
  }
}

}  // namespace lily::gps
