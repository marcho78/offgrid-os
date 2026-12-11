#pragma once

#include <cstddef>
#include <cstdint>
#include "lily/bsp/bsp.hpp"
#include "lily/core/map_math.hpp"

namespace lily::gps {

struct MapStyleInfo {
  char name[20] = "";          // Display name e.g. "Dark", "Street", "Topo", "Sat"
  char basePath[40] = "";      // Primary SD folder path e.g. "/maps/dark"
  char fallbackPath[40] = "";  // Optional fallback SD folder e.g. "/maps/street"
  bool applyDarkFilter = false;
  bool applyDarkFilterOnFallback = false;
};

class MapTileCache {
 public:
  static constexpr size_t kCacheSlots = 12;
  static constexpr size_t kMaxStyles = 8;
  static constexpr size_t kRawTileBufBytes = 96 * 1024;  // 96 KB max compressed tile

  MapTileCache() = default;
  ~MapTileCache() { close(); }

  MapTileCache(const MapTileCache&) = delete;
  MapTileCache& operator=(const MapTileCache&) = delete;

  // Allocates PSRAM cache buffers & scans /maps on SD card
  bool open(bsp::Bsp* bsp);
  void close();
  void rescanStyles();

  size_t styleCount() const { return styleCount_; }
  const MapStyleInfo* style(size_t idx) const {
    return (idx < styleCount_) ? &styles_[idx] : nullptr;
  }
  int findStyleByName(const char* name) const;
  bool sdAvailable() const { return bsp_ != nullptr && bsp_->storage().sdMounted(); }

  // Blits exact tile (z,x,y) or nearest downloaded parent (z-1 / z-2 upscaled) into dstBuf.
  // Returns true if real map pixels were drawn, false if no tile exists for this area.
  bool blitTileOrFallback(uint16_t* dstBuf,
                          int32_t dstW,
                          int32_t dstH,
                          uint8_t styleIdx,
                          uint8_t z,
                          int32_t tx,
                          int32_t ty,
                          int32_t screenX,
                          int32_t screenY);

  uint32_t tilesDecoded() const { return tilesDecoded_; }

 private:
  // Loads/caches a single 256x256 tile; returns pointer to RGB565 pixels or nullptr if missing
  const uint16_t* fetchTile(uint8_t styleIdx, uint8_t z, int32_t tx, int32_t ty);
  bool readTileFileLocked(const char* path, size_t& outLen);
  bool decodeTileIntoSlot(size_t slot, bool isJpg, size_t rawLen);

  static void blitDirect(uint16_t* dst,
                         int32_t dstW,
                         int32_t dstH,
                         const uint16_t* src256,
                         int32_t screenX,
                         int32_t screenY);

  static void blitUpscaledSubtile(uint16_t* dst,
                                  int32_t dstW,
                                  int32_t dstH,
                                  const uint16_t* parent256,
                                  int32_t screenX,
                                  int32_t screenY,
                                  int32_t subOffX,
                                  int32_t subOffY,
                                  int32_t scaleShift);

  bsp::Bsp* bsp_ = nullptr;
  uint16_t* slotPool_ = nullptr;  // kCacheSlots * 256 * 256 RGB565 pixels in PSRAM
  uint8_t* rawBuf_ = nullptr;     // Reusable compressed tile read buffer in PSRAM
  core::map::TileCacheLru<kCacheSlots> lru_{};

  MapStyleInfo styles_[kMaxStyles]{};
  size_t styleCount_ = 0;
  uint32_t tilesDecoded_ = 0;
  bool opened_ = false;
};

}  // namespace lily::gps
