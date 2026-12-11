#pragma once

#include <cstdint>
#include "lily/bsp/bsp.hpp"
#include "lily/core/gps_types.hpp"
#include "lily/core/mesh_types.hpp"
#include "lily/core/nmea_parser.hpp"
#include "lily/core/result.hpp"

namespace lily::gps {

using BroadcastPositionFn = core::Error (*)(int32_t latE7,
                                            int32_t lonE7,
                                            int32_t altMeters,
                                            uint32_t epochSec,
                                            void* ctx);

struct TrackPoint {
  int32_t latE7 = 0;
  int32_t lonE7 = 0;
};

struct MapJumpTarget {
  bool pending = false;
  double latDeg = 0.0;
  double lonDeg = 0.0;
  uint8_t zoom = 12;
  char styleName[16] = "";
};

class GpsService {
 public:
  static constexpr size_t kMaxTrackPoints = 128;

  core::Error init(bsp::Bsp& bsp, uint32_t detectedBaud, bool detected);
  void tick(uint32_t nowMs);

  core::Error applyConfig(const core::GpsConfig& cfg, bool saveToNvs = true);
  core::Error setEnabled(bool on);

  // Trigger an immediate mesh position broadcast (uses active fix + preciseLocation setting)
  core::Error broadcastPositionNow();

  void setBroadcastCallback(BroadcastPositionFn fn, void* ctx) {
    broadcastFn_ = fn;
    broadcastCtx_ = ctx;
  }

  // Adapter matching lily::mesh::PositionProviderFn
  static bool provideMeshPosition(core::PositionSample& out, void* ctx);

  bool formatDisplayClock(char out[8]) const;

  const core::GpsConfig& config() const { return config_; }
  const core::GpsSnapshot& snapshot() const { return parser_.snapshot(); }
  bsp::Bsp* bsp() const { return bsp_; }
  bool isDetected() const { return detected_; }
  bool isUbloxM10() const { return baudRate_ == 38400U; }
  uint32_t baudRate() const { return baudRate_; }
  const char* chipName() const { return isUbloxM10() ? "MIA-M10Q" : (detected_ ? "L76K" : "GNSS"); }
  uint32_t revision() const { return revision_; }

  size_t trackCount() const { return trackCount_; }
  TrackPoint trackPointAt(size_t idx) const;
  void clearTrack() {
    trackHead_ = 0;
    trackCount_ = 0;
  }

  void setMapJumpTarget(double latDeg, double lonDeg, uint8_t zoom, const char* styleName) {
    jumpTarget_.pending = true;
    jumpTarget_.latDeg = latDeg;
    jumpTarget_.lonDeg = lonDeg;
    jumpTarget_.zoom = zoom;
    if (styleName != nullptr) {
      size_t i = 0;
      for (; styleName[i] != '\0' && i + 1 < sizeof(jumpTarget_.styleName); ++i) {
        jumpTarget_.styleName[i] = styleName[i];
      }
      jumpTarget_.styleName[i] = '\0';
    } else {
      jumpTarget_.styleName[0] = '\0';
    }
  }

  bool consumeMapJumpTarget(MapJumpTarget& out) {
    if (!jumpTarget_.pending) return false;
    out = jumpTarget_;
    jumpTarget_.pending = false;
    return true;
  }

 private:
  void loadConfigFromNvs();
  void saveConfigToNvs() const;
  void pushHardwareConfig();
  void sendHardwareSleep();
  void sendHardwareWake();
  void maybeRecordTrackPoint();

  bsp::Bsp* bsp_ = nullptr;
  core::GpsConfig config_{};
  core::gnss::NmeaParser parser_{};
  uint32_t baudRate_ = 38400U;
  bool detected_ = false;
  bool initialized_ = false;

  char lineBuf_[128]{};
  size_t linePos_ = 0;
  uint32_t revision_ = 1;
  uint32_t lastBroadcastMs_ = 0;

  TrackPoint track_[kMaxTrackPoints]{};
  size_t trackHead_ = 0;
  size_t trackCount_ = 0;

  BroadcastPositionFn broadcastFn_ = nullptr;
  void* broadcastCtx_ = nullptr;
  MapJumpTarget jumpTarget_{};
};

}  // namespace lily::gps
