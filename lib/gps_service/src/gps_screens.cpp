#if !defined(LILYOS_HEADLESS)
#include "lily/gps/gps_screens.hpp"

#include <Arduino.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <esp_heap_caps.h>
#include "lily/ui/components.hpp"
#include "lily/ui/icons.hpp"
#include "lily/ui/theme.hpp"

namespace lily::gps {

namespace {

GpsService* gGpsSvc = nullptr;
MapNodeProviderFn gMapNodeProvider = nullptr;
void* gMapNodeProviderCtx = nullptr;

// Sky plot geometry (matches 06_gps.html 1:1)
constexpr int32_t kPlotSize = 144;
constexpr int32_t kPlotCx = 72;
constexpr int32_t kPlotCy = 72;
constexpr int32_t kPlotR = 56;
constexpr int32_t kPlotR30 = 37;
constexpr int32_t kPlotR60 = 19;

// Constellation colors (matches 06_gps.html 1:1)
constexpr uint32_t kColGps = 0x8CC2FFU;
constexpr uint32_t kColGalileo = 0xB9B2FFU;
constexpr uint32_t kColGlonass = 0xFFB870U;
constexpr uint32_t kColBeiDou = 0xFF9EC0U;

// 7x7 alpha masks for the 2x2 constellation legend shapes (circle, square, triangle, diamond)
static const uint8_t kMaskCircle7x7[49] = {
    0x00, 0x60, 0xE0, 0xFF, 0xE0, 0x60, 0x00,  //
    0x60, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x60,  //
    0xE0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xE0,  //
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,  //
    0xE0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xE0,  //
    0x60, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x60,  //
    0x00, 0x60, 0xE0, 0xFF, 0xE0, 0x60, 0x00,  //
};

static const uint8_t kMaskSquare7x7[49] = {
    0x60, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x60,  //
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,  //
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,  //
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,  //
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,  //
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,  //
    0x60, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x60,  //
};

static const uint8_t kMaskTriangle7x7[49] = {
    0x00, 0x00, 0x00, 0xFF, 0x00, 0x00, 0x00,  //
    0x00, 0x00, 0x90, 0xFF, 0x90, 0x00, 0x00,  //
    0x00, 0x00, 0xFF, 0xFF, 0xFF, 0x00, 0x00,  //
    0x00, 0x90, 0xFF, 0xFF, 0xFF, 0x90, 0x00,  //
    0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00,  //
    0x90, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x90,  //
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,  //
};

static const uint8_t kMaskDiamond7x7[49] = {
    0x00, 0x00, 0x00, 0xFF, 0x00, 0x00, 0x00,  //
    0x00, 0x00, 0xFF, 0xFF, 0xFF, 0x00, 0x00,  //
    0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00,  //
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,  //
    0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00,  //
    0x00, 0x00, 0xFF, 0xFF, 0xFF, 0x00, 0x00,  //
    0x00, 0x00, 0x00, 0xFF, 0x00, 0x00, 0x00,  //
};

static const lv_image_dsc_t kIconCircle7 = {
    .header = {.magic = LV_IMAGE_HEADER_MAGIC,
               .cf = LV_COLOR_FORMAT_A8,
               .flags = 0,
               .w = 7,
               .h = 7,
               .stride = 7,
               .reserved_2 = 0},
    .data_size = sizeof(kMaskCircle7x7),
    .data = kMaskCircle7x7,
    .reserved = nullptr,
    .reserved_2 = nullptr,
};

static const lv_image_dsc_t kIconSquare7 = {
    .header = {.magic = LV_IMAGE_HEADER_MAGIC,
               .cf = LV_COLOR_FORMAT_A8,
               .flags = 0,
               .w = 7,
               .h = 7,
               .stride = 7,
               .reserved_2 = 0},
    .data_size = sizeof(kMaskSquare7x7),
    .data = kMaskSquare7x7,
    .reserved = nullptr,
    .reserved_2 = nullptr,
};

static const lv_image_dsc_t kIconTriangle7 = {
    .header = {.magic = LV_IMAGE_HEADER_MAGIC,
               .cf = LV_COLOR_FORMAT_A8,
               .flags = 0,
               .w = 7,
               .h = 7,
               .stride = 7,
               .reserved_2 = 0},
    .data_size = sizeof(kMaskTriangle7x7),
    .data = kMaskTriangle7x7,
    .reserved = nullptr,
    .reserved_2 = nullptr,
};

static const lv_image_dsc_t kIconDiamond7 = {
    .header = {.magic = LV_IMAGE_HEADER_MAGIC,
               .cf = LV_COLOR_FORMAT_A8,
               .flags = 0,
               .w = 7,
               .h = 7,
               .stride = 7,
               .reserved_2 = 0},
    .data_size = sizeof(kMaskDiamond7x7),
    .data = kMaskDiamond7x7,
    .reserved = nullptr,
    .reserved_2 = nullptr,
};

void clearChrome(lv_obj_t* obj) {
  lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(obj, 0, 0);
  lv_obj_set_style_pad_all(obj, 0, 0);
  lv_obj_set_style_radius(obj, 0, 0);
  lv_obj_set_scrollable(obj, false);
}

void goBack(void* ctx) {
  static_cast<ui::ScreenManager*>(ctx)->pop();
}

lv_obj_t* createScrollBody(lv_obj_t* parent) {
  lv_obj_t* body = lv_obj_create(parent);
  clearChrome(body);
  lv_obj_set_width(body, ui::layout::kScreenW);
  lv_obj_set_flex_grow(body, 1);
  lv_obj_set_scrollable(body, true);
  lv_obj_set_scrollbar_mode(body, LV_SCROLLBAR_MODE_AUTO);
  lv_obj_set_style_pad_left(body, ui::layout::kMargin, 0);
  lv_obj_set_style_pad_right(body, ui::layout::kMargin, 0);
  lv_obj_set_style_pad_top(body, 2, 0);
  lv_obj_set_style_pad_bottom(body, 14, 0);
  lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(body, 6, 0);
  return body;
}

// ---------- Fast RGB565 Sky Plot rasterizer (zero heap/LVGL layer overhead) ----------

inline uint16_t rgb565(uint32_t hex) {
  return lv_color_to_u16(lv_color_hex(hex));
}

inline void putPx(uint16_t* buf, int32_t x, int32_t y, uint16_t col) {
  if (x >= 0 && x < kPlotSize && y >= 0 && y < kPlotSize) {
    buf[y * kPlotSize + x] = col;
  }
}

void drawHLine(uint16_t* buf, int32_t x0, int32_t x1, int32_t y, uint16_t col) {
  if (y < 0 || y >= kPlotSize) return;
  if (x0 > x1) {
    const int32_t t = x0;
    x0 = x1;
    x1 = t;
  }
  if (x0 < 0) x0 = 0;
  if (x1 >= kPlotSize) x1 = kPlotSize - 1;
  uint16_t* row = buf + y * kPlotSize;
  for (int32_t x = x0; x <= x1; ++x) {
    row[x] = col;
  }
}

void drawVLine(uint16_t* buf, int32_t x, int32_t y0, int32_t y1, uint16_t col) {
  if (x < 0 || x >= kPlotSize) return;
  if (y0 > y1) {
    const int32_t t = y0;
    y0 = y1;
    y1 = t;
  }
  if (y0 < 0) y0 = 0;
  if (y1 >= kPlotSize) y1 = kPlotSize - 1;
  for (int32_t y = y0; y <= y1; ++y) {
    buf[y * kPlotSize + x] = col;
  }
}

void drawLine(uint16_t* buf, int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint16_t col) {
  const int32_t dx = std::abs(x1 - x0);
  const int32_t sx = x0 < x1 ? 1 : -1;
  const int32_t dy = -std::abs(y1 - y0);
  const int32_t sy = y0 < y1 ? 1 : -1;
  int32_t err = dx + dy;
  while (true) {
    putPx(buf, x0, y0, col);
    if (x0 == x1 && y0 == y1) break;
    const int32_t e2 = 2 * err;
    if (e2 >= dy) {
      err += dy;
      x0 += sx;
    }
    if (e2 <= dx) {
      err += dx;
      y0 += sy;
    }
  }
}

void fillCircle(uint16_t* buf, int32_t cx, int32_t cy, int32_t r, uint16_t col) {
  const int32_t r2 = r * r;
  for (int32_t dy = -r; dy <= r; ++dy) {
    const int32_t span = static_cast<int32_t>(std::sqrt(static_cast<double>(r2 - dy * dy)));
    drawHLine(buf, cx - span, cx + span, cy + dy, col);
  }
}

void strokeCircle(uint16_t* buf, int32_t cx, int32_t cy, int32_t r, uint16_t col) {
  int32_t x = r;
  int32_t y = 0;
  int32_t err = 1 - x;
  while (x >= y) {
    putPx(buf, cx + x, cy + y, col);
    putPx(buf, cx + y, cy + x, col);
    putPx(buf, cx - y, cy + x, col);
    putPx(buf, cx - x, cy + y, col);
    putPx(buf, cx - x, cy - y, col);
    putPx(buf, cx - y, cy - x, col);
    putPx(buf, cx + y, cy - x, col);
    putPx(buf, cx + x, cy - y, col);
    ++y;
    if (err < 0) {
      err += 2 * y + 1;
    } else {
      --x;
      err += 2 * (y - x + 1);
    }
  }
}

void drawSatMarker(uint16_t* buf,
                   core::GnssConstellation cons,
                   int32_t x,
                   int32_t y,
                   bool usedInFix) {
  switch (cons) {
    case core::GnssConstellation::Gps: {
      const uint16_t col = rgb565(kColGps);
      if (usedInFix) {
        fillCircle(buf, x, y, 4, col);
      } else {
        strokeCircle(buf, x, y, 4, col);
        strokeCircle(buf, x, y, 3, col);
      }
      break;
    }
    case core::GnssConstellation::Galileo: {
      const uint16_t col = rgb565(kColGalileo);
      if (usedInFix) {
        for (int32_t dy = -3; dy <= 3; ++dy) {
          const int32_t inset = (dy == -3 || dy == 3) ? 1 : 0;
          drawHLine(buf, x - 3 + inset, x + 3 - inset, y + dy, col);
        }
      } else {
        drawHLine(buf, x - 3, x + 3, y - 3, col);
        drawHLine(buf, x - 3, x + 3, y + 3, col);
        drawVLine(buf, x - 3, y - 3, y + 3, col);
        drawVLine(buf, x + 3, y - 3, y + 3, col);
        drawHLine(buf, x - 2, x + 2, y - 2, col);
        drawHLine(buf, x - 2, x + 2, y + 2, col);
      }
      break;
    }
    case core::GnssConstellation::Glonass: {
      const uint16_t col = rgb565(kColGlonass);
      // Upward triangle centered around (x, y)
      const int32_t topY = y - 4;
      const int32_t botY = y + 3;
      if (usedInFix) {
        for (int32_t dy = 0; dy <= (botY - topY); ++dy) {
          const int32_t halfW = (dy * 4) / (botY - topY);
          drawHLine(buf, x - halfW, x + halfW, topY + dy, col);
        }
      } else {
        drawLine(buf, x, topY, x + 4, botY, col);
        drawLine(buf, x, topY, x - 4, botY, col);
        drawHLine(buf, x - 4, x + 4, botY, col);
        drawLine(buf, x, topY + 1, x + 3, botY - 1, col);
        drawLine(buf, x, topY + 1, x - 3, botY - 1, col);
      }
      break;
    }
    case core::GnssConstellation::BeiDou: {
      const uint16_t col = rgb565(kColBeiDou);
      if (usedInFix) {
        for (int32_t dy = -4; dy <= 4; ++dy) {
          const int32_t halfW = 4 - std::abs(dy);
          drawHLine(buf, x - halfW, x + halfW, y + dy, col);
        }
      } else {
        drawLine(buf, x, y - 4, x + 4, y, col);
        drawLine(buf, x + 4, y, x, y + 4, col);
        drawLine(buf, x, y + 4, x - 4, y, col);
        drawLine(buf, x - 4, y, x, y - 4, col);
        drawLine(buf, x, y - 3, x + 3, y, col);
        drawLine(buf, x + 3, y, x, y + 3, col);
        drawLine(buf, x, y + 3, x - 3, y, col);
        drawLine(buf, x - 3, y, x, y - 3, col);
      }
      break;
    }
  }
}

void renderSkyPlotBitmap(uint16_t* buf, const core::GpsSnapshot& snap, bool enabled) {
  if (buf == nullptr) return;
  const uint16_t cGround = rgb565(ui::colors::kGround);
  const uint16_t cDisk = rgb565(ui::colors::kGroup);
  const uint16_t cRing = rgb565(0x2B3539U);
  const uint16_t cCross = rgb565(0x222B2FU);

  const size_t totalPx = static_cast<size_t>(kPlotSize) * static_cast<size_t>(kPlotSize);
  for (size_t i = 0; i < totalPx; ++i) {
    buf[i] = cGround;
  }

  fillCircle(buf, kPlotCx, kPlotCy, kPlotR, cDisk);
  drawVLine(buf, kPlotCx, kPlotCy - kPlotR, kPlotCy + kPlotR, cCross);
  drawHLine(buf, kPlotCx - kPlotR, kPlotCx + kPlotR, kPlotCy, cCross);
  strokeCircle(buf, kPlotCx, kPlotCy, kPlotR, cRing);
  strokeCircle(buf, kPlotCx, kPlotCy, kPlotR30, cRing);
  strokeCircle(buf, kPlotCx, kPlotCy, kPlotR60, cRing);

  if (!enabled) return;

  // Draw tracked-only satellites first (hollow), then used-in-fix satellites on top (filled)
  for (int pass = 0; pass < 2; ++pass) {
    const bool wantUsed = (pass == 1);
    for (uint8_t i = 0; i < snap.satCount; ++i) {
      const auto& s = snap.sats[i];
      if (s.usedInFix != wantUsed) continue;
      int32_t sx = kPlotCx;
      int32_t sy = kPlotCy;
      core::gnss::projectSkyPlot(s.elevationDeg, s.azimuthDeg, kPlotCx, kPlotCy, kPlotR - 2, sx,
                                 sy);
      drawSatMarker(buf, s.constellation, sx, sy, s.usedInFix);
    }
  }
}

// ============================================================
// 1. GpsScreen (Matches 06_gps.html 1:1)
// ============================================================

class GpsScreen final : public ui::IScreen {
 public:
  explicit GpsScreen(GpsService& gps) : gps_(gps) {}
  ~GpsScreen() override { freeCanvasBuffer(); }

