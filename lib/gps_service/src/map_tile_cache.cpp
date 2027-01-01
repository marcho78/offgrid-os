#if !defined(LILYOS_HEADLESS)
#include "lily/gps/map_tile_cache.hpp"

#include <Arduino.h>
#include <SD.h>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <esp_heap_caps.h>
#include "lily/core/connectivity_types.hpp"
#define LGFX_USE_V1
#include <LovyanGFX.hpp>

namespace lily::gps {

namespace {

constexpr size_t kTilePixels = 256U * 256U;
constexpr uint16_t kDarkFallbackRgb565 = 0x0862U;  // ~#0A0E10

bool isAllDigits(const char* s) {
  if (s == nullptr || s[0] == '\0') return false;
  for (const char* p = s; *p != '\0'; ++p) {
    if (*p < '0' || *p > '9') return false;
  }
  return true;
}

void formatPrettyStyleName(const char* rawName, char* out, size_t cap) {
  if (rawName == nullptr || rawName[0] == '\0' || cap == 0) {
    if (cap > 0) out[0] = '\0';
    return;
  }
  if (strcasecmp(rawName, "osm") == 0) {
    snprintf(out, cap, "OSM");
    return;
  }
  size_t i = 0;
  for (; rawName[i] != '\0' && i + 1 < cap; ++i) {
    char c = rawName[i];
    if (c == '_' || c == '-') c = ' ';
    if (i == 0 && c >= 'a' && c <= 'z') {
      c = static_cast<char>(c - ('a' - 'A'));
    }
    out[i] = c;
  }
  out[i] = '\0';
}

}  // namespace

bool MapTileCache::open(bsp::Bsp* bsp) {
  close();
  bsp_ = bsp;

  const size_t poolBytes = kCacheSlots * kTilePixels * sizeof(uint16_t);
  slotPool_ = static_cast<uint16_t*>(
      heap_caps_malloc(poolBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  rawBuf_ = static_cast<uint8_t*>(
      heap_caps_malloc(kRawTileBufBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));

  if (slotPool_ == nullptr || rawBuf_ == nullptr) {
    close();
    return false;
  }

  lru_.clear();
  tilesDecoded_ = 0;
  opened_ = true;
  rescanStyles();
  return true;
}

void MapTileCache::close() {
  if (slotPool_ != nullptr) {
    heap_caps_free(slotPool_);
    slotPool_ = nullptr;
  }
  if (rawBuf_ != nullptr) {
    heap_caps_free(rawBuf_);
    rawBuf_ = nullptr;
  }
  lru_.clear();
  styleCount_ = 0;
  opened_ = false;
}

void MapTileCache::rescanStyles() {
  styleCount_ = 0;
  lru_.clear();
  if (!sdAvailable()) return;

  bsp::SpiGuard guard(bsp_->spi(), 200);
  if (!guard.acquired()) return;

  if (!SD.exists("/maps")) {
    SD.mkdir("/maps");
    return;
  }

  File root = SD.open("/maps");
  if (!root || !root.isDirectory()) {
    if (root) root.close();
    return;
  }

  bool hasDark = false;
  bool hasStreet = false;
  bool hasTopo = false;
  bool hasSat = false;
  bool hasFlatZoomDirs = false;
  char extraDirs[kMaxStyles][24]{};
  size_t extraCount = 0;

  File entry = root.openNextFile();
  while (entry) {
    if (entry.isDirectory()) {
      const char* full = entry.name();
      const char* base = std::strrchr(full, '/');
      base = (base != nullptr) ? (base + 1) : full;
      if (base[0] != '\0' && base[0] != '.') {
        if (isAllDigits(base)) {
          hasFlatZoomDirs = true;
        } else if (strcasecmp(base, "dark") == 0) {
          hasDark = true;
        } else if (strcasecmp(base, "street") == 0) {
          hasStreet = true;
        } else if (strcasecmp(base, "topo") == 0) {
          hasTopo = true;
        } else if (strcasecmp(base, "sat") == 0) {
          hasSat = true;
        } else if (extraCount < kMaxStyles) {
          snprintf(extraDirs[extraCount++], sizeof(extraDirs[0]), "%s", base);
        }
      }
    }
    entry.close();
    entry = root.openNextFile();
  }
  root.close();

  auto pushStyle = [&](const char* name, const char* base, const char* fallback, bool darkBase,
                       bool darkFallback) {
    if (styleCount_ >= kMaxStyles) return;
    auto& s = styles_[styleCount_++];
    s = MapStyleInfo{};
    snprintf(s.name, sizeof(s.name), "%s", name);
    snprintf(s.basePath, sizeof(s.basePath), "%s", base);
    if (fallback != nullptr) {
      snprintf(s.fallbackPath, sizeof(s.fallbackPath), "%s", fallback);
    }
    s.applyDarkFilter = darkBase;
    s.applyDarkFilterOnFallback = darkFallback;
  };

  // Predictable canonical order: Dark | Street | Topo | Sat, preserving /maps/dark untouched
  // while automatically falling back to dark-filtered /maps/street tiles for new regions!
  if (hasDark && hasStreet) {
    pushStyle("Dark", "/maps/dark", "/maps/street", false, true);
  } else if (hasDark) {
    pushStyle("Dark", "/maps/dark", nullptr, false, false);
  } else if (hasStreet) {
    pushStyle("Dark", "/maps/street", nullptr, true, false);
  }

  if (hasStreet) {
    pushStyle("Street", "/maps/street", nullptr, false, false);
  }
  if (hasTopo) {
    pushStyle("Topo", "/maps/topo", nullptr, false, false);
  }
  if (hasSat) {
    pushStyle("Sat", "/maps/sat", nullptr, false, false);
  }

  for (size_t i = 0; i < extraCount && styleCount_ < kMaxStyles; ++i) {
    char pretty[20]{};
    char path[40]{};
    formatPrettyStyleName(extraDirs[i], pretty, sizeof(pretty));
    snprintf(path, sizeof(path), "/maps/%s", extraDirs[i]);
    pushStyle(pretty, path, nullptr, false, false);
  }

  if (hasFlatZoomDirs && styleCount_ < kMaxStyles) {
    pushStyle("Tiles", "/maps", nullptr, false, false);
  }
}

int MapTileCache::findStyleByName(const char* name) const {
  if (name == nullptr || name[0] == '\0') return -1;
  for (size_t i = 0; i < styleCount_; ++i) {
    if (strcasecmp(styles_[i].name, name) == 0) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

bool MapTileCache::readTileFileLocked(const char* path, size_t& outLen) {
  outLen = 0;
  if (!SD.exists(path)) return false;
  File f = SD.open(path, FILE_READ);
  if (!f || f.isDirectory()) {
    if (f) f.close();
    return false;
  }
  const size_t sz = static_cast<size_t>(f.size());
  if (sz == 0 || sz > kRawTileBufBytes) {
    f.close();
    return false;
  }
  const size_t got = f.read(rawBuf_, sz);
  f.close();
  if (got != sz) return false;
  outLen = sz;
  return true;
}

bool MapTileCache::decodeTileIntoSlot(size_t slot, bool isJpg, size_t rawLen) {
  if (slotPool_ == nullptr || rawBuf_ == nullptr || slot >= kCacheSlots) return false;
  uint16_t* dst = slotPool_ + slot * kTilePixels;

  // LovyanGFX rgb565_nonswapped (0x0110) matches LVGL 9 LV_COLOR_FORMAT_RGB565 bit-for-bit!
  lgfx::LGFX_Sprite spr;
  spr.setColorDepth(lgfx::color_depth_t::rgb565_nonswapped);
  spr.setBuffer(dst, 256, 256, 0);
  spr.fillScreen(0x0A0E10U);

  const bool ok = isJpg ? spr.drawJpg(rawBuf_, rawLen, 0, 0)
                        : spr.drawPng(rawBuf_, rawLen, 0, 0);
  if (ok) {
    ++tilesDecoded_;
  } else {
    Serial.printf("[MAP] decode fail jpg=%d len=%u\n", isJpg ? 1 : 0, static_cast<unsigned>(rawLen));
  }
  return ok;
}

const uint16_t* MapTileCache::fetchTile(uint8_t styleIdx, uint8_t z, int32_t tx, int32_t ty) {
  if (!opened_ || styleIdx >= styleCount_) return nullptr;
  const int32_t maxIdx = core::map::tileCountAtZoom(z) - 1;
  if (ty < 0 || ty > maxIdx) return nullptr;
  tx = core::map::wrapTileX(tx, z);

  const core::map::TileKey key{styleIdx, z, tx, ty};
  bool hasPixels = false;
  const int hit = lru_.find(key, hasPixels);
  if (hit >= 0) {
    return hasPixels ? (slotPool_ + static_cast<size_t>(hit) * kTilePixels) : nullptr;
  }

  if (!sdAvailable()) return nullptr;

  const auto& st = styles_[styleIdx];
  char pathJpg[72];
  char pathPng[72];
  snprintf(pathJpg, sizeof(pathJpg), "%s/%u/%ld/%ld.jpg", st.basePath,
           static_cast<unsigned>(z), static_cast<long>(tx), static_cast<long>(ty));
  snprintf(pathPng, sizeof(pathPng), "%s/%u/%ld/%ld.png", st.basePath,
           static_cast<unsigned>(z), static_cast<long>(tx), static_cast<long>(ty));

  char fbJpg[72]{};
  char fbPng[72]{};
  const bool hasFb = (st.fallbackPath[0] != '\0');
  if (hasFb) {
    snprintf(fbJpg, sizeof(fbJpg), "%s/%u/%ld/%ld.jpg", st.fallbackPath,
             static_cast<unsigned>(z), static_cast<long>(tx), static_cast<long>(ty));
    snprintf(fbPng, sizeof(fbPng), "%s/%u/%ld/%ld.png", st.fallbackPath,
             static_cast<unsigned>(z), static_cast<long>(tx), static_cast<long>(ty));
  }

  size_t rawLen = 0;
  bool isJpg = false;
  bool found = false;
  bool usedFallback = false;

  // Hold SPI mutex ONLY for the fast SD read (~1-2 ms); release BEFORE CPU JPEG/PNG decode!
  {
    bsp::SpiGuard guard(bsp_->spi(), 150);
    if (guard.acquired()) {
      if (readTileFileLocked(pathJpg, rawLen)) {
        isJpg = true;
        found = true;
      } else if (readTileFileLocked(pathPng, rawLen)) {
        isJpg = false;
        found = true;
      } else if (hasFb && readTileFileLocked(fbJpg, rawLen)) {
        isJpg = true;
        found = true;
        usedFallback = true;
      } else if (hasFb && readTileFileLocked(fbPng, rawLen)) {
        isJpg = false;
        found = true;
        usedFallback = true;
      }
    }
  }

  if (!found) {
    lru_.allocate(key, false);  // Cache negative lookup to avoid repeated SD hits
    return nullptr;
  }

  const size_t slot = lru_.allocate(key, true);
  if (!decodeTileIntoSlot(slot, isJpg, rawLen)) {
    lru_.allocate(key, false);
    return nullptr;
  }
  uint16_t* pixels = slotPool_ + slot * kTilePixels;
  if (usedFallback ? st.applyDarkFilterOnFallback : st.applyDarkFilter) {
    core::conn::applyDarkStreetFilterRgb565(pixels, kTilePixels);
  }
  return pixels;
}

void MapTileCache::blitDirect(uint16_t* dst,
                              int32_t dstW,
                              int32_t dstH,
                              const uint16_t* src256,
                              int32_t screenX,
                              int32_t screenY) {
  int32_t srcX0 = 0;
  int32_t dstX0 = screenX;
  int32_t copyW = 256;
  if (dstX0 < 0) {
    srcX0 = -dstX0;
    copyW += dstX0;
    dstX0 = 0;
  }
  if (dstX0 + copyW > dstW) {
    copyW = dstW - dstX0;
  }
  if (copyW <= 0) return;

  int32_t srcY0 = 0;
  int32_t dstY0 = screenY;
  int32_t copyH = 256;
  if (dstY0 < 0) {
    srcY0 = -dstY0;
    copyH += dstY0;
    dstY0 = 0;
  }
  if (dstY0 + copyH > dstH) {
    copyH = dstH - dstY0;
  }
  if (copyH <= 0) return;

  const size_t rowBytes = static_cast<size_t>(copyW) * sizeof(uint16_t);
  for (int32_t row = 0; row < copyH; ++row) {
    std::memcpy(dst + (dstY0 + row) * dstW + dstX0,
                src256 + (srcY0 + row) * 256 + srcX0, rowBytes);
  }
}

void MapTileCache::blitUpscaledSubtile(uint16_t* dst,
                                       int32_t dstW,
                                       int32_t dstH,
                                       const uint16_t* parent256,
                                       int32_t screenX,
                                       int32_t screenY,
                                       int32_t subOffX,
                                       int32_t subOffY,
                                       int32_t scaleShift) {
  int32_t x0 = screenX < 0 ? 0 : screenX;
  int32_t x1 = (screenX + 256) > dstW ? dstW : (screenX + 256);
  int32_t y0 = screenY < 0 ? 0 : screenY;
  int32_t y1 = (screenY + 256) > dstH ? dstH : (screenY + 256);
  if (x0 >= x1 || y0 >= y1) return;

  for (int32_t dy = y0; dy < y1; ++dy) {
    const int32_t sy = subOffY + ((dy - screenY) >> scaleShift);
    const uint16_t* srcRow = parent256 + sy * 256;
    uint16_t* dstRow = dst + dy * dstW;
    for (int32_t dx = x0; dx < x1; ++dx) {
      const int32_t sx = subOffX + ((dx - screenX) >> scaleShift);
      dstRow[dx] = srcRow[sx];
    }
  }
}

bool MapTileCache::blitTileOrFallback(uint16_t* dstBuf,
                                      int32_t dstW,
                                      int32_t dstH,
                                      uint8_t styleIdx,
                                      uint8_t z,
                                      int32_t tx,
                                      int32_t ty,
                                      int32_t screenX,
                                      int32_t screenY) {
  if (dstBuf == nullptr || !opened_ || styleIdx >= styleCount_) return false;
  const int32_t maxIdx = core::map::tileCountAtZoom(z) - 1;
  if (ty < 0 || ty > maxIdx) return false;
  tx = core::map::wrapTileX(tx, z);

  // 1. Exact zoom match
  if (const uint16_t* exact = fetchTile(styleIdx, z, tx, ty)) {
    blitDirect(dstBuf, dstW, dstH, exact, screenX, screenY);
    return true;
  }

  // 2. Graceful parent upscaling up to 2 zoom levels out (so zooming past downloaded tiles works!)
  for (int32_t shift = 1; shift <= 2; ++shift) {
    if (z <= static_cast<uint8_t>(shift)) break;
    const uint8_t pz = static_cast<uint8_t>(z - shift);
    const int32_t ptx = tx >> shift;
    const int32_t pty = ty >> shift;
    if (const uint16_t* parent = fetchTile(styleIdx, pz, ptx, pty)) {
      const int32_t mask = (1 << shift) - 1;
      const int32_t subSize = 256 >> shift;
      const int32_t subOffX = (tx & mask) * subSize;
      const int32_t subOffY = (ty & mask) * subSize;
      blitUpscaledSubtile(dstBuf, dstW, dstH, parent, screenX, screenY, subOffX, subOffY, shift);
      return true;
    }
  }

  return false;
}

}  // namespace lily::gps
#endif  // !LILYOS_HEADLESS
