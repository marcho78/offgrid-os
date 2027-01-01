#include "lily/ui/home_screen.hpp"

#include <cstdio>
#include <cstring>
#include <esp_heap_caps.h>
#include "lily/core/version.hpp"
#include "lily/ui/components.hpp"
#include "lily/ui/icons.hpp"
#include "lily/ui/theme.hpp"

namespace lily::ui {

namespace {

void clearChrome(lv_obj_t* obj) {
  lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(obj, 0, 0);
  lv_obj_set_style_pad_all(obj, 0, 0);
  lv_obj_set_style_radius(obj, 0, 0);
  lv_obj_set_scrollable(obj, false);
}

lv_obj_t* createScrollBody(lv_obj_t* parent, int32_t padBottom = 14) {
  lv_obj_t* body = lv_obj_create(parent);
  clearChrome(body);
  lv_obj_set_width(body, layout::kScreenW);
  lv_obj_set_flex_grow(body, 1);
  lv_obj_set_scrollable(body, true);
  lv_obj_set_scrollbar_mode(body, LV_SCROLLBAR_MODE_AUTO);
  lv_obj_set_style_pad_left(body, layout::kMargin, 0);
  lv_obj_set_style_pad_right(body, layout::kMargin, 0);
  lv_obj_set_style_pad_top(body, 4, 0);
  lv_obj_set_style_pad_bottom(body, padBottom, 0);
  lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(body, 8, 0);
  return body;
}

void goBack(void* ctx) {
  static_cast<ScreenManager*>(ctx)->pop();
}

// ============================================================
// 1. HomeScreen (Exact 320x240 3x2 Apple+Material 3 Launcher)
// ============================================================

class HomeScreen final : public IScreen {
 public:
  core::ScreenId id() const override { return core::ScreenId::Home; }
  const char* title() const override { return "Home"; }

