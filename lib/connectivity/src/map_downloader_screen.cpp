#if !defined(LILYOS_HEADLESS)
#include "lily/conn/conn_screens.hpp"

#include <Arduino.h>
#include <cstdio>
#include <cstring>
#include "lily/core/connectivity_types.hpp"
#include "lily/ui/components.hpp"
#include "lily/ui/icons.hpp"
#include "lily/ui/theme.hpp"

namespace lily::conn {

namespace {

WifiService* gMapWifi = nullptr;
MapDownloadService* gMapDl = nullptr;
gps::GpsService* gMapGps = nullptr;

void clearChrome(lv_obj_t* obj) {
  lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(obj, 0, 0);
  lv_obj_set_style_outline_width(obj, 0, 0);
  lv_obj_set_style_shadow_width(obj, 0, 0);
  lv_obj_set_style_pad_all(obj, 0, 0);
  lv_obj_set_style_radius(obj, 0, 0);
  lv_obj_set_scrollable(obj, false);
}

void goBack(void* ctx) {
  auto* mgr = static_cast<ui::ScreenManager*>(ctx);
  if (mgr != nullptr) mgr->pop();
}

void addDivider(lv_obj_t* parent) {
  lv_obj_t* d = lv_obj_create(parent);
  clearChrome(d);
  lv_obj_set_size(d, LV_PCT(100), 1);
  lv_obj_set_style_bg_color(d, lv_color_hex(ui::colors::kDivider), 0);
  lv_obj_set_style_bg_opa(d, LV_OPA_COVER, 0);
}

lv_obj_t* makeControlRow(lv_obj_t* card, const char* label) {
  lv_obj_t* row = lv_obj_create(card);
  clearChrome(row);
  lv_obj_set_size(row, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_style_pad_left(row, 10, 0);
  lv_obj_set_style_pad_right(row, 10, 0);
  lv_obj_set_style_pad_top(row, 6, 0);
  lv_obj_set_style_pad_bottom(row, 6, 0);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);

  lv_obj_t* lbl = lv_label_create(row);
  lv_label_set_text(lbl, label);
  lv_obj_set_style_text_font(lbl, ui::Theme::fontSecondary11(), 0);
  lv_obj_set_style_text_color(lbl, lv_color_hex(ui::colors::kTextSecondary), 0);
  return row;
}

lv_obj_t* makeMiniPill(lv_obj_t* parent,
                       const char* text,
                       uint32_t bgHex,
                       uint32_t fgHex,
                       lv_event_cb_t cb,
                       void* userData,
                       lv_group_t* group) {
  lv_obj_t* btn = lv_button_create(parent);
  clearChrome(btn);
  lv_obj_set_size(btn, LV_SIZE_CONTENT, 24);
  lv_obj_set_style_radius(btn, 12, 0);
  lv_obj_set_style_bg_color(btn, lv_color_hex(bgHex), 0);
  lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
  lv_obj_set_style_pad_left(btn, 9, 0);
  lv_obj_set_style_pad_right(btn, 9, 0);
  lv_obj_set_flex_flow(btn, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(btn, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_add_style(btn, ui::Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
  lv_obj_add_style(btn, ui::Theme::pressedStyle(), LV_STATE_PRESSED);

  lv_obj_t* lbl = lv_label_create(btn);
  lv_label_set_text(lbl, text);
  lv_obj_set_style_text_font(lbl, ui::Theme::fontLabel10(), 0);
  lv_obj_set_style_text_color(lbl, lv_color_hex(fgHex), 0);
  lv_obj_set_event_bubble(lbl, true);

  if (cb != nullptr) {
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, userData);
  }
  if (group != nullptr) {
    lv_group_add_obj(group, btn);
  }
  return btn;
}

class MapDownloaderScreen final : public ui::IScreen {
 public:
  core::ScreenId id() const override { return core::ScreenId::MapDownloader; }
  const char* title() const override { return "Offline Maps"; }

  void onCreate(lv_obj_t* root, lv_group_t* group, ui::ScreenManager& mgr) override {
    mgr_ = &mgr;
    group_ = group;
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(root, 0, 0);

    // Default center from GPS if locked, else SoCal preset
    if (gMapGps != nullptr && gMapGps->snapshot().hasFix) {
      sourceIdx_ = 0;  // GPS
      plan_.centerLatDeg = static_cast<double>(gMapGps->snapshot().latE7) / 1e7;
      plan_.centerLonDeg = static_cast<double>(gMapGps->snapshot().lonE7) / 1e7;
    } else {
      sourceIdx_ = 1;  // Presets
      const auto& p = core::conn::mapRegionPreset(presetIdx_);
      plan_.centerLatDeg = p.latDeg;
      plan_.centerLonDeg = p.lonDeg;
    }
    plan_.radiusKm = 10;
    plan_.minZoom = 4;
    plan_.maxZoom = 13;
    plan_.style = core::conn::MapStyleId::Dark;

    const auto hdr = ui::createAppHeader(root, "Offline Maps", false, goBack, &mgr, group);
    wifiPillBtn_ = makeMiniPill(
        hdr.rightSlot, "Wi-Fi", ui::colors::kControlOff, ui::colors::kTextSecondary,
        [](lv_event_t* e) {
          static_cast<MapDownloaderScreen*>(lv_event_get_user_data(e))
              ->mgr_->push(core::ScreenId::WifiSettings);
        },
        this, group);

    lv_obj_t* body = lv_obj_create(root);
    clearChrome(body);
    lv_obj_set_size(body, ui::layout::kScreenW, 186);
    lv_obj_set_scrollable(body, true);
    lv_obj_set_scroll_dir(body, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(body, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_pad_left(body, 10, 0);
    lv_obj_set_style_pad_right(body, 10, 0);
    lv_obj_set_style_pad_top(body, 4, 0);
    lv_obj_set_style_pad_bottom(body, 14, 0);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(body, 6, 0);

    // ---- Card 1: Region Source ----
    lv_obj_t* regionCard = ui::createGroupedList(body, 300);

    lv_obj_t* srcRow = makeControlRow(regionCard, "Region");
    static constexpr ui::SegmentedOption kSrcOpts[3] = {{"GPS"}, {"Presets"}, {"Search"}};
    srcSeg_.create(
        srcRow, kSrcOpts, 3, sourceIdx_, false,
        [](int32_t idx, void* ctx) {
          auto* self = static_cast<MapDownloaderScreen*>(ctx);
          self->sourceIdx_ = static_cast<size_t>(idx);
          self->applySelectedSource();
          self->syncAll();
        },
        this, group);

    addDivider(regionCard);

    // Sub-view 1A: GPS coordinate readout
    gpsInfoRow_ = lv_obj_create(regionCard);
    clearChrome(gpsInfoRow_);
    lv_obj_set_size(gpsInfoRow_, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_left(gpsInfoRow_, 10, 0);
    lv_obj_set_style_pad_right(gpsInfoRow_, 10, 0);
    lv_obj_set_style_pad_top(gpsInfoRow_, 7, 0);
    lv_obj_set_style_pad_bottom(gpsInfoRow_, 7, 0);
    gpsInfoLbl_ = lv_label_create(gpsInfoRow_);
    lv_obj_set_style_text_font(gpsInfoLbl_, ui::Theme::fontMono12(), 0);
    lv_obj_set_style_text_color(gpsInfoLbl_, lv_color_hex(ui::colors::kOnContainer), 0);

    // Sub-view 1B: Curated Presets cycler row
    ui::ListRowSpec presetSpec{};
    presetSpec.title = "City";
    presetSpec.value = core::conn::mapRegionPreset(presetIdx_).name;
    presetSpec.rightKind = ui::RowRightKind::ValueChevron;
    presetSpec.showTopDivider = false;
    presetSpec.onClick = [](void* ctx) {
      auto* self = static_cast<MapDownloaderScreen*>(ctx);
      self->presetIdx_ = (self->presetIdx_ + 1U) % core::conn::kMapRegionPresetCount;
      self->applySelectedSource();
      self->syncAll();
    };
    presetSpec.ctx = this;
    presetParts_ = ui::addListRow(regionCard, presetSpec, group);

    // Sub-view 1C: City search / lat,lon input
    searchRow_ = lv_obj_create(regionCard);
    clearChrome(searchRow_);
    lv_obj_set_size(searchRow_, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(searchRow_, 8, 0);
    lv_obj_set_flex_flow(searchRow_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(searchRow_, 5, 0);

    lv_obj_t* searchInputLine = lv_obj_create(searchRow_);
    clearChrome(searchInputLine);
    lv_obj_set_size(searchInputLine, LV_PCT(100), 28);
    lv_obj_set_flex_flow(searchInputLine, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(searchInputLine, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(searchInputLine, 6, 0);

    searchTa_ = lv_textarea_create(searchInputLine);
    lv_textarea_set_one_line(searchTa_, true);
    lv_textarea_set_max_length(searchTa_, 48);
    lv_textarea_set_placeholder_text(searchTa_, "City or lat, lon");
    lv_obj_set_height(searchTa_, 28);
    lv_obj_set_flex_grow(searchTa_, 1);
    lv_obj_set_style_radius(searchTa_, 8, 0);
    lv_obj_set_style_bg_color(searchTa_, lv_color_hex(ui::colors::kTile), 0);
    lv_obj_set_style_bg_opa(searchTa_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(searchTa_, 0, 0);
    lv_obj_set_style_border_width(searchTa_, 1, LV_STATE_FOCUS_KEY);
    lv_obj_set_style_border_color(searchTa_, lv_color_hex(ui::colors::kPrimary), LV_STATE_FOCUS_KEY);
    lv_obj_set_style_pad_left(searchTa_, 7, 0);
    lv_obj_set_style_pad_right(searchTa_, 7, 0);
    lv_obj_set_style_pad_top(searchTa_, 6, 0);
    lv_obj_set_style_text_font(searchTa_, ui::Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(searchTa_, lv_color_hex(ui::colors::kTextPrimary), 0);
    lv_obj_set_style_text_color(searchTa_, lv_color_hex(ui::colors::kTextMuted),
                                LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_scroll_on_focus(searchTa_, true);
    lv_obj_add_event_cb(
        searchTa_,
        [](lv_event_t* e) {
          static_cast<MapDownloaderScreen*>(lv_event_get_user_data(e))->triggerSearch();
        },
        LV_EVENT_READY, this);
    if (group != nullptr) lv_group_add_obj(group, searchTa_);

    makeMiniPill(
        searchInputLine, "Find", ui::colors::kContainer, ui::colors::kOnContainer,
        [](lv_event_t* e) {
          static_cast<MapDownloaderScreen*>(lv_event_get_user_data(e))->triggerSearch();
        },
        this, group);

    searchResLbl_ = lv_label_create(searchRow_);
    lv_label_set_long_mode(searchResLbl_, LV_LABEL_LONG_DOT);
    lv_obj_set_width(searchResLbl_, LV_PCT(100));
    lv_obj_set_style_text_font(searchResLbl_, ui::Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(searchResLbl_, lv_color_hex(ui::colors::kTextSecondary), 0);

    // ---- Card 2: Radius, Detail, Style ----
    lv_obj_t* optCard = ui::createGroupedList(body, 300);

    lv_obj_t* radRow = makeControlRow(optCard, "Radius");
    static constexpr ui::SegmentedOption kRadOpts[3] = {{"10 km"}, {"25 km"}, {"60 km"}};
    radSeg_.create(
        radRow, kRadOpts, 3, 0, false,
        [](int32_t idx, void* ctx) {
          auto* self = static_cast<MapDownloaderScreen*>(ctx);
          static constexpr uint16_t kRadii[3] = {10, 25, 60};
          self->plan_.radiusKm = kRadii[idx >= 0 && idx < 3 ? idx : 0];
          self->clearConfirm_ = false;
          self->syncAll();
        },
        this, group);

    addDivider(optCard);
    lv_obj_t* detRow = makeControlRow(optCard, "Detail");
    static constexpr ui::SegmentedOption kDetOpts[3] = {{"Z11"}, {"Z13"}, {"Z14"}};
    detSeg_.create(
        detRow, kDetOpts, 3, 1, false,
        [](int32_t idx, void* ctx) {
          auto* self = static_cast<MapDownloaderScreen*>(ctx);
          static constexpr uint8_t kMaxZ[3] = {11, 13, 14};
          self->plan_.maxZoom = kMaxZ[idx >= 0 && idx < 3 ? idx : 1];
          self->clearConfirm_ = false;
          self->syncAll();
        },
        this, group);

    addDivider(optCard);
    lv_obj_t* styRow = makeControlRow(optCard, "Style");
    static constexpr ui::SegmentedOption kStyOpts[4] = {{"Dark"}, {"Street"}, {"Topo"}, {"Sat"}};
    stySeg_.create(
        styRow, kStyOpts, 4, 0, false,
        [](int32_t idx, void* ctx) {
          auto* self = static_cast<MapDownloaderScreen*>(ctx);
          self->plan_.style = static_cast<core::conn::MapStyleId>(idx >= 0 && idx < 4 ? idx : 0);
          self->clearConfirm_ = false;
          self->syncAll();
        },
        this, group);

    // ---- Card 3: Estimate, Progress & Actions ----
    lv_obj_t* dlCard = lv_obj_create(body);
    clearChrome(dlCard);
    lv_obj_set_width(dlCard, 300);
    lv_obj_set_height(dlCard, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(dlCard, 12, 0);
    lv_obj_set_style_bg_color(dlCard, lv_color_hex(ui::colors::kGroup), 0);
    lv_obj_set_style_bg_opa(dlCard, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(dlCard, 9, 0);
    lv_obj_set_flex_flow(dlCard, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(dlCard, 6, 0);

    estLbl_ = lv_label_create(dlCard);
    lv_label_set_long_mode(estLbl_, LV_LABEL_LONG_DOT);
    lv_obj_set_width(estLbl_, LV_PCT(100));
    lv_obj_set_style_text_font(estLbl_, ui::Theme::fontMono12(), 0);
    lv_obj_set_style_text_color(estLbl_, lv_color_hex(ui::colors::kTextPrimary), 0);

    progBar_ = lv_bar_create(dlCard);
    lv_obj_set_size(progBar_, LV_PCT(100), 6);
    lv_bar_set_range(progBar_, 0, 100);
    lv_bar_set_value(progBar_, 0, LV_ANIM_OFF);
    lv_obj_set_style_radius(progBar_, 3, LV_PART_MAIN);
    lv_obj_set_style_bg_color(progBar_, lv_color_hex(ui::colors::kTrack), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(progBar_, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(progBar_, 3, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(progBar_, lv_color_hex(ui::colors::kPrimary), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(progBar_, LV_OPA_COVER, LV_PART_INDICATOR);

    statusLbl_ = lv_label_create(dlCard);
    lv_label_set_long_mode(statusLbl_, LV_LABEL_LONG_DOT);
    lv_obj_set_width(statusLbl_, LV_PCT(100));
    lv_obj_set_style_text_font(statusLbl_, ui::Theme::fontSecondary11(), 0);
    lv_obj_set_style_text_color(statusLbl_, lv_color_hex(ui::colors::kTextSecondary), 0);

    lv_obj_t* btnRow = lv_obj_create(dlCard);
    clearChrome(btnRow);
    lv_obj_set_size(btnRow, LV_PCT(100), 26);
    lv_obj_set_flex_flow(btnRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(btnRow, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(btnRow, 6, 0);

    dlBtn_ = lv_button_create(btnRow);
    clearChrome(dlBtn_);
    lv_obj_set_height(dlBtn_, 26);
    lv_obj_set_flex_grow(dlBtn_, 1);
    lv_obj_set_style_radius(dlBtn_, 13, 0);
    lv_obj_set_style_bg_opa(dlBtn_, LV_OPA_COVER, 0);
    lv_obj_set_flex_flow(dlBtn_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(dlBtn_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_style(dlBtn_, ui::Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
    lv_obj_add_style(dlBtn_, ui::Theme::pressedStyle(), LV_STATE_PRESSED);
    dlBtnLbl_ = lv_label_create(dlBtn_);
    lv_obj_set_style_text_font(dlBtnLbl_, ui::Theme::fontBody12(), 0);
    lv_obj_set_event_bubble(dlBtnLbl_, true);
    lv_obj_add_event_cb(
        dlBtn_,
        [](lv_event_t* e) {
          static_cast<MapDownloaderScreen*>(lv_event_get_user_data(e))->onDownloadOrCancel();
        },
        LV_EVENT_CLICKED, this);
    if (group != nullptr) lv_group_add_obj(group, dlBtn_);

    openMapBtn_ = makeMiniPill(
        btnRow, "Map", ui::colors::kContainer, ui::colors::kOnContainer,
        [](lv_event_t* e) {
          static_cast<MapDownloaderScreen*>(lv_event_get_user_data(e))->openRegionOnMap();
        },
        this, group);

    clearBtn_ = makeMiniPill(
        btnRow, "Clear", 0x3B1A24U, 0xFF90ACU,
        [](lv_event_t* e) {
          static_cast<MapDownloaderScreen*>(lv_event_get_user_data(e))->onClearStyleClick();
        },
        this, group);

    applySelectedSource();
    syncAll();
  }

  void onShow(ui::ScreenManager&) override { syncAll(); }

  bool onShortcutKey(char ch, ui::ScreenManager&) override {
    if (ch == 'd' || ch == 'D') {
      onDownloadOrCancel();
      return true;
    }
    if (ch == 'm' || ch == 'M') {
      openRegionOnMap();
      return true;
    }
    return false;
  }

  void onTick(uint32_t, ui::ScreenManager&) override {
    bool needSync = false;
    if (gMapDl != nullptr) {
      const auto geo = gMapDl->consumeGeocodeResult();
      if (geo.ready) {
        if (geo.ok) {
          plan_.centerLatDeg = geo.latDeg;
          plan_.centerLonDeg = geo.lonDeg;
          hasSearchResult_ = true;
          snprintf(searchName_, sizeof(searchName_), "%s", geo.displayName);
          if (mgr_ != nullptr) {
            mgr_->showToast("Location updated", ui::ToastTone::Success, 1600);
          }
        } else if (mgr_ != nullptr) {
          mgr_->showToast("City not found", ui::ToastTone::Warn, 1800);
        }
        needSync = true;
      }

      const uint32_t dlRev = gMapDl->revision();
      if (dlRev != lastDlRev_) {
        lastDlRev_ = dlRev;
        needSync = true;
      }
    }
    if (gMapWifi != nullptr) {
      const uint32_t wRev = gMapWifi->revision();
      if (wRev != lastWifiRev_) {
        lastWifiRev_ = wRev;
        needSync = true;
      }
    }
    if (needSync) {
      syncAll();
    }
  }

 private:
  void applySelectedSource() {
    clearConfirm_ = false;
    if (sourceIdx_ == 0) {
      if (gMapGps != nullptr && gMapGps->snapshot().hasFix) {
        plan_.centerLatDeg = static_cast<double>(gMapGps->snapshot().latE7) / 1e7;
        plan_.centerLonDeg = static_cast<double>(gMapGps->snapshot().lonE7) / 1e7;
      } else if (gMapGps != nullptr && gMapGps->trackCount() > 0) {
        const auto pt = gMapGps->trackPointAt(gMapGps->trackCount() - 1);
        plan_.centerLatDeg = static_cast<double>(pt.latE7) / 1e7;
        plan_.centerLonDeg = static_cast<double>(pt.lonE7) / 1e7;
      }
    } else if (sourceIdx_ == 1) {
      const auto& p = core::conn::mapRegionPreset(presetIdx_);
      plan_.centerLatDeg = p.latDeg;
      plan_.centerLonDeg = p.lonDeg;
    }
  }

  void triggerSearch() {
    if (gMapDl == nullptr || searchTa_ == nullptr || mgr_ == nullptr) return;
    const char* q = lv_textarea_get_text(searchTa_);
    if (q == nullptr || q[0] == '\0') {
      mgr_->showToast("Enter city name or lat, lon", ui::ToastTone::Warn, 1600);
      return;
    }
    const auto err = gMapDl->startGeocode(q);
    if (err == core::Error::Blocked) {
      mgr_->showToast("Connect Wi-Fi to search cities", ui::ToastTone::Warn, 2000);
    } else if (err == core::Error::BusBusy) {
      mgr_->showToast("Busy — wait or cancel first", ui::ToastTone::Warn, 1600);
    }
    syncAll();
  }

  void onDownloadOrCancel() {
    if (gMapDl == nullptr || mgr_ == nullptr) return;
    if (gMapDl->isBusy()) {
      gMapDl->cancel();
      syncAll();
      return;
    }
    clearConfirm_ = false;
    if (sourceIdx_ == 0) applySelectedSource();

    const auto err = gMapDl->startDownload(plan_);
    if (err == core::Error::Blocked) {
      mgr_->showToast("Connect to Wi-Fi first", ui::ToastTone::Warn, 2000);
    } else if (err == core::Error::NotFound) {
      mgr_->showToast("No MicroSD card mounted", ui::ToastTone::Alert, 2000);
    } else if (err == core::Error::OutOfMemory) {
      mgr_->showToast("Low RAM · turn off Bluetooth", ui::ToastTone::Warn, 2200);
    } else if (err == core::Error::Ok) {
      mgr_->showToast("Downloading tiles to SD...", ui::ToastTone::Info, 1600);
    }
    syncAll();
  }

  void onClearStyleClick() {
    if (gMapDl == nullptr || mgr_ == nullptr) return;
    if (gMapDl->isBusy()) {
      mgr_->showToast("Stop active job first", ui::ToastTone::Warn, 1500);
      return;
    }
    const char* dirName = core::conn::mapStyleDirName(plan_.style);
    if (!clearConfirm_) {
      clearConfirm_ = true;
      char msg[48];
      snprintf(msg, sizeof(msg), "Tap Clear again to wipe /maps/%s", dirName);
      mgr_->showToast(msg, ui::ToastTone::Warn, 2500);
      syncAll();
      return;
    }
    clearConfirm_ = false;
    gMapDl->startClearStyle(plan_.style);
    syncAll();
  }

  void openRegionOnMap() {
    if (mgr_ == nullptr) return;
    if (gMapGps != nullptr) {
      const uint8_t targetZ = plan_.maxZoom >= 12 ? 12 : plan_.maxZoom;
      gMapGps->setMapJumpTarget(plan_.centerLatDeg, plan_.centerLonDeg, targetZ,
                                core::conn::mapStyleLabel(plan_.style));
    }
    mgr_->push(core::ScreenId::GpsMap);
  }

  void syncAll() {
    if (gMapDl != nullptr) lastDlRev_ = gMapDl->revision();
    if (gMapWifi != nullptr) lastWifiRev_ = gMapWifi->revision();

    // Header Wi-Fi badge
    if (wifiPillBtn_ != nullptr) {
      const bool wifiOk = (gMapWifi != nullptr && gMapWifi->isConnected());
      lv_obj_set_style_bg_color(
          wifiPillBtn_, lv_color_hex(wifiOk ? 0x163B2DU : ui::colors::kControlOff), 0);
      lv_obj_t* lbl = lv_obj_get_child(wifiPillBtn_, 0);
      if (lbl != nullptr) {
        lv_label_set_text(lbl, wifiOk ? "Wi-Fi OK" : "Wi-Fi Off");
        lv_obj_set_style_text_color(
            lbl, lv_color_hex(wifiOk ? 0x7AE7B7U : ui::colors::kTextSecondary), 0);
      }
    }

    // Source sub-view visibility
    lv_obj_set_hidden(gpsInfoRow_, sourceIdx_ != 0);
    lv_obj_set_hidden(presetParts_.row, sourceIdx_ != 1);
    lv_obj_set_hidden(searchRow_, sourceIdx_ != 2);

    if (sourceIdx_ == 0 && gpsInfoLbl_ != nullptr) {
      char buf[52];
      const bool hasFix = (gMapGps != nullptr && gMapGps->snapshot().hasFix);
      snprintf(buf, sizeof(buf), "%.4f, %.4f · %s", plan_.centerLatDeg, plan_.centerLonDeg,
               hasFix ? "3D Fix" : "Last Pos");
      lv_label_set_text(gpsInfoLbl_, buf);
    } else if (sourceIdx_ == 1 && presetParts_.valueLabel != nullptr) {
      lv_label_set_text(presetParts_.valueLabel, core::conn::mapRegionPreset(presetIdx_).name);
    } else if (sourceIdx_ == 2 && searchResLbl_ != nullptr) {
      if (hasSearchResult_) {
        char buf[64];
        snprintf(buf, sizeof(buf), "%.32s (%.3f, %.3f)", searchName_, plan_.centerLatDeg,
                 plan_.centerLonDeg);
        lv_label_set_text(searchResLbl_, buf);
        lv_obj_set_style_text_color(searchResLbl_, lv_color_hex(0x7FE3A0U), 0);
      } else {
        lv_label_set_text(searchResLbl_, "Type city (e.g. Austin TX) or lat, lon & press Enter");
        lv_obj_set_style_text_color(searchResLbl_, lv_color_hex(ui::colors::kTextSecondary), 0);
      }
    }

    // Estimate line
    const auto est = core::conn::estimateMapDownload(plan_);
    char sizeBuf[20]{};
    core::conn::formatByteSize(static_cast<uint64_t>(est.estKb) * 1024ULL, sizeBuf,
                               sizeof(sizeBuf));
    char estLine[64];
    snprintf(estLine, sizeof(estLine), "~%lu tiles · ~%s -> /maps/%s",
             static_cast<unsigned long>(est.tileCount), sizeBuf,
             core::conn::mapDownloadTargetDir(plan_.style));
    lv_label_set_text(estLbl_, estLine);

    // Progress bar + status + buttons
    const auto prog = gMapDl != nullptr ? gMapDl->snapshot() : MapDownloadProgress{};
    const bool busy = (prog.job != MapJobKind::Idle);

    int32_t pct = 0;
    if (prog.job == MapJobKind::Downloading && prog.totalTiles > 0) {
      pct = static_cast<int32_t>((prog.doneTiles * 100U) / prog.totalTiles);
    } else if (prog.lastSucceeded && prog.doneTiles > 0) {
      pct = 100;
    }
    lv_bar_set_value(progBar_, pct, LV_ANIM_OFF);
    lv_label_set_text(statusLbl_, prog.status[0] != '\0' ? prog.status : "Ready");
    lv_obj_set_style_text_color(
        statusLbl_,
        lv_color_hex(busy ? ui::colors::kPrimary
                          : (prog.lastSucceeded ? 0x7FE3A0U : ui::colors::kTextSecondary)),
        0);

    if (busy) {
      lv_obj_set_style_bg_color(dlBtn_, lv_color_hex(0x5A1F2DU), 0);
      lv_obj_set_style_text_color(dlBtnLbl_, lv_color_hex(0xFF90ACU), 0);
      lv_label_set_text(dlBtnLbl_, "Cancel");
    } else {
      lv_obj_set_style_bg_color(dlBtn_, lv_color_hex(ui::colors::kPrimary), 0);
      lv_obj_set_style_text_color(dlBtnLbl_, lv_color_hex(ui::colors::kOnPrimary), 0);
      lv_label_set_text(dlBtnLbl_, "Download [D]");
    }

    if (clearBtn_ != nullptr) {
      lv_obj_t* cl = lv_obj_get_child(clearBtn_, 0);
      if (cl != nullptr) {
        lv_label_set_text(cl, clearConfirm_ ? "Confirm?" : "Clear");
      }
    }
  }

  ui::ScreenManager* mgr_ = nullptr;
  lv_group_t* group_ = nullptr;
  lv_obj_t* wifiPillBtn_ = nullptr;

  ui::SegmentedControl srcSeg_{};
  lv_obj_t* gpsInfoRow_ = nullptr;
  lv_obj_t* gpsInfoLbl_ = nullptr;
  ui::ListRowParts presetParts_{};
  lv_obj_t* searchRow_ = nullptr;
  lv_obj_t* searchTa_ = nullptr;
  lv_obj_t* searchResLbl_ = nullptr;

  ui::SegmentedControl radSeg_{};
  ui::SegmentedControl detSeg_{};
  ui::SegmentedControl stySeg_{};

  lv_obj_t* estLbl_ = nullptr;
  lv_obj_t* progBar_ = nullptr;
  lv_obj_t* statusLbl_ = nullptr;
  lv_obj_t* dlBtn_ = nullptr;
  lv_obj_t* dlBtnLbl_ = nullptr;
  lv_obj_t* openMapBtn_ = nullptr;
  lv_obj_t* clearBtn_ = nullptr;

  size_t sourceIdx_ = 1;
  size_t presetIdx_ = 0;
  bool hasSearchResult_ = false;
  bool clearConfirm_ = false;
  char searchName_[64]{};
  core::conn::MapDownloadPlan plan_{};

  uint32_t lastDlRev_ = 0;
  uint32_t lastWifiRev_ = 0;
};

}  // namespace

void registerMapDownloaderScreen(ui::ScreenManager& mgr,
                                 WifiService& wifi,
                                 MapDownloadService& mapDl,
                                 gps::GpsService& gps) {
  gMapWifi = &wifi;
  gMapDl = &mapDl;
  gMapGps = &gps;
  mgr.registerScreen(core::ScreenId::MapDownloader,
                     []() -> ui::IScreen* { return new MapDownloaderScreen(); });
}

}  // namespace lily::conn
#endif
