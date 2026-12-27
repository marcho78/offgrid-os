#include "lily/ui/theme.hpp"

#include <Arduino.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <SD.h>
#include <cstdio>
#include <cstring>
#include <esp_heap_caps.h>
#include "lily/bsp/bsp.hpp"

namespace lily::ui {

namespace {

constexpr const char* kNvsNs = "lilyos";
constexpr const char* kNvsThemeKey = "theme_v1";
constexpr const char* kLfsWallpaperPath = "/ui/bg.rgb565";

bool gInit = false;
core::ThemeConfig gCfg = core::defaultThemeConfig();
uint32_t gRev = 1;

uint8_t* gWallpaperBuf = nullptr;
bool gWallpaperLoaded = false;
lv_image_dsc_t gWallpaperDsc{};

lv_style_t gScreen;
lv_style_t gGroupCard;
lv_style_t gTile;
lv_style_t gTileFocus;
lv_style_t gRowFocus;
lv_style_t gPressed;
lv_style_t gKeycap;
lv_style_t gPrimaryBtn;
lv_style_t gContainerBtn;

void syncPaletteColors(const core::ThemeConfig& cfg) {
  const auto p = core::resolveThemePalette(cfg);
  colors::kGround = p.ground;
  colors::kGroup = p.group;
  colors::kTile = p.tile;
  colors::kTrack = p.track;
  colors::kDivider = p.divider;
  colors::kRowDivider = p.rowDivider;
  colors::kSheetBackdrop = p.sheetBackdrop;
  colors::kSheet = p.sheet;
  colors::kFloatingBar = p.floatingBar;
  colors::kFloatingBorder = p.floatingBorder;
  colors::kControlOff = p.controlOff;
  colors::kControlBorder = p.controlBorder;
  colors::kChipBorder = p.chipBorder;
  colors::kDisabledBg = p.disabledBg;

  colors::kPrimary = p.primary;
  colors::kOnPrimary = p.onPrimary;
  colors::kContainer = p.container;
  colors::kOnContainer = p.onContainer;
  colors::kChipBg = p.chipBg;
  colors::kChipFg = p.chipFg;
  colors::kFocusBg = p.focusBg;

  colors::kTextPrimary = p.textPrimary;
  colors::kTextSecondary = p.textSecondary;
  colors::kTextMuted = p.textMuted;
  colors::kRx = p.primary;
}

void syncStylesFromColors() {
  const bool glass = gCfg.wallpaperEnabled && gWallpaperLoaded;
  const lv_opa_t cardOpa =
      glass ? static_cast<lv_opa_t>((static_cast<uint32_t>(gCfg.cardOpacityPct) * 255U) / 100U)
            : static_cast<lv_opa_t>(LV_OPA_COVER);

  lv_style_set_bg_color(&gScreen, lv_color_hex(colors::kGround));
  lv_style_set_bg_opa(&gScreen, LV_OPA_COVER);
  lv_style_set_text_color(&gScreen, lv_color_hex(colors::kTextPrimary));

  lv_style_set_bg_color(&gGroupCard, lv_color_hex(colors::kGroup));
  lv_style_set_bg_opa(&gGroupCard, cardOpa);
  lv_style_set_border_color(&gGroupCard, lv_color_hex(colors::kDivider));
  lv_style_set_border_width(&gGroupCard, glass ? 1 : 0);
  lv_style_set_border_opa(&gGroupCard, glass ? LV_OPA_60 : LV_OPA_TRANSP);

  lv_style_set_bg_color(&gTile, lv_color_hex(colors::kTile));
  lv_style_set_bg_opa(&gTile, cardOpa);
  lv_style_set_border_color(&gTile, lv_color_hex(colors::kDivider));
  lv_style_set_border_width(&gTile, glass ? 1 : 0);
  lv_style_set_border_opa(&gTile, glass ? LV_OPA_60 : LV_OPA_TRANSP);

  lv_style_set_bg_color(&gTileFocus, lv_color_hex(colors::kFocusBg));
  lv_style_set_bg_opa(&gTileFocus, glass ? LV_OPA_90 : LV_OPA_COVER);
  lv_style_set_border_color(&gTileFocus, lv_color_hex(colors::kPrimary));

  lv_style_set_bg_color(&gRowFocus, lv_color_hex(colors::kFocusBg));
  lv_style_set_bg_opa(&gRowFocus, glass ? LV_OPA_90 : LV_OPA_COVER);
  lv_style_set_border_color(&gRowFocus, lv_color_hex(colors::kPrimary));

  lv_style_set_bg_color(&gPressed, lv_color_hex(colors::kContainer));
  lv_style_set_text_color(&gPressed, lv_color_hex(colors::kOnContainer));

  lv_style_set_bg_color(&gKeycap, lv_color_hex(colors::kControlOff));
  lv_style_set_border_color(&gKeycap, lv_color_hex(colors::kControlBorder));
  lv_style_set_text_color(&gKeycap, lv_color_hex(colors::kTextPrimary));

  lv_style_set_bg_color(&gPrimaryBtn, lv_color_hex(colors::kPrimary));
  lv_style_set_text_color(&gPrimaryBtn, lv_color_hex(colors::kOnPrimary));

  lv_style_set_bg_color(&gContainerBtn, lv_color_hex(colors::kContainer));
  lv_style_set_text_color(&gContainerBtn, lv_color_hex(colors::kOnContainer));
}

bool readFileExact(File& f, uint8_t* dst, size_t expectedBytes) {
  if (!f || f.isDirectory()) return false;
  if (f.size() != expectedBytes) return false;
  size_t got = 0;
  while (got < expectedBytes) {
    const size_t chunk = (expectedBytes - got > 4096U) ? 4096U : (expectedBytes - got);
    const size_t n = f.read(dst + got, chunk);
    if (n == 0) return false;
    got += n;
  }
  return true;
}

}  // namespace

void Theme::init() {
  if (gInit) {
    return;
  }

  lv_style_init(&gScreen);
  lv_style_set_text_font(&gScreen, fontBody13());
  lv_style_set_pad_all(&gScreen, 0);
  lv_style_set_border_width(&gScreen, 0);
  lv_style_set_radius(&gScreen, 0);

  lv_style_init(&gGroupCard);
  lv_style_set_radius(&gGroupCard, 12);
  lv_style_set_pad_all(&gGroupCard, 0);

  lv_style_init(&gTile);
  lv_style_set_radius(&gTile, 16);
  lv_style_set_pad_top(&gTile, 8);
  lv_style_set_pad_bottom(&gTile, 8);
  lv_style_set_pad_left(&gTile, 9);
  lv_style_set_pad_right(&gTile, 9);

  lv_style_init(&gTileFocus);
  lv_style_set_border_width(&gTileFocus, 2);
  lv_style_set_border_opa(&gTileFocus, LV_OPA_COVER);
  lv_style_set_outline_width(&gTileFocus, 0);

  lv_style_init(&gRowFocus);
  lv_style_set_radius(&gRowFocus, 10);
  lv_style_set_border_width(&gRowFocus, 2);
  lv_style_set_border_opa(&gRowFocus, LV_OPA_COVER);
  lv_style_set_outline_width(&gRowFocus, 0);

  lv_style_init(&gPressed);
  lv_style_set_bg_opa(&gPressed, LV_OPA_COVER);

  lv_style_init(&gKeycap);
  lv_style_set_bg_opa(&gKeycap, LV_OPA_COVER);
  lv_style_set_radius(&gKeycap, 4);
  lv_style_set_border_width(&gKeycap, 1);
  lv_style_set_text_font(&gKeycap, fontKeycap9());
  lv_style_set_pad_left(&gKeycap, 3);
  lv_style_set_pad_right(&gKeycap, 3);
  lv_style_set_pad_top(&gKeycap, 1);
  lv_style_set_pad_bottom(&gKeycap, 1);

  lv_style_init(&gPrimaryBtn);
  lv_style_set_bg_opa(&gPrimaryBtn, LV_OPA_COVER);
  lv_style_set_text_font(&gPrimaryBtn, fontBody12());
  lv_style_set_radius(&gPrimaryBtn, LV_RADIUS_CIRCLE);
  lv_style_set_border_width(&gPrimaryBtn, 0);

  lv_style_init(&gContainerBtn);
  lv_style_set_bg_opa(&gContainerBtn, LV_OPA_COVER);
  lv_style_set_text_font(&gContainerBtn, fontBody12());
  lv_style_set_radius(&gContainerBtn, LV_RADIUS_CIRCLE);
  lv_style_set_border_width(&gContainerBtn, 0);

  syncPaletteColors(gCfg);
  syncStylesFromColors();
  gInit = true;
}

void Theme::loadFromNvs() {
  Preferences prefs;
  if (prefs.begin(kNvsNs, true)) {
    core::ThemeConfig raw{};
    if (prefs.isKey(kNvsThemeKey) &&
        prefs.getBytes(kNvsThemeKey, &raw, sizeof(raw)) == sizeof(raw)) {
      gCfg = core::sanitizeThemeConfig(raw);
    } else {
      gCfg = core::defaultThemeConfig();
    }
    prefs.end();
  }
  syncPaletteColors(gCfg);
  if (gInit) {
    syncStylesFromColors();
  }
}

void Theme::saveToNvs() {
  Preferences prefs;
  if (!prefs.begin(kNvsNs, false)) return;
  prefs.putBytes(kNvsThemeKey, &gCfg, sizeof(gCfg));
  prefs.end();
}

void Theme::applyConfig(const core::ThemeConfig& cfg, bool save) {
  gCfg = core::sanitizeThemeConfig(cfg);
  if (save) {
    saveToNvs();
  }
  syncPaletteColors(gCfg);
  if (gInit) {
    syncStylesFromColors();
  }
  ++gRev;
}

const core::ThemeConfig& Theme::config() { return gCfg; }
uint32_t Theme::revision() { return gRev; }

void Theme::releaseWallpaper() {
  gWallpaperLoaded = false;
  if (gWallpaperBuf != nullptr) {
    heap_caps_free(gWallpaperBuf);
    gWallpaperBuf = nullptr;
  }
  if (gInit) {
    syncStylesFromColors();
  }
}

bool Theme::reloadWallpaper(bsp::Bsp& bsp) {
  if (!gCfg.wallpaperEnabled) {
    releaseWallpaper();
    return false;
  }

  if (gWallpaperBuf == nullptr) {
    gWallpaperBuf = static_cast<uint8_t*>(
        heap_caps_malloc(kWallpaperBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (gWallpaperBuf == nullptr) {
      gWallpaperLoaded = false;
      return false;
    }
  }

  bool ok = false;
  // 1. Check MicroSD /wallpapers/<name>.rgb565 first when named & SD mounted
  if (bsp.storage().sdMounted() && gCfg.wallpaperName[0] != '\0' &&
      std::strcmp(gCfg.wallpaperName, "custom") != 0) {
    char sdPath[64];
    snprintf(sdPath, sizeof(sdPath), "/wallpapers/%s.rgb565", gCfg.wallpaperName);
    bsp::SpiGuard guard(bsp.spi(), 400);
    if (guard.acquired() && SD.exists(sdPath)) {
      File f = SD.open(sdPath, FILE_READ);
      ok = readFileExact(f, gWallpaperBuf, kWallpaperBytes);
      if (f) f.close();
    }
  }

  // 2. Fallback to LittleFS /ui/bg.rgb565 (uploaded via Web Console when no SD or custom)
  if (!ok && LittleFS.exists(kLfsWallpaperPath)) {
    File f = LittleFS.open(kLfsWallpaperPath, "r");
    ok = readFileExact(f, gWallpaperBuf, kWallpaperBytes);
    if (f) f.close();
  }

  // 3. Fallback: if SD has /wallpapers/custom.rgb565
  if (!ok && bsp.storage().sdMounted()) {
    bsp::SpiGuard guard(bsp.spi(), 400);
    if (guard.acquired() && SD.exists("/wallpapers/custom.rgb565")) {
      File f = SD.open("/wallpapers/custom.rgb565", FILE_READ);
      ok = readFileExact(f, gWallpaperBuf, kWallpaperBytes);
      if (f) f.close();
    }
  }

  if (!ok) {
    releaseWallpaper();
    return false;
  }

  gWallpaperDsc = lv_image_dsc_t{};
  gWallpaperDsc.header.magic = LV_IMAGE_HEADER_MAGIC;
  gWallpaperDsc.header.cf = LV_COLOR_FORMAT_RGB565;
  gWallpaperDsc.header.flags = 0;
  gWallpaperDsc.header.w = layout::kScreenW;
  gWallpaperDsc.header.h = layout::kScreenH;
  gWallpaperDsc.header.stride = layout::kScreenW * 2U;
  gWallpaperDsc.data_size = kWallpaperBytes;
  gWallpaperDsc.data = gWallpaperBuf;
  gWallpaperLoaded = true;
  if (gInit) {
    syncStylesFromColors();
  }
  return true;
}

bool Theme::hasWallpaperLoaded() { return gWallpaperLoaded && gWallpaperBuf != nullptr; }
const lv_image_dsc_t* Theme::wallpaperDsc() { return hasWallpaperLoaded() ? &gWallpaperDsc : nullptr; }

size_t Theme::listWallpapers(bsp::Bsp& bsp, char outNames[][32], size_t maxOut) {
  if (outNames == nullptr || maxOut == 0) return 0;
  size_t count = 0;

  if (bsp.storage().sdMounted()) {
    bsp::SpiGuard guard(bsp.spi(), 350);
    if (guard.acquired() && SD.exists("/wallpapers")) {
      File dir = SD.open("/wallpapers");
      if (dir && dir.isDirectory()) {
        File entry = dir.openNextFile();
        int lim = 32;
        while (entry && lim-- > 0 && count < maxOut) {
          if (!entry.isDirectory() && entry.size() == kWallpaperBytes) {
            const char* nm = entry.name();
            const char* slash = std::strrchr(nm, '/');
            if (slash != nullptr) nm = slash + 1;
            const size_t nlen = std::strlen(nm);
            if (nlen > 7 && std::strcmp(nm + nlen - 7, ".rgb565") == 0) {
              char slug[32]{};
              const size_t copy = (nlen - 7 < 31) ? (nlen - 7) : 31;
              std::memcpy(slug, nm, copy);
              slug[copy] = '\0';
              snprintf(outNames[count++], 32, "%s", slug);
            }
          }
          entry.close();
          entry = dir.openNextFile();
        }
      }
      if (dir) dir.close();
    }
  }

  if (LittleFS.exists(kLfsWallpaperPath) && count < maxOut) {
    bool dup = false;
    for (size_t i = 0; i < count; ++i) {
      if (std::strcmp(outNames[i], "custom") == 0) {
        dup = true;
        break;
      }
    }
    if (!dup) {
      snprintf(outNames[count++], 32, "custom");
    }
  }
  return count;
}

bool Theme::initialized() { return gInit; }
const lv_style_t* Theme::screenStyle() { return &gScreen; }
const lv_style_t* Theme::groupCardStyle() { return &gGroupCard; }
const lv_style_t* Theme::tileStyle() { return &gTile; }
const lv_style_t* Theme::tileFocusStyle() { return &gTileFocus; }
const lv_style_t* Theme::rowFocusStyle() { return &gRowFocus; }
const lv_style_t* Theme::pressedStyle() { return &gPressed; }
const lv_style_t* Theme::keycapStyle() { return &gKeycap; }
const lv_style_t* Theme::primaryBtnStyle() { return &gPrimaryBtn; }
const lv_style_t* Theme::containerBtnStyle() { return &gContainerBtn; }

}  // namespace lily::ui
