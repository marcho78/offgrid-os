#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include "lily/bsp/bsp.hpp"
#include "lily/conn/wifi_service.hpp"
#include "lily/core/connectivity_types.hpp"
#include "lily/core/result.hpp"

namespace lily::conn {

enum class MapJobKind : uint8_t {
  Idle = 0,
  Geocoding,
  Downloading,
  Clearing,
};

struct MapDownloadProgress {
  MapJobKind job = MapJobKind::Idle;
  uint32_t totalTiles = 0;
  uint32_t doneTiles = 0;
  uint32_t skippedTiles = 0;
  uint32_t failedTiles = 0;
  uint32_t bytesDownloaded = 0;
  uint16_t kbps = 0;
  bool lastSucceeded = false;
  char status[64]{};
};

struct MapGeocodeResult {
  bool ready = false;
  bool ok = false;
  double latDeg = 0.0;
  double lonDeg = 0.0;
  char displayName[64]{};
};

// On-device Wi-Fi Offline Map Tile Downloader & Nominatim City Geocoder.
// Runs all HTTPS network I/O and scoped SpiGuard SD writes on an on-demand
// Core 0 worker task so LVGL and LoRa stay completely responsive.
// Safe to allocate in PSRAM via placement new (mutex created via FreeRTOS).
class MapDownloadService {
 public:
  static constexpr size_t kTileBufBytes = 96 * 1024;  // PSRAM JPEG read buffer
  static constexpr size_t kJsonBufBytes = 4 * 1024;   // PSRAM Nominatim JSON buffer

  core::Error init(bsp::Bsp& bsp, WifiService& wifi);

  core::Error startDownload(const core::conn::MapDownloadPlan& plan);
  core::Error startGeocode(const char* query);
  core::Error startClearStyle(core::conn::MapStyleId style);
  void cancel();

  bool isBusy() const { return jobKind_.load() != MapJobKind::Idle; }
  MapJobKind jobKind() const { return jobKind_.load(); }
  MapDownloadProgress snapshot() const;
  MapGeocodeResult consumeGeocodeResult();
  uint32_t revision() const { return revision_.load(); }

  // Last completed download target (so UI can offer one-tap "Open on Map")
  bool hasLastCompletedPlan() const { return hasLastPlan_.load(); }
  core::conn::MapDownloadPlan lastCompletedPlan() const;

 private:
  static void workerEntry(void* arg);
  void runDownloadJob();
  void runGeocodeJob();
  void runClearStyleJob();

  void ensureBuffersAllocated();
  void setStatus(const char* msg);
  bool ensureTileDirLocked(const char* dirPath);
  bool tileExistsLocked(const char* path);
  bool writeTileLocked(const char* dirPath, const char* filePath, const uint8_t* data, size_t len);

  bsp::Bsp* bsp_ = nullptr;
  WifiService* wifi_ = nullptr;
  SemaphoreHandle_t lock_ = nullptr;
  TaskHandle_t taskHandle_ = nullptr;
  bool initialized_ = false;

  uint8_t* tileBuf_ = nullptr;  // 96 KB in PSRAM
  char* jsonBuf_ = nullptr;     // 4 KB in PSRAM

  core::conn::MapDownloadPlan activePlan_{};
  core::conn::MapDownloadPlan completedPlan_{};
  char geocodeQuery_[64]{};
  core::conn::MapStyleId clearStyle_ = core::conn::MapStyleId::Street;
  char lastCreatedDir_[64]{};

  std::atomic<MapJobKind> jobKind_{MapJobKind::Idle};
  std::atomic<bool> cancelRequested_{false};
  std::atomic<bool> lastSucceeded_{false};
  std::atomic<bool> hasLastPlan_{false};
  std::atomic<uint32_t> totalTiles_{0};
  std::atomic<uint32_t> doneTiles_{0};
  std::atomic<uint32_t> skippedTiles_{0};
  std::atomic<uint32_t> failedTiles_{0};
  std::atomic<uint32_t> bytesDownloaded_{0};
  std::atomic<uint16_t> kbps_{0};
  std::atomic<uint32_t> revision_{1};

  char statusText_[64] = "Ready";
  MapGeocodeResult geocodeRes_{};
};

}  // namespace lily::conn