  core::ScreenId id() const override { return core::ScreenId::Gps; }
  const char* title() const override { return "GPS"; }

  void onCreate(lv_obj_t* root, lv_group_t* group, ui::ScreenManager& mgr) override {
    mgr_ = &mgr;
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(root, 0, 0);

    // Header: Back + "GPS" + fix status pill + gear button
    auto hdr = ui::createAppHeader(root, "GPS", false, goBack, &mgr, group);
    lv_obj_set_style_pad_column(hdr.rightSlot, 6, 0);

    fixPill_ = lv_obj_create(hdr.rightSlot);
    clearChrome(fixPill_);
    lv_obj_set_size(fixPill_, LV_SIZE_CONTENT, 22);
    lv_obj_set_style_radius(fixPill_, 11, 0);
    lv_obj_set_style_bg_opa(fixPill_, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_left(fixPill_, 7, 0);
    lv_obj_set_style_pad_right(fixPill_, 9, 0);
    lv_obj_set_flex_flow(fixPill_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(fixPill_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(fixPill_, 5, 0);

    fixDot_ = lv_obj_create(fixPill_);
    clearChrome(fixDot_);
    lv_obj_set_size(fixDot_, 6, 6);
    lv_obj_set_style_radius(fixDot_, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(fixDot_, LV_OPA_COVER, 0);

    fixLbl_ = lv_label_create(fixPill_);
    lv_obj_set_style_text_font(fixLbl_, ui::Theme::fontLabel10(), 0);

    // Compact "Map" pill button (opens full-screen offline map; shortcut key [M])
    lv_obj_t* mapBtn = lv_button_create(hdr.rightSlot);
    clearChrome(mapBtn);
    lv_obj_set_size(mapBtn, LV_SIZE_CONTENT, 22);
    lv_obj_set_style_radius(mapBtn, 11, 0);
    lv_obj_set_style_bg_color(mapBtn, lv_color_hex(ui::colors::kContainer), 0);
    lv_obj_set_style_bg_opa(mapBtn, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_left(mapBtn, 8, 0);
    lv_obj_set_style_pad_right(mapBtn, 8, 0);
    lv_obj_set_flex_flow(mapBtn, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(mapBtn, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_style(mapBtn, ui::Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
    lv_obj_add_style(mapBtn, ui::Theme::pressedStyle(), LV_STATE_PRESSED);
    lv_obj_t* mapLbl = lv_label_create(mapBtn);
    lv_label_set_text(mapLbl, "Map");
    lv_obj_set_style_text_font(mapLbl, ui::Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(mapLbl, lv_color_hex(ui::colors::kOnContainer), 0);
    lv_obj_set_event_bubble(mapLbl, true);
    lv_obj_add_event_cb(
        mapBtn,
        [](lv_event_t* e) {
          static_cast<ui::ScreenManager*>(lv_event_get_user_data(e))
              ->push(core::ScreenId::GpsMap);
        },
        LV_EVENT_CLICKED, &mgr);
    if (group != nullptr) {
      lv_group_add_obj(group, mapBtn);
    }

    lv_obj_t* gearBtn = lv_button_create(hdr.rightSlot);
    clearChrome(gearBtn);
    lv_obj_set_size(gearBtn, 24, 24);
    lv_obj_set_style_radius(gearBtn, 12, 0);
    lv_obj_set_style_bg_color(gearBtn, lv_color_hex(ui::colors::kTile), 0);
    lv_obj_set_style_bg_opa(gearBtn, LV_OPA_COVER, 0);
    lv_obj_add_style(gearBtn, ui::Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
    lv_obj_add_style(gearBtn, ui::Theme::pressedStyle(), LV_STATE_PRESSED);
    lv_obj_t* gearIc =
        ui::createTintedIcon(gearBtn, &lily_icon_settings, ui::colors::kTextPrimary);
    lv_obj_center(gearIc);
    lv_obj_set_event_bubble(gearIc, true);
    lv_obj_add_event_cb(
        gearBtn,
        [](lv_event_t* e) {
          static_cast<ui::ScreenManager*>(lv_event_get_user_data(e))
              ->push(core::ScreenId::GpsSettings);
        },
        LV_EVENT_CLICKED, &mgr);
    if (group != nullptr) {
      lv_group_add_obj(group, gearBtn);
    }

    // Two-column main content (left: 144px Sky Plot + legend, right: telemetry card + Send button)
    lv_obj_t* content = lv_obj_create(root);
    clearChrome(content);
    lv_obj_set_width(content, ui::layout::kScreenW);
    lv_obj_set_flex_grow(content, 1);
    lv_obj_set_style_pad_left(content, 10, 0);
    lv_obj_set_style_pad_right(content, 10, 0);
    lv_obj_set_style_pad_top(content, 2, 0);
    lv_obj_set_flex_flow(content, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(content, 6, 0);

    // Left column (144px)
    lv_obj_t* leftCol = lv_obj_create(content);
    clearChrome(leftCol);
    lv_obj_set_size(leftCol, kPlotSize, 182);
    lv_obj_set_flex_flow(leftCol, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(leftCol, 2, 0);

    lv_obj_t* plotBox = lv_obj_create(leftCol);
    clearChrome(plotBox);
    lv_obj_set_size(plotBox, kPlotSize, kPlotSize);

    const size_t bufBytes =
        static_cast<size_t>(kPlotSize) * static_cast<size_t>(kPlotSize) * sizeof(uint16_t);
    canvasBuf_ = static_cast<uint16_t*>(
        heap_caps_malloc(bufBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (canvasBuf_ == nullptr) {
      canvasBuf_ = static_cast<uint16_t*>(heap_caps_malloc(bufBytes, MALLOC_CAP_8BIT));
    }
    if (canvasBuf_ != nullptr) {
      canvas_ = lv_canvas_create(plotBox);
      lv_obj_set_pos(canvas_, 0, 0);
      lv_canvas_set_buffer(canvas_, canvasBuf_, kPlotSize, kPlotSize, LV_COLOR_FORMAT_RGB565);
    }

    // Cardinal compass labels overlaid on plotBox
    addCompassLabel(plotBox, "N", ui::colors::kPrimary, LV_ALIGN_TOP_MID, 0, 1);
    addCompassLabel(plotBox, "E", ui::colors::kTextSecondary, LV_ALIGN_RIGHT_MID, -2, 0);
    addCompassLabel(plotBox, "S", ui::colors::kTextSecondary, LV_ALIGN_BOTTOM_MID, 0, -1);
    addCompassLabel(plotBox, "W", ui::colors::kTextSecondary, LV_ALIGN_LEFT_MID, 1, 0);

    // 2x2 Constellation legend (matches 06_gps.html)
    lv_obj_t* legend = lv_obj_create(leftCol);
    clearChrome(legend);
    lv_obj_set_size(legend, kPlotSize, 32);
    lv_obj_set_flex_flow(legend, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(legend, 2, 0);

    lv_obj_t* legRow0 = lv_obj_create(legend);
    clearChrome(legRow0);
    lv_obj_set_size(legRow0, kPlotSize, 14);
    lv_obj_set_flex_flow(legRow0, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(legRow0, 4, 0);

    lv_obj_t* legRow1 = lv_obj_create(legend);
    clearChrome(legRow1);
    lv_obj_set_size(legRow1, kPlotSize, 14);
    lv_obj_set_flex_flow(legRow1, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(legRow1, 4, 0);

    legendLbls_[0] = addLegendItem(legRow0, &kIconCircle7, kColGps, "GPS 0");
    legendLbls_[1] = addLegendItem(legRow0, &kIconSquare7, kColGalileo, "Galileo 0");
    legendLbls_[2] = addLegendItem(legRow1, &kIconTriangle7, kColGlonass, "GLONASS 0");
    legendLbls_[3] = addLegendItem(legRow1, &kIconDiamond7, kColBeiDou, "BeiDou 0");

    // Right column (flex-grow 1 = 150px)
    lv_obj_t* rightCol = lv_obj_create(content);
    clearChrome(rightCol);
    lv_obj_set_height(rightCol, 182);
    lv_obj_set_flex_grow(rightCol, 1);
    lv_obj_set_flex_flow(rightCol, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(rightCol, 6, 0);

    // Telemetry card (height: 140px, 6 rows x 22px, radius 14, #151B1E)
    lv_obj_t* card = lv_obj_create(rightCol);
    clearChrome(card);
    lv_obj_set_size(card, LV_PCT(100), 140);
    lv_obj_set_style_radius(card, 14, 0);
    lv_obj_set_style_bg_color(card, lv_color_hex(ui::colors::kGroup), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_top(card, 4, 0);
    lv_obj_set_style_pad_bottom(card, 4, 0);
    lv_obj_set_style_pad_left(card, 8, 0);
    lv_obj_set_style_pad_right(card, 8, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(card, 0, 0);

    static constexpr const char* kRowKeys[6] = {
        "Latitude", "Longitude", "Altitude", "Accuracy", "HDOP", "UTC",
    };
    for (int i = 0; i < 6; ++i) {
      if (i > 0) {
        lv_obj_t* div = lv_obj_create(card);
        clearChrome(div);
        lv_obj_set_size(div, LV_PCT(100), 1);
        lv_obj_set_style_bg_color(div, lv_color_hex(0x222B2FU), 0);
        lv_obj_set_style_bg_opa(div, LV_OPA_COVER, 0);
      }
      lv_obj_t* row = lv_obj_create(card);
      clearChrome(row);
      lv_obj_set_size(row, LV_PCT(100), 21);
      lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
      lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                            LV_FLEX_ALIGN_CENTER);

      lv_obj_t* kLbl = lv_label_create(row);
      lv_label_set_text(kLbl, kRowKeys[i]);
      lv_obj_set_style_text_font(kLbl, ui::Theme::fontLabel10(), 0);
      lv_obj_set_style_text_color(kLbl, lv_color_hex(ui::colors::kTextSecondary), 0);

      valLbls_[i] = lv_label_create(row);
      lv_label_set_text(valLbls_[i], "—");
      lv_obj_set_style_text_font(valLbls_[i], ui::Theme::fontBody12(), 0);
      lv_obj_set_style_text_color(valLbls_[i], lv_color_hex(ui::colors::kTextPrimary), 0);
    }

    // Green "Send position [P]" pill (matches 06_gps.html 1:1)
    sendBtn_ = lv_button_create(rightCol);
    clearChrome(sendBtn_);
    lv_obj_set_size(sendBtn_, LV_PCT(100), 30);
    lv_obj_set_style_radius(sendBtn_, 15, 0);
    lv_obj_set_style_bg_color(sendBtn_, lv_color_hex(ui::colors::kGpsBg), 0);
    lv_obj_set_style_bg_opa(sendBtn_, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_left(sendBtn_, 8, 0);
    lv_obj_set_style_pad_right(sendBtn_, 6, 0);
    lv_obj_set_flex_flow(sendBtn_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(sendBtn_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(sendBtn_, 5, 0);
    lv_obj_add_style(sendBtn_, ui::Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
    lv_obj_add_style(sendBtn_, ui::Theme::pressedStyle(), LV_STATE_PRESSED);
    lv_obj_add_event_cb(sendBtn_, onSendClick, LV_EVENT_CLICKED, this);

    lv_obj_t* sendIc =
        ui::createTintedIcon(sendBtn_, &lily_icon_nav_arrow, ui::colors::kGpsFg);
    lv_obj_set_event_bubble(sendIc, true);

    lv_obj_t* sendLbl = lv_label_create(sendBtn_);
    lv_label_set_text(sendLbl, "Send position");
    lv_obj_set_style_text_font(sendLbl, ui::Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(sendLbl, lv_color_hex(ui::colors::kGpsFg), 0);
    lv_obj_set_event_bubble(sendLbl, true);

    // Matching green keycap [P]
    lv_obj_t* cap = lv_obj_create(sendBtn_);
    clearChrome(cap);
    lv_obj_set_size(cap, 15, 15);
    lv_obj_set_style_radius(cap, 4, 0);
    lv_obj_set_style_bg_color(cap, lv_color_hex(0x164D2AU), 0);
    lv_obj_set_style_bg_opa(cap, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(cap, lv_color_hex(0x2F6B45U), 0);
    lv_obj_set_style_border_width(cap, 1, 0);
    lv_obj_set_event_bubble(cap, true);
    lv_obj_t* capLbl = lv_label_create(cap);
    lv_label_set_text(capLbl, "P");
    lv_obj_set_style_text_font(capLbl, ui::Theme::fontKeycap9(), 0);
    lv_obj_set_style_text_color(capLbl, lv_color_hex(0xD2F7DDU), 0);
    lv_obj_center(capLbl);
    lv_obj_set_event_bubble(capLbl, true);

    if (group != nullptr) {
      lv_group_add_obj(group, sendBtn_);
      lv_group_focus_obj(sendBtn_);
    }

    lastRev_ = 0;
    lastRedrawMs_ = 0;
  }

  void onShow(ui::ScreenManager& mgr) override {
    mgr_ = &mgr;
    refreshUi(millis(), true);
  }

  void onTick(uint32_t nowMs, ui::ScreenManager& mgr) override {
    mgr_ = &mgr;
    refreshUi(nowMs, false);
  }

  void onDestroy() override { freeCanvasBuffer(); }

  bool onShortcutKey(char ch, ui::ScreenManager& mgr) override {
    if (ch == 'p' || ch == 'P') {
      mgr_ = &mgr;
      triggerPositionBroadcast();
      return true;
    }
    if (ch == 'm' || ch == 'M') {
      mgr.push(core::ScreenId::GpsMap);
      return true;
    }
    return false;
  }

 private:
  void freeCanvasBuffer() {
    if (canvasBuf_ != nullptr) {
      heap_caps_free(canvasBuf_);
      canvasBuf_ = nullptr;
    }
    canvas_ = nullptr;
  }

  static void addCompassLabel(lv_obj_t* parent,
                              const char* text,
                              uint32_t colHex,
                              lv_align_t align,
                              int32_t dx,
                              int32_t dy) {
    lv_obj_t* lbl = lv_label_create(parent);
    lv_label_set_text(lbl, text);
    lv_obj_set_style_text_font(lbl, ui::Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(colHex), 0);
    lv_obj_align(lbl, align, dx, dy);
  }

  static lv_obj_t* addLegendItem(lv_obj_t* row,
                                 const lv_image_dsc_t* shapeIcon,
                                 uint32_t colHex,
                                 const char* initialText) {
    lv_obj_t* item = lv_obj_create(row);
    clearChrome(item);
    lv_obj_set_height(item, 14);
    lv_obj_set_flex_grow(item, 1);
    lv_obj_set_flex_flow(item, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(item, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(item, 3, 0);

    ui::createTintedIcon(item, shapeIcon, colHex);

    lv_obj_t* lbl = lv_label_create(item);
    lv_label_set_text(lbl, initialText);
    lv_obj_set_style_text_font(lbl, ui::Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(ui::colors::kTextSecondary), 0);
    return lbl;
  }

  void refreshUi(uint32_t nowMs, bool force) {
    const uint32_t rev = gps_.revision();
    if (!force && rev == lastRev_) return;
    if (!force && (nowMs - lastRedrawMs_) < 500U) return;

    lastRev_ = rev;
    lastRedrawMs_ = nowMs;

    const auto& cfg = gps_.config();
    const auto& snap = gps_.snapshot();

    // Update fix pill
    char buf[32];
    if (!cfg.enabled) {
      lv_obj_set_style_bg_color(fixPill_, lv_color_hex(ui::colors::kTrack), 0);
      lv_obj_set_style_bg_color(fixDot_, lv_color_hex(ui::colors::kTextMuted), 0);
      lv_obj_set_style_text_color(fixLbl_, lv_color_hex(ui::colors::kTextSecondary), 0);
      lv_label_set_text(fixLbl_, "GPS Off");
    } else if (snap.hasFix) {
      lv_obj_set_style_bg_color(fixPill_, lv_color_hex(ui::colors::kGpsBg), 0);
      lv_obj_set_style_bg_color(fixDot_, lv_color_hex(ui::colors::kGpsFix), 0);
      lv_obj_set_style_text_color(fixLbl_, lv_color_hex(ui::colors::kGpsFg), 0);
      const uint8_t inView = snap.satCount >= snap.satsUsed ? snap.satCount : snap.satsUsed;
      snprintf(buf, sizeof(buf), "%s · %u/%u",
               snap.fixMode == core::GpsFixMode::Fix2D ? "2D fix" : "3D fix",
               static_cast<unsigned>(snap.satsUsed), static_cast<unsigned>(inView));
      lv_label_set_text(fixLbl_, buf);
    } else {
      lv_obj_set_style_bg_color(fixPill_, lv_color_hex(ui::colors::kTxBg), 0);
      lv_obj_set_style_bg_color(fixDot_, lv_color_hex(ui::colors::kTx), 0);
      lv_obj_set_style_text_color(fixLbl_, lv_color_hex(ui::colors::kTxFg), 0);
      if (snap.satCount > 0) {
        snprintf(buf, sizeof(buf), "No fix · 0/%u", static_cast<unsigned>(snap.satCount));
        lv_label_set_text(fixLbl_, buf);
      } else {
        lv_label_set_text(fixLbl_, gps_.isDetected() ? "Searching" : "No GNSS");
      }
    }

    // Re-render Sky Plot bitmap into PSRAM canvas
    if (canvasBuf_ != nullptr && canvas_ != nullptr) {
      renderSkyPlotBitmap(canvasBuf_, snap, cfg.enabled);
      lv_obj_invalidate(canvas_);
    }

    // Update 2x2 legend counts (used counts when locked, in-view counts while acquiring)
    static constexpr core::GnssConstellation kCons[4] = {
        core::GnssConstellation::Gps,
        core::GnssConstellation::Galileo,
        core::GnssConstellation::Glonass,
        core::GnssConstellation::BeiDou,
    };
    static constexpr const char* kConsNames[4] = {"GPS", "Galileo", "GLONASS", "BeiDou"};
    for (int i = 0; i < 4; ++i) {
      const uint8_t count =
          !cfg.enabled ? 0U : (snap.hasFix ? snap.countUsed(kCons[i]) : snap.countInView(kCons[i]));
      snprintf(buf, sizeof(buf), "%s %u", kConsNames[i], static_cast<unsigned>(count));
      lv_label_set_text(legendLbls_[i], buf);
    }

    // Update 6 telemetry rows
    const lv_font_t* coordFont = (cfg.coordFormat == core::CoordFormat::Dms)
                                     ? ui::Theme::fontLabel10()
                                     : ui::Theme::fontBody12();
    lv_obj_set_style_text_font(valLbls_[0], coordFont, 0);
    lv_obj_set_style_text_font(valLbls_[1], coordFont, 0);

    if (cfg.enabled && snap.hasFix) {
      core::gnss::formatCoordinate(snap.latE7, true, cfg.coordFormat, buf, sizeof(buf));
      lv_label_set_text(valLbls_[0], buf);
      core::gnss::formatCoordinate(snap.lonE7, false, cfg.coordFormat, buf, sizeof(buf));
      lv_label_set_text(valLbls_[1], buf);
      core::gnss::formatAltitude(snap.altitudeM, cfg.imperialUnits, buf, sizeof(buf));
      lv_label_set_text(valLbls_[2], buf);
      core::gnss::formatAccuracy(snap.estimatedAccuracyM(), cfg.imperialUnits, buf, sizeof(buf));
      lv_label_set_text(valLbls_[3], buf);
    } else {
      lv_label_set_text(valLbls_[0], "—");
      lv_label_set_text(valLbls_[1], "—");
      lv_label_set_text(valLbls_[2], "—");
      lv_label_set_text(valLbls_[3], "—");
    }

    if (cfg.enabled && snap.hdop < 50.0f) {
      snprintf(buf, sizeof(buf), "%.1f", static_cast<double>(snap.hdop));
      lv_label_set_text(valLbls_[4], buf);
    } else {
      lv_label_set_text(valLbls_[4], "—");
    }

    if (cfg.enabled && snap.hasTime) {
      snprintf(buf, sizeof(buf), "%02u:%02u:%02u", static_cast<unsigned>(snap.utcHour),
               static_cast<unsigned>(snap.utcMin), static_cast<unsigned>(snap.utcSec));
      lv_label_set_text(valLbls_[5], buf);
    } else {
      lv_label_set_text(valLbls_[5], "—");
    }
  }

  void triggerPositionBroadcast() {
    if (mgr_ == nullptr) return;
    const auto err = gps_.broadcastPositionNow();
    switch (err) {
      case core::Error::Ok:
        mgr_->showToast("Position broadcast sent", ui::ToastTone::Success, 2200);
        break;
      case core::Error::NotFound:
        mgr_->showToast("Waiting for GPS fix", ui::ToastTone::Warn, 2200);
        break;
      case core::Error::Blocked:
        mgr_->showToast("TX blocked (listen only / radio off)", ui::ToastTone::Warn, 2400);
        break;
      default:
        mgr_->showToast("Position TX failed", ui::ToastTone::Alert, 2200);
        break;
    }
  }

  static void onSendClick(lv_event_t* e) {
    auto* self = static_cast<GpsScreen*>(lv_event_get_user_data(e));
    if (self != nullptr) {
      self->triggerPositionBroadcast();
    }
  }

  GpsService& gps_;
  ui::ScreenManager* mgr_ = nullptr;
  uint16_t* canvasBuf_ = nullptr;
  lv_obj_t* canvas_ = nullptr;
  lv_obj_t* fixPill_ = nullptr;
  lv_obj_t* fixDot_ = nullptr;
  lv_obj_t* fixLbl_ = nullptr;
  lv_obj_t* legendLbls_[4]{};
  lv_obj_t* valLbls_[6]{};
  lv_obj_t* sendBtn_ = nullptr;
  uint32_t lastRev_ = 0;
  uint32_t lastRedrawMs_ = 0;
};

// ============================================================
// 2. GpsSettingsScreen (Matches 07_gps_settings.html 1:1)
// ============================================================

class GpsSettingsScreen final : public ui::IScreen {
 public:
  explicit GpsSettingsScreen(GpsService& gps) : gps_(gps) {}

  core::ScreenId id() const override { return core::ScreenId::GpsSettings; }
  const char* title() const override { return "GPS settings"; }

  void onCreate(lv_obj_t* root, lv_group_t* group, ui::ScreenManager& mgr) override {
    mgr_ = &mgr;
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(root, 0, 0);
    ui::createAppHeader(root, "GPS settings", false, goBack, &mgr, group);

    lv_obj_t* body = createScrollBody(root);
    const auto& cfg = gps_.config();

    // -------- Section 1: Receiver --------
    ui::createSectionHeader(body, "Receiver");
    lv_obj_t* recvCard = ui::createGroupedList(body);

    char chipSub[48];
    snprintf(chipSub, sizeof(chipSub), "%s · up to 4 constellations", gps_.chipName());
    ui::ListRowSpec gnssRow{};
    gnssRow.title = "GNSS receiver";
    gnssRow.subtitle = chipSub;
    gnssRow.rightKind = ui::RowRightKind::Switch;
    gnssRow.switchState = cfg.enabled;
    gnssRow.showTopDivider = false;
    gnssRow.onToggle = onGnssToggle;
    gnssRow.ctx = this;
    ui::addListRow(recvCard, gnssRow, group);

    // Constellations 2x2 chip grid
    addDivider(recvCard);
    lv_obj_t* consWrap = lv_obj_create(recvCard);
    clearChrome(consWrap);
    lv_obj_set_width(consWrap, LV_PCT(100));
    lv_obj_set_height(consWrap, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_top(consWrap, 8, 0);
    lv_obj_set_style_pad_bottom(consWrap, 10, 0);
    lv_obj_set_style_pad_left(consWrap, 10, 0);
    lv_obj_set_style_pad_right(consWrap, 10, 0);
    lv_obj_set_flex_flow(consWrap, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(consWrap, 6, 0);

    lv_obj_t* consTitle = lv_label_create(consWrap);
    lv_label_set_text(consTitle, "Constellations");
    lv_obj_set_style_text_font(consTitle, ui::Theme::fontBody13(), 0);
    lv_obj_set_style_text_color(consTitle, lv_color_hex(ui::colors::kTextPrimary), 0);

    static constexpr const char* kConsLabels[4] = {"GPS", "Galileo", "GLONASS", "BeiDou"};
    for (int r = 0; r < 2; ++r) {
      lv_obj_t* chipRow = lv_obj_create(consWrap);
      clearChrome(chipRow);
      lv_obj_set_size(chipRow, LV_PCT(100), 26);
      lv_obj_set_flex_flow(chipRow, LV_FLEX_FLOW_ROW);
      lv_obj_set_style_pad_column(chipRow, 5, 0);
      for (int c = 0; c < 2; ++c) {
        const int idx = r * 2 + c;
        consChips_[idx] = createConstellationChip(chipRow, idx, kConsLabels[idx], group);
      }
    }
    syncConstellationChips();

    // Power mode segmented row
    addDivider(recvCard);
    lv_obj_t* pwrRow = createInlineControlRow(recvCard, "Power mode");
    static constexpr ui::SegmentedOption kPowerOpts[3] = {{"Full"}, {"Balanced"}, {"Saver"}};
    powerSeg_.create(pwrRow, kPowerOpts, 3, static_cast<size_t>(cfg.powerMode), false,
                     onPowerSelect, this, group);

    // Update rate row
    ui::ListRowSpec rateRow{};
    rateRow.title = "Update rate";
    rateRow.value = formatUpdateRate(cfg.updateRateSec);
    rateRow.rightKind = ui::RowRightKind::ValueChevron;
    rateRow.showTopDivider = true;
    rateRow.onClick = onCycleRate;
    rateRow.ctx = this;
    rateParts_ = ui::addListRow(recvCard, rateRow, group);

    // -------- Section 2: Location sharing --------
    ui::createSectionHeader(body, "Location sharing");
    lv_obj_t* shareCard = ui::createGroupedList(body);

    ui::ListRowSpec bcastRow{};
    bcastRow.title = "Broadcast my position";
    bcastRow.rightKind = ui::RowRightKind::Switch;
    bcastRow.switchState = cfg.broadcastPosition;
    bcastRow.showTopDivider = false;
    bcastRow.onToggle = onBroadcastToggle;
    bcastRow.ctx = this;
    ui::addListRow(shareCard, bcastRow, group);

    ui::ListRowSpec intRow{};
    intRow.title = "Interval";
    intRow.value = formatInterval(cfg.broadcastIntervalMin);
    intRow.rightKind = ui::RowRightKind::ValueChevron;
    intRow.showTopDivider = true;
    intRow.onClick = onCycleInterval;
    intRow.ctx = this;
    intervalParts_ = ui::addListRow(shareCard, intRow, group);

    ui::ListRowSpec precRow{};
    precRow.title = "Precise location";
    precRow.subtitle = preciseSubtitle(cfg.preciseLocation);
    precRow.rightKind = ui::RowRightKind::Switch;
    precRow.switchState = cfg.preciseLocation;
    precRow.showTopDivider = true;
    precRow.onToggle = onPreciseToggle;
    precRow.ctx = this;
    preciseParts_ = ui::addListRow(shareCard, precRow, group);

    // -------- Section 3: Display & time --------
    ui::createSectionHeader(body, "Display & time");
    lv_obj_t* dispCard = ui::createGroupedList(body);

    ui::ListRowSpec coordRow{};
    coordRow.title = "Coordinates";
    coordRow.value = formatCoordKind(cfg.coordFormat);
    coordRow.rightKind = ui::RowRightKind::ValueChevron;
    coordRow.showTopDivider = false;
    coordRow.onClick = onCycleCoord;
    coordRow.ctx = this;
    coordParts_ = ui::addListRow(dispCard, coordRow, group);

    // Units segmented row
    addDivider(dispCard);
    lv_obj_t* unitRow = createInlineControlRow(dispCard, "Units");
    static constexpr ui::SegmentedOption kUnitOpts[2] = {{"Metric"}, {"Imperial"}};
    unitsSeg_.create(unitRow, kUnitOpts, 2, cfg.imperialUnits ? 1U : 0U, false, onUnitsSelect,
                     this, group);

    ui::ListRowSpec clockRow{};
    clockRow.title = "Set clock from GPS";
    clockRow.rightKind = ui::RowRightKind::Switch;
    clockRow.switchState = cfg.syncClockFromGps;
    clockRow.showTopDivider = true;
    clockRow.onToggle = onClockSyncToggle;
    clockRow.ctx = this;
    ui::addListRow(dispCard, clockRow, group);

    char tzBuf[16];
    formatTz(cfg.tzOffsetMinutes, tzBuf, sizeof(tzBuf));
    ui::ListRowSpec tzRow{};
    tzRow.title = "Time zone";
    tzRow.value = tzBuf;
    tzRow.rightKind = ui::RowRightKind::ValueChevron;
    tzRow.showTopDivider = true;
    tzRow.onClick = onCycleTz;
    tzRow.ctx = this;
    tzParts_ = ui::addListRow(dispCard, tzRow, group);
  }

 private:
  static void addDivider(lv_obj_t* card) {
    lv_obj_t* div = lv_obj_create(card);
    clearChrome(div);
    lv_obj_set_size(div, LV_PCT(100), 1);
    lv_obj_set_style_bg_color(div, lv_color_hex(ui::colors::kDivider), 0);
    lv_obj_set_style_bg_opa(div, LV_OPA_COVER, 0);
  }

  static lv_obj_t* createInlineControlRow(lv_obj_t* card, const char* title) {
    lv_obj_t* row = lv_obj_create(card);
    clearChrome(row);
    lv_obj_set_size(row, LV_PCT(100), ui::layout::kRowH);
    lv_obj_set_style_pad_left(row, 10, 0);
    lv_obj_set_style_pad_right(row, 10, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    lv_obj_t* lbl = lv_label_create(row);
    lv_label_set_text(lbl, title);
    lv_obj_set_style_text_font(lbl, ui::Theme::fontBody13(), 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(ui::colors::kTextPrimary), 0);
    return row;
  }

  lv_obj_t* createConstellationChip(lv_obj_t* parent,
                                    int idx,
                                    const char* label,
                                    lv_group_t* group) {
    lv_obj_t* chip = lv_button_create(parent);
    clearChrome(chip);
    lv_obj_set_height(chip, 26);
    lv_obj_set_flex_grow(chip, 1);
    lv_obj_set_style_radius(chip, 8, 0);
    lv_obj_set_flex_flow(chip, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(chip, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(chip, 4, 0);
    lv_obj_set_scroll_on_focus(chip, true);
    lv_obj_add_style(chip, ui::Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
    lv_obj_add_style(chip, ui::Theme::pressedStyle(), LV_STATE_PRESSED);
    lv_obj_set_user_data(chip, reinterpret_cast<void*>(static_cast<uintptr_t>(idx)));
    lv_obj_add_event_cb(chip, onConsChipClick, LV_EVENT_CLICKED, this);

    consChecks_[idx] = ui::createTintedIcon(chip, &lily_icon_check, ui::colors::kChipFg);
    lv_obj_set_event_bubble(consChecks_[idx], true);

    consLbls_[idx] = lv_label_create(chip);
    lv_label_set_text(consLbls_[idx], label);
    lv_obj_set_style_text_font(consLbls_[idx], ui::Theme::fontBody12(), 0);
    lv_obj_set_event_bubble(consLbls_[idx], true);

    if (group != nullptr) {
      lv_group_add_obj(group, chip);
    }
    return chip;
  }

  void syncConstellationChips() {
    const uint8_t mask = gps_.config().constellationMask;
    for (int i = 0; i < 4; ++i) {
      const bool on = (mask & (1U << i)) != 0;
      lv_obj_t* chip = consChips_[i];
      if (chip == nullptr) continue;
      if (on) {
        lv_obj_set_style_bg_color(chip, lv_color_hex(ui::colors::kChipBg), 0);
        lv_obj_set_style_bg_opa(chip, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(chip, 0, 0);
        lv_obj_set_hidden(consChecks_[i], false);
        lv_obj_set_style_text_color(consLbls_[i], lv_color_hex(ui::colors::kChipFg), 0);
      } else {
        lv_obj_set_style_bg_opa(chip, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_color(chip, lv_color_hex(ui::colors::kChipBorder), 0);
        lv_obj_set_style_border_width(chip, 1, 0);
        lv_obj_set_hidden(consChecks_[i], true);
        lv_obj_set_style_text_color(consLbls_[i], lv_color_hex(ui::colors::kTextPrimary), 0);
      }
    }
  }

  static const char* formatUpdateRate(uint8_t sec) {
    switch (sec) {
      case 2:
        return "Every 2 s";
      case 5:
        return "Every 5 s";
      default:
        return "Every 1 s";
    }
  }

  static const char* formatInterval(uint8_t mins) {
    switch (mins) {
      case 5:
        return "Every 5 min";
      case 30:
        return "Every 30 min";
      case 60:
        return "Every 60 min";
      default:
        return "Every 15 min";
    }
  }

  static const char* preciseSubtitle(bool precise) {
    return precise ? "Shares your exact position" : "Off: shares an area about 1 km wide";
  }

  static const char* formatCoordKind(core::CoordFormat fmt) {
    switch (fmt) {
      case core::CoordFormat::Ddm:
        return "Deg dec min";
      case core::CoordFormat::Dms:
        return "Deg min sec";
      default:
        return "Decimal degrees";
    }
  }

  static void formatTz(int16_t offsetMin, char* out, size_t cap) {
    const int hrs = offsetMin / 60;
    const int rem = std::abs(offsetMin % 60);
    if (rem == 0) {
      snprintf(out, cap, "UTC%+d", hrs);
    } else {
      snprintf(out, cap, "UTC%+d:%02d", hrs, rem);
    }
  }

  static void onGnssToggle(bool on, void* ctx) {
    auto* self = static_cast<GpsSettingsScreen*>(ctx);
    if (self == nullptr) return;
    core::GpsConfig next = self->gps_.config();
    next.enabled = on;
    self->gps_.applyConfig(next, true);
    if (self->mgr_ != nullptr) {
      self->mgr_->state().gpsOn = on;
      if (!on) {
        self->mgr_->state().gpsFix = false;
        self->mgr_->state().gpsSats = 0;
      }
      self->mgr_->refreshStatusBar();
    }
  }

  static void onConsChipClick(lv_event_t* e) {
    auto* self = static_cast<GpsSettingsScreen*>(lv_event_get_user_data(e));
    lv_obj_t* target = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    if (self == nullptr || target == nullptr) return;
    const int idx = static_cast<int>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(target)));
    core::GpsConfig next = self->gps_.config();
    const uint8_t bit = static_cast<uint8_t>(1U << idx);
    const uint8_t candidate = static_cast<uint8_t>(next.constellationMask ^ bit);
    if (candidate == 0) {
      if (self->mgr_ != nullptr) {
        self->mgr_->showToast("Keep at least 1 constellation", ui::ToastTone::Warn, 1800);
      }
      return;
    }
    next.constellationMask = candidate;
    self->gps_.applyConfig(next, true);
    self->syncConstellationChips();
  }

  static void onPowerSelect(int32_t idx, void* ctx) {
    auto* self = static_cast<GpsSettingsScreen*>(ctx);
    if (self == nullptr) return;
    core::GpsConfig next = self->gps_.config();
    next.powerMode = static_cast<core::GpsPowerMode>(idx);
    self->gps_.applyConfig(next, true);
  }

  static void onCycleRate(void* ctx) {
    auto* self = static_cast<GpsSettingsScreen*>(ctx);
    if (self == nullptr) return;
    core::GpsConfig next = self->gps_.config();
    if (next.updateRateSec == 1) {
      next.updateRateSec = 2;
    } else if (next.updateRateSec == 2) {
      next.updateRateSec = 5;
    } else {
      next.updateRateSec = 1;
    }
    self->gps_.applyConfig(next, true);
    if (self->rateParts_.valueLabel != nullptr) {
      lv_label_set_text(self->rateParts_.valueLabel, formatUpdateRate(next.updateRateSec));
    }
  }

  static void onBroadcastToggle(bool on, void* ctx) {
    auto* self = static_cast<GpsSettingsScreen*>(ctx);
    if (self == nullptr) return;
    core::GpsConfig next = self->gps_.config();
    next.broadcastPosition = on;
    self->gps_.applyConfig(next, true);
  }

  static void onCycleInterval(void* ctx) {
    auto* self = static_cast<GpsSettingsScreen*>(ctx);
    if (self == nullptr) return;
    core::GpsConfig next = self->gps_.config();
    if (next.broadcastIntervalMin == 5) {
      next.broadcastIntervalMin = 15;
    } else if (next.broadcastIntervalMin == 15) {
      next.broadcastIntervalMin = 30;
    } else if (next.broadcastIntervalMin == 30) {
      next.broadcastIntervalMin = 60;
    } else {
      next.broadcastIntervalMin = 5;
    }
    self->gps_.applyConfig(next, true);
    if (self->intervalParts_.valueLabel != nullptr) {
      lv_label_set_text(self->intervalParts_.valueLabel,
                        formatInterval(next.broadcastIntervalMin));
    }
  }

  static void onPreciseToggle(bool on, void* ctx) {
    auto* self = static_cast<GpsSettingsScreen*>(ctx);
    if (self == nullptr) return;
    core::GpsConfig next = self->gps_.config();
    next.preciseLocation = on;
    self->gps_.applyConfig(next, true);
    if (self->preciseParts_.subtitleLabel != nullptr) {
      lv_label_set_text(self->preciseParts_.subtitleLabel, preciseSubtitle(on));
    }
  }

  static void onCycleCoord(void* ctx) {
    auto* self = static_cast<GpsSettingsScreen*>(ctx);
    if (self == nullptr) return;
    core::GpsConfig next = self->gps_.config();
    const uint8_t cur = static_cast<uint8_t>(next.coordFormat);
    next.coordFormat = static_cast<core::CoordFormat>((cur + 1U) % 3U);
    self->gps_.applyConfig(next, true);
    if (self->coordParts_.valueLabel != nullptr) {
      lv_label_set_text(self->coordParts_.valueLabel, formatCoordKind(next.coordFormat));
    }
  }

  static void onUnitsSelect(int32_t idx, void* ctx) {
    auto* self = static_cast<GpsSettingsScreen*>(ctx);
    if (self == nullptr) return;
    core::GpsConfig next = self->gps_.config();
    next.imperialUnits = (idx == 1);
    self->gps_.applyConfig(next, true);
  }

  static void onClockSyncToggle(bool on, void* ctx) {
    auto* self = static_cast<GpsSettingsScreen*>(ctx);
    if (self == nullptr) return;
    core::GpsConfig next = self->gps_.config();
    next.syncClockFromGps = on;
    self->gps_.applyConfig(next, true);
    if (on && self->mgr_ != nullptr) {
      char clk[8];
      if (self->gps_.formatDisplayClock(clk)) {
        std::strncpy(self->mgr_->state().clockStr, clk, sizeof(self->mgr_->state().clockStr) - 1);
        self->mgr_->state().clockStr[sizeof(self->mgr_->state().clockStr) - 1] = '\0';
        self->mgr_->refreshStatusBar();
      }
    }
  }

  static void onCycleTz(void* ctx) {
    auto* self = static_cast<GpsSettingsScreen*>(ctx);
    if (self == nullptr) return;
    core::GpsConfig next = self->gps_.config();
    int16_t hrs = static_cast<int16_t>(next.tzOffsetMinutes / 60);
    ++hrs;
    if (hrs > 12) hrs = -11;
    next.tzOffsetMinutes = static_cast<int16_t>(hrs * 60);
    self->gps_.applyConfig(next, true);

    char tzBuf[16];
    formatTz(next.tzOffsetMinutes, tzBuf, sizeof(tzBuf));
    if (self->tzParts_.valueLabel != nullptr) {
      lv_label_set_text(self->tzParts_.valueLabel, tzBuf);
    }
    if (self->mgr_ != nullptr) {
      char clk[8];
      if (self->gps_.formatDisplayClock(clk)) {
        std::strncpy(self->mgr_->state().clockStr, clk, sizeof(self->mgr_->state().clockStr) - 1);
        self->mgr_->state().clockStr[sizeof(self->mgr_->state().clockStr) - 1] = '\0';
        self->mgr_->refreshStatusBar();
      }
    }
  }

  GpsService& gps_;
  ui::ScreenManager* mgr_ = nullptr;
  lv_obj_t* consChips_[4]{};
  lv_obj_t* consChecks_[4]{};
  lv_obj_t* consLbls_[4]{};
  ui::SegmentedControl powerSeg_{};
  ui::SegmentedControl unitsSeg_{};
  ui::ListRowParts rateParts_{};
  ui::ListRowParts intervalParts_{};
  ui::ListRowParts preciseParts_{};
  ui::ListRowParts coordParts_{};
  ui::ListRowParts tzParts_{};
};

}  // namespace

namespace detail {

ui::IScreen* createGpsScreen(GpsService& gps) {
  return new GpsScreen(gps);
}

ui::IScreen* createGpsSettingsScreen(GpsService& gps) {
  return new GpsSettingsScreen(gps);
}

}  // namespace detail

void registerGpsScreens(ui::ScreenManager& mgr,
                        GpsService& gps,
                        MapNodeProviderFn nodeProvider,
                        void* nodeProviderCtx) {
  gGpsSvc = &gps;
  gMapNodeProvider = nodeProvider;
  gMapNodeProviderCtx = nodeProviderCtx;
  mgr.registerScreen(core::ScreenId::Gps, []() -> ui::IScreen* {
    return detail::createGpsScreen(*gGpsSvc);
  });
  mgr.registerScreen(core::ScreenId::GpsMap, []() -> ui::IScreen* {
    return detail::createGpsMapScreen(*gGpsSvc, gMapNodeProvider, gMapNodeProviderCtx);
  });
  mgr.registerScreen(core::ScreenId::GpsSettings, []() -> ui::IScreen* {
    return detail::createGpsSettingsScreen(*gGpsSvc);
  });
}

}  // namespace lily::gps
#endif  // !LILYOS_HEADLESS
