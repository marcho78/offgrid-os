#if !defined(LILYOS_HEADLESS)
#include "lily/conn/map_download_service.hpp"

#include <Arduino.h>
#include <HTTPClient.h>
#include <SD.h>
#include <WiFiClientSecure.h>
#include <cstdio>
#include <cstring>
#include <esp_heap_caps.h>

namespace lily::conn {

namespace {

constexpr uint32_t kWorkerStackBytes = 10240U;
constexpr size_t kMinFreeInternalForTls = 52000U;
constexpr const char* kUserAgent = "OffGridOS/0.8 (T-Deck Plus Offline Maps)";

void urlEncode(const char* src, char* dst, size_t dstCap) {
  static const char kHex[] = "0123456789ABCDEF";
  size_t w = 0;
  for (size_t i = 0; src != nullptr && src[i] != '\0' && w + 4 < dstCap; ++i) {
    const unsigned char c = static_cast<unsigned char>(src[i]);
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' ||
        c == '_' || c == '.' || c == '~') {
      dst[w++] = static_cast<char>(c);
    } else if (c == ' ') {
      dst[w++] = '%';
      dst[w++] = '2';
      dst[w++] = '0';
    } else {
      dst[w++] = '%';
      dst[w++] = kHex[(c >> 4) & 0x0FU];
      dst[w++] = kHex[c & 0x0FU];
    }
  }
  if (dstCap > 0) dst[w] = '\0';
}

bool isValidJpeg(const uint8_t* data, size_t len) {
  return data != nullptr && len >= 256U && data[0] == 0xFFU && data[1] == 0xD8U;
}

}  // namespace

core::Error MapDownloadService::init(bsp::Bsp& bsp, WifiService& wifi) {
  if (initialized_) return core::Error::Ok;
  bsp_ = &bsp;
  wifi_ = &wifi;
  lock_ = xSemaphoreCreateMutex();
  if (lock_ == nullptr) return core::Error::OutOfMemory;
  setStatus("Ready");
  initialized_ = true;
  ++revision_;
  return core::Error::Ok;
}