  void onCreate(lv_obj_t* root, lv_group_t* group, ScreenManager& mgr) override {
    mgr_ = &mgr;
    group_ = group;

    // Context header (24 px): Date/Title left · Listening dot + frequency right
    lv_obj_t* ctxBar = lv_obj_create(root);
    clearChrome(ctxBar);
    lv_obj_set_size(ctxBar, layout::kScreenW, 24);
    lv_obj_set_pos(ctxBar, 0, 0);
    lv_obj_set_style_pad_left(ctxBar, 12, 0);
    lv_obj_set_style_pad_right(ctxBar, 12, 0);
    lv_obj_set_style_pad_top(ctxBar, 2, 0);
    lv_obj_set_flex_flow(ctxBar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(ctxBar, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    dateLbl_ = lv_label_create(ctxBar);
    lv_obj_set_style_text_font(dateLbl_, Theme::fontTitle15(), 0);
    lv_obj_set_style_text_color(dateLbl_, lv_color_hex(colors::kTextPrimary), 0);

    lv_obj_t* radioPill = lv_button_create(ctxBar);
    clearChrome(radioPill);
    lv_obj_set_size(radioPill, LV_SIZE_CONTENT, 20);
    lv_obj_set_style_radius(radioPill, 10, 0);
    lv_obj_set_style_bg_color(radioPill, lv_color_hex(colors::kTile), 0);
    lv_obj_set_style_bg_opa(radioPill, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(radioPill, lv_color_hex(colors::kDivider), 0);
    lv_obj_set_style_border_width(radioPill, 1, 0);
    lv_obj_set_style_pad_left(radioPill, 7, 0);
    lv_obj_set_style_pad_right(radioPill, 7, 0);
    lv_obj_set_flex_flow(radioPill, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(radioPill, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(radioPill, 5, 0);
    lv_obj_add_style(radioPill, Theme::pressedStyle(), LV_STATE_PRESSED);
    lv_obj_add_event_cb(
        radioPill,
        [](lv_event_t* e) {
          auto* self = static_cast<HomeScreen*>(lv_event_get_user_data(e));
          if (self == nullptr || self->mgr_ == nullptr) return;
          if (self->mgr_->hooks().onRadioProfileSwitched != nullptr) {
            const uint8_t next = (self->mgr_->state().loraProfile == 1U) ? 0U : 1U;
            self->mgr_->hooks().onRadioProfileSwitched(next, self->mgr_->hooks().radioCtx);
            self->refreshTiles(*self->mgr_);
          }
        },
        LV_EVENT_CLICKED, this);

    radioDot_ = lv_obj_create(radioPill);
    clearChrome(radioDot_);
    lv_obj_set_size(radioDot_, 6, 6);
    lv_obj_set_style_radius(radioDot_, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(radioDot_, LV_OPA_COVER, 0);
    lv_obj_set_event_bubble(radioDot_, true);

    radioLbl_ = lv_label_create(radioPill);
    lv_obj_set_style_text_font(radioLbl_, Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(radioLbl_, lv_color_hex(colors::kTextPrimary), 0);
    lv_obj_set_event_bubble(radioLbl_, true);

    // 3x2 App Tile Grid (6 tiles: 96x74 each, 6px gap -> exact 300x154)
    struct TileDef {
      core::ScreenId target;
      const char* name;
      const lv_image_dsc_t* icon;
      colors::IconHue hue;
    };
    static constexpr TileDef kTiles[6] = {
        {core::ScreenId::Messages, "Messages", &lily_icon_messages, colors::kHueMessages},
        {core::ScreenId::Radio, "Radio", &lily_icon_radio, colors::kHueRadio},
        {core::ScreenId::Gps, "GPS", &lily_icon_gps, colors::kHueGps},
        {core::ScreenId::Sound, "Sound", &lily_icon_sound, colors::kHueSound},
        {core::ScreenId::Apps, "Apps", &lily_icon_apps, colors::kHueApps},
        {core::ScreenId::Settings, "Settings", &lily_icon_settings, colors::kHueSystem},
    };

    for (size_t i = 0; i < 6; ++i) {
      const int32_t col = static_cast<int32_t>(i % 3);
      const int32_t row = static_cast<int32_t>(i / 3);
      const int32_t x = 10 + col * (96 + 6);
      const int32_t y = 30 + row * (74 + 6);

      lv_obj_t* tile = lv_button_create(root);
      lv_obj_set_scrollable(tile, false);
      lv_obj_add_style(tile, Theme::tileStyle(), 0);
      lv_obj_add_style(tile, Theme::tileFocusStyle(), LV_STATE_FOCUS_KEY);
      lv_obj_add_style(tile, Theme::pressedStyle(), LV_STATE_PRESSED);
      lv_obj_set_size(tile, 96, layout::kTileH);
      lv_obj_set_pos(tile, x, y);
      lv_obj_set_style_pad_top(tile, 8, 0);
      lv_obj_set_style_pad_bottom(tile, 7, 0);
      lv_obj_set_style_pad_left(tile, 9, 0);
      lv_obj_set_style_pad_right(tile, 9, 0);
      lv_obj_set_flex_flow(tile, LV_FLEX_FLOW_COLUMN);
      lv_obj_set_flex_align(tile, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START,
                            LV_FLEX_ALIGN_START);
      lv_obj_set_overflow_visible(tile, false);
      lv_obj_set_user_data(tile, reinterpret_cast<void*>(static_cast<uintptr_t>(kTiles[i].target)));
      lv_obj_add_event_cb(tile, onTileClick, LV_EVENT_CLICKED, this);

      // Top row inside tile: 24x24 tinted icon well + optional badge on right
      lv_obj_t* topRow = lv_obj_create(tile);
      clearChrome(topRow);
      lv_obj_set_size(topRow, LV_PCT(100), 24);
      lv_obj_set_flex_flow(topRow, LV_FLEX_FLOW_ROW);
      lv_obj_set_flex_align(topRow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_START,
                            LV_FLEX_ALIGN_START);
      lv_obj_set_event_bubble(topRow, true);

      createIconWell(topRow, kTiles[i].icon, kTiles[i].hue, 24, 7);

      if (i == 0) {  // Messages unread badge
        unreadBadge_ = lv_obj_create(topRow);
        clearChrome(unreadBadge_);
        lv_obj_set_size(unreadBadge_, LV_SIZE_CONTENT, 15);
        lv_obj_set_style_min_width(unreadBadge_, 15, 0);
        lv_obj_set_style_radius(unreadBadge_, 8, 0);
        lv_obj_set_style_bg_color(unreadBadge_, lv_color_hex(colors::kAlert), 0);
        lv_obj_set_style_bg_opa(unreadBadge_, LV_OPA_COVER, 0);
        lv_obj_set_style_pad_left(unreadBadge_, 4, 0);
        lv_obj_set_style_pad_right(unreadBadge_, 4, 0);
        lv_obj_set_flex_flow(unreadBadge_, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(unreadBadge_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER);
        lv_obj_set_event_bubble(unreadBadge_, true);
        unreadLbl_ = lv_label_create(unreadBadge_);
        lv_obj_set_style_text_font(unreadLbl_, Theme::fontKeycap9(), 0);
        lv_obj_set_style_text_color(unreadLbl_, lv_color_hex(colors::kWhite), 0);
      } else if (i == 1) {  // Radio 4-bar cyan signal meter
        lv_obj_t* sig = lv_obj_create(topRow);
        clearChrome(sig);
        lv_obj_set_size(sig, 14, 10);
        lv_obj_set_flex_flow(sig, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(sig, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_END,
                              LV_FLEX_ALIGN_END);
        lv_obj_set_event_bubble(sig, true);
        static constexpr int32_t kH[4] = {3, 5, 7, 10};
        for (int b = 0; b < 4; ++b) {
          radioBars_[b] = lv_obj_create(sig);
          clearChrome(radioBars_[b]);
          lv_obj_set_size(radioBars_[b], 2, kH[b]);
          lv_obj_set_style_radius(radioBars_[b], 1, 0);
          lv_obj_set_style_bg_opa(radioBars_[b], LV_OPA_COVER, 0);
        }
      } else if (i == 2) {  // GPS 3D / WAIT badge
        gpsBadge_ = lv_obj_create(topRow);
        clearChrome(gpsBadge_);
        lv_obj_set_size(gpsBadge_, LV_SIZE_CONTENT, 14);
        lv_obj_set_style_radius(gpsBadge_, 7, 0);
        lv_obj_set_style_bg_opa(gpsBadge_, LV_OPA_COVER, 0);
        lv_obj_set_style_pad_left(gpsBadge_, 5, 0);
        lv_obj_set_style_pad_right(gpsBadge_, 5, 0);
        lv_obj_set_flex_flow(gpsBadge_, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(gpsBadge_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER);
        lv_obj_set_event_bubble(gpsBadge_, true);
        gpsBadgeLbl_ = lv_label_create(gpsBadge_);
        lv_obj_set_style_text_font(gpsBadgeLbl_, Theme::fontKeycap9(), 0);
      } else if (i == 4) {  // Apps SD badge
        sdBadge_ = lv_obj_create(topRow);
        clearChrome(sdBadge_);
        lv_obj_set_size(sdBadge_, LV_SIZE_CONTENT, 14);
        lv_obj_set_style_radius(sdBadge_, 7, 0);
        lv_obj_set_style_bg_color(sdBadge_, lv_color_hex(colors::kContainer), 0);
        lv_obj_set_style_bg_opa(sdBadge_, LV_OPA_COVER, 0);
        lv_obj_set_style_pad_left(sdBadge_, 5, 0);
        lv_obj_set_style_pad_right(sdBadge_, 5, 0);
        lv_obj_set_flex_flow(sdBadge_, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(sdBadge_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER);
        lv_obj_set_event_bubble(sdBadge_, true);
        lv_obj_t* sdLbl = lv_label_create(sdBadge_);
        lv_label_set_text(sdLbl, "SD");
        lv_obj_set_style_text_font(sdLbl, Theme::fontKeycap9(), 0);
        lv_obj_set_style_text_color(sdLbl, lv_color_hex(colors::kOnContainer), 0);
      }

      // Bottom text stack inside tile
      lv_obj_t* bottomStack = lv_obj_create(tile);
      clearChrome(bottomStack);
      lv_obj_set_size(bottomStack, LV_PCT(100), LV_SIZE_CONTENT);
      lv_obj_set_flex_flow(bottomStack, LV_FLEX_FLOW_COLUMN);
      lv_obj_set_style_pad_row(bottomStack, 1, 0);
      lv_obj_set_event_bubble(bottomStack, true);

      lv_obj_t* titleLbl = lv_label_create(bottomStack);
      lv_label_set_text(titleLbl, kTiles[i].name);
      lv_obj_set_style_text_font(titleLbl, Theme::fontBody12(), 0);
      lv_obj_set_style_text_color(titleLbl, lv_color_hex(colors::kTextPrimary), 0);
      lv_obj_set_event_bubble(titleLbl, true);

      subLbls_[i] = lv_label_create(bottomStack);
      lv_label_set_long_mode(subLbls_[i], LV_LABEL_LONG_DOT);
      lv_obj_set_width(subLbls_[i], LV_PCT(100));
      lv_obj_set_style_text_font(subLbls_[i], Theme::fontLabel10(), 0);
      lv_obj_set_style_text_color(subLbls_[i], lv_color_hex(colors::kTextSecondary), 0);
      lv_obj_set_event_bubble(subLbls_[i], true);

      tiles_[i] = tile;
      lv_group_add_obj(group, tile);
    }

    // Bottom Universal Search + [?] Shortcuts Pill (300x24 at y=190)
    searchPill_ = lv_button_create(root);
    clearChrome(searchPill_);
    lv_obj_set_size(searchPill_, 300, 24);
    lv_obj_set_pos(searchPill_, 10, 190);
    lv_obj_set_style_radius(searchPill_, 12, 0);
    lv_obj_set_style_bg_color(searchPill_, lv_color_hex(colors::kTile), 0);
    lv_obj_set_style_bg_opa(searchPill_, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_left(searchPill_, 10, 0);
    lv_obj_set_style_pad_right(searchPill_, 6, 0);
    lv_obj_set_flex_flow(searchPill_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(searchPill_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(searchPill_, 6, 0);
    lv_obj_add_style(searchPill_, Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
    lv_obj_add_style(searchPill_, Theme::pressedStyle(), LV_STATE_PRESSED);
    lv_obj_add_event_cb(searchPill_, onSearchClick, LV_EVENT_CLICKED, this);

    lv_obj_t* sIc = createTintedIcon(searchPill_, &lily_icon_search, colors::kTextSecondary);
    lv_obj_set_event_bubble(sIc, true);

    lv_obj_t* sTxt = lv_label_create(searchPill_);
    lv_label_set_text(sTxt, "Type anywhere to search");
    lv_obj_set_flex_grow(sTxt, 1);
    lv_obj_set_style_text_font(sTxt, Theme::fontSecondary11(), 0);
    lv_obj_set_style_text_color(sTxt, lv_color_hex(colors::kTextSecondary), 0);
    lv_obj_set_event_bubble(sTxt, true);

    lv_obj_t* helpBtn = lv_button_create(searchPill_);
    clearChrome(helpBtn);
    lv_obj_set_size(helpBtn, LV_SIZE_CONTENT, 20);
    lv_obj_set_flex_flow(helpBtn, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(helpBtn, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(helpBtn, 4, 0);
    lv_obj_add_event_cb(helpBtn, onShortcutsClick, LV_EVENT_CLICKED, this);
    createKeycap(helpBtn, "?");
    lv_obj_t* hLbl = lv_label_create(helpBtn);
    lv_label_set_text(hLbl, "Shortcuts");
    lv_obj_set_style_text_font(hLbl, Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(hLbl, lv_color_hex(colors::kTextSecondary), 0);
    lv_obj_set_event_bubble(hLbl, true);

    lv_group_add_obj(group, searchPill_);
  }

  void onShow(ScreenManager& mgr) override { refreshTiles(mgr); }

  void onTick(uint32_t nowMs, ScreenManager& mgr) override {
    if (nowMs - lastRefreshMs_ >= 1000) {
      lastRefreshMs_ = nowMs;
      refreshTiles(mgr);
    }
  }

  // Crisp 2D trackball grid navigation + roll-up-at-top -> Quick Controls
  bool onTrackball(core::TrackballAction action, uint8_t steps, ScreenManager& mgr) override {
    (void)steps;
    if (action == core::TrackballAction::Click || action == core::TrackballAction::Hold) {
      return false;
    }
    lv_obj_t* focused = lv_group_get_focused(group_);
    int32_t idx = 0;
    if (focused == searchPill_) {
      idx = 6;
    } else {
      for (int32_t i = 0; i < 6; ++i) {
        if (tiles_[i] == focused) {
          idx = i;
          break;
        }
      }
    }

    int32_t next = idx;
    switch (action) {
      case core::TrackballAction::Left:
        if (idx >= 0 && idx <= 5 && (idx % 3) > 0) {
          next = idx - 1;
        }
        break;
      case core::TrackballAction::Right:
        if (idx >= 0 && idx <= 5 && (idx % 3) < 2) {
          next = idx + 1;
        }
        break;
      case core::TrackballAction::Up:
        if (idx <= 2) {
          mgr.openQuickControls();
          return true;
        } else if (idx <= 5) {
          next = idx - 3;
        } else {
          next = 4;  // Return from search pill to bottom-center tile (Apps)
        }
        break;
      case core::TrackballAction::Down:
        if (idx <= 2) {
          next = idx + 3;
        } else if (idx <= 5) {
          next = 6;  // Search pill
        }
        break;
      default:
        break;
    }

    if (next != idx) {
      lv_group_focus_obj(next == 6 ? searchPill_ : tiles_[next]);
    }
    return true;
  }

 private:
  void refreshTiles(ScreenManager& mgr) {
    const ShellState& st = mgr.state();
    lv_label_set_text(dateLbl_, st.dateStr);

    char buf[36];
    const char* netTag = "Meshtastic";
    if (st.loraProfile == 1U) netTag = "MeshCore";
    else if (st.loraProfile == 2U) netTag = "Raw LoRa";
    else if (st.loraProfile == 3U) netTag = "Reticulum";
    if (!st.loraOn) {
      lv_obj_set_style_bg_color(radioDot_, lv_color_hex(colors::kTextMuted), 0);
      snprintf(buf, sizeof(buf), "%s · Off", netTag);
      lv_label_set_text(radioLbl_, buf);
    } else if (st.listenOnly) {
      lv_obj_set_style_bg_color(radioDot_, lv_color_hex(colors::kTx), 0);
      snprintf(buf, sizeof(buf), "%s · %lu.%03lu", netTag,
               static_cast<unsigned long>(st.loraFreqKhz / 1000),
               static_cast<unsigned long>(st.loraFreqKhz % 1000));
      lv_label_set_text(radioLbl_, buf);
    } else {
      lv_obj_set_style_bg_color(radioDot_, lv_color_hex(colors::kRx), 0);
      snprintf(buf, sizeof(buf), "%s · %lu.%03lu", netTag,
               static_cast<unsigned long>(st.loraFreqKhz / 1000),
               static_cast<unsigned long>(st.loraFreqKhz % 1000));
      lv_label_set_text(radioLbl_, buf);
    }

    // Tile 0: Messages
    if (st.unreadMessages > 0) {
      lv_obj_set_hidden(unreadBadge_, false);
      snprintf(buf, sizeof(buf), "%u", st.unreadMessages);
      lv_label_set_text(unreadLbl_, buf);
      snprintf(buf, sizeof(buf), "%u unread", st.unreadMessages);
      lv_label_set_text(subLbls_[0], buf);
    } else {
      lv_obj_set_hidden(unreadBadge_, true);
      lv_label_set_text(subLbls_[0], "Mesh ready");
    }

    // Tile 1: Radio
    const uint8_t bars = st.loraOn ? st.signalBars : 0;
    for (int b = 0; b < 4; ++b) {
      lv_obj_set_style_bg_color(
          radioBars_[b], lv_color_hex(b < bars ? colors::kPrimary : colors::kChipBorder), 0);
    }
    if (st.loraOn) {
      snprintf(buf, sizeof(buf), "%lu.%03lu · SF%u",
               static_cast<unsigned long>(st.loraFreqKhz / 1000),
               static_cast<unsigned long>(st.loraFreqKhz % 1000), st.loraSf);
      lv_label_set_text(subLbls_[1], buf);
    } else {
      lv_label_set_text(subLbls_[1], "Radio off");
    }

    // Tile 2: GPS
    if (!st.gpsOn) {
      lv_obj_set_style_bg_color(gpsBadge_, lv_color_hex(colors::kTrack), 0);
      lv_obj_set_style_text_color(gpsBadgeLbl_, lv_color_hex(colors::kTextMuted), 0);
      lv_label_set_text(gpsBadgeLbl_, "OFF");
      lv_label_set_text(subLbls_[2], "Disabled");
    } else if (st.gpsFix) {
      lv_obj_set_style_bg_color(gpsBadge_, lv_color_hex(colors::kGpsBg), 0);
      lv_obj_set_style_text_color(gpsBadgeLbl_, lv_color_hex(colors::kGpsFg), 0);
      lv_label_set_text(gpsBadgeLbl_, "3D");
      snprintf(buf, sizeof(buf), "%u satellites", st.gpsSats);
      lv_label_set_text(subLbls_[2], buf);
    } else {
      lv_obj_set_style_bg_color(gpsBadge_, lv_color_hex(colors::kTrack), 0);
      lv_obj_set_style_text_color(gpsBadgeLbl_, lv_color_hex(colors::kTextSecondary), 0);
      lv_label_set_text(gpsBadgeLbl_, "WAIT");
      lv_label_set_text(subLbls_[2], st.gpsDetected ? "Searching" : "No module");
    }

    // Tile 3: Sound
    if (st.silent) {
      lv_label_set_text(subLbls_[3], "Silent");
    } else {
      snprintf(buf, sizeof(buf), "Volume %u%%", mgr.bsp().settings().volumePct);
      lv_label_set_text(subLbls_[3], buf);
    }

    // Tile 4: Apps
    lv_obj_set_hidden(sdBadge_, !st.sdMounted);
    lv_label_set_text(subLbls_[4], st.sdMounted ? "Utilities & SD" : "Utilities");

    // Tile 5: Settings
    lv_label_set_text(subLbls_[5], mgr.bsp().settings().nodeName);
  }

  static void onTileClick(lv_event_t* e) {
    auto* self = static_cast<HomeScreen*>(lv_event_get_user_data(e));
    lv_obj_t* tile = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    if (self != nullptr && tile != nullptr) {
      const auto target =
          static_cast<core::ScreenId>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(tile)));
      self->mgr_->push(target);
    }
  }

  static void onSearchClick(lv_event_t* e) {
    auto* self = static_cast<HomeScreen*>(lv_event_get_user_data(e));
    if (self != nullptr && self->mgr_ != nullptr) {
      self->mgr_->openUniversalSearch('\0');
    }
  }

  static void onShortcutsClick(lv_event_t* e) {
    auto* self = static_cast<HomeScreen*>(lv_event_get_user_data(e));
    if (self != nullptr && self->mgr_ != nullptr) {
      self->mgr_->openShortcuts();
    }
  }

  ScreenManager* mgr_ = nullptr;
  lv_group_t* group_ = nullptr;
  lv_obj_t* dateLbl_ = nullptr;
  lv_obj_t* radioDot_ = nullptr;
  lv_obj_t* radioLbl_ = nullptr;
  lv_obj_t* tiles_[6]{};
  lv_obj_t* subLbls_[6]{};
  lv_obj_t* unreadBadge_ = nullptr;
  lv_obj_t* unreadLbl_ = nullptr;
  lv_obj_t* radioBars_[4]{};
  lv_obj_t* gpsBadge_ = nullptr;
  lv_obj_t* gpsBadgeLbl_ = nullptr;
  lv_obj_t* sdBadge_ = nullptr;
  lv_obj_t* searchPill_ = nullptr;
  uint32_t lastRefreshMs_ = 0;
};

// ============================================================
// 2. AppsLibraryScreen (Utilities + SD Card Lua Apps)
// ============================================================

class AppsLibraryScreen final : public IScreen {
 public:
  core::ScreenId id() const override { return core::ScreenId::Apps; }
  const char* title() const override { return "Apps"; }

  void onCreate(lv_obj_t* root, lv_group_t* group, ScreenManager& mgr) override {
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(root, 0, 0);
    createAppHeader(root, "Apps", false, goBack, &mgr, group);

    lv_obj_t* body = createScrollBody(root);

    createSectionHeader(body, "BUILT-IN UTILITIES");
    lv_obj_t* utilCard = createGroupedList(body);

    char sdVal[20];
    if (mgr.state().sdMounted) {
      snprintf(sdVal, sizeof(sdVal), "%lu.%lu GB",
               static_cast<unsigned long>(mgr.state().sdFreeMb / 1024),
               static_cast<unsigned long>((mgr.state().sdFreeMb % 1024) / 103));
    } else {
      snprintf(sdVal, sizeof(sdVal), "LittleFS");
    }

    ListRowSpec filesRow{};
    filesRow.title = "Files";
    filesRow.subtitle = "MicroSD & internal storage";
    filesRow.value = sdVal;
    filesRow.icon = &lily_icon_folder;
    filesRow.hue = colors::kHueDisplay;
    filesRow.rightKind = RowRightKind::ValueChevron;
    filesRow.showTopDivider = false;
    filesRow.onClick = [](void* c) { static_cast<ScreenManager*>(c)->push(core::ScreenId::FilesApp); };
    filesRow.ctx = &mgr;
    addListRow(utilCard, filesRow, group);

    ListRowSpec notesRow{};
    notesRow.title = "Notes";
    notesRow.subtitle = "Offline text notes";
    notesRow.icon = &lily_icon_note;
    notesRow.hue = colors::kHueMessages;
    notesRow.rightKind = RowRightKind::Chevron;
    notesRow.onClick = [](void* c) { static_cast<ScreenManager*>(c)->push(core::ScreenId::NotesApp); };
    notesRow.ctx = &mgr;
    addListRow(utilCard, notesRow, group);

    ListRowSpec wifiRow{};
    wifiRow.title = "Wi-Fi";
    wifiRow.value = mgr.state().wifiOn
                        ? ((mgr.state().wifiConnected && mgr.state().wifiSsid[0] != '\0')
                               ? mgr.state().wifiSsid
                               : "On")
                        : "Off";
    wifiRow.icon = &lily_icon_wifi;
    wifiRow.hue = colors::kHueMessages;
    wifiRow.rightKind = RowRightKind::ValueChevron;
    wifiRow.onClick = [](void* c) { static_cast<ScreenManager*>(c)->push(core::ScreenId::WifiSettings); };
    wifiRow.ctx = &mgr;
    addListRow(utilCard, wifiRow, group);

    ListRowSpec bleRow{};
    bleRow.title = "Bluetooth";
    bleRow.value = mgr.state().bluetoothOn
                       ? (mgr.state().bleConnected
                              ? "Connected"
                              : (mgr.state().bleLabel[0] != '\0' ? mgr.state().bleLabel : "On"))
                       : "Off";
    bleRow.icon = &lily_icon_bluetooth;
    bleRow.hue = colors::kHueMessages;
    bleRow.rightKind = RowRightKind::ValueChevron;
    bleRow.onClick = [](void* c) {
      static_cast<ScreenManager*>(c)->push(core::ScreenId::BluetoothSettings);
    };
    bleRow.ctx = &mgr;
    addListRow(utilCard, bleRow, group);

    ListRowSpec mapDlRow{};
    mapDlRow.title = "Offline Maps";
    mapDlRow.subtitle = "Download map regions over Wi-Fi";
    mapDlRow.icon = &lily_icon_gps;
    mapDlRow.hue = colors::kHueGps;
    mapDlRow.rightKind = RowRightKind::Chevron;
    mapDlRow.onClick = [](void* c) {
      static_cast<ScreenManager*>(c)->push(core::ScreenId::MapDownloader);
    };
    mapDlRow.ctx = &mgr;
    addListRow(utilCard, mapDlRow, group);

    createSectionHeader(body, "SD CARD APPS (/apps)");
    lv_obj_t* sdCard = createGroupedList(body);

    ListRowSpec luaRow{};
    luaRow.title = mgr.state().sdMounted ? "No Lua apps installed" : "No SD card mounted";
    luaRow.subtitle = "Lua 5.4 app runtime arrives in Module 8";
    luaRow.icon = &lily_icon_sd;
    luaRow.hue = colors::kHueApps;
    luaRow.rightKind = RowRightKind::None;
    luaRow.showTopDivider = false;
    luaRow.onClick = [](void* c) {
      static_cast<ScreenManager*>(c)->showToast("SD Lua runtime coming in Module 8", ToastTone::Info);
    };
    luaRow.ctx = &mgr;
    addListRow(sdCard, luaRow, group);
  }
};

// ============================================================
// 3. SettingsOverviewScreen (Matches 10_settings.html 1:1)
// ============================================================

class SettingsOverviewScreen final : public IScreen {
 public:
  core::ScreenId id() const override { return core::ScreenId::Settings; }
  const char* title() const override { return "Settings"; }

  void onCreate(lv_obj_t* root, lv_group_t* group, ScreenManager& mgr) override {
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(root, 0, 0);
    createAppHeader(root, "Settings", true, goBack, &mgr, group);

    lv_obj_t* body = createScrollBody(root);

    // Search settings bar
    lv_obj_t* searchBtn = lv_button_create(body);
    clearChrome(searchBtn);
    lv_obj_set_size(searchBtn, 300, 28);
    lv_obj_set_style_radius(searchBtn, 10, 0);
    lv_obj_set_style_bg_color(searchBtn, lv_color_hex(colors::kTile), 0);
    lv_obj_set_style_bg_opa(searchBtn, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_left(searchBtn, 10, 0);
    lv_obj_set_style_pad_right(searchBtn, 10, 0);
    lv_obj_set_flex_flow(searchBtn, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(searchBtn, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(searchBtn, 7, 0);
    lv_obj_add_style(searchBtn, Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
    lv_obj_add_event_cb(
        searchBtn,
        [](lv_event_t* e) { static_cast<ScreenManager*>(lv_event_get_user_data(e))->openUniversalSearch('\0'); },
        LV_EVENT_CLICKED, &mgr);
    createTintedIcon(searchBtn, &lily_icon_search, colors::kTextSecondary);
    lv_obj_t* sLbl = lv_label_create(searchBtn);
    lv_label_set_text(sLbl, "Search settings");
    lv_obj_set_style_text_font(sLbl, Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(sLbl, lv_color_hex(colors::kTextSecondary), 0);
    lv_group_add_obj(group, searchBtn);

    // Node identity card (52 px)
    lv_obj_t* nodeCard = lv_button_create(body);
    lv_obj_set_scrollable(nodeCard, false);
    lv_obj_add_style(nodeCard, Theme::groupCardStyle(), 0);
    lv_obj_add_style(nodeCard, Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
    lv_obj_set_size(nodeCard, 300, 52);
    lv_obj_set_style_pad_top(nodeCard, 0, 0);
    lv_obj_set_style_pad_bottom(nodeCard, 0, 0);
    lv_obj_set_style_pad_left(nodeCard, 10, 0);
    lv_obj_set_style_pad_right(nodeCard, 10, 0);
    lv_obj_set_flex_flow(nodeCard, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(nodeCard, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(nodeCard, 10, 0);
    lv_obj_add_event_cb(
        nodeCard,
        [](lv_event_t* e) { static_cast<ScreenManager*>(lv_event_get_user_data(e))->push(core::ScreenId::NodeIdentity); },
        LV_EVENT_CLICKED, &mgr);

    lv_obj_t* avatar = lv_obj_create(nodeCard);
    clearChrome(avatar);
    lv_obj_set_size(avatar, 34, 34);
    lv_obj_set_style_radius(avatar, 10, 0);
    lv_obj_set_style_bg_color(avatar, lv_color_hex(colors::kContainer), 0);
    lv_obj_set_style_bg_opa(avatar, LV_OPA_COVER, 0);
    lv_obj_set_event_bubble(avatar, true);
    char initials[3] = {mgr.bsp().settings().nodeName[0], mgr.bsp().settings().nodeName[1], '\0'};
    lv_obj_t* avLbl = lv_label_create(avatar);
    lv_label_set_text(avLbl, initials);
    lv_obj_set_style_text_font(avLbl, Theme::fontMono12(), 0);
    lv_obj_set_style_text_color(avLbl, lv_color_hex(colors::kOnContainer), 0);
    lv_obj_center(avLbl);

    lv_obj_t* idCol = lv_obj_create(nodeCard);
    clearChrome(idCol);
    lv_obj_set_height(idCol, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(idCol, 1);
    lv_obj_set_flex_flow(idCol, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_event_bubble(idCol, true);

    lv_obj_t* nodeName = lv_label_create(idCol);
    lv_label_set_text(nodeName, mgr.bsp().settings().nodeName);
    lv_obj_set_style_text_font(nodeName, Theme::fontBody13(), 0);
    lv_obj_set_style_text_color(nodeName, lv_color_hex(colors::kTextPrimary), 0);
    lv_obj_t* nodeSub = lv_label_create(idCol);
    lv_label_set_text(nodeSub, "Node name, keys & channels");
    lv_obj_set_style_text_font(nodeSub, Theme::fontSecondary11(), 0);
    lv_obj_set_style_text_color(nodeSub, lv_color_hex(colors::kTextSecondary), 0);

    createTintedIcon(nodeCard, &lily_icon_chevron, colors::kTextMuted);
    lv_group_add_obj(group, nodeCard);

    // Group 1: Radios & Connectivity
    lv_obj_t* g1 = createGroupedList(body);
    char freqVal[20];
    snprintf(freqVal, sizeof(freqVal), "%lu.%03lu MHz",
             static_cast<unsigned long>(mgr.state().loraFreqKhz / 1000),
             static_cast<unsigned long>(mgr.state().loraFreqKhz % 1000));
    addNavRow(g1, "Radio", freqVal, &lily_icon_radio, colors::kHueRadio, core::ScreenId::RadioConfig,
              false, group, mgr);
    addNavRow(g1, "GPS", mgr.state().gpsFix ? "On · 3D fix" : (mgr.state().gpsOn ? "On" : "Off"),
              &lily_icon_gps, colors::kHueGps, core::ScreenId::GpsSettings, true, group, mgr);
    const char* btVal = "Off";
    if (mgr.state().bluetoothOn) {
      btVal = mgr.state().bleConnected
                  ? "Connected"
                  : (mgr.state().bleLabel[0] != '\0' ? mgr.state().bleLabel : "On");
    }
    addNavRow(g1, "Bluetooth", btVal, &lily_icon_bluetooth, colors::kHueMessages,
              core::ScreenId::BluetoothSettings, true, group, mgr);
    const char* wifiVal = "Off";
    if (mgr.state().wifiOn) {
      wifiVal = (mgr.state().wifiConnected && mgr.state().wifiSsid[0] != '\0')
                    ? mgr.state().wifiSsid
                    : "On";
    }
    addNavRow(g1, "Wi-Fi", wifiVal, &lily_icon_wifi, colors::kHueMessages,
              core::ScreenId::WifiSettings, true, group, mgr);
    addNavRow(g1, "Web Console",
              mgr.state().wifiConnected ? "offgrid.local" : "LAN / AP", &lily_icon_settings,
              colors::kHueApps, core::ScreenId::WebConsole, true, group, mgr);

    // Group 2: Sound, Keyboard & Display
    lv_obj_t* g2 = createGroupedList(body);
    char volVal[12];
    snprintf(volVal, sizeof(volVal), "%u%%", mgr.bsp().settings().volumePct);
    addNavRow(g2, "Sound", volVal, &lily_icon_sound, colors::kHueSound, core::ScreenId::Sound, false,
              group, mgr);
    addNavRow(g2, "Keyboard & trackball",
              mgr.bsp().settings().kbTimeoutSec == 0 ? "Always" : "Auto", &lily_icon_keyboard,
              colors::kHueKeyboard, core::ScreenId::KeyboardSettings, true, group, mgr);
    addNavRow(g2, "Appearance", core::themePresetName(Theme::config().preset), &lily_icon_sun,
              colors::kHueApps, core::ScreenId::AppearanceSettings, true, group, mgr);
    char dispVal[20];
    if (mgr.bsp().settings().displayTimeoutSec == 0) {
      snprintf(dispVal, sizeof(dispVal), "%u%% · Never", mgr.bsp().settings().displayBrightnessPct);
    } else {
      snprintf(dispVal, sizeof(dispVal), "%u%% · %us", mgr.bsp().settings().displayBrightnessPct,
               mgr.bsp().settings().displayTimeoutSec);
    }
    addNavRow(g2, "Display", dispVal, &lily_icon_sun, colors::kHueDisplay,
              core::ScreenId::DisplaySettings, true, group, mgr);

    // Group 3: Battery, Storage & About
    lv_obj_t* g3 = createGroupedList(body);
    char batVal[12];
    snprintf(batVal, sizeof(batVal), "%u%%", mgr.state().batteryPct);
    addNavRow(g3, "Battery", batVal, &lily_icon_battery, colors::kHueGps,
              core::ScreenId::BatterySettings, false, group, mgr);
    char storVal[24];
    if (mgr.state().sdMounted) {
      snprintf(storVal, sizeof(storVal), "SD · %lu.%lu GB",
               static_cast<unsigned long>(mgr.state().sdFreeMb / 1024),
               static_cast<unsigned long>((mgr.state().sdFreeMb % 1024) / 103));
    } else {
      snprintf(storVal, sizeof(storVal), "Internal only");
    }
    addNavRow(g3, "Storage", storVal, &lily_icon_sd, colors::kHueSystem,
              core::ScreenId::StorageSettings, true, group, mgr);
    addNavRow(g3, "About", core::kOsTitleVersion, &lily_icon_info, colors::kHueSystem,
              core::ScreenId::AboutSettings, true, group, mgr);
  }

 private:
  struct NavTarget {
    ScreenManager* mgr;
    core::ScreenId id;
  };

  static void addNavRow(lv_obj_t* card,
                        const char* title,
                        const char* val,
                        const lv_image_dsc_t* icon,
                        colors::IconHue hue,
                        core::ScreenId target,
                        bool divider,
                        lv_group_t* group,
                        ScreenManager& mgr) {
    ListRowSpec spec{};
    spec.title = title;
    spec.value = val;
    spec.icon = icon;
    spec.hue = hue;
    spec.rightKind = RowRightKind::ValueChevron;
    spec.showTopDivider = divider;
    ListRowParts p = addListRow(card, spec, group);
    auto* nav = new NavTarget{&mgr, target};
    lv_obj_add_event_cb(
        p.row,
        [](lv_event_t* e) {
          auto* n = static_cast<NavTarget*>(lv_event_get_user_data(e));
          if (n != nullptr) {
            n->mgr->push(n->id);
          }
        },
        LV_EVENT_CLICKED, nav);
    lv_obj_add_event_cb(
        p.row,
        [](lv_event_t* e) { delete static_cast<NavTarget*>(lv_event_get_user_data(e)); },
        LV_EVENT_DELETE, nav);
  }
};

// ============================================================
// 4. SoundScreen (Matches 08_sound.html with VerticalVolumePill)
// ============================================================

class SoundScreen final : public IScreen {
 public:
  core::ScreenId id() const override { return core::ScreenId::Sound; }
  const char* title() const override { return "Sound"; }

  void onCreate(lv_obj_t* root, lv_group_t* group, ScreenManager& mgr) override {
    mgr_ = &mgr;
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(root, 0, 0);
    createAppHeader(root, "Sound", false, goBack, &mgr, group);

    lv_obj_t* rowWrap = lv_obj_create(root);
    clearChrome(rowWrap);
    lv_obj_set_size(rowWrap, layout::kScreenW, 184);
    lv_obj_set_style_pad_left(rowWrap, 10, 0);
    lv_obj_set_style_pad_right(rowWrap, 10, 0);
    lv_obj_set_style_pad_top(rowWrap, 4, 0);
    lv_obj_set_flex_flow(rowWrap, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(rowWrap, 8, 0);

    // Left column: 62x156 VerticalVolumePill + label
    lv_obj_t* leftCol = lv_obj_create(rowWrap);
    clearChrome(leftCol);
    lv_obj_set_size(leftCol, 64, 176);
    lv_obj_set_flex_flow(leftCol, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(leftCol, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(leftCol, 4, 0);

    volPill_.create(leftCol, mgr.bsp().settings().volumePct, onVolChange, this, group);

    lv_obj_t* vLbl = lv_label_create(leftCol);
    lv_label_set_text(vLbl, "Volume");
    lv_obj_set_style_text_font(vLbl, Theme::fontSecondary11(), 0);
    lv_obj_set_style_text_color(vLbl, lv_color_hex(colors::kTextSecondary), 0);

    // Right column: Grouped list + Play test tone pill
    lv_obj_t* rightCol = lv_obj_create(rowWrap);
    clearChrome(rightCol);
    lv_obj_set_height(rightCol, 176);
    lv_obj_set_flex_grow(rightCol, 1);
    lv_obj_set_flex_flow(rightCol, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(rightCol, 6, 0);

    lv_obj_t* card = createGroupedList(rightCol, 228);

    ListRowSpec msgTone{};
    msgTone.title = "Message tone";
    msgTone.value = "Chirp";
    msgTone.rightKind = RowRightKind::ValueChevron;
    msgTone.showTopDivider = false;
    msgTone.onClick = [](void* c) {
      static_cast<ScreenManager*>(c)->showToast("Audio synth wired in Module 5", ToastTone::Info);
    };
    msgTone.ctx = &mgr;
    addListRow(card, msgTone, group);

    ListRowSpec chTone{};
    chTone.title = "Channel tone";
    chTone.value = "Soft ping";
    chTone.rightKind = RowRightKind::ValueChevron;
    chTone.onClick = [](void* c) {
      static_cast<ScreenManager*>(c)->showToast("Audio synth wired in Module 5", ToastTone::Info);
    };
    chTone.ctx = &mgr;
    addListRow(card, chTone, group);

    ListRowSpec clicksRow{};
    clicksRow.title = "Key clicks";
    clicksRow.rightKind = RowRightKind::Switch;
    clicksRow.switchState = mgr.bsp().settings().keyClicks;
    clicksRow.onToggle = [](bool on, void* c) {
      auto* m = static_cast<ScreenManager*>(c);
      m->bsp().settings().keyClicks = on;
      m->persistSettings();
    };
    clicksRow.ctx = &mgr;
    addListRow(card, clicksRow, group);

    ListRowSpec quietRow{};
    quietRow.title = "Quiet hours";
    quietRow.subtitle = "22:00-07:00 · priority rings";
    quietRow.rightKind = RowRightKind::Switch;
    quietRow.switchState = mgr.bsp().settings().quietHours;
    quietRow.onToggle = [](bool on, void* c) {
      auto* m = static_cast<ScreenManager*>(c);
      m->bsp().settings().quietHours = on;
      m->persistSettings();
    };
    quietRow.ctx = &mgr;
    addListRow(card, quietRow, group);

    lv_obj_t* testBtn = createActionPill(
        rightCol, &lily_icon_sound, "Play test tone", nullptr, colors::kHueSound.bg,
        colors::kHueSound.fg,
        [](void* c) {
          static_cast<ScreenManager*>(c)->showToast("MAX98357A speaker audio in Module 5",
                                                    ToastTone::Info);
        },
        &mgr, group);
    lv_obj_set_width(testBtn, LV_PCT(100));
    lv_obj_set_height(testBtn, 26);
  }

  void onHide(ScreenManager& mgr) override {
    if (dirty_) {
      mgr.persistSettings();
      dirty_ = false;
    }
  }

 private:
  static void onVolChange(int32_t val, void* ctx) {
    auto* self = static_cast<SoundScreen*>(ctx);
    if (self != nullptr && self->mgr_ != nullptr) {
      self->mgr_->bsp().settings().volumePct = static_cast<uint8_t>(val);
      self->dirty_ = true;
    }
  }

  ScreenManager* mgr_ = nullptr;
  VerticalVolumePill volPill_{};
  bool dirty_ = false;
};

// ============================================================
// 5. AppearanceSettingsScreen (Themes, Accent Colors & Wallpaper)
// ============================================================

class AppearanceSettingsScreen final : public IScreen {
 public:
  core::ScreenId id() const override { return core::ScreenId::AppearanceSettings; }
  const char* title() const override { return "Appearance"; }

  void onCreate(lv_obj_t* root, lv_group_t* group, ScreenManager& mgr) override {
    mgr_ = &mgr;
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(root, 0, 0);
    createAppHeader(root, "Appearance", false, goBack, &mgr, group);

    lv_obj_t* body = createScrollBody(root);
    const auto& tc = Theme::config();

    // 1. 6 Curated Color Theme Presets (immediately visible at top)
    createSectionHeader(body, "COLOR THEMES");
    static constexpr const char* kThemeLabels[6] = {"Cyan",  "Amber",    "NVG Red",
                                                    "Green", "Obsidian", "Light"};
    lv_obj_t* themeWrap = lv_obj_create(body);
    clearChrome(themeWrap);
    lv_obj_set_size(themeWrap, 300, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(themeWrap, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(themeWrap, 6, 0);
    lv_obj_set_style_pad_column(themeWrap, 6, 0);

    for (size_t i = 0; i < 6; ++i) {
      const auto pid = static_cast<core::ThemePresetId>(i);
      const auto& pInfo = core::themePresetInfo(pid);
      const bool active = (tc.preset == pid);
      lv_obj_t* btn = lv_button_create(themeWrap);
      clearChrome(btn);
      lv_obj_set_size(btn, 96, 28);
      lv_obj_set_style_radius(btn, 10, 0);
      lv_obj_set_style_bg_color(btn, lv_color_hex(active ? pInfo.accentColor : colors::kTile), 0);
      lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
      lv_obj_set_style_border_color(btn, lv_color_hex(pInfo.accentColor), 0);
      lv_obj_set_style_border_width(btn, active ? 2 : 1, 0);
      lv_obj_set_style_outline_color(btn, lv_color_hex(colors::kWhite), LV_STATE_FOCUS_KEY);
      lv_obj_set_style_outline_width(btn, 2, LV_STATE_FOCUS_KEY);
      lv_obj_set_scroll_on_focus(btn, true);
      lv_obj_set_flex_flow(btn, LV_FLEX_FLOW_ROW);
      lv_obj_set_flex_align(btn, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
      lv_obj_set_style_pad_column(btn, 5, 0);
      lv_obj_set_user_data(btn, reinterpret_cast<void*>(static_cast<uintptr_t>(i)));
      lv_obj_add_event_cb(btn, onThemePresetClick, LV_EVENT_CLICKED, this);

      lv_obj_t* dot = lv_obj_create(btn);
      clearChrome(dot);
      lv_obj_set_size(dot, 8, 8);
      lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
      lv_obj_set_style_bg_color(dot, lv_color_hex(active ? pInfo.bgColor : pInfo.accentColor), 0);
      lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
      lv_obj_set_event_bubble(dot, true);

      lv_obj_t* lbl = lv_label_create(btn);
      lv_label_set_text(lbl, kThemeLabels[i]);
      lv_obj_set_style_text_font(lbl, Theme::fontLabel10(), 0);
      const uint32_t txtCol =
          active ? core::resolveThemePalette(core::themeConfigFromPreset(pid)).onPrimary
                 : colors::kTextPrimary;
      lv_obj_set_style_text_color(lbl, lv_color_hex(txtCol), 0);
      lv_obj_set_event_bubble(lbl, true);
      lv_group_add_obj(group, btn);
    }

    // 2. 10 Curated Accent Color Swatches (on-device customization)
    createSectionHeader(body, "ACCENT COLOR");
    static constexpr uint32_t kAccents[10] = {
        0x5AD7F0U, 0x38BDF8U, 0xF5A623U, 0xFB923CU, 0xFF453AU,
        0x34D399U, 0xA78BFAU, 0xF472B6U, 0xFACC15U, 0xE2E8F0U,
    };
    lv_obj_t* accWrap = lv_obj_create(body);
    clearChrome(accWrap);
    lv_obj_set_size(accWrap, 300, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(accWrap, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(accWrap, 6, 0);
    lv_obj_set_style_pad_column(accWrap, 6, 0);

    for (size_t i = 0; i < 10; ++i) {
      const bool sel = ((tc.accentColor & 0xFFFFFFU) == kAccents[i]);
      lv_obj_t* sw = lv_button_create(accWrap);
      clearChrome(sw);
      lv_obj_set_size(sw, 55, 24);
      lv_obj_set_style_radius(sw, 12, 0);
      lv_obj_set_style_bg_color(sw, lv_color_hex(kAccents[i]), 0);
      lv_obj_set_style_bg_opa(sw, LV_OPA_COVER, 0);
      lv_obj_set_style_border_color(sw, lv_color_hex(colors::kWhite), 0);
      lv_obj_set_style_border_width(sw, sel ? 2 : 0, 0);
      lv_obj_set_style_outline_color(sw, lv_color_hex(colors::kWhite), LV_STATE_FOCUS_KEY);
      lv_obj_set_style_outline_width(sw, 2, LV_STATE_FOCUS_KEY);
      lv_obj_set_scroll_on_focus(sw, true);
      lv_obj_set_user_data(sw, reinterpret_cast<void*>(static_cast<uintptr_t>(kAccents[i])));
      lv_obj_add_event_cb(sw, onAccentClick, LV_EVENT_CLICKED, this);
      if (sel) {
        lv_obj_t* dot = lv_obj_create(sw);
        clearChrome(dot);
        lv_obj_set_size(dot, 6, 6);
        lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
        lv_obj_set_style_bg_color(dot, lv_color_hex(colors::kOnPrimary), 0);
        lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
        lv_obj_center(dot);
        lv_obj_set_event_bubble(dot, true);
      }
      lv_group_add_obj(group, sw);
    }

    // 3. Light / Dark Surface Toggle
    createSectionHeader(body, "SURFACE MODE");
    lv_obj_t* modeCard = createGroupedList(body);
    ListRowSpec lightRow{};
    lightRow.title = "Light Daylight Mode";
    lightRow.subtitle = tc.lightMode ? "Bright surfaces for outdoor sun" : "Dark OLED surfaces";
    lightRow.rightKind = RowRightKind::Switch;
    lightRow.switchState = tc.lightMode;
    lightRow.showTopDivider = false;
    lightRow.onToggle = onLightModeToggle;
    lightRow.ctx = this;
    addListRow(modeCard, lightRow, group);

    // 4. Background Wallpaper Controls
    createSectionHeader(body, "BACKGROUND WALLPAPER");
    lv_obj_t* wpCard = createGroupedList(body);
    char wpNames[8][32]{};
    const size_t wpCount = Theme::listWallpapers(mgr.bsp(), wpNames, 8);
    ListRowSpec wpToggle{};
    wpToggle.title = "Background Wallpaper";
    wpToggle.subtitle =
        (wpCount > 0) ? (tc.wallpaperEnabled ? "Active behind screens" : "Tap to enable saved photo")
                      : "Upload any photo in Web Console";
    wpToggle.rightKind = RowRightKind::Switch;
    wpToggle.switchState = tc.wallpaperEnabled;
    wpToggle.showTopDivider = false;
    wpToggle.onToggle = onWallpaperToggle;
    wpToggle.ctx = this;
    addListRow(wpCard, wpToggle, group);

    if (wpCount > 0) {
      for (size_t i = 0; i < wpCount; ++i) {
        const bool isSel = (std::strcmp(tc.wallpaperName, wpNames[i]) == 0) ||
                           (tc.wallpaperName[0] == '\0' && std::strcmp(wpNames[i], "custom") == 0);
        snprintf(wpSlugs_[i], sizeof(wpSlugs_[i]), "%s", wpNames[i]);
        wpItems_[i] = WpItem{this, static_cast<uint8_t>(i)};
        ListRowSpec wr{};
        wr.title = wpSlugs_[i];
        wr.value = isSel ? "Active" : "Use";
        wr.rightKind = RowRightKind::ValueOnly;
        wr.showTopDivider = true;
        wr.onClick = onWallpaperSelect;
        wr.ctx = &wpItems_[i];
        addListRow(wpCard, wr, group);
      }

      lv_obj_t* dimBox = lv_obj_create(wpCard);
      clearChrome(dimBox);
      lv_obj_set_size(dimBox, LV_PCT(100), LV_SIZE_CONTENT);
      lv_obj_set_style_pad_all(dimBox, 10, 0);
      lv_obj_set_style_border_color(dimBox, lv_color_hex(colors::kRowDivider), 0);
      lv_obj_set_style_border_width(dimBox, 1, 0);
      lv_obj_set_style_border_side(dimBox, LV_BORDER_SIDE_TOP, 0);
      wpDimSlider_.create(dimBox, 0, 85, tc.wallpaperDimPct, colors::kPrimary, true, nullptr,
                          "Dim", onWallpaperDimChange, this, group);

      lv_obj_t* opaBox = lv_obj_create(wpCard);
      clearChrome(opaBox);
      lv_obj_set_size(opaBox, LV_PCT(100), LV_SIZE_CONTENT);
      lv_obj_set_style_pad_all(opaBox, 10, 0);
      lv_obj_set_style_border_color(opaBox, lv_color_hex(colors::kRowDivider), 0);
      lv_obj_set_style_border_width(opaBox, 1, 0);
      lv_obj_set_style_border_side(opaBox, LV_BORDER_SIDE_TOP, 0);
      wpOpaSlider_.create(opaBox, 55, 100, tc.cardOpacityPct, colors::kPrimary, true, nullptr,
                          "Glass", onCardOpacityChange, this, group);
    }

    // 5. Reset
    lv_obj_t* rstCard = createGroupedList(body);
    ListRowSpec rstRow{};
    rstRow.title = "Reset to Default Theme";
    rstRow.subtitle = "Restores Off Grid Cyan colors";
    rstRow.rightKind = RowRightKind::Chevron;
    rstRow.showTopDivider = false;
    rstRow.onClick = onResetTheme;
    rstRow.ctx = this;
    addListRow(rstCard, rstRow, group);
  }

 private:
  struct WpItem {
    AppearanceSettingsScreen* self = nullptr;
    uint8_t idx = 0;
  };

  static void onThemePresetClick(lv_event_t* e) {
    auto* self = static_cast<AppearanceSettingsScreen*>(lv_event_get_user_data(e));
    lv_obj_t* btn = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    if (self == nullptr || btn == nullptr || self->mgr_ == nullptr) return;
    const auto pid = static_cast<core::ThemePresetId>(
        reinterpret_cast<uintptr_t>(lv_obj_get_user_data(btn)));
    auto next = core::themeConfigFromPreset(pid);
    const auto& cur = Theme::config();
    next.wallpaperEnabled = cur.wallpaperEnabled;
    next.wallpaperDimPct = cur.wallpaperDimPct;
    next.wallpaperBlurPx = cur.wallpaperBlurPx;
    next.cardOpacityPct = cur.cardOpacityPct;
    std::memcpy(next.wallpaperName, cur.wallpaperName, sizeof(next.wallpaperName));
    Theme::applyConfig(next, true);
    self->mgr_->requestThemeReload();
  }

  static void onAccentClick(lv_event_t* e) {
    auto* self = static_cast<AppearanceSettingsScreen*>(lv_event_get_user_data(e));
    lv_obj_t* btn = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    if (self == nullptr || btn == nullptr || self->mgr_ == nullptr) return;
    const uint32_t rgb = static_cast<uint32_t>(
        reinterpret_cast<uintptr_t>(lv_obj_get_user_data(btn)));
    auto next = Theme::config();
    next.accentColor = rgb & 0xFFFFFFU;
    next.preset = core::ThemePresetId::Custom;
    Theme::applyConfig(next, true);
    self->mgr_->requestThemeReload();
  }

  static void onLightModeToggle(bool on, void* ctx) {
    auto* self = static_cast<AppearanceSettingsScreen*>(ctx);
    if (self == nullptr || self->mgr_ == nullptr) return;
    auto next = Theme::config();
    next.lightMode = on;
    next.bgColor = on ? 0xEEF2F7U : 0x0A0E10U;
    next.surfaceColor = on ? 0xFFFFFFU : 0x151B1EU;
    next.preset = core::ThemePresetId::Custom;
    Theme::applyConfig(next, true);
    self->mgr_->requestThemeReload();
  }

  static void onWallpaperToggle(bool on, void* ctx) {
    auto* self = static_cast<AppearanceSettingsScreen*>(ctx);
    if (self == nullptr || self->mgr_ == nullptr) return;
    auto next = Theme::config();
    next.wallpaperEnabled = on;
    Theme::applyConfig(next, true);
    self->mgr_->requestThemeReload();
  }

  static void onWallpaperSelect(void* ctx) {
    auto* item = static_cast<WpItem*>(ctx);
    if (item == nullptr || item->self == nullptr || item->self->mgr_ == nullptr) return;
    auto* self = item->self;
    if (item->idx >= 8 || self->wpSlugs_[item->idx][0] == '\0') return;
    auto next = Theme::config();
    snprintf(next.wallpaperName, sizeof(next.wallpaperName), "%s", self->wpSlugs_[item->idx]);
    next.wallpaperEnabled = true;
    Theme::applyConfig(next, true);
    self->mgr_->requestThemeReload();
  }

  static void onWallpaperDimChange(int32_t val, void* ctx) {
    auto* self = static_cast<AppearanceSettingsScreen*>(ctx);
    if (self == nullptr || self->mgr_ == nullptr) return;
    auto next = Theme::config();
    next.wallpaperDimPct = static_cast<uint8_t>(val < 0 ? 0 : (val > 85 ? 85 : val));
    Theme::applyConfig(next, true);
    self->mgr_->requestThemeReload();
  }

  static void onCardOpacityChange(int32_t val, void* ctx) {
    auto* self = static_cast<AppearanceSettingsScreen*>(ctx);
    if (self == nullptr || self->mgr_ == nullptr) return;
    auto next = Theme::config();
    next.cardOpacityPct = static_cast<uint8_t>(val < 55 ? 55 : (val > 100 ? 100 : val));
    Theme::applyConfig(next, true);
    self->mgr_->requestThemeReload();
  }

  static void onResetTheme(void* ctx) {
    auto* self = static_cast<AppearanceSettingsScreen*>(ctx);
    if (self == nullptr || self->mgr_ == nullptr) return;
    auto next = core::defaultThemeConfig();
    const auto& cur = Theme::config();
    next.wallpaperEnabled = cur.wallpaperEnabled;
    std::memcpy(next.wallpaperName, cur.wallpaperName, sizeof(next.wallpaperName));
    Theme::applyConfig(next, true);
    self->mgr_->requestThemeReload();
    self->mgr_->showToast("Theme reset to default", ToastTone::Success, 1600);
  }

  ScreenManager* mgr_ = nullptr;
  ExpressiveSlider wpDimSlider_{};
  ExpressiveSlider wpOpaSlider_{};
  char wpSlugs_[8][32]{};
  WpItem wpItems_[8]{};
};

// ============================================================
// 5b. DisplaySettingsScreen (Live Hardware Backlight + NVS)
// ============================================================

class DisplaySettingsScreen final : public IScreen {
 public:
  core::ScreenId id() const override { return core::ScreenId::DisplaySettings; }
  const char* title() const override { return "Display"; }

  void onCreate(lv_obj_t* root, lv_group_t* group, ScreenManager& mgr) override {
    mgr_ = &mgr;
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(root, 0, 0);
    createAppHeader(root, "Display", false, goBack, &mgr, group);

    lv_obj_t* body = createScrollBody(root);

    lv_obj_t* appCard = createGroupedList(body);
    ListRowSpec appRow{};
    appRow.title = "Appearance & Themes";
    appRow.subtitle = "Color themes, accent & wallpaper";
    appRow.value = core::themePresetName(Theme::config().preset);
    appRow.rightKind = RowRightKind::ValueChevron;
    appRow.showTopDivider = false;
    appRow.onClick = onOpenAppearance;
    appRow.ctx = this;
    addListRow(appCard, appRow, group);

    createSectionHeader(body, "SCREEN BRIGHTNESS");
    lv_obj_t* brCard = createGroupedList(body);
    lv_obj_set_style_pad_all(brCard, 10, 0);
    brSlider_.create(brCard, 10, 100, mgr.bsp().settings().displayBrightnessPct, colors::kPrimary,
                     true, &lily_icon_sun, "Brightness", onBrChange, this, group);

    createSectionHeader(body, "KEYBOARD BACKLIGHT");
    lv_obj_t* kbCard = createGroupedList(body);
    lv_obj_set_style_pad_all(kbCard, 10, 0);
    kbSlider_.create(kbCard, 0, 100, mgr.bsp().settings().kbBrightnessPct, colors::kPrimary, true,
                     &lily_icon_keyboard, "Keys", onKbChange, this, group);

    createSectionHeader(body, "SCREEN SLEEP TIMEOUT");
    static constexpr SegmentedOption kOpts[5] = {{"15s"}, {"30s"}, {"1m"}, {"5m"}, {"Never"}};
    size_t initIdx = 1;
    const uint16_t t = mgr.bsp().settings().displayTimeoutSec;
    if (t == 0) {
      initIdx = 4;
    } else if (t <= 20) {
      initIdx = 0;
    } else if (t <= 45) {
      initIdx = 1;
    } else if (t <= 180) {
      initIdx = 2;
    } else {
      initIdx = 3;
    }
    timeoutSeg_.create(body, kOpts, 5, initIdx, false, onTimeoutSelect, this, group);

    createSectionHeader(body, "CHAT DISPLAY");
    lv_obj_t* chatCard = createGroupedList(body);
    ListRowSpec hopsRow{};
    hopsRow.title = "Show Hop Info in Chat";
    hopsRow.subtitle = "Direct, hop count & repeater route";
    hopsRow.rightKind = RowRightKind::Switch;
    hopsRow.switchState = mgr.bsp().settings().showChatHops;
    hopsRow.showTopDivider = false;
    hopsRow.onToggle = [](bool on, void* ctx) {
      auto* self = static_cast<DisplaySettingsScreen*>(ctx);
      if (self != nullptr && self->mgr_ != nullptr) {
        self->mgr_->bsp().settings().showChatHops = on;
        self->mgr_->persistSettings();
      }
    };
    hopsRow.ctx = this;
    addListRow(chatCard, hopsRow, group);

    createSectionHeader(body, "DISPLAY POWER");
    lv_obj_t* pwrCard = createGroupedList(body);
    ListRowSpec sleepRow{};
    sleepRow.title = "Screen Off Now";
    sleepRow.subtitle = "LCD off · LoRa, Wi-Fi & OS stay live";
    sleepRow.rightKind = RowRightKind::Chevron;
    sleepRow.showTopDivider = false;
    sleepRow.onClick = onSleepNow;
    sleepRow.ctx = this;
    addListRow(pwrCard, sleepRow, group);
  }

  void onHide(ScreenManager& mgr) override {
    if (dirty_) {
      mgr.persistSettings();
      dirty_ = false;
    }
  }

 private:
  static void onOpenAppearance(void* ctx) {
    auto* self = static_cast<DisplaySettingsScreen*>(ctx);
    if (self != nullptr && self->mgr_ != nullptr) {
      self->mgr_->push(core::ScreenId::AppearanceSettings);
    }
  }

  static void onBrChange(int32_t val, void* ctx) {
    auto* self = static_cast<DisplaySettingsScreen*>(ctx);
    const uint8_t pct = static_cast<uint8_t>(val < 10 ? 10 : (val > 100 ? 100 : val));
    self->mgr_->bsp().settings().displayBrightnessPct = pct;
    self->mgr_->bsp().display().setBrightness(pct);
    self->dirty_ = true;
  }

  static void onKbChange(int32_t val, void* ctx) {
    auto* self = static_cast<DisplaySettingsScreen*>(ctx);
    const uint8_t pct = static_cast<uint8_t>(val < 0 ? 0 : (val > 100 ? 100 : val));
    self->mgr_->bsp().settings().kbBrightnessPct = pct;
    self->mgr_->bsp().keyboard().setBacklight(pct);
    self->dirty_ = true;
  }

  static void onTimeoutSelect(int32_t idx, void* ctx) {
    auto* self = static_cast<DisplaySettingsScreen*>(ctx);
    static constexpr uint16_t kSecs[5] = {15, 30, 60, 300, 0};
    if (idx >= 0 && idx < 5) {
      self->mgr_->bsp().settings().displayTimeoutSec = kSecs[idx];
      self->dirty_ = true;
    }
  }

  static void onSleepNow(void* ctx) {
    auto* self = static_cast<DisplaySettingsScreen*>(ctx);
    if (self != nullptr && self->mgr_ != nullptr) {
      self->mgr_->sleepDisplay();
    }
  }

  ScreenManager* mgr_ = nullptr;
  ExpressiveSlider brSlider_{};
  ExpressiveSlider kbSlider_{};
  SegmentedControl timeoutSeg_{};
  bool dirty_ = false;
};

// ============================================================
// 6. RadioPreviewScreen & RadioConfigPreviewScreen
//    (Showcases SegmentedControl, Chips, ActionPill, StagedBar)
// ============================================================

class RadioPreviewScreen final : public IScreen {
 public:
  core::ScreenId id() const override { return core::ScreenId::Radio; }
  const char* title() const override { return "Radio"; }

  void onCreate(lv_obj_t* root, lv_group_t* group, ScreenManager& mgr) override {
    mgr_ = &mgr;
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(root, 0, 0);

    AppHeaderParts hdr = createAppHeader(root, "Radio", false, goBack, &mgr, group);
    static constexpr SegmentedOption kSeg[2] = {{"Live"}, {"Config"}};
    seg_.create(
        hdr.rightSlot, kSeg, 2, 0, false,
        [](int32_t idx, void* ctx) {
          if (idx == 1) {
            static_cast<ScreenManager*>(ctx)->push(core::ScreenId::RadioConfig);
          }
        },
        &mgr, group);

    lv_obj_t* body = createScrollBody(root);

    // Big 30 px light readout card
    lv_obj_t* hero = createGroupedList(body);
    lv_obj_set_style_pad_all(hero, 10, 0);
    lv_obj_set_style_pad_row(hero, 4, 0);

    char freqBuf[24];
    snprintf(freqBuf, sizeof(freqBuf), "%lu.%03lu MHz",
             static_cast<unsigned long>(mgr.state().loraFreqKhz / 1000),
             static_cast<unsigned long>(mgr.state().loraFreqKhz % 1000));
    lv_obj_t* freqLbl = lv_label_create(hero);
    lv_label_set_text(freqLbl, freqBuf);
    lv_obj_set_style_text_font(freqLbl, Theme::fontReadout30(), 0);
    lv_obj_set_style_text_color(freqLbl, lv_color_hex(colors::kTextPrimary), 0);

    lv_obj_t* subLbl = lv_label_create(hero);
    lv_label_set_text(subLbl, mgr.state().sx1262Ok
                                  ? "SX1262 ready · SF9 · BW 125 kHz · CR 4/5"
                                  : "SX1262 not detected");
    lv_obj_set_style_text_font(subLbl, Theme::fontSecondary11(), 0);
    lv_obj_set_style_text_color(subLbl, lv_color_hex(colors::kTextSecondary), 0);

    // Filter chips row
    lv_obj_t* chipRow = lv_obj_create(body);
    clearChrome(chipRow);
    lv_obj_set_size(chipRow, 300, 26);
    lv_obj_set_flex_flow(chipRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(chipRow, 6, 0);
    createFilterChip(chipRow, "Meshtastic", true, onChipToast, &mgr, group);
    createFilterChip(chipRow, "MeshCore", false, onChipToast, &mgr, group);
    createFilterChip(chipRow, "Raw LoRa", false, onChipToast, &mgr, group);

    // Action pill with [T] keycap
    createActionPill(body, &lily_icon_radio, "Send test", "T", colors::kContainer,
                     colors::kOnContainer, onSendTest, &mgr, group);
  }

  bool onShortcutKey(char ch, ScreenManager& mgr) override {
    if (ch == 't' || ch == 'T') {
      onSendTest(&mgr);
      return true;
    }
    return false;
  }

 private:
  static void onChipToast(void* ctx) {
    static_cast<ScreenManager*>(ctx)->showToast("Radio presets wired in Module 3", ToastTone::Info);
  }
  static void onSendTest(void* ctx) {
    static_cast<ScreenManager*>(ctx)->showToast("SX1262 live TX wired in Module 3", ToastTone::Warn);
  }

  ScreenManager* mgr_ = nullptr;
  SegmentedControl seg_{};
};

class RadioConfigPreviewScreen final : public IScreen {
 public:
  core::ScreenId id() const override { return core::ScreenId::RadioConfig; }
  const char* title() const override { return "Radio Config"; }

  void onCreate(lv_obj_t* root, lv_group_t* group, ScreenManager& mgr) override {
    mgr_ = &mgr;
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(root, 0, 0);
    createAppHeader(root, "Radio Config", false, goBack, &mgr, group);

    lv_obj_t* body = createScrollBody(root, 60);
    lv_obj_t* card = createGroupedList(body);

    ListRowSpec band{};
    band.title = "Region / Band";
    band.value = "US 915 MHz";
    band.rightKind = RowRightKind::ValueChevron;
    band.showTopDivider = false;
    band.onClick = onStage;
    band.ctx = this;
    addListRow(card, band, group);

    ListRowSpec crc{};
    crc.title = "CRC check";
    crc.rightKind = RowRightKind::Switch;
    crc.switchState = true;
    crc.onToggle = [](bool, void* c) { onStage(c); };
    crc.ctx = this;
    addListRow(card, crc, group);

    ListRowSpec iq{};
    iq.title = "Invert IQ";
    iq.rightKind = RowRightKind::Switch;
    iq.switchState = false;
    iq.onToggle = [](bool, void* c) { onStage(c); };
    iq.ctx = this;
    addListRow(card, iq, group);

    staged_ = createStagedChangesBar(root, onRevert, onApply, this, group);
    lv_obj_set_hidden(staged_.root, true);
  }

 private:
  static void onStage(void* ctx) {
    auto* self = static_cast<RadioConfigPreviewScreen*>(ctx);
    ++self->changes_;
    char buf[24];
    snprintf(buf, sizeof(buf), "%u change%s staged", self->changes_, self->changes_ == 1 ? "" : "s");
    lv_label_set_text(self->staged_.titleLabel, buf);
    lv_obj_set_hidden(self->staged_.root, false);
  }
  static void onRevert(void* ctx) {
    auto* self = static_cast<RadioConfigPreviewScreen*>(ctx);
    self->changes_ = 0;
    lv_obj_set_hidden(self->staged_.root, true);
    self->mgr_->showToast("Changes reverted", ToastTone::Info);
  }
  static void onApply(void* ctx) {
    auto* self = static_cast<RadioConfigPreviewScreen*>(ctx);
    self->changes_ = 0;
    lv_obj_set_hidden(self->staged_.root, true);
    self->mgr_->showToast("RadioLib apply arrives in Module 3", ToastTone::Success);
  }

  ScreenManager* mgr_ = nullptr;
  StagedBarParts staged_{};
  uint8_t changes_ = 0;
};

// ============================================================
// 7. MessagesPreviewScreen (Showcases FAB + [C] keycap)
// ============================================================

class MessagesPreviewScreen final : public IScreen {
 public:
  core::ScreenId id() const override { return core::ScreenId::Messages; }
  const char* title() const override { return "Messages"; }

  void onCreate(lv_obj_t* root, lv_group_t* group, ScreenManager& mgr) override {
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(root, 0, 0);
    createAppHeader(root, "Messages", true, goBack, &mgr, group);

    lv_obj_t* body = createScrollBody(root, 54);
    lv_obj_t* card = createGroupedList(body);

    ListRowSpec ch0{};
    ch0.title = "LongFast (Primary)";
    ch0.subtitle = "Meshtastic / MeshCore chat arrives in Module 6";
    ch0.value = "Ch 0";
    ch0.icon = &lily_icon_messages;
    ch0.hue = colors::kHueMessages;
    ch0.rightKind = RowRightKind::ValueChevron;
    ch0.showTopDivider = false;
    ch0.onClick = onCompose;
    ch0.ctx = &mgr;
    addListRow(card, ch0, group);

    lv_obj_t* fab = createFabButton(root, &lily_icon_edit, "C", onCompose, &mgr, group);
    lv_obj_align(fab, LV_ALIGN_BOTTOM_RIGHT, -12, -12);
  }

  bool onShortcutKey(char ch, ScreenManager& mgr) override {
    if (ch == 'c' || ch == 'C') {
      onCompose(&mgr);
      return true;
    }
    return false;
  }

 private:
  static void onCompose(void* ctx) {
    static_cast<ScreenManager*>(ctx)->showToast("Mesh messaging wired in Module 6", ToastTone::Info);
  }
};

// ============================================================
// 8. AboutScreen & Live Hardware Info Stubs
// ============================================================

class AboutScreen final : public IScreen {
 public:
  core::ScreenId id() const override { return core::ScreenId::AboutSettings; }
  const char* title() const override { return "About"; }

  void onCreate(lv_obj_t* root, lv_group_t* group, ScreenManager& mgr) override {
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(root, 0, 0);
    createAppHeader(root, "About", false, goBack, &mgr, group);

    lv_obj_t* body = createScrollBody(root);
    lv_obj_t* card = createGroupedList(body);

    addInfoRow(card, "OS", core::kOsTitleVersion, false, false, group);
    addInfoRow(card, "Device", "LILYGO T-Deck Plus", false, true, group);

    char memBuf[32];
    snprintf(memBuf, sizeof(memBuf), "%luKB int · %luKB PS",
             static_cast<unsigned long>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
             static_cast<unsigned long>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
    addInfoRow(card, "Free RAM", memBuf, true, true, group);

    addInfoRow(card, "LoRa Radio", mgr.state().sx1262Ok ? "SX1262 OK" : "Not found", false, true,
               group);

    char gpsBuf[24];
    if (mgr.state().gpsDetected) {
      snprintf(gpsBuf, sizeof(gpsBuf), "GNSS @ %lu", static_cast<unsigned long>(mgr.state().gpsBaud));
    } else {
      snprintf(gpsBuf, sizeof(gpsBuf), "Not detected");
    }
    addInfoRow(card, "GPS", gpsBuf, true, true, group);
  }

 private:
  static void addInfoRow(lv_obj_t* card,
                         const char* title,
                         const char* val,
                         bool mono,
                         bool divider,
                         lv_group_t* group) {
    ListRowSpec row{};
    row.title = title;
    row.value = val;
    row.monoValue = mono;
    row.rightKind = RowRightKind::ValueOnly;
    row.showTopDivider = divider;
    addListRow(card, row, group);
  }
};

class HardwareStubScreen final : public IScreen {
 public:
  HardwareStubScreen(core::ScreenId id,
                     const char* title,
                     const char* detail,
                     const char* moduleNote,
                     const lv_image_dsc_t* icon,
                     colors::IconHue hue)
      : id_(id), title_(title), detail_(detail), note_(moduleNote), icon_(icon), hue_(hue) {}

  core::ScreenId id() const override { return id_; }
  const char* title() const override { return title_; }

  void onCreate(lv_obj_t* root, lv_group_t* group, ScreenManager& mgr) override {
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(root, 0, 0);
    createAppHeader(root, title_, false, goBack, &mgr, group);

    lv_obj_t* body = createScrollBody(root);
    lv_obj_t* card = createGroupedList(body);

    ListRowSpec r1{};
    r1.title = detail_;
    r1.subtitle = note_;
    r1.icon = icon_;
    r1.hue = hue_;
    r1.rightKind = RowRightKind::None;
    r1.showTopDivider = false;
    addListRow(card, r1, group);

    if (id_ == core::ScreenId::BatterySettings) {
      const auto bat = mgr.bsp().power().readBattery();
      char mvBuf[24];
      snprintf(mvBuf, sizeof(mvBuf), "%u mV (%u%%)", bat.millivolts, bat.percent);
      ListRowSpec r2{};
      r2.title = "Live battery voltage";
      r2.value = mvBuf;
      r2.monoValue = true;
      r2.rightKind = RowRightKind::ValueOnly;
      addListRow(card, r2, group);
    } else if (id_ == core::ScreenId::StorageSettings || id_ == core::ScreenId::FilesApp) {
      const auto st = mgr.bsp().storage().stats();
      char sdBuf[28];
      snprintf(sdBuf, sizeof(sdBuf), "%lu MB free",
               static_cast<unsigned long>(st.sdFreeBytes() / (1024ULL * 1024ULL)));
      ListRowSpec r2{};
      r2.title = st.sdMounted ? "MicroSD FAT32" : "MicroSD not mounted";
      r2.value = st.sdMounted ? sdBuf : "None";
      r2.monoValue = true;
      r2.rightKind = RowRightKind::ValueOnly;
      addListRow(card, r2, group);

      char lfsBuf[28];
      snprintf(lfsBuf, sizeof(lfsBuf), "%lu KB total",
               static_cast<unsigned long>(st.littlefsTotalBytes / 1024ULL));
      ListRowSpec r3{};
      r3.title = "Internal LittleFS";
      r3.value = lfsBuf;
      r3.monoValue = true;
      r3.rightKind = RowRightKind::ValueOnly;
      addListRow(card, r3, group);
    }
  }

 private:
  core::ScreenId id_;
  const char* title_;
  const char* detail_;
  const char* note_;
  const lv_image_dsc_t* icon_;
  colors::IconHue hue_;
};

}  // namespace

void registerBuiltinScreens(ScreenManager& mgr) {
  mgr.registerScreen(core::ScreenId::Home, []() -> IScreen* { return new HomeScreen(); });
  mgr.registerScreen(core::ScreenId::Apps, []() -> IScreen* { return new AppsLibraryScreen(); });
  mgr.registerScreen(core::ScreenId::Settings,
                     []() -> IScreen* { return new SettingsOverviewScreen(); });
  mgr.registerScreen(core::ScreenId::Sound, []() -> IScreen* { return new SoundScreen(); });
  mgr.registerScreen(core::ScreenId::AppearanceSettings,
                     []() -> IScreen* { return new AppearanceSettingsScreen(); });
  mgr.registerScreen(core::ScreenId::DisplaySettings,
                     []() -> IScreen* { return new DisplaySettingsScreen(); });
  mgr.registerScreen(core::ScreenId::Radio, []() -> IScreen* { return new RadioPreviewScreen(); });
  mgr.registerScreen(core::ScreenId::RadioConfig,
                     []() -> IScreen* { return new RadioConfigPreviewScreen(); });
  mgr.registerScreen(core::ScreenId::Messages,
                     []() -> IScreen* { return new MessagesPreviewScreen(); });
  mgr.registerScreen(core::ScreenId::AboutSettings, []() -> IScreen* { return new AboutScreen(); });

  mgr.registerScreen(core::ScreenId::Gps, []() -> IScreen* {
    return new HardwareStubScreen(core::ScreenId::Gps, "GPS", "GNSS Sky Plot & Fix",
                                  "MIA-M10Q live NMEA parser arrives in Module 4", &lily_icon_gps,
                                  colors::kHueGps);
  });
  mgr.registerScreen(core::ScreenId::GpsSettings, []() -> IScreen* {
    return new HardwareStubScreen(core::ScreenId::GpsSettings, "GPS Settings",
                                  "Constellations & Power", "Configured in Module 4",
                                  &lily_icon_gps, colors::kHueGps);
  });
  mgr.registerScreen(core::ScreenId::KeyboardSettings, []() -> IScreen* {
    return new HardwareStubScreen(core::ScreenId::KeyboardSettings, "Keyboard & trackball",
                                  "Key Tester & Tuning", "Full input tuner arrives in Module 5",
                                  &lily_icon_keyboard, colors::kHueKeyboard);
  });
  mgr.registerScreen(core::ScreenId::BatterySettings, []() -> IScreen* {
    return new HardwareStubScreen(core::ScreenId::BatterySettings, "Battery", "Power & Health",
                                  "Live ADC battery telemetry", &lily_icon_battery,
                                  colors::kHueGps);
  });
  mgr.registerScreen(core::ScreenId::StorageSettings, []() -> IScreen* {
    return new HardwareStubScreen(core::ScreenId::StorageSettings, "Storage", "SD & LittleFS",
                                  "File manager arrives in Module 7", &lily_icon_sd,
                                  colors::kHueSystem);
  });
  mgr.registerScreen(core::ScreenId::FilesApp, []() -> IScreen* {
    return new HardwareStubScreen(core::ScreenId::FilesApp, "Files", "MicroSD Browser",
                                  "Full file browser arrives in Module 7", &lily_icon_folder,
                                  colors::kHueDisplay);
  });
  mgr.registerScreen(core::ScreenId::NotesApp, []() -> IScreen* {
    return new HardwareStubScreen(core::ScreenId::NotesApp, "Notes", "Offline Scratchpad",
                                  "Notes editor arrives in Module 7", &lily_icon_note,
                                  colors::kHueMessages);
  });
  mgr.registerScreen(core::ScreenId::WifiSettings, []() -> IScreen* {
    return new HardwareStubScreen(core::ScreenId::WifiSettings, "Wi-Fi", "Wireless & NTP",
                                  "Wi-Fi scanner & NTP arrive in Module 7", &lily_icon_wifi,
                                  colors::kHueMessages);
  });
  mgr.registerScreen(core::ScreenId::BluetoothSettings, []() -> IScreen* {
    return new HardwareStubScreen(core::ScreenId::BluetoothSettings, "Bluetooth", "BLE 5 & HID",
                                  "BLE scanner & HID keyboard arrive in Module 7",
                                  &lily_icon_bluetooth, colors::kHueMessages);
  });
  mgr.registerScreen(core::ScreenId::NodeIdentity, []() -> IScreen* {
    return new HardwareStubScreen(core::ScreenId::NodeIdentity, "Node Identity",
                                  "Name, Keys & Channels", "Editable mesh identity in Module 6",
                                  &lily_icon_settings, colors::kHueApps);
  });
}

}  // namespace lily::ui
