#if !defined(LILYOS_HEADLESS)
#include "lily/gps/gps_screens.hpp"

#include <Arduino.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <esp_heap_caps.h>
#include "lily/core/map_math.hpp"
#include "lily/gps/map_tile_cache.hpp"
#include "lily/ui/components.hpp"
#include "lily/ui/icons.hpp"
#include "lily/ui/theme.hpp"

namespace lily::gps {

namespace {

constexpr int32_t kMapW = 320;
constexpr int32_t kMapH = 220;  // Full screen below 20 px Status Bar
constexpr size_t kMaxMapNodes = 24;
constexpr size_t kMaxPinLabels = 8;

// Default view center (Los Angeles) used only before first GPS lock
constexpr double kDefaultLat = 34.0522;
constexpr double kDefaultLon = -118.2437;
constexpr uint8_t kDefaultZoom = 13;

void clearChrome(lv_obj_t* obj) {
  lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(obj, 0, 0);
  lv_obj_set_style_pad_all(obj, 0, 0);
  lv_obj_set_style_radius(obj, 0, 0);
  lv_obj_set_scrollable(obj, false);
}

inline uint16_t rgb565(uint32_t hex) {
  return lv_color_to_u16(lv_color_hex(hex));
}

inline void putPx(uint16_t* buf, int32_t x, int32_t y, uint16_t col) {
  if (x >= 0 && x < kMapW && y >= 0 && y < kMapH) {
    buf[y * kMapW + x] = col;
  }
}

void drawHLine(uint16_t* buf, int32_t x0, int32_t x1, int32_t y, uint16_t col) {
  if (y < 0 || y >= kMapH) return;
  if (x0 > x1) {
    const int32_t t = x0;
    x0 = x1;
    x1 = t;
  }
  if (x0 < 0) x0 = 0;
  if (x1 >= kMapW) x1 = kMapW - 1;
  uint16_t* row = buf + y * kMapW;
  for (int32_t x = x0; x <= x1; ++x) {
    row[x] = col;
  }
}

void drawVLine(uint16_t* buf, int32_t x, int32_t y0, int32_t y1, uint16_t col) {
  if (x < 0 || x >= kMapW) return;
  if (y0 > y1) {
    const int32_t t = y0;
    y0 = y1;
    y1 = t;
  }
  if (y0 < 0) y0 = 0;
  if (y1 >= kMapH) y1 = kMapH - 1;
  for (int32_t y = y0; y <= y1; ++y) {
    buf[y * kMapW + x] = col;
  }
}

void drawThickLine(uint16_t* buf,
                   int32_t x0,
                   int32_t y0,
                   int32_t x1,
                   int32_t y1,
                   uint16_t col,
                   bool thick) {
  // Reject wildly offscreen segments to keep Bresenham fast
  if ((x0 < -400 && x1 < -400) || (x0 > kMapW + 400 && x1 > kMapW + 400) ||
      (y0 < -400 && y1 < -400) || (y0 > kMapH + 400 && y1 > kMapH + 400)) {
    return;
  }
  const int32_t dx = std::abs(x1 - x0);
  const int32_t sx = x0 < x1 ? 1 : -1;
  const int32_t dy = -std::abs(y1 - y0);
  const int32_t sy = y0 < y1 ? 1 : -1;
  int32_t err = dx + dy;
  int32_t guardSteps = 0;
  while (guardSteps++ < 2048) {
    putPx(buf, x0, y0, col);
    if (thick) {
      putPx(buf, x0 + 1, y0, col);
      putPx(buf, x0, y0 + 1, col);
    }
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
  if (r <= 0) return;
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

uint32_t rolePinColor(uint8_t role) {
  switch (role) {
    case 2:
      return 0xFFB870U;  // Repeater: amber
    case 3:
      return 0xB9B2FFU;  // Room server: violet
    case 4:
      return 0x7FE3A0U;  // Sensor: green
    default:
      return 0x8CC2FFU;  // User / Chat: sky blue
  }
}

void styleFloatingPill(lv_obj_t* obj, int32_t radius) {
  lv_obj_set_style_radius(obj, radius, 0);
  lv_obj_set_style_bg_color(obj, lv_color_hex(ui::colors::kSheet), 0);
  lv_obj_set_style_bg_opa(obj, LV_OPA_90, 0);
  lv_obj_set_style_border_color(obj, lv_color_hex(ui::colors::kFloatingBorder), 0);
  lv_obj_set_style_border_width(obj, 1, 0);
}

// ============================================================
// GpsMapScreen: Interactive Offline Slippy-Tile Map
// ============================================================

class GpsMapScreen final : public ui::IScreen {
 public:
  GpsMapScreen(GpsService& gps, MapNodeProviderFn nodeProvider, void* nodeCtx)
      : gps_(gps), nodeProvider_(nodeProvider), nodeCtx_(nodeCtx) {}

  ~GpsMapScreen() override { releaseResources(); }

  core::ScreenId id() const override { return core::ScreenId::GpsMap; }
  const char* title() const override { return "Map"; }

  void onCreate(lv_obj_t* root, lv_group_t* group, ui::ScreenManager& mgr) override {
    mgr_ = &mgr;
    lv_obj_set_scrollable(root, false);

    // Initialize initial map center from live GPS fix (or remembered last fix / default)
    const auto& snap = gps_.snapshot();
    if (snap.hasFix) {
      viewLat_ = static_cast<double>(snap.latE7) / 1e7;
      viewLon_ = static_cast<double>(snap.lonE7) / 1e7;
      followGps_ = true;
    } else if (gps_.trackCount() > 0) {
      const TrackPoint last = gps_.trackPointAt(gps_.trackCount() - 1);
      viewLat_ = static_cast<double>(last.latE7) / 1e7;
      viewLon_ = static_cast<double>(last.lonE7) / 1e7;
      followGps_ = true;
    } else {
      viewLat_ = kDefaultLat;
      viewLon_ = kDefaultLon;
      followGps_ = true;
    }

    // Allocate PSRAM viewport canvas buffer (320 x 220 x 2 = 140,800 B) + 12-slot tile cache
    const size_t canvasBytes = static_cast<size_t>(kMapW) * static_cast<size_t>(kMapH) * sizeof(uint16_t);
    canvasBuf_ = static_cast<uint16_t*>(
        heap_caps_malloc(canvasBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (canvasBuf_ == nullptr) {
      canvasBuf_ = static_cast<uint16_t*>(heap_caps_malloc(canvasBytes, MALLOC_CAP_8BIT));
    }

    tileCache_ = new MapTileCache();
    if (tileCache_ != nullptr) {
      tileCache_->open(gps_.bsp());
    }

    // Full-bleed map canvas with direct touch drag panning
    canvas_ = lv_canvas_create(root);
    lv_obj_set_pos(canvas_, 0, 0);
    lv_obj_set_size(canvas_, kMapW, kMapH);
    if (canvasBuf_ != nullptr) {
      lv_canvas_set_buffer(canvas_, canvasBuf_, kMapW, kMapH, LV_COLOR_FORMAT_RGB565);
    }
    lv_obj_set_clickable(canvas_, true);
    lv_obj_add_event_cb(canvas_, onCanvasTouch, LV_EVENT_PRESSED, this);
    lv_obj_add_event_cb(canvas_, onCanvasTouch, LV_EVENT_PRESSING, this);
    lv_obj_add_event_cb(canvas_, onCanvasTouch, LV_EVENT_RELEASED, this);

    // Pooled crisp floating node label tags (positioned dynamically on render)
    for (size_t i = 0; i < kMaxPinLabels; ++i) {
      lv_obj_t* tag = lv_obj_create(root);
      clearChrome(tag);
      lv_obj_set_size(tag, LV_SIZE_CONTENT, 13);
      lv_obj_set_style_radius(tag, 4, 0);
      lv_obj_set_style_bg_color(tag, lv_color_hex(ui::colors::kSheet), 0);
      lv_obj_set_style_bg_opa(tag, LV_OPA_80, 0);
      lv_obj_set_style_pad_left(tag, 3, 0);
      lv_obj_set_style_pad_right(tag, 3, 0);
      lv_obj_set_clickable(tag, false);
      lv_obj_set_hidden(tag, true);

      lv_obj_t* lbl = lv_label_create(tag);
      lv_obj_set_style_text_font(lbl, ui::Theme::fontKeycap9(), 0);
      lv_obj_set_style_text_color(lbl, lv_color_hex(ui::colors::kTextPrimary), 0);
      lv_obj_center(lbl);

      pinTags_[i] = tag;
      pinTagLbls_[i] = lbl;
    }

    // ---- Top-left floating bar: Back + Style/Zoom pill ----
    lv_obj_t* topLeft = lv_obj_create(root);
    clearChrome(topLeft);
    lv_obj_set_size(topLeft, LV_SIZE_CONTENT, 26);
    lv_obj_set_pos(topLeft, 8, 6);
    lv_obj_set_flex_flow(topLeft, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(topLeft, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(topLeft, 6, 0);

    lv_obj_t* backBtn = lv_button_create(topLeft);
    clearChrome(backBtn);
    lv_obj_set_size(backBtn, 26, 26);
    styleFloatingPill(backBtn, 13);
    lv_obj_add_style(backBtn, ui::Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
    lv_obj_add_style(backBtn, ui::Theme::pressedStyle(), LV_STATE_PRESSED);
    lv_obj_t* backIc = ui::createTintedIcon(backBtn, &lily_icon_back, ui::colors::kTextPrimary);
    lv_obj_center(backIc);
    lv_obj_set_event_bubble(backIc, true);
    lv_obj_add_event_cb(
        backBtn,
        [](lv_event_t* e) { static_cast<ui::ScreenManager*>(lv_event_get_user_data(e))->pop(); },
        LV_EVENT_CLICKED, &mgr);
    if (group != nullptr) lv_group_add_obj(group, backBtn);

    stylePill_ = lv_button_create(topLeft);
    clearChrome(stylePill_);
    lv_obj_set_size(stylePill_, LV_SIZE_CONTENT, 26);
    styleFloatingPill(stylePill_, 13);
    lv_obj_set_style_pad_left(stylePill_, 9, 0);
    lv_obj_set_style_pad_right(stylePill_, 9, 0);
    lv_obj_set_flex_flow(stylePill_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(stylePill_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_style(stylePill_, ui::Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
    lv_obj_add_style(stylePill_, ui::Theme::pressedStyle(), LV_STATE_PRESSED);
    lv_obj_add_event_cb(stylePill_, onStyleClick, LV_EVENT_CLICKED, this);

    styleLbl_ = lv_label_create(stylePill_);
    lv_obj_set_style_text_font(styleLbl_, ui::Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(styleLbl_, lv_color_hex(ui::colors::kTextPrimary), 0);
    lv_obj_set_event_bubble(styleLbl_, true);
    if (group != nullptr) lv_group_add_obj(group, stylePill_);

    lv_obj_t* getBtn = lv_button_create(topLeft);
    clearChrome(getBtn);
    lv_obj_set_size(getBtn, LV_SIZE_CONTENT, 26);
    lv_obj_set_style_radius(getBtn, 13, 0);
    lv_obj_set_style_bg_color(getBtn, lv_color_hex(ui::colors::kContainer), 0);
    lv_obj_set_style_bg_opa(getBtn, LV_OPA_90, 0);
    lv_obj_set_style_border_color(getBtn, lv_color_hex(ui::colors::kPrimary), 0);
    lv_obj_set_style_border_width(getBtn, 1, 0);
    lv_obj_set_style_pad_left(getBtn, 8, 0);
    lv_obj_set_style_pad_right(getBtn, 8, 0);
    lv_obj_set_flex_flow(getBtn, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(getBtn, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_style(getBtn, ui::Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
    lv_obj_add_style(getBtn, ui::Theme::pressedStyle(), LV_STATE_PRESSED);
    lv_obj_add_event_cb(
        getBtn,
        [](lv_event_t* e) {
          static_cast<ui::ScreenManager*>(lv_event_get_user_data(e))
              ->push(core::ScreenId::MapDownloader);
        },
        LV_EVENT_CLICKED, &mgr);
    lv_obj_t* getLbl = lv_label_create(getBtn);
    lv_label_set_text(getLbl, "Get");
    lv_obj_set_style_text_font(getLbl, ui::Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(getLbl, lv_color_hex(ui::colors::kOnContainer), 0);
    lv_obj_set_event_bubble(getLbl, true);
    if (group != nullptr) lv_group_add_obj(group, getBtn);

    // ---- Top-right floating pill: GPS fix + Nodes cycle ----
    nodePill_ = lv_button_create(root);
    clearChrome(nodePill_);
    lv_obj_set_size(nodePill_, LV_SIZE_CONTENT, 26);
    lv_obj_align(nodePill_, LV_ALIGN_TOP_RIGHT, -8, 6);
    styleFloatingPill(nodePill_, 13);
    lv_obj_set_style_pad_left(nodePill_, 8, 0);
    lv_obj_set_style_pad_right(nodePill_, 9, 0);
    lv_obj_set_flex_flow(nodePill_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(nodePill_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(nodePill_, 5, 0);
    lv_obj_add_style(nodePill_, ui::Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
    lv_obj_add_style(nodePill_, ui::Theme::pressedStyle(), LV_STATE_PRESSED);
    lv_obj_add_event_cb(nodePill_, onNodeCycleClick, LV_EVENT_CLICKED, this);

    gpsDot_ = lv_obj_create(nodePill_);
    clearChrome(gpsDot_);
    lv_obj_set_size(gpsDot_, 6, 6);
    lv_obj_set_style_radius(gpsDot_, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(gpsDot_, LV_OPA_COVER, 0);
    lv_obj_set_event_bubble(gpsDot_, true);

    nodePillLbl_ = lv_label_create(nodePill_);
    lv_obj_set_style_text_font(nodePillLbl_, ui::Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(nodePillLbl_, lv_color_hex(ui::colors::kTextPrimary), 0);
    lv_obj_set_event_bubble(nodePillLbl_, true);
    if (group != nullptr) lv_group_add_obj(group, nodePill_);

    // ---- Right-edge vertical control stack: [+], [-], [Center] ----
    lv_obj_t* ctrlCol = lv_obj_create(root);
    clearChrome(ctrlCol);
    lv_obj_set_size(ctrlCol, 30, LV_SIZE_CONTENT);
    lv_obj_align(ctrlCol, LV_ALIGN_RIGHT_MID, -8, 12);
    lv_obj_set_flex_flow(ctrlCol, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(ctrlCol, 5, 0);

    lv_obj_t* zoomInBtn = createMapCtrlBtn(ctrlCol, "+", onZoomInClick, group);
    (void)zoomInBtn;
    lv_obj_t* zoomOutBtn = createMapCtrlBtn(ctrlCol, "−", onZoomOutClick, group);
    (void)zoomOutBtn;

    centerBtn_ = lv_button_create(ctrlCol);
    clearChrome(centerBtn_);
    lv_obj_set_size(centerBtn_, 30, 28);
    styleFloatingPill(centerBtn_, 9);
    lv_obj_add_style(centerBtn_, ui::Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
    lv_obj_add_style(centerBtn_, ui::Theme::pressedStyle(), LV_STATE_PRESSED);
    lv_obj_add_event_cb(centerBtn_, onCenterClick, LV_EVENT_CLICKED, this);
    centerIc_ = ui::createTintedIcon(centerBtn_, &lily_icon_nav_arrow, ui::colors::kOnContainer);
    lv_obj_center(centerIc_);
    lv_obj_set_event_bubble(centerIc_, true);
    if (group != nullptr) lv_group_add_obj(group, centerBtn_);

    // ---- Bottom-left HUD: Scale Bar + Coordinate/Node Info Pill ----
    lv_obj_t* botLeft = lv_obj_create(root);
    clearChrome(botLeft);
    lv_obj_set_size(botLeft, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_align(botLeft, LV_ALIGN_BOTTOM_LEFT, 8, -7);
    lv_obj_set_flex_flow(botLeft, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(botLeft, 4, 0);

    // Scale bar row
    lv_obj_t* scalePill = lv_obj_create(botLeft);
    clearChrome(scalePill);
    lv_obj_set_size(scalePill, LV_SIZE_CONTENT, 16);
    styleFloatingPill(scalePill, 6);
    lv_obj_set_style_pad_left(scalePill, 6, 0);
    lv_obj_set_style_pad_right(scalePill, 6, 0);
    lv_obj_set_flex_flow(scalePill, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(scalePill, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(scalePill, 5, 0);

    scaleBarLine_ = lv_obj_create(scalePill);
    clearChrome(scaleBarLine_);
    lv_obj_set_size(scaleBarLine_, 40, 2);
    lv_obj_set_style_bg_color(scaleBarLine_, lv_color_hex(ui::colors::kTextPrimary), 0);
    lv_obj_set_style_bg_opa(scaleBarLine_, LV_OPA_COVER, 0);

    scaleLbl_ = lv_label_create(scalePill);
    lv_obj_set_style_text_font(scaleLbl_, ui::Theme::fontKeycap9(), 0);
    lv_obj_set_style_text_color(scaleLbl_, lv_color_hex(ui::colors::kTextPrimary), 0);

    // Info pill (focused node distance/bearing OR coordinates OR SD tile hint)
    lv_obj_t* infoPill = lv_obj_create(botLeft);
    clearChrome(infoPill);
    lv_obj_set_size(infoPill, LV_SIZE_CONTENT, 20);
    styleFloatingPill(infoPill, 8);
    lv_obj_set_style_pad_left(infoPill, 7, 0);
    lv_obj_set_style_pad_right(infoPill, 7, 0);
    lv_obj_set_flex_flow(infoPill, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(infoPill, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    infoLbl_ = lv_label_create(infoPill);
    lv_obj_set_style_text_font(infoLbl_, ui::Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(infoLbl_, lv_color_hex(ui::colors::kTextSecondary), 0);

    dirty_ = true;
    lastGpsRev_ = 0;
  }

  void onShow(ui::ScreenManager& mgr) override {
    mgr_ = &mgr;
    if (tileCache_ != nullptr) {
      tileCache_->rescanStyles();
      if (styleIdx_ >= tileCache_->styleCount()) styleIdx_ = 0;
    }
    MapJumpTarget jt{};
    if (gps_.consumeMapJumpTarget(jt)) {
      viewLat_ = jt.latDeg;
      viewLon_ = jt.lonDeg;
      zoom_ = jt.zoom;
      followGps_ = false;
      focusedNodeIdx_ = -1;
      if (tileCache_ != nullptr && jt.styleName[0] != '\0') {
        const int idx = tileCache_->findStyleByName(jt.styleName);
        if (idx >= 0) {
          styleIdx_ = static_cast<uint8_t>(idx);
        }
      }
    }
    dirty_ = true;
    renderAll();
  }

  void onTick(uint32_t nowMs, ui::ScreenManager& mgr) override {
    mgr_ = &mgr;
    const uint32_t rev = gps_.revision();
    if (rev != lastGpsRev_ && (nowMs - lastRenderMs_) >= 900U) {
      lastGpsRev_ = rev;
      if (followGps_ && gps_.snapshot().hasFix) {
        viewLat_ = static_cast<double>(gps_.snapshot().latE7) / 1e7;
        viewLon_ = static_cast<double>(gps_.snapshot().lonE7) / 1e7;
      }
      dirty_ = true;
    }
    if (dirty_) {
      renderAll();
      lastRenderMs_ = nowMs;
    }
  }

  void onDestroy() override { releaseResources(); }

  bool onTrackball(core::TrackballAction action, uint8_t steps, ui::ScreenManager& mgr) override {
    (void)mgr;
    const int32_t dist = static_cast<int32_t>(steps > 0 ? steps : 1) * 32;
    switch (action) {
      case core::TrackballAction::Left:
        panByPixels(-dist, 0);
        return true;
      case core::TrackballAction::Right:
        panByPixels(dist, 0);
        return true;
      case core::TrackballAction::Up:
        panByPixels(0, -dist);
        return true;
      case core::TrackballAction::Down:
        panByPixels(0, dist);
        return true;
      case core::TrackballAction::Click:
        centerOnGps();
        return true;
      default:
        return false;
    }
  }

  bool onShortcutKey(char ch, ui::ScreenManager& mgr) override {
    mgr_ = &mgr;
    if (ch == '+' || ch == '=' || ch == 'i' || ch == 'I') {
      adjustZoom(+1);
      return true;
    }
    if (ch == '-' || ch == '_' || ch == 'o' || ch == 'O') {
      adjustZoom(-1);
      return true;
    }
    if (ch == 'c' || ch == 'C') {
      centerOnGps();
      return true;
    }
    if (ch == 's' || ch == 'S') {
      cycleStyle();
      return true;
    }
    if (ch == 'd' || ch == 'D') {
      mgr.push(core::ScreenId::MapDownloader);
      return true;
    }
    if (ch == 'n' || ch == 'N') {
      cycleNodeFocus();
      return true;
    }
    if (ch == 't' || ch == 'T') {
      showTrack_ = !showTrack_;
      dirty_ = true;
      mgr.showToast(showTrack_ ? "Track trail on" : "Track trail off", ui::ToastTone::Info, 1400);
      return true;
    }
    if (ch == 'r' || ch == 'R') {
      if (tileCache_ != nullptr) {
        tileCache_->rescanStyles();
        if (styleIdx_ >= tileCache_->styleCount()) styleIdx_ = 0;
        dirty_ = true;
        mgr.showToast("Rescanned /maps on SD", ui::ToastTone::Info, 1600);
      }
      return true;
    }
    return false;
  }

 private:
  void releaseResources() {
    if (tileCache_ != nullptr) {
      tileCache_->close();
      delete tileCache_;
      tileCache_ = nullptr;
    }
    if (canvasBuf_ != nullptr) {
      heap_caps_free(canvasBuf_);
      canvasBuf_ = nullptr;
    }
    canvas_ = nullptr;
  }

  lv_obj_t* createMapCtrlBtn(lv_obj_t* parent,
                             const char* txt,
                             lv_event_cb_t cb,
                             lv_group_t* group) {
    lv_obj_t* btn = lv_button_create(parent);
    clearChrome(btn);
    lv_obj_set_size(btn, 30, 28);
    styleFloatingPill(btn, 9);
    lv_obj_add_style(btn, ui::Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
    lv_obj_add_style(btn, ui::Theme::pressedStyle(), LV_STATE_PRESSED);
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, this);

    lv_obj_t* lbl = lv_label_create(btn);
    lv_label_set_text(lbl, txt);
    lv_obj_set_style_text_font(lbl, ui::Theme::fontTitle15(), 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(ui::colors::kTextPrimary), 0);
    lv_obj_center(lbl);
    lv_obj_set_event_bubble(lbl, true);
    if (group != nullptr) lv_group_add_obj(group, btn);
    return btn;
  }

  void panByPixels(int32_t dxPx, int32_t dyPx) {
    const auto cur = core::map::latLonToWorldPx(viewLat_, viewLon_, zoom_);
    const auto next = core::map::worldPxToLatLon(cur.x + dxPx, cur.y + dyPx, zoom_);
    viewLat_ = next.latDeg;
    viewLon_ = next.lonDeg;
    followGps_ = false;
    focusedNodeIdx_ = -1;
    dirty_ = true;
  }

  void adjustZoom(int delta) {
    int next = static_cast<int>(zoom_) + delta;
    if (next < static_cast<int>(core::map::kMinZoom)) next = core::map::kMinZoom;
    if (next > 16) next = 16;
    if (static_cast<uint8_t>(next) != zoom_) {
      zoom_ = static_cast<uint8_t>(next);
      renderAll();
    }
  }

  void centerOnGps() {
    followGps_ = true;
    focusedNodeIdx_ = -1;
    const auto& snap = gps_.snapshot();
    if (snap.hasFix) {
      viewLat_ = static_cast<double>(snap.latE7) / 1e7;
      viewLon_ = static_cast<double>(snap.lonE7) / 1e7;
    } else if (mgr_ != nullptr) {
      mgr_->showToast("Waiting for GPS fix", ui::ToastTone::Warn, 1600);
    }
    renderAll();
  }

  void cycleStyle() {
    if (tileCache_ == nullptr || tileCache_->styleCount() <= 1) {
      if (mgr_ != nullptr) {
        mgr_->showToast("Tap Get [D] to download styles", ui::ToastTone::Info, 1800);
      }
      return;
    }
    styleIdx_ = static_cast<uint8_t>((styleIdx_ + 1U) % tileCache_->styleCount());
    renderAll();
  }

  void cycleNodeFocus() {
    refreshNodesList();
    if (nodeCount_ == 0) {
      focusedNodeIdx_ = -1;
      if (mgr_ != nullptr) {
        mgr_->showToast("No mesh nodes with GPS yet", ui::ToastTone::Info, 1800);
      }
      return;
    }
    ++focusedNodeIdx_;
    if (focusedNodeIdx_ >= static_cast<int>(nodeCount_)) {
      focusedNodeIdx_ = -1;
      centerOnGps();
      return;
    }
    followGps_ = false;
    viewLat_ = static_cast<double>(nodes_[focusedNodeIdx_].latE7) / 1e7;
    viewLon_ = static_cast<double>(nodes_[focusedNodeIdx_].lonE7) / 1e7;
    renderAll();
  }

  void refreshNodesList() {
    nodeCount_ = 0;
    if (nodeProvider_ != nullptr) {
      nodeCount_ = nodeProvider_(nodes_, kMaxMapNodes, nodeCtx_);
    }
    if (focusedNodeIdx_ >= static_cast<int>(nodeCount_)) {
      focusedNodeIdx_ = -1;
    }
  }

  void renderGraticule(double topLeftWorldX, double topLeftWorldY) {
    const uint16_t cBg = rgb565(0x0C1216U);
    const uint16_t cGrid = rgb565(0x182329U);
    const uint16_t cSub = rgb565(0x121B20U);

    const size_t total = static_cast<size_t>(kMapW) * static_cast<size_t>(kMapH);
    for (size_t i = 0; i < total; ++i) {
      canvasBuf_[i] = cBg;
    }

    // 64px sub-grid and 256px tile grid lines aligned to world coordinates
    const int32_t offX64 = 64 - (static_cast<int32_t>(std::floor(topLeftWorldX)) & 63);
    const int32_t offY64 = 64 - (static_cast<int32_t>(std::floor(topLeftWorldY)) & 63);
    for (int32_t x = offX64 % 64; x < kMapW; x += 64) {
      drawVLine(canvasBuf_, x, 0, kMapH - 1, cSub);
    }
    for (int32_t y = offY64 % 64; y < kMapH; y += 64) {
      drawHLine(canvasBuf_, 0, kMapW - 1, y, cSub);
    }

    const int32_t offX256 = 256 - (static_cast<int32_t>(std::floor(topLeftWorldX)) & 255);
    const int32_t offY256 = 256 - (static_cast<int32_t>(std::floor(topLeftWorldY)) & 255);
    for (int32_t x = offX256 % 256; x < kMapW; x += 256) {
      drawVLine(canvasBuf_, x, 0, kMapH - 1, cGrid);
    }
    for (int32_t y = offY256 % 256; y < kMapH; y += 256) {
      drawHLine(canvasBuf_, 0, kMapW - 1, y, cGrid);
    }
  }

  void renderAll() {
    dirty_ = false;
    if (canvasBuf_ == nullptr || canvas_ == nullptr) return;

    refreshNodesList();

    const auto centerPx = core::map::latLonToWorldPx(viewLat_, viewLon_, zoom_);
    const double tlX = centerPx.x - static_cast<double>(kMapW) * 0.5;
    const double tlY = centerPx.y - static_cast<double>(kMapH) * 0.5;

    // 1. Base graticule background (so any uncovered edge or missing tile looks intentional)
    renderGraticule(tlX, tlY);

    // 2. Blit visible offline tiles from MicroSD / PSRAM LRU cache
    bool anyTileDrawn = false;
    if (tileCache_ != nullptr && tileCache_->styleCount() > 0) {
      if (styleIdx_ >= tileCache_->styleCount()) styleIdx_ = 0;
      const int32_t tx0 = static_cast<int32_t>(std::floor(tlX / 256.0));
      const int32_t ty0 = static_cast<int32_t>(std::floor(tlY / 256.0));
      const int32_t tx1 = static_cast<int32_t>(std::floor((tlX + kMapW - 1) / 256.0));
      const int32_t ty1 = static_cast<int32_t>(std::floor((tlY + kMapH - 1) / 256.0));

      for (int32_t ty = ty0; ty <= ty1; ++ty) {
        for (int32_t tx = tx0; tx <= tx1; ++tx) {
          const int32_t sx = static_cast<int32_t>(std::lround(static_cast<double>(tx) * 256.0 - tlX));
          const int32_t sy = static_cast<int32_t>(std::lround(static_cast<double>(ty) * 256.0 - tlY));
          if (tileCache_->blitTileOrFallback(canvasBuf_, kMapW, kMapH, styleIdx_, zoom_, tx, ty,
                                             sx, sy)) {
            anyTileDrawn = true;
          }
        }
      }
    }
    hasTilesVisible_ = anyTileDrawn;

    // 3. GPS breadcrumb trail
    if (showTrack_ && gps_.trackCount() >= 2) {
      const uint16_t cTrail = rgb565(0x36B5D4U);
      const size_t n = gps_.trackCount();
      TrackPoint p0 = gps_.trackPointAt(0);
      auto w0 = core::map::latLonToWorldPx(static_cast<double>(p0.latE7) / 1e7,
                                           static_cast<double>(p0.lonE7) / 1e7, zoom_);
      for (size_t i = 1; i < n; ++i) {
        TrackPoint p1 = gps_.trackPointAt(i);
        auto w1 = core::map::latLonToWorldPx(static_cast<double>(p1.latE7) / 1e7,
                                             static_cast<double>(p1.lonE7) / 1e7, zoom_);
        drawThickLine(canvasBuf_,
                      static_cast<int32_t>(std::lround(w0.x - tlX)),
                      static_cast<int32_t>(std::lround(w0.y - tlY)),
                      static_cast<int32_t>(std::lround(w1.x - tlX)),
                      static_cast<int32_t>(std::lround(w1.y - tlY)),
                      cTrail, true);
        w0 = w1;
      }
    }

    // 4. MeshCore / Meshtastic node pins + pooled crisp LVGL labels
    for (size_t i = 0; i < kMaxPinLabels; ++i) {
      lv_obj_set_hidden(pinTags_[i], true);
    }
    size_t usedLabels = 0;
    const uint16_t cDarkHalo = rgb565(ui::colors::kGround);
    const uint16_t cCyan = rgb565(ui::colors::kPrimary);
    for (size_t i = 0; i < nodeCount_; ++i) {
      const auto& nd = nodes_[i];
      const auto wp = core::map::latLonToWorldPx(static_cast<double>(nd.latE7) / 1e7,
                                                 static_cast<double>(nd.lonE7) / 1e7, zoom_);
      const int32_t px = static_cast<int32_t>(std::lround(wp.x - tlX));
      const int32_t py = static_cast<int32_t>(std::lround(wp.y - tlY));
      if (px < -10 || px > kMapW + 10 || py < -10 || py > kMapH + 10) continue;

      const bool focused = (static_cast<int>(i) == focusedNodeIdx_);
      const uint16_t pinCol = rgb565(rolePinColor(nd.role));
      if (focused) {
        strokeCircle(canvasBuf_, px, py, 8, cCyan);
        strokeCircle(canvasBuf_, px, py, 7, cCyan);
      }
      fillCircle(canvasBuf_, px, py, focused ? 5 : 4, cDarkHalo);
      fillCircle(canvasBuf_, px, py, focused ? 4 : 3, pinCol);

      if (usedLabels < kMaxPinLabels && nd.label[0] != '\0' && px > 12 && px < kMapW - 44 &&
          py > 34 && py < kMapH - 36) {
        lv_obj_t* tag = pinTags_[usedLabels];
        lv_label_set_text(pinTagLbls_[usedLabels], nd.label);
        lv_obj_set_style_text_color(pinTagLbls_[usedLabels], lv_color_hex(rolePinColor(nd.role)), 0);
        lv_obj_set_pos(tag, px + 6, py - 7);
        lv_obj_set_hidden(tag, false);
        ++usedLabels;
      }
    }

    // 5. Live GPS position marker (accuracy halo + heading needle + cyan dot)
    const auto& snap = gps_.snapshot();
    if (gps_.config().enabled && snap.hasFix) {
      const auto gp = core::map::latLonToWorldPx(static_cast<double>(snap.latE7) / 1e7,
                                                 static_cast<double>(snap.lonE7) / 1e7, zoom_);
      const int32_t gx = static_cast<int32_t>(std::lround(gp.x - tlX));
      const int32_t gy = static_cast<int32_t>(std::lround(gp.y - tlY));
      if (gx >= -48 && gx <= kMapW + 48 && gy >= -48 && gy <= kMapH + 48) {
        const double mpp = core::map::metersPerPixel(static_cast<double>(snap.latE7) / 1e7, zoom_);
        int32_t accR = static_cast<int32_t>(std::lround(snap.estimatedAccuracyM() / mpp));
        if (accR < 9) accR = 9;
        if (accR > 42) accR = 42;
        strokeCircle(canvasBuf_, gx, gy, accR, rgb565(0x1E6B7DU));

        if (snap.speedMps > 0.8f) {
          const double rad = static_cast<double>(snap.courseDeg) * (core::map::kPi / 180.0);
          const int32_t hx = gx + static_cast<int32_t>(std::lround(13.0 * std::sin(rad)));
          const int32_t hy = gy - static_cast<int32_t>(std::lround(13.0 * std::cos(rad)));
          drawThickLine(canvasBuf_, gx, gy, hx, hy, cCyan, true);
        }

        fillCircle(canvasBuf_, gx, gy, 6, rgb565(ui::colors::kWhite));
        fillCircle(canvasBuf_, gx, gy, 4, cCyan);
      }
    }

    lv_obj_invalidate(canvas_);
    updateHud();
  }

  void updateHud() {
    const auto& cfg = gps_.config();
    const auto& snap = gps_.snapshot();
    char buf[48];

    // Style + Zoom pill
    const char* styleName = "Grid";
    if (tileCache_ != nullptr && tileCache_->styleCount() > 0 && styleIdx_ < tileCache_->styleCount()) {
      styleName = tileCache_->style(styleIdx_)->name;
    }
    snprintf(buf, sizeof(buf), "%s · Z%u", styleName, static_cast<unsigned>(zoom_));
    lv_label_set_text(styleLbl_, buf);

    // Top-right GPS + Node counter pill
    if (!cfg.enabled) {
      lv_obj_set_style_bg_color(gpsDot_, lv_color_hex(ui::colors::kTextMuted), 0);
    } else if (snap.hasFix) {
      lv_obj_set_style_bg_color(gpsDot_, lv_color_hex(ui::colors::kGpsFix), 0);
    } else {
      lv_obj_set_style_bg_color(gpsDot_, lv_color_hex(ui::colors::kTx), 0);
    }
    const char* fixTxt = !cfg.enabled ? "Off" : (snap.hasFix ? "3D" : "Wait");
    if (nodeCount_ > 0) {
      snprintf(buf, sizeof(buf), "%s · %u %s", fixTxt, static_cast<unsigned>(nodeCount_),
               nodeCount_ == 1 ? "node" : "nodes");
    } else {
      snprintf(buf, sizeof(buf), "%s fix", fixTxt);
    }
    lv_label_set_text(nodePillLbl_, buf);

    // Center button active glow when following live GPS
    if (followGps_) {
      lv_obj_set_style_bg_color(centerBtn_, lv_color_hex(ui::colors::kContainer), 0);
      lv_obj_set_style_image_recolor(centerIc_, lv_color_hex(ui::colors::kPrimary), 0);
    } else {
      lv_obj_set_style_bg_color(centerBtn_, lv_color_hex(ui::colors::kSheet), 0);
      lv_obj_set_style_image_recolor(centerIc_, lv_color_hex(ui::colors::kTextSecondary), 0);
    }

    // Scale bar
    const auto sb = core::map::computeScaleBar(viewLat_, zoom_, 64, cfg.imperialUnits);
    lv_obj_set_width(scaleBarLine_, sb.widthPx);
    lv_label_set_text(scaleLbl_, sb.label);

    // Bottom info pill
    if (focusedNodeIdx_ >= 0 && focusedNodeIdx_ < static_cast<int>(nodeCount_)) {
      const auto& nd = nodes_[focusedNodeIdx_];
      if (snap.hasFix) {
        const double d = core::map::distanceMeters(
            static_cast<double>(snap.latE7) / 1e7, static_cast<double>(snap.lonE7) / 1e7,
            static_cast<double>(nd.latE7) / 1e7, static_cast<double>(nd.lonE7) / 1e7);
        const double b = core::map::bearingDeg(
            static_cast<double>(snap.latE7) / 1e7, static_cast<double>(snap.lonE7) / 1e7,
            static_cast<double>(nd.latE7) / 1e7, static_cast<double>(nd.lonE7) / 1e7);
        char distBuf[16];
        core::map::formatDistance(d, cfg.imperialUnits, distBuf, sizeof(distBuf));
        snprintf(buf, sizeof(buf), "%.14s · %s %s",
                 nd.fullName[0] ? nd.fullName : nd.label, distBuf,
                 core::map::bearingToCardinal(b));
      } else {
        snprintf(buf, sizeof(buf), "%.18s", nd.fullName[0] ? nd.fullName : nd.label);
      }
      lv_obj_set_style_text_color(infoLbl_, lv_color_hex(ui::colors::kOnContainer), 0);
      lv_label_set_text(infoLbl_, buf);
    } else if (!hasTilesVisible_) {
      lv_obj_set_style_text_color(infoLbl_, lv_color_hex(ui::colors::kTxFg), 0);
      lv_label_set_text(infoLbl_, "No tiles here · Tap Get [D] to download");
    } else {
      char latS[20];
      char lonS[20];
      core::gnss::formatCoordinate(static_cast<int32_t>(std::lround(viewLat_ * 1e7)), true,
                                   core::CoordFormat::Decimal, latS, sizeof(latS));
      core::gnss::formatCoordinate(static_cast<int32_t>(std::lround(viewLon_ * 1e7)), false,
                                   core::CoordFormat::Decimal, lonS, sizeof(lonS));
      snprintf(buf, sizeof(buf), "%s  %s", latS, lonS);
      lv_obj_set_style_text_color(infoLbl_, lv_color_hex(ui::colors::kTextSecondary), 0);
      lv_label_set_text(infoLbl_, buf);
    }
  }

  static void onCanvasTouch(lv_event_t* e) {
    auto* self = static_cast<GpsMapScreen*>(lv_event_get_user_data(e));
    if (self == nullptr) return;
    lv_indev_t* indev = lv_indev_active();
    if (indev == nullptr || lv_indev_get_type(indev) != LV_INDEV_TYPE_POINTER) return;
    lv_point_t pt{};
    lv_indev_get_point(indev, &pt);

    const lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) {
      self->dragging_ = true;
      self->lastTouch_ = pt;
    } else if (code == LV_EVENT_PRESSING && self->dragging_) {
      const int32_t dx = pt.x - self->lastTouch_.x;
      const int32_t dy = pt.y - self->lastTouch_.y;
      if (std::abs(dx) >= 4 || std::abs(dy) >= 4) {
        self->lastTouch_ = pt;
        self->panByPixels(-dx, -dy);
        self->renderAll();
      }
    } else if (code == LV_EVENT_RELEASED) {
      self->dragging_ = false;
    }
  }

  static void onZoomInClick(lv_event_t* e) {
    auto* self = static_cast<GpsMapScreen*>(lv_event_get_user_data(e));
    if (self != nullptr) self->adjustZoom(+1);
  }

  static void onZoomOutClick(lv_event_t* e) {
    auto* self = static_cast<GpsMapScreen*>(lv_event_get_user_data(e));
    if (self != nullptr) self->adjustZoom(-1);
  }

  static void onCenterClick(lv_event_t* e) {
    auto* self = static_cast<GpsMapScreen*>(lv_event_get_user_data(e));
    if (self != nullptr) self->centerOnGps();
  }

  static void onStyleClick(lv_event_t* e) {
    auto* self = static_cast<GpsMapScreen*>(lv_event_get_user_data(e));
    if (self != nullptr) self->cycleStyle();
  }

  static void onNodeCycleClick(lv_event_t* e) {
    auto* self = static_cast<GpsMapScreen*>(lv_event_get_user_data(e));
    if (self != nullptr) self->cycleNodeFocus();
  }

  GpsService& gps_;
  MapNodeProviderFn nodeProvider_ = nullptr;
  void* nodeCtx_ = nullptr;
  ui::ScreenManager* mgr_ = nullptr;

  uint16_t* canvasBuf_ = nullptr;
  MapTileCache* tileCache_ = nullptr;

  lv_obj_t* canvas_ = nullptr;
  lv_obj_t* stylePill_ = nullptr;
  lv_obj_t* styleLbl_ = nullptr;
  lv_obj_t* nodePill_ = nullptr;
  lv_obj_t* gpsDot_ = nullptr;
  lv_obj_t* nodePillLbl_ = nullptr;
  lv_obj_t* centerBtn_ = nullptr;
  lv_obj_t* centerIc_ = nullptr;
  lv_obj_t* scaleBarLine_ = nullptr;
  lv_obj_t* scaleLbl_ = nullptr;
  lv_obj_t* infoLbl_ = nullptr;
  lv_obj_t* pinTags_[kMaxPinLabels]{};
  lv_obj_t* pinTagLbls_[kMaxPinLabels]{};

  double viewLat_ = kDefaultLat;
  double viewLon_ = kDefaultLon;
  uint8_t zoom_ = kDefaultZoom;
  uint8_t styleIdx_ = 0;
  bool followGps_ = true;
  bool showTrack_ = true;
  bool hasTilesVisible_ = false;
  bool dirty_ = true;

  bool dragging_ = false;
  lv_point_t lastTouch_{};

  MapNodePin nodes_[kMaxMapNodes]{};
  size_t nodeCount_ = 0;
  int focusedNodeIdx_ = -1;

  uint32_t lastGpsRev_ = 0;
  uint32_t lastRenderMs_ = 0;
};

}  // namespace

namespace detail {

ui::IScreen* createGpsMapScreen(GpsService& gps,
                                MapNodeProviderFn nodeProvider,
                                void* nodeProviderCtx) {
  return new GpsMapScreen(gps, nodeProvider, nodeProviderCtx);
}

}  // namespace detail

}  // namespace lily::gps
#endif  // !LILYOS_HEADLESS