void MapDownloadService::ensureBuffersAllocated() {
  if (tileBuf_ == nullptr) {
    tileBuf_ = static_cast<uint8_t*>(
        heap_caps_malloc(kTileBufBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  }
  if (jsonBuf_ == nullptr) {
    jsonBuf_ = static_cast<char*>(
        heap_caps_malloc(kJsonBufBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  }
}

void MapDownloadService::setStatus(const char* msg) {
  if (lock_ != nullptr && xSemaphoreTake(lock_, pdMS_TO_TICKS(50)) == pdTRUE) {
    snprintf(statusText_, sizeof(statusText_), "%s", msg != nullptr ? msg : "");
    xSemaphoreGive(lock_);
  }
  ++revision_;
}

MapDownloadProgress MapDownloadService::snapshot() const {
  MapDownloadProgress p{};
  p.job = jobKind_.load();
  p.totalTiles = totalTiles_.load();
  p.doneTiles = doneTiles_.load();
  p.skippedTiles = skippedTiles_.load();
  p.failedTiles = failedTiles_.load();
  p.bytesDownloaded = bytesDownloaded_.load();
  p.kbps = kbps_.load();
  p.lastSucceeded = lastSucceeded_.load();
  if (lock_ != nullptr && xSemaphoreTake(lock_, pdMS_TO_TICKS(50)) == pdTRUE) {
    snprintf(p.status, sizeof(p.status), "%s", statusText_);
    xSemaphoreGive(lock_);
  }
  return p;
}

MapGeocodeResult MapDownloadService::consumeGeocodeResult() {
  MapGeocodeResult res{};
  if (lock_ != nullptr && xSemaphoreTake(lock_, pdMS_TO_TICKS(50)) == pdTRUE) {
    res = geocodeRes_;
    geocodeRes_.ready = false;
    xSemaphoreGive(lock_);
  }
  return res;
}

core::conn::MapDownloadPlan MapDownloadService::lastCompletedPlan() const {
  core::conn::MapDownloadPlan plan{};
  if (lock_ != nullptr && xSemaphoreTake(lock_, pdMS_TO_TICKS(50)) == pdTRUE) {
    plan = completedPlan_;
    xSemaphoreGive(lock_);
  }
  return plan;
}

void MapDownloadService::cancel() {
  if (isBusy()) {
    cancelRequested_.store(true);
    setStatus("Cancelling...");
  }
}

core::Error MapDownloadService::startDownload(const core::conn::MapDownloadPlan& plan) {
  if (!initialized_) return core::Error::NotInitialized;
  if (isBusy()) return core::Error::BusBusy;
  if (wifi_ == nullptr || !wifi_->isConnected()) {
    setStatus("Connect to Wi-Fi first");
    return core::Error::Blocked;
  }
  if (bsp_ == nullptr || !bsp_->storage().sdMounted()) {
    setStatus("Insert MicroSD card first");
    return core::Error::NotFound;
  }
  if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < kMinFreeInternalForTls) {
    setStatus("Low internal RAM (pause BLE first)");
    return core::Error::OutOfMemory;
  }

  ensureBuffersAllocated();
  if (tileBuf_ == nullptr) {
    setStatus("PSRAM allocation failed");
    return core::Error::OutOfMemory;
  }

  const auto est = core::conn::estimateMapDownload(plan);
  if (est.tileCount == 0) {
    setStatus("Empty tile range");
    return core::Error::InvalidArg;
  }

  activePlan_ = plan;
  lastCreatedDir_[0] = '\0';
  cancelRequested_.store(false);
  lastSucceeded_.store(false);
  totalTiles_.store(est.tileCount);
  doneTiles_.store(0);
  skippedTiles_.store(0);
  failedTiles_.store(0);
  bytesDownloaded_.store(0);
  kbps_.store(0);
  jobKind_.store(MapJobKind::Downloading);
  setStatus("Connecting to tile server...");

  const BaseType_t rc =
      xTaskCreatePinnedToCore(workerEntry, "map_dl", kWorkerStackBytes, this, 1, &taskHandle_, 0);
  if (rc != pdPASS) {
    jobKind_.store(MapJobKind::Idle);
    setStatus("Worker start failed");
    return core::Error::OutOfMemory;
  }
  return core::Error::Ok;
}

core::Error MapDownloadService::startGeocode(const char* query) {
  if (!initialized_) return core::Error::NotInitialized;
  if (query == nullptr || query[0] == '\0') return core::Error::InvalidArg;

  // Fast offline path: direct "lat, lon" input requires zero Wi-Fi!
  double lat = 0.0;
  double lon = 0.0;
  if (core::conn::parseLatLonInput(query, lat, lon)) {
    if (lock_ != nullptr && xSemaphoreTake(lock_, pdMS_TO_TICKS(50)) == pdTRUE) {
      geocodeRes_.ready = true;
      geocodeRes_.ok = true;
      geocodeRes_.latDeg = lat;
      geocodeRes_.lonDeg = lon;
      snprintf(geocodeRes_.displayName, sizeof(geocodeRes_.displayName), "%.4f, %.4f", lat, lon);
      xSemaphoreGive(lock_);
    }
    setStatus("Coordinates parsed");
    return core::Error::Ok;
  }

  if (isBusy()) return core::Error::BusBusy;
  if (wifi_ == nullptr || !wifi_->isConnected()) {
    setStatus("Connect to Wi-Fi to search cities");
    return core::Error::Blocked;
  }
  if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < kMinFreeInternalForTls) {
    setStatus("Low internal RAM for search");
    return core::Error::OutOfMemory;
  }

  ensureBuffersAllocated();
  if (jsonBuf_ == nullptr) return core::Error::OutOfMemory;

  snprintf(geocodeQuery_, sizeof(geocodeQuery_), "%s", query);
  cancelRequested_.store(false);
  jobKind_.store(MapJobKind::Geocoding);
  setStatus("Searching OpenStreetMap...");

  const BaseType_t rc =
      xTaskCreatePinnedToCore(workerEntry, "map_geo", kWorkerStackBytes, this, 1, &taskHandle_, 0);
  if (rc != pdPASS) {
    jobKind_.store(MapJobKind::Idle);
    setStatus("Search worker failed");
    return core::Error::OutOfMemory;
  }
  return core::Error::Ok;
}

core::Error MapDownloadService::startClearStyle(core::conn::MapStyleId style) {
  if (!initialized_) return core::Error::NotInitialized;
  if (isBusy()) return core::Error::BusBusy;
  if (bsp_ == nullptr || !bsp_->storage().sdMounted()) {
    setStatus("No MicroSD card mounted");
    return core::Error::NotFound;
  }

  clearStyle_ = style;
  cancelRequested_.store(false);
  lastSucceeded_.store(false);
  totalTiles_.store(0);
  doneTiles_.store(0);
  jobKind_.store(MapJobKind::Clearing);
  setStatus("Clearing map tiles...");

  const BaseType_t rc =
      xTaskCreatePinnedToCore(workerEntry, "map_clr", 6144, this, 1, &taskHandle_, 0);
  if (rc != pdPASS) {
    jobKind_.store(MapJobKind::Idle);
    setStatus("Clear worker failed");
    return core::Error::OutOfMemory;
  }
  return core::Error::Ok;
}

void MapDownloadService::workerEntry(void* arg) {
  auto* self = static_cast<MapDownloadService*>(arg);
  if (self != nullptr) {
    const auto kind = self->jobKind_.load();
    if (kind == MapJobKind::Downloading) {
      self->runDownloadJob();
    } else if (kind == MapJobKind::Geocoding) {
      self->runGeocodeJob();
    } else if (kind == MapJobKind::Clearing) {
      self->runClearStyleJob();
    }
    self->taskHandle_ = nullptr;
    self->jobKind_.store(MapJobKind::Idle);
    ++self->revision_;
  }
  vTaskDelete(nullptr);
}

bool MapDownloadService::ensureTileDirLocked(const char* dirPath) {
  if (dirPath == nullptr || dirPath[0] != '/') return false;
  if (std::strcmp(lastCreatedDir_, dirPath) == 0) return true;

  char partial[64]{};
  const size_t len = std::strlen(dirPath);
  if (len >= sizeof(partial)) return false;

  for (size_t i = 1; i <= len; ++i) {
    if (dirPath[i] == '/' || dirPath[i] == '\0') {
      std::memcpy(partial, dirPath, i);
      partial[i] = '\0';
      if (!SD.exists(partial)) {
        if (!SD.mkdir(partial)) {
          return false;
        }
      }
    }
  }
  snprintf(lastCreatedDir_, sizeof(lastCreatedDir_), "%s", dirPath);
  return true;
}

bool MapDownloadService::tileExistsLocked(const char* path) {
  if (!SD.exists(path)) return false;
  File f = SD.open(path, FILE_READ);
  if (!f || f.isDirectory()) {
    if (f) f.close();
    return false;
  }
  const size_t sz = static_cast<size_t>(f.size());
  f.close();
  return sz >= 256U;
}

bool MapDownloadService::writeTileLocked(const char* dirPath,
                                         const char* filePath,
                                         const uint8_t* data,
                                         size_t len) {
  if (!ensureTileDirLocked(dirPath)) return false;
  File f = SD.open(filePath, FILE_WRITE);
  if (!f) return false;
  const size_t written = f.write(data, len);
  f.close();
  return written == len;
}

void MapDownloadService::runDownloadJob() {
  const auto plan = activePlan_;
  const char* svc = core::conn::mapStyleEsriService(plan.style);
  const char* targetDir = core::conn::mapDownloadTargetDir(plan.style);
  const uint8_t zLo = plan.minZoom < core::map::kMinZoom ? core::map::kMinZoom : plan.minZoom;
  const uint8_t zHi = plan.maxZoom > core::map::kMaxZoom ? core::map::kMaxZoom : plan.maxZoom;

  Serial.printf("[MAPDL] Start style=%s->/maps/%s center=%.4f,%.4f r=%ukm Z%u..Z%u (%lu tiles)\n",
                core::conn::mapStyleLabel(plan.style), targetDir, plan.centerLatDeg,
                plan.centerLonDeg, static_cast<unsigned>(plan.radiusKm),
                static_cast<unsigned>(zLo), static_cast<unsigned>(zHi),
                static_cast<unsigned long>(totalTiles_.load()));

  WiFiClientSecure client;
  client.setInsecure();
  client.setTimeout(10);

  HTTPClient http;
  http.setReuse(true);
  http.setConnectTimeout(8000);
  http.setTimeout(10000);
  http.setUserAgent(kUserAgent);

  const uint32_t startMs = millis();
  uint32_t netBytes = 0;
  uint32_t done = 0;
  uint32_t skipped = 0;
  uint32_t failed = 0;
  uint32_t consecutiveFails = 0;

  char url[160]{};
  char dirPath[64]{};
  char filePath[80]{};
  char stMsg[64]{};

  for (uint8_t z = zLo; z <= zHi && !cancelRequested_.load(); ++z) {
    const auto range =
        core::conn::computeZoomTileRange(plan.centerLatDeg, plan.centerLonDeg, plan.radiusKm, z);
    for (int32_t tx = range.xMin; tx <= range.xMax && !cancelRequested_.load(); ++tx) {
      snprintf(dirPath, sizeof(dirPath), "/maps/%s/%u/%ld", targetDir, static_cast<unsigned>(z),
               static_cast<long>(tx));

      for (int32_t ty = range.yMin; ty <= range.yMax && !cancelRequested_.load(); ++ty) {
        if (wifi_ == nullptr || !wifi_->isConnected()) {
          cancelRequested_.store(true);
          setStatus("Wi-Fi disconnected");
          break;
        }

        snprintf(filePath, sizeof(filePath), "%s/%ld.jpg", dirPath, static_cast<long>(ty));

        // 1. Short scoped SPI check: skip already-downloaded tiles
        bool alreadyThere = false;
        {
          bsp::SpiGuard guard(bsp_->spi(), 200);
          if (guard.acquired()) {
            alreadyThere = tileExistsLocked(filePath);
          }
        }
        if (alreadyThere) {
          ++skipped;
          ++done;
          skippedTiles_.store(skipped);
          doneTiles_.store(done);
          if ((done & 7U) == 0U || done == totalTiles_.load()) {
            snprintf(stMsg, sizeof(stMsg), "Z%u · %lu/%lu (%lu cached)", static_cast<unsigned>(z),
                     static_cast<unsigned long>(done),
                     static_cast<unsigned long>(totalTiles_.load()),
                     static_cast<unsigned long>(skipped));
            setStatus(stMsg);
          }
          continue;
        }

        // 2. Fetch JPEG tile over persistent HTTPS (Esri order is tile/{z}/{y}/{x})
        snprintf(url, sizeof(url),
                 "https://server.arcgisonline.com/ArcGIS/rest/services/%s/MapServer/tile/%u/%ld/%ld",
                 svc, static_cast<unsigned>(z), static_cast<long>(ty), static_cast<long>(tx));

        size_t gotLen = 0;
        bool fetched = false;

        for (int attempt = 0; attempt < 2 && !fetched && !cancelRequested_.load(); ++attempt) {
          if (http.begin(client, url)) {
            const int code = http.GET();
            if (code == HTTP_CODE_OK) {
              auto* stream = http.getStreamPtr();
              const int contentLen = http.getSize();
              if (contentLen <= 0 || static_cast<size_t>(contentLen) <= kTileBufBytes) {
                gotLen = 0;
                int remaining = contentLen;
                uint32_t lastReadMs = millis();
                while ((remaining > 0 || remaining == -1) && !cancelRequested_.load()) {
                  const size_t avail = stream->available();
                  if (avail > 0) {
                    const size_t space = kTileBufBytes - gotLen;
                    if (space == 0) break;
                    const size_t toRead = avail < space ? avail : space;
                    const int r = stream->readBytes(tileBuf_ + gotLen, toRead);
                    if (r > 0) {
                      gotLen += static_cast<size_t>(r);
                      if (remaining > 0) remaining -= r;
                      lastReadMs = millis();
                    }
                  } else {
                    if (!http.connected() || (millis() - lastReadMs) > 6000U) break;
                    vTaskDelay(pdMS_TO_TICKS(2));
                  }
                }
                if (isValidJpeg(tileBuf_, gotLen)) {
                  fetched = true;
                }
              }
            }
            http.end();
          }
          if (!fetched && attempt == 0) {
            client.stop();  // Reset TLS socket before retry
            vTaskDelay(pdMS_TO_TICKS(80));
          }
        }

        // 3. Short scoped SPI write to MicroSD
        bool saved = false;
        if (fetched) {
          bsp::SpiGuard guard(bsp_->spi(), 350);
          if (guard.acquired()) {
            saved = writeTileLocked(dirPath, filePath, tileBuf_, gotLen);
          }
        }

        if (saved) {
          netBytes += static_cast<uint32_t>(gotLen);
          bytesDownloaded_.store(netBytes);
          consecutiveFails = 0;
        } else {
          ++failed;
          ++consecutiveFails;
          failedTiles_.store(failed);
        }

        ++done;
        doneTiles_.store(done);

        const uint32_t elapsedMs = millis() - startMs;
        if (elapsedMs > 250U) {
          const uint32_t rate = (netBytes / 1024U) * 1000U / elapsedMs;
          kbps_.store(static_cast<uint16_t>(rate > 65535U ? 65535U : rate));
        }

        snprintf(stMsg, sizeof(stMsg), "Z%u · %lu/%lu · %u KB/s", static_cast<unsigned>(z),
                 static_cast<unsigned long>(done),
                 static_cast<unsigned long>(totalTiles_.load()),
                 static_cast<unsigned>(kbps_.load()));
        setStatus(stMsg);

        if (consecutiveFails >= 12U) {
          setStatus("Stopped: repeated network errors");
          cancelRequested_.store(true);
          break;
        }

        // Yield briefly so Wi-Fi/BLE/LVGL stay silky smooth
        vTaskDelay(pdMS_TO_TICKS(4));
      }
    }
  }

  http.end();
  client.stop();

  const bool cancelled = cancelRequested_.load();
  const bool ok = !cancelled && (done > 0) && (failed < done);
  lastSucceeded_.store(ok);

  if (ok) {
    if (lock_ != nullptr && xSemaphoreTake(lock_, pdMS_TO_TICKS(50)) == pdTRUE) {
      completedPlan_ = plan;
      xSemaphoreGive(lock_);
    }
    hasLastPlan_.store(true);
    snprintf(stMsg, sizeof(stMsg), "Done · %lu tiles (%lu cached, %lu err)",
             static_cast<unsigned long>(done), static_cast<unsigned long>(skipped),
             static_cast<unsigned long>(failed));
    setStatus(stMsg);
  } else if (cancelled) {
    snprintf(stMsg, sizeof(stMsg), "Cancelled at %lu/%lu tiles", static_cast<unsigned long>(done),
             static_cast<unsigned long>(totalTiles_.load()));
    setStatus(stMsg);
  } else {
    setStatus("Download failed");
  }

  Serial.printf("[MAPDL] End ok=%d done=%lu/%lu skipped=%lu failed=%lu bytes=%lu heap=%lu KB\n",
                ok ? 1 : 0, static_cast<unsigned long>(done),
                static_cast<unsigned long>(totalTiles_.load()),
                static_cast<unsigned long>(skipped), static_cast<unsigned long>(failed),
                static_cast<unsigned long>(netBytes),
                static_cast<unsigned long>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024UL));
}

void MapDownloadService::runGeocodeJob() {
  char enc[192]{};
  urlEncode(geocodeQuery_, enc, sizeof(enc));

  char url[288]{};
  snprintf(url, sizeof(url),
           "https://nominatim.openstreetmap.org/search?format=json&limit=1&q=%s", enc);

  WiFiClientSecure client;
  client.setInsecure();
  client.setTimeout(10);

  HTTPClient http;
  http.setConnectTimeout(8000);
  http.setTimeout(10000);
  http.setUserAgent(kUserAgent);

  bool ok = false;
  double lat = 0.0;
  double lon = 0.0;
  char disp[64]{};

  if (http.begin(client, url)) {
    const int code = http.GET();
    if (code == HTTP_CODE_OK) {
      auto* stream = http.getStreamPtr();
      size_t got = 0;
      uint32_t lastReadMs = millis();
      while (got + 1 < kJsonBufBytes && !cancelRequested_.load()) {
        const size_t avail = stream->available();
        if (avail > 0) {
          const size_t space = (kJsonBufBytes - 1) - got;
          const size_t toRead = avail < space ? avail : space;
          const int r = stream->readBytes(reinterpret_cast<uint8_t*>(jsonBuf_ + got), toRead);
          if (r > 0) {
            got += static_cast<size_t>(r);
            lastReadMs = millis();
          }
        } else {
          if (!http.connected() || (millis() - lastReadMs) > 4000U) break;
          vTaskDelay(pdMS_TO_TICKS(5));
        }
      }
      jsonBuf_[got] = '\0';
      ok = core::conn::parseNominatimLatLon(jsonBuf_, lat, lon, disp, sizeof(disp));
    }
    http.end();
  }
  client.stop();

  if (lock_ != nullptr && xSemaphoreTake(lock_, pdMS_TO_TICKS(50)) == pdTRUE) {
    geocodeRes_.ready = true;
    geocodeRes_.ok = ok;
    geocodeRes_.latDeg = lat;
    geocodeRes_.lonDeg = lon;
    if (ok) {
      snprintf(geocodeRes_.displayName, sizeof(geocodeRes_.displayName), "%s",
               disp[0] != '\0' ? disp : geocodeQuery_);
    } else {
      geocodeRes_.displayName[0] = '\0';
    }
    xSemaphoreGive(lock_);
  }

  if (ok) {
    char msg[64];
    snprintf(msg, sizeof(msg), "Found %.42s", disp[0] != '\0' ? disp : geocodeQuery_);
    setStatus(msg);
  } else {
    setStatus("Place not found · try City, State");
  }
  Serial.printf("[MAPGEO] query='%s' ok=%d lat=%.4f lon=%.4f\n", geocodeQuery_, ok ? 1 : 0, lat,
                lon);
}

void MapDownloadService::runClearStyleJob() {
  const char* dirName = core::conn::mapStyleDirName(clearStyle_);
  char rootPath[40]{};
  snprintf(rootPath, sizeof(rootPath), "/maps/%s", dirName);

  uint32_t removed = 0;

  // Slippy tile layout is fixed depth: /maps/<style>/<z>/<x>/<y>.jpg
  // Enumerate zoom dirs cleanly without deep recursion and yield SPI between x-folders.
  char zPaths[20][48]{};
  size_t zCount = 0;

  {
    bsp::SpiGuard guard(bsp_->spi(), 300);
    if (guard.acquired() && SD.exists(rootPath)) {
      File r = SD.open(rootPath);
      if (r && r.isDirectory()) {
        File zf = r.openNextFile();
        while (zf && zCount < 20U) {
          const char* name = zf.name();
          const char* base = std::strrchr(name, '/');
          base = base ? (base + 1) : name;
          if (zf.isDirectory() && base[0] != '.') {
            snprintf(zPaths[zCount++], sizeof(zPaths[0]), "%s/%s", rootPath, base);
          } else {
            char fp[72];
            snprintf(fp, sizeof(fp), "%s/%s", rootPath, base);
            zf.close();
            if (SD.remove(fp)) ++removed;
            zf = r.openNextFile();
            continue;
          }
          zf.close();
          zf = r.openNextFile();
        }
        r.close();
      }
    }
  }

  for (size_t zi = 0; zi < zCount && !cancelRequested_.load(); ++zi) {
    // Delete x subdirectories inside zPaths[zi] in batches
    bool moreX = true;
    while (moreX && !cancelRequested_.load()) {
      char xPath[64]{};
      moreX = false;
      {
        bsp::SpiGuard guard(bsp_->spi(), 300);
        if (guard.acquired()) {
          File zd = SD.open(zPaths[zi]);
          if (zd && zd.isDirectory()) {
            File xf = zd.openNextFile();
            while (xf) {
              const char* xn = xf.name();
              const char* xb = std::strrchr(xn, '/');
              xb = xb ? (xb + 1) : xn;
              if (xb[0] != '.') {
                snprintf(xPath, sizeof(xPath), "%.44s/%.16s", zPaths[zi], xb);
                const bool isDir = xf.isDirectory();
                xf.close();
                if (!isDir) {
                  if (SD.remove(xPath)) ++removed;
                  moreX = true;
                  break;
                }
                moreX = true;
                break;
              }
              xf.close();
              xf = zd.openNextFile();
            }
            zd.close();
          }
        }
      }

      if (moreX && xPath[0] != '\0') {
        // Delete files inside xPath in small batches (close dir before SD.remove for FATFS safety)
        bool moreFiles = true;
        while (moreFiles && !cancelRequested_.load()) {
          char batch[12][24]{};
          size_t batchCount = 0;
          {
            bsp::SpiGuard guard(bsp_->spi(), 300);
            if (guard.acquired()) {
              File xd = SD.open(xPath);
              if (xd && xd.isDirectory()) {
                File tf = xd.openNextFile();
                while (tf && batchCount < 12U) {
                  const char* tn = tf.name();
                  const char* tb = std::strrchr(tn, '/');
                  tb = tb ? (tb + 1) : tn;
                  if (tb[0] != '\0' && tb[0] != '.') {
                    snprintf(batch[batchCount++], sizeof(batch[0]), "%s", tb);
                  }
                  tf.close();
                  tf = xd.openNextFile();
                }
                xd.close();
              }
              for (size_t bi = 0; bi < batchCount; ++bi) {
                char full[96];
                snprintf(full, sizeof(full), "%.64s/%.24s", xPath, batch[bi]);
                if (SD.remove(full)) ++removed;
              }
            }
          }
          moreFiles = (batchCount == 12U);
          doneTiles_.store(removed);
          vTaskDelay(pdMS_TO_TICKS(2));
        }
        {
          bsp::SpiGuard guard(bsp_->spi(), 200);
          if (guard.acquired()) {
            SD.rmdir(xPath);
          }
        }
      }
    }

    bsp::SpiGuard guard(bsp_->spi(), 200);
    if (guard.acquired()) {
      SD.rmdir(zPaths[zi]);
    }
  }

  {
    bsp::SpiGuard guard(bsp_->spi(), 200);
    if (guard.acquired()) {
      SD.rmdir(rootPath);
    }
  }

  lastSucceeded_.store(true);
  char msg[64];
  snprintf(msg, sizeof(msg), "Cleared /maps/%s (%lu files)", dirName,
           static_cast<unsigned long>(removed));
  setStatus(msg);
  Serial.printf("[MAPDL] Cleared %s (%lu files)\n", rootPath, static_cast<unsigned long>(removed));
}

}  // namespace lily::conn
#endif
