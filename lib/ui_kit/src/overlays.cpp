#include "lily/ui/overlays.hpp"

#include <cstdio>
#include "lily/ui/icons.hpp"
#include "lily/ui/screen.hpp"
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

struct CatalogMeta {
  core::SearchEntry entry;
  const lv_image_dsc_t* icon;
  colors::IconHue hue;
};

const CatalogMeta kSearchMeta[] = {
    {{core::ScreenId::Messages, "Messages", "chat dm mesh meshtastic meshcore sms", "App"},
     &lily_icon_messages,
     colors::kHueMessages},
    {{core::ScreenId::JoinChannel, "Join Channel", "channel join hashtag psk meshtastic meshcore discover", "App"},
     &lily_icon_messages,
     colors::kHueApps},
    {{core::ScreenId::Radio, "Radio", "lora rx tx frequency rssi snr sx1262", "App"},
     &lily_icon_radio,
     colors::kHueRadio},
    {{core::ScreenId::RadioConfig, "Radio Config", "sf bw band region power preset channel", "Settings"},
     &lily_icon_radio,
     colors::kHueRadio},
    {{core::ScreenId::RadioConsole, "LoRa Console", "raw packet hex monitor terminal tx rx", "App"},
     &lily_icon_radio,
     colors::kHueRadio},
    {{core::ScreenId::Gps, "GPS", "gnss satellites sky plot coordinates location fix", "App"},
     &lily_icon_gps,
     colors::kHueGps},
    {{core::ScreenId::GpsMap, "Map", "offline map tiles gps nodes topo street dark", "App"},
     &lily_icon_gps,
     colors::kHueGps},
    {{core::ScreenId::MapDownloader, "Offline Maps", "download wifi map region tiles street topo satellite", "Utility"},
     &lily_icon_gps,
     colors::kHueGps},
    {{core::ScreenId::GpsSettings, "GPS Settings", "constellation nmea power position share", "Settings"},
     &lily_icon_gps,
     colors::kHueGps},
    {{core::ScreenId::Sound, "Sound", "volume speaker tone quiet hours mute audio", "App"},
     &lily_icon_sound,
     colors::kHueSound},
    {{core::ScreenId::VoiceMemos, "Voice Memos", "record microphone wav audio playback es7210 memo", "App"},
     &lily_icon_sound,
     colors::kHueSound},
    {{core::ScreenId::Apps, "Apps", "lua sd card library utilities launcher", "App"},
     &lily_icon_apps,
     colors::kHueApps},
    {{core::ScreenId::Settings, "Settings", "preferences config system device", "App"},
     &lily_icon_settings,
     colors::kHueSystem},
    {{core::ScreenId::KeyboardSettings, "Keyboard & trackball", "backlight typing speed key test", "Settings"},
     &lily_icon_keyboard,
     colors::kHueKeyboard},
    {{core::ScreenId::AppearanceSettings, "Appearance", "theme color wallpaper background dark light accent", "Settings"},
     &lily_icon_sun,
     colors::kHueDisplay},
    {{core::ScreenId::DisplaySettings, "Display", "brightness screen backlight timeout dim", "Settings"},
     &lily_icon_sun,
     colors::kHueDisplay},
    {{core::ScreenId::FilesApp, "Files", "sd card microsd littlefs browser storage", "Utility"},
     &lily_icon_folder,
     colors::kHueDisplay},
    {{core::ScreenId::NotesApp, "Notes", "text memo scratchpad editor", "Utility"},
     &lily_icon_note,
     colors::kHueMessages},
    {{core::ScreenId::WifiSettings, "Wi-Fi", "network wireless ntp tcp meshgo meshtastic scan internet", "Utility"},
     &lily_icon_wifi,
     colors::kHueMessages},
    {{core::ScreenId::WebConsole, "Web Console", "web browser http offgrid.local pin hotspot softap manage", "Utility"},
     &lily_icon_settings,
     colors::kHueApps},
    {{core::ScreenId::BluetoothSettings, "Bluetooth", "ble meshcore meshgo meshtastic companion hid keyboard scan wireless", "Utility"},
     &lily_icon_bluetooth,
     colors::kHueMessages},
    {{core::ScreenId::BatterySettings, "Battery", "power voltage charge percent", "Settings"},
     &lily_icon_battery,
     colors::kHueGps},
    {{core::ScreenId::StorageSettings, "Storage", "sd fat32 flash space format", "Settings"},
     &lily_icon_sd,
     colors::kHueSystem},
    {{core::ScreenId::NodeIdentity, "Node Identity", "name keys channels mesh id", "Settings"},
     &lily_icon_settings,
     colors::kHueApps},
    {{core::ScreenId::AboutSettings, "About", "firmware version hardware psram esp32", "Settings"},
     &lily_icon_info,
     colors::kHueSystem},
};

constexpr size_t kCatalogCount = sizeof(kSearchMeta) / sizeof(kSearchMeta[0]);

const CatalogMeta* findMeta(core::ScreenId id) {
  for (size_t i = 0; i < kCatalogCount; ++i) {
    if (kSearchMeta[i].entry.target == id) {
      return &kSearchMeta[i];
    }
  }
  return &kSearchMeta[0];
}

// ---------- QuickControlsOverlay ----------

struct PillDef {
  const char* title;
  const lv_image_dsc_t* icon;
};

constexpr PillDef kPillDefs[6] = {
    {"LoRa radio", &lily_icon_radio},
    {"Listen only", &lily_icon_listen_only},
    {"GPS", &lily_icon_gps},
    {"Bluetooth", &lily_icon_bluetooth},
    {"Wi-Fi", &lily_icon_wifi},
    {"Silent", &lily_icon_silent},
};

}  // namespace

void QuickControlsOverlay::create(lv_obj_t* topLayer, ScreenManager& mgr) {
  mgr_ = &mgr;
  group_ = lv_group_create();
  lv_group_set_wrap(group_, false);

  backdrop_ = lv_obj_create(topLayer);
  clearChrome(backdrop_);
  lv_obj_set_size(backdrop_, layout::kScreenW, layout::kScreenH);
  lv_obj_set_pos(backdrop_, 0, 0);
  lv_obj_set_style_bg_color(backdrop_, lv_color_hex(colors::kSheetBackdrop), 0);
  lv_obj_set_style_bg_opa(backdrop_, LV_OPA_80, 0);
  lv_obj_set_clickable(backdrop_, true);
  lv_obj_add_event_cb(backdrop_, onBackdropClick, LV_EVENT_CLICKED, this);
  lv_obj_set_hidden(backdrop_, true);

  sheet_ = lv_obj_create(backdrop_);
  clearChrome(sheet_);
  lv_obj_set_size(sheet_, layout::kScreenW, 238);
  lv_obj_set_pos(sheet_, 0, 0);
  lv_obj_set_style_bg_color(sheet_, lv_color_hex(colors::kSheet), 0);
  lv_obj_set_style_bg_opa(sheet_, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(sheet_, 18, 0);
  lv_obj_set_style_pad_top(sheet_, 5, 0);
  lv_obj_set_style_pad_left(sheet_, 10, 0);
  lv_obj_set_style_pad_right(sheet_, 10, 0);
  lv_obj_set_style_pad_bottom(sheet_, 3, 0);
  lv_obj_set_flex_flow(sheet_, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(sheet_, 5, 0);

  // Header: clock + date | battery + Settings gear
  lv_obj_t* hdr = lv_obj_create(sheet_);
  clearChrome(hdr);
  lv_obj_set_size(hdr, 300, 24);
  lv_obj_set_flex_flow(hdr, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(hdr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);

  lv_obj_t* hdrLeft = lv_obj_create(hdr);
  clearChrome(hdrLeft);
  lv_obj_set_size(hdrLeft, LV_SIZE_CONTENT, 24);
  lv_obj_set_flex_flow(hdrLeft, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(hdrLeft, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(hdrLeft, 5, 0);

  timeLbl_ = lv_label_create(hdrLeft);
  lv_label_set_text(timeLbl_, "10:24");
  lv_obj_set_style_text_font(timeLbl_, Theme::fontHeader20(), 0);
  lv_obj_set_style_text_color(timeLbl_, lv_color_hex(colors::kTextPrimary), 0);

  dateLbl_ = lv_label_create(hdrLeft);
  lv_label_set_text(dateLbl_, "Off Grid OS");
  lv_obj_set_style_text_font(dateLbl_, Theme::fontSecondary11(), 0);
  lv_obj_set_style_text_color(dateLbl_, lv_color_hex(colors::kTextSecondary), 0);
  lv_obj_set_style_pad_bottom(dateLbl_, 2, 0);

  lv_obj_t* hdrRight = lv_obj_create(hdr);
  clearChrome(hdrRight);
  lv_obj_set_size(hdrRight, LV_SIZE_CONTENT, 24);
  lv_obj_set_flex_flow(hdrRight, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(hdrRight, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(hdrRight, 4, 0);

  // 1-tap Meshtastic <-> MeshCore switcher pill right in Quick Controls header
  netBtn_ = lv_button_create(hdrRight);
  clearChrome(netBtn_);
  lv_obj_set_size(netBtn_, LV_SIZE_CONTENT, 22);
  lv_obj_set_style_radius(netBtn_, 11, 0);
  lv_obj_set_style_bg_color(netBtn_, lv_color_hex(colors::kContainer), 0);
  lv_obj_set_style_bg_opa(netBtn_, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(netBtn_, lv_color_hex(colors::kPrimary), 0);
  lv_obj_set_style_border_width(netBtn_, 1, 0);
  lv_obj_set_style_pad_left(netBtn_, 6, 0);
  lv_obj_set_style_pad_right(netBtn_, 6, 0);
  lv_obj_set_style_outline_color(netBtn_, lv_color_hex(colors::kWhite), LV_STATE_FOCUS_KEY);
  lv_obj_set_style_outline_width(netBtn_, 2, LV_STATE_FOCUS_KEY);
  lv_obj_set_style_outline_pad(netBtn_, 1, LV_STATE_FOCUS_KEY);
  lv_obj_add_event_cb(
      netBtn_,
      [](lv_event_t* e) { onNetSwitchClick(lv_event_get_user_data(e)); },
      LV_EVENT_CLICKED, this);

  netLbl_ = lv_label_create(netBtn_);
  lv_label_set_text(netLbl_, "MeshCore");
  lv_obj_set_style_text_font(netLbl_, Theme::fontLabel10(), 0);
  lv_obj_set_style_text_color(netLbl_, lv_color_hex(colors::kOnContainer), 0);
  lv_obj_center(netLbl_);
  lv_obj_set_event_bubble(netLbl_, true);

  // 1-tap Agent Mode pill right next to network switcher
  agentBtn_ = lv_button_create(hdrRight);
  clearChrome(agentBtn_);
  lv_obj_set_size(agentBtn_, LV_SIZE_CONTENT, 22);
  lv_obj_set_style_radius(agentBtn_, 11, 0);
  lv_obj_set_style_bg_color(agentBtn_, lv_color_hex(colors::kTile), 0);
  lv_obj_set_style_bg_opa(agentBtn_, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(agentBtn_, lv_color_hex(colors::kDivider), 0);
  lv_obj_set_style_border_width(agentBtn_, 1, 0);
  lv_obj_set_style_pad_left(agentBtn_, 6, 0);
  lv_obj_set_style_pad_right(agentBtn_, 6, 0);
  lv_obj_set_style_outline_color(agentBtn_, lv_color_hex(colors::kWhite), LV_STATE_FOCUS_KEY);
  lv_obj_set_style_outline_width(agentBtn_, 2, LV_STATE_FOCUS_KEY);
  lv_obj_set_style_outline_pad(agentBtn_, 1, LV_STATE_FOCUS_KEY);
  lv_obj_add_event_cb(
      agentBtn_,
      [](lv_event_t* e) { onAgentToggleClick(lv_event_get_user_data(e)); },
      LV_EVENT_CLICKED, this);

  agentLbl_ = lv_label_create(agentBtn_);
  lv_label_set_text(agentLbl_, "AI");
  lv_obj_set_style_text_font(agentLbl_, Theme::fontLabel10(), 0);
  lv_obj_set_style_text_color(agentLbl_, lv_color_hex(colors::kTextSecondary), 0);
  lv_obj_center(agentLbl_);
  lv_obj_set_event_bubble(agentLbl_, true);

  batLbl_ = lv_label_create(hdrRight);
  lv_label_set_text(batLbl_, "100%");
  lv_obj_set_style_text_font(batLbl_, Theme::fontLabel10(), 0);
  lv_obj_set_style_text_color(batLbl_, lv_color_hex(colors::kTextPrimary), 0);

  settingsBtn_ = lv_button_create(hdrRight);
  clearChrome(settingsBtn_);
  lv_obj_set_size(settingsBtn_, 24, 24);
  lv_obj_set_style_radius(settingsBtn_, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(settingsBtn_, lv_color_hex(colors::kTile), 0);
  lv_obj_set_style_bg_opa(settingsBtn_, LV_OPA_COVER, 0);
  lv_obj_set_style_outline_color(settingsBtn_, lv_color_hex(colors::kPrimary), LV_STATE_FOCUS_KEY);
  lv_obj_set_style_outline_width(settingsBtn_, 2, LV_STATE_FOCUS_KEY);
  lv_obj_set_style_outline_pad(settingsBtn_, 1, LV_STATE_FOCUS_KEY);
  lv_obj_t* gear = createTintedIcon(settingsBtn_, &lily_icon_settings, colors::kTextPrimary);
  lv_obj_center(gear);
  lv_obj_add_event_cb(
      settingsBtn_,
      [](lv_event_t* e) { onSettingsClick(lv_event_get_user_data(e)); },
      LV_EVENT_CLICKED, this);

  // 2x3 Toggle Pill Grid (3 rows of 2 pills)
  lv_obj_t* gridCol = lv_obj_create(sheet_);
  clearChrome(gridCol);
  lv_obj_set_size(gridCol, 300, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(gridCol, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(gridCol, 6, 0);

  for (size_t row = 0; row < 3; ++row) {
    lv_obj_t* r = lv_obj_create(gridCol);
    clearChrome(r);
    lv_obj_set_size(r, 300, 34);
    lv_obj_set_flex_flow(r, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(r, 6, 0);

    for (size_t col = 0; col < 2; ++col) {
      const size_t idx = row * 2 + col;
      PillWidget& pw = pills_[idx];
      pw.btn = lv_button_create(r);
      clearChrome(pw.btn);
      lv_obj_set_size(pw.btn, 147, 34);
      lv_obj_set_style_radius(pw.btn, 17, 0);
      lv_obj_set_style_pad_left(pw.btn, 5, 0);
      lv_obj_set_style_pad_right(pw.btn, 8, 0);
      lv_obj_set_flex_flow(pw.btn, LV_FLEX_FLOW_ROW);
      lv_obj_set_flex_align(pw.btn, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                            LV_FLEX_ALIGN_CENTER);
      lv_obj_set_style_pad_column(pw.btn, 7, 0);
      lv_obj_set_style_outline_color(pw.btn, lv_color_hex(colors::kPrimary), LV_STATE_FOCUS_KEY);
      lv_obj_set_style_outline_width(pw.btn, 2, LV_STATE_FOCUS_KEY);
      lv_obj_set_style_outline_pad(pw.btn, 1, LV_STATE_FOCUS_KEY);
      lv_obj_set_user_data(pw.btn, reinterpret_cast<void*>(static_cast<uintptr_t>(idx)));
      lv_obj_add_event_cb(pw.btn, onPillClick, LV_EVENT_CLICKED, this);

      pw.iconCircle = lv_obj_create(pw.btn);
      clearChrome(pw.iconCircle);
      lv_obj_set_size(pw.iconCircle, 24, 24);
      lv_obj_set_style_radius(pw.iconCircle, LV_RADIUS_CIRCLE, 0);
      lv_obj_set_style_bg_opa(pw.iconCircle, LV_OPA_COVER, 0);
      lv_obj_set_event_bubble(pw.iconCircle, true);

      pw.iconImg = createTintedIcon(pw.iconCircle, kPillDefs[idx].icon, colors::kTextPrimary);
      lv_obj_center(pw.iconImg);
      lv_obj_set_event_bubble(pw.iconImg, true);

      lv_obj_t* txtCol = lv_obj_create(pw.btn);
      clearChrome(txtCol);
      lv_obj_set_height(txtCol, LV_SIZE_CONTENT);
      lv_obj_set_flex_grow(txtCol, 1);
      lv_obj_set_flex_flow(txtCol, LV_FLEX_FLOW_COLUMN);
      lv_obj_set_event_bubble(txtCol, true);

      pw.titleLbl = lv_label_create(txtCol);
      lv_label_set_text(pw.titleLbl, kPillDefs[idx].title);
      lv_label_set_long_mode(pw.titleLbl, LV_LABEL_LONG_DOT);
      lv_obj_set_width(pw.titleLbl, LV_PCT(100));
      lv_obj_set_style_text_font(pw.titleLbl, Theme::fontBody12(), 0);
      lv_obj_set_event_bubble(pw.titleLbl, true);

      pw.subLbl = lv_label_create(txtCol);
      lv_label_set_text(pw.subLbl, "Off");
      lv_label_set_long_mode(pw.subLbl, LV_LABEL_LONG_DOT);
      lv_obj_set_width(pw.subLbl, LV_PCT(100));
      lv_obj_set_style_text_font(pw.subLbl, Theme::fontLabel10(), 0);
      lv_obj_set_event_bubble(pw.subLbl, true);

      focusOrder_[idx] = pw.btn;
      lv_group_add_obj(group_, pw.btn);
    }
  }

  // Expressive Quick Sliders: Brightness + Volume
  lv_obj_t* sliderCol = lv_obj_create(sheet_);
  clearChrome(sliderCol);
  lv_obj_set_size(sliderCol, 300, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(sliderCol, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(sliderCol, 5, 0);

  focusOrder_[6] = brightnessSlider_.create(
      sliderCol, 10, 100, mgr.bsp().settings().displayBrightnessPct, colors::kPrimary, true,
      &lily_icon_sun, "Brightness", onBrightnessChange, this, group_);
  focusOrder_[7] = volumeSlider_.create(
      sliderCol, 0, 100, mgr.bsp().settings().volumePct, colors::kPrimary, true, &lily_icon_sound,
      "Volume", onVolumeChange, this, group_);

  // Bottom Footer: 1-tap Sleep Screen + Close pill
  lv_obj_t* footerRow = lv_obj_create(sheet_);
  clearChrome(footerRow);
  lv_obj_set_size(footerRow, 300, 20);
  lv_obj_set_flex_flow(footerRow, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(footerRow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(footerRow, 6, 0);

  sleepBtn_ = lv_button_create(footerRow);
  clearChrome(sleepBtn_);
  lv_obj_set_size(sleepBtn_, 147, 20);
  lv_obj_set_style_radius(sleepBtn_, 10, 0);
  lv_obj_set_style_bg_color(sleepBtn_, lv_color_hex(colors::kTile), 0);
  lv_obj_set_style_bg_opa(sleepBtn_, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(sleepBtn_, lv_color_hex(colors::kDivider), 0);
  lv_obj_set_style_border_width(sleepBtn_, 1, 0);
  lv_obj_set_style_outline_color(sleepBtn_, lv_color_hex(colors::kPrimary), LV_STATE_FOCUS_KEY);
  lv_obj_set_style_outline_width(sleepBtn_, 2, LV_STATE_FOCUS_KEY);
  lv_obj_set_style_outline_pad(sleepBtn_, 1, LV_STATE_FOCUS_KEY);
  lv_obj_add_event_cb(
      sleepBtn_,
      [](lv_event_t* e) { onSleepClick(lv_event_get_user_data(e)); },
      LV_EVENT_CLICKED, this);

  lv_obj_t* sleepLbl = lv_label_create(sleepBtn_);
  lv_label_set_text(sleepLbl, "Screen Off");
  lv_obj_set_style_text_font(sleepLbl, Theme::fontLabel10(), 0);
  lv_obj_set_style_text_color(sleepLbl, lv_color_hex(colors::kTextPrimary), 0);
  lv_obj_center(sleepLbl);
  lv_obj_set_event_bubble(sleepLbl, true);

  closeHandleBtn_ = lv_button_create(footerRow);
  clearChrome(closeHandleBtn_);
  lv_obj_set_size(closeHandleBtn_, 147, 20);
  lv_obj_set_style_radius(closeHandleBtn_, 10, 0);
  lv_obj_set_style_bg_color(closeHandleBtn_, lv_color_hex(colors::kTile), 0);
  lv_obj_set_style_bg_opa(closeHandleBtn_, LV_OPA_COVER, 0);
  lv_obj_set_style_outline_color(closeHandleBtn_, lv_color_hex(colors::kPrimary), LV_STATE_FOCUS_KEY);
  lv_obj_set_style_outline_width(closeHandleBtn_, 2, LV_STATE_FOCUS_KEY);
  lv_obj_set_style_outline_pad(closeHandleBtn_, 1, LV_STATE_FOCUS_KEY);
  lv_obj_set_flex_flow(closeHandleBtn_, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(closeHandleBtn_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_add_event_cb(
      closeHandleBtn_,
      [](lv_event_t* e) { onCloseClick(lv_event_get_user_data(e)); },
      LV_EVENT_CLICKED, this);

  lv_obj_t* closeLbl = lv_label_create(closeHandleBtn_);
  lv_label_set_text(closeLbl, "Close");
  lv_obj_set_style_text_font(closeLbl, Theme::fontLabel10(), 0);
  lv_obj_set_style_text_color(closeLbl, lv_color_hex(colors::kTextSecondary), 0);
  lv_obj_set_event_bubble(closeLbl, true);

  focusOrder_[8] = sleepBtn_;
  focusOrder_[9] = closeHandleBtn_;
  focusOrder_[10] = settingsBtn_;
  focusOrder_[11] = netBtn_;
  focusOrder_[12] = agentBtn_;
  lv_group_add_obj(group_, sleepBtn_);
  lv_group_add_obj(group_, closeHandleBtn_);
  lv_group_add_obj(group_, settingsBtn_);
  lv_group_add_obj(group_, netBtn_);
  lv_group_add_obj(group_, agentBtn_);

  syncFromState();
}

void QuickControlsOverlay::open() {
  if (open_) {
    return;
  }
  open_ = true;
  dirtySettings_ = false;
  syncFromState();
  lv_obj_set_hidden(backdrop_, false);
  lv_obj_move_foreground(backdrop_);
  focusByIndex(0);
}

void QuickControlsOverlay::close() {
  if (!open_) {
    return;
  }
  open_ = false;
  lv_obj_set_hidden(backdrop_, true);
  if (dirtySettings_ && mgr_ != nullptr) {
    mgr_->persistSettings();
    dirtySettings_ = false;
  }
}

void QuickControlsOverlay::stylePill(size_t idx, bool on, const char* subText) {
  PillWidget& pw = pills_[idx];
  lv_obj_set_style_bg_color(pw.btn, lv_color_hex(on ? colors::kPrimary : colors::kTile), 0);
  lv_obj_set_style_bg_opa(pw.btn, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(pw.iconCircle, lv_color_hex(on ? 0x45B5CCU : colors::kTrack), 0);
  lv_obj_set_style_image_recolor(pw.iconImg,
                                 lv_color_hex(on ? colors::kOnPrimary : colors::kTextPrimary), 0);
  lv_obj_set_style_text_color(pw.titleLbl,
                              lv_color_hex(on ? colors::kOnPrimary : colors::kTextPrimary), 0);
  lv_obj_set_style_text_color(pw.subLbl,
                              lv_color_hex(on ? 0x08404CU : colors::kTextSecondary), 0);
  lv_label_set_text(pw.subLbl, subText);
}

void QuickControlsOverlay::syncFromState() {
  if (mgr_ == nullptr) {
    return;
  }
  const ShellState& st = mgr_->state();
  lv_label_set_text(timeLbl_, st.clockStr);
  lv_label_set_text(dateLbl_, st.dateStr);
  if (netLbl_ != nullptr) {
    const char* netName = "Meshtastic";
    if (st.loraProfile == 1U) netName = "MeshCore";
    else if (st.loraProfile == 2U) netName = "Raw LoRa";
    else if (st.loraProfile == 3U) netName = "Reticulum";
    lv_label_set_text(netLbl_, netName);
  }
  if (agentBtn_ != nullptr && agentLbl_ != nullptr) {
    lv_obj_set_style_bg_color(agentBtn_, lv_color_hex(st.agentModeOn ? colors::kPrimary : colors::kTile),
                              0);
    lv_obj_set_style_border_color(
        agentBtn_, lv_color_hex(st.agentModeOn ? colors::kPrimary : colors::kDivider), 0);
    lv_label_set_text(agentLbl_, st.agentModeOn ? "AI ON" : "AI");
    lv_obj_set_style_text_color(
        agentLbl_, lv_color_hex(st.agentModeOn ? colors::kOnPrimary : colors::kTextSecondary), 0);
  }
  char batBuf[10];
  snprintf(batBuf, sizeof(batBuf), "%u%%", st.batteryPct);
  lv_label_set_text(batLbl_, batBuf);

  char loraSub[24];
  if (st.loraOn) {
    snprintf(loraSub, sizeof(loraSub), "On · %lu.%03lu", static_cast<unsigned long>(st.loraFreqKhz / 1000),
             static_cast<unsigned long>(st.loraFreqKhz % 1000));
  } else {
    snprintf(loraSub, sizeof(loraSub), "Off");
  }
  stylePill(0, st.loraOn, loraSub);
  stylePill(1, st.listenOnly, st.listenOnly ? "TX blocked" : "TX allowed");

  char gpsSub[24];
  if (!st.gpsOn) {
    snprintf(gpsSub, sizeof(gpsSub), "Off");
  } else if (st.gpsFix) {
    snprintf(gpsSub, sizeof(gpsSub), "3D · %u sats", st.gpsSats);
  } else {
    snprintf(gpsSub, sizeof(gpsSub), "Searching");
  }
  stylePill(2, st.gpsOn, gpsSub);
  const char* btSub = "Off";
  if (st.bluetoothOn) {
    btSub = st.bleConnected ? "Connected" : (st.bleLabel[0] != '\0' ? st.bleLabel : "On");
  }
  stylePill(3, st.bluetoothOn, btSub);
  const char* wifiSub = "Off";
  if (st.wifiOn) {
    wifiSub = (st.wifiConnected && st.wifiSsid[0] != '\0') ? st.wifiSsid : "On";
  }
  stylePill(4, st.wifiOn, wifiSub);
  stylePill(5, st.silent, st.silent ? "On" : "Off");

  brightnessSlider_.setValue(mgr_->bsp().settings().displayBrightnessPct, false);
  volumeSlider_.setValue(mgr_->bsp().settings().volumePct, false);
}

void QuickControlsOverlay::toggleByIndex(size_t idx) {
  if (mgr_ == nullptr) {
    return;
  }
  ShellState& st = mgr_->state();
  switch (idx) {
    case 0:
      st.loraOn = !st.loraOn;
      if (mgr_->hooks().onLoraEnabledChanged != nullptr) {
        mgr_->hooks().onLoraEnabledChanged(st.loraOn, mgr_->hooks().radioCtx);
      }
      break;
    case 1:
      st.listenOnly = !st.listenOnly;
      if (mgr_->hooks().onListenOnlyChanged != nullptr) {
        mgr_->hooks().onListenOnlyChanged(st.listenOnly, mgr_->hooks().radioCtx);
      }
      break;
    case 2:
      st.gpsOn = !st.gpsOn;
      if (mgr_->hooks().onGpsEnabledChanged != nullptr) {
        mgr_->hooks().onGpsEnabledChanged(st.gpsOn, mgr_->hooks().gpsCtx);
      }
      break;
    case 3:
      st.bluetoothOn = !st.bluetoothOn;
      if (mgr_->hooks().onBluetoothEnabledChanged != nullptr) {
        mgr_->hooks().onBluetoothEnabledChanged(st.bluetoothOn, mgr_->hooks().connCtx);
      }
      break;
    case 4:
      st.wifiOn = !st.wifiOn;
      if (mgr_->hooks().onWifiEnabledChanged != nullptr) {
        mgr_->hooks().onWifiEnabledChanged(st.wifiOn, mgr_->hooks().connCtx);
      }
      break;
    case 5:
      st.silent = !st.silent;
      if (mgr_->hooks().onSilentChanged != nullptr) {
        mgr_->hooks().onSilentChanged(st.silent, mgr_->hooks().audioCtx);
      }
      break;
    default:
      break;
  }
  syncFromState();
  mgr_->refreshStatusBar();
}

int32_t QuickControlsOverlay::currentFocusIdx() const {
  lv_obj_t* focused = lv_group_get_focused(group_);
  for (int32_t i = 0; i < 13; ++i) {
    if (focusOrder_[i] == focused) {
      return i;
    }
  }
  return 0;
}

void QuickControlsOverlay::focusByIndex(int32_t idx) {
  if (idx < 0 || idx >= 13 || focusOrder_[idx] == nullptr) {
    return;
  }
  lv_group_focus_obj(focusOrder_[idx]);
}

bool QuickControlsOverlay::handleTrackball(core::TrackballAction action, uint8_t steps) {
  (void)steps;
  const int32_t cur = currentFocusIdx();

  // Horizontal sliders: Left/Right adjust directly via LVGL key handling
  if (cur == 6 || cur == 7) {
    if (action == core::TrackballAction::Left || action == core::TrackballAction::Right ||
        action == core::TrackballAction::Click) {
      return false;
    }
    if (action == core::TrackballAction::Up) {
      focusByIndex(cur == 6 ? 4 : 6);
      return true;
    }
    if (action == core::TrackballAction::Down) {
      focusByIndex(cur == 6 ? 7 : 8);
      return true;
    }
    return true;
  }

  if (cur >= 0 && cur <= 5) {
    if (action == core::TrackballAction::Left) {
      if (cur % 2 == 1) {
        focusByIndex(cur - 1);
      }
      return true;
    }
    if (action == core::TrackballAction::Right) {
      if (cur % 2 == 0) {
        focusByIndex(cur + 1);
      }
      return true;
    }
    if (action == core::TrackballAction::Up) {
      focusByIndex(cur >= 2 ? (cur - 2) : (cur == 0 ? 11 : 10));
      return true;
    }
    if (action == core::TrackballAction::Down) {
      focusByIndex(cur <= 3 ? (cur + 2) : 6);
      return true;
    }
    if (action == core::TrackballAction::Click) {
      toggleByIndex(static_cast<size_t>(cur));
      return true;
    }
  } else if (cur == 8) {  // Screen Off pill
    if (action == core::TrackballAction::Up) {
      focusByIndex(7);
      return true;
    }
    if (action == core::TrackballAction::Right) {
      focusByIndex(9);
      return true;
    }
    if (action == core::TrackballAction::Click) {
      onSleepClick(this);
      return true;
    }
  } else if (cur == 9) {  // Close pill
    if (action == core::TrackballAction::Up) {
      focusByIndex(7);
      return true;
    }
    if (action == core::TrackballAction::Left) {
      focusByIndex(8);
      return true;
    }
    if (action == core::TrackballAction::Down || action == core::TrackballAction::Click) {
      mgr_->closeQuickControls();
      return true;
    }
  } else if (cur == 10) {  // Settings gear
    if (action == core::TrackballAction::Down) {
      focusByIndex(1);
      return true;
    }
    if (action == core::TrackballAction::Left) {
      focusByIndex(12);
      return true;
    }
    if (action == core::TrackballAction::Click) {
      onSettingsClick(this);
      return true;
    }
  } else if (cur == 11) {  // Network Switcher pill
    if (action == core::TrackballAction::Down) {
      focusByIndex(0);
      return true;
    }
    if (action == core::TrackballAction::Right) {
      focusByIndex(12);
      return true;
    }
    if (action == core::TrackballAction::Click) {
      onNetSwitchClick(this);
      return true;
    }
  } else if (cur == 12) {  // Agent Mode pill
    if (action == core::TrackballAction::Down) {
      focusByIndex(1);
      return true;
    }
    if (action == core::TrackballAction::Left) {
      focusByIndex(11);
      return true;
    }
    if (action == core::TrackballAction::Right) {
      focusByIndex(10);
      return true;
    }
    if (action == core::TrackballAction::Click) {
      onAgentToggleClick(this);
      return true;
    }
  }

  if (action == core::TrackballAction::Hold) {
    mgr_->closeQuickControls();
    return true;
  }
  return true;
}

bool QuickControlsOverlay::handleKey(uint8_t ascii) {
  if (ascii == '\b' || ascii == 0x7F || ascii == 0x1B) {
    mgr_->closeQuickControls();
    return true;
  }
  if (ascii == '?') {
    mgr_->openShortcuts();
    return true;
  }
  if (ascii == 'a' || ascii == 'A') {
    onAgentToggleClick(this);
    return true;
  }
  if (ascii == 's' || ascii == 'S') {
    onSleepClick(this);
    return true;
  }
  return false;
}

void QuickControlsOverlay::onBackdropClick(lv_event_t* e) {
  auto* self = static_cast<QuickControlsOverlay*>(lv_event_get_user_data(e));
  if (self != nullptr && lv_event_get_target(e) == self->backdrop_) {
    self->mgr_->closeQuickControls();
  }
}

void QuickControlsOverlay::onSettingsClick(void* ctx) {
  auto* self = static_cast<QuickControlsOverlay*>(ctx);
  if (self != nullptr && self->mgr_ != nullptr) {
    self->mgr_->closeQuickControls();
    self->mgr_->push(core::ScreenId::Settings);
  }
}

void QuickControlsOverlay::onNetSwitchClick(void* ctx) {
  auto* self = static_cast<QuickControlsOverlay*>(ctx);
  if (self == nullptr || self->mgr_ == nullptr) return;
  if (self->mgr_->hooks().onRadioProfileSwitched != nullptr) {
    const uint8_t next = (self->mgr_->state().loraProfile == 1U) ? 0U : 1U;
    self->mgr_->hooks().onRadioProfileSwitched(next, self->mgr_->hooks().radioCtx);
    self->syncFromState();
  }
}

void QuickControlsOverlay::onAgentToggleClick(void* ctx) {
  auto* self = static_cast<QuickControlsOverlay*>(ctx);
  if (self == nullptr || self->mgr_ == nullptr) return;
  const bool next = !self->mgr_->state().agentModeOn;
  self->mgr_->state().agentModeOn = next;
  if (self->mgr_->hooks().onAgentModeChanged != nullptr) {
    self->mgr_->hooks().onAgentModeChanged(next, self->mgr_->hooks().connCtx);
  }
  self->syncFromState();
  self->mgr_->refreshStatusBar();
}

void QuickControlsOverlay::onSleepClick(void* ctx) {
  auto* self = static_cast<QuickControlsOverlay*>(ctx);
  if (self != nullptr && self->mgr_ != nullptr) {
    self->mgr_->closeQuickControls();
    self->mgr_->sleepDisplay();
  }
}

void QuickControlsOverlay::onCloseClick(void* ctx) {
  auto* self = static_cast<QuickControlsOverlay*>(ctx);
  if (self != nullptr && self->mgr_ != nullptr) {
    self->mgr_->closeQuickControls();
  }
}

void QuickControlsOverlay::onPillClick(lv_event_t* e) {
  auto* self = static_cast<QuickControlsOverlay*>(lv_event_get_user_data(e));
  lv_obj_t* btn = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
  if (self != nullptr && btn != nullptr) {
    const size_t idx = static_cast<size_t>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(btn)));
    self->toggleByIndex(idx);
  }
}

void QuickControlsOverlay::onBrightnessChange(int32_t val, void* ctx) {
  auto* self = static_cast<QuickControlsOverlay*>(ctx);
  if (self == nullptr || self->mgr_ == nullptr) {
    return;
  }
  const uint8_t pct = static_cast<uint8_t>(val < 10 ? 10 : (val > 100 ? 100 : val));
  self->mgr_->bsp().settings().displayBrightnessPct = pct;
  self->mgr_->bsp().display().setBrightness(pct);
  self->dirtySettings_ = true;
}

void QuickControlsOverlay::onVolumeChange(int32_t val, void* ctx) {
  auto* self = static_cast<QuickControlsOverlay*>(ctx);
  if (self == nullptr || self->mgr_ == nullptr) {
    return;
  }
  const uint8_t pct = static_cast<uint8_t>(val < 0 ? 0 : (val > 100 ? 100 : val));
  self->mgr_->bsp().settings().volumePct = pct;
  if (self->mgr_->hooks().onVolumeChanged != nullptr) {
    self->mgr_->hooks().onVolumeChanged(pct, self->mgr_->hooks().audioCtx);
  }
  self->dirtySettings_ = true;
}

// ---------- UniversalSearchOverlay ----------

void UniversalSearchOverlay::create(lv_obj_t* topLayer, ScreenManager& mgr) {
  mgr_ = &mgr;
  group_ = lv_group_create();

  root_ = lv_obj_create(topLayer);
  clearChrome(root_);
  lv_obj_set_size(root_, layout::kScreenW, layout::kScreenH - layout::kStatusBarH);
  lv_obj_set_pos(root_, 0, layout::kStatusBarH);
  lv_obj_set_style_bg_color(root_, lv_color_hex(colors::kGround), 0);
  lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);
  lv_obj_set_style_pad_top(root_, 6, 0);
  lv_obj_set_style_pad_left(root_, 10, 0);
  lv_obj_set_style_pad_right(root_, 10, 0);
  lv_obj_set_flex_flow(root_, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(root_, 8, 0);
  lv_obj_set_clickable(root_, true);
  lv_obj_add_event_cb(root_, onBackdropClick, LV_EVENT_CLICKED, this);
  lv_obj_set_hidden(root_, true);

  // Top search pill bar
  lv_obj_t* bar = lv_obj_create(root_);
  clearChrome(bar);
  lv_obj_set_size(bar, 300, 30);
  lv_obj_set_style_radius(bar, 10, 0);
  lv_obj_set_style_bg_color(bar, lv_color_hex(colors::kTile), 0);
  lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(bar, lv_color_hex(colors::kPrimary), 0);
  lv_obj_set_style_border_width(bar, 1, 0);
  lv_obj_set_style_pad_left(bar, 8, 0);
  lv_obj_set_style_pad_right(bar, 6, 0);
  lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(bar, 6, 0);

  createTintedIcon(bar, &lily_icon_search, colors::kPrimary);

  textarea_ = lv_textarea_create(bar);
  lv_textarea_set_one_line(textarea_, true);
  lv_textarea_set_placeholder_text(textarea_, "Search apps & settings");
  lv_obj_set_flex_grow(textarea_, 1);
  lv_obj_set_height(textarea_, 26);
  lv_obj_set_style_bg_opa(textarea_, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(textarea_, 0, 0);
  lv_obj_set_style_pad_all(textarea_, 3, 0);
  lv_obj_set_style_text_font(textarea_, Theme::fontBody12(), 0);
  lv_obj_set_style_text_color(textarea_, lv_color_hex(colors::kTextPrimary), 0);
  lv_obj_set_style_text_color(textarea_, lv_color_hex(colors::kTextMuted), LV_PART_TEXTAREA_PLACEHOLDER);
  lv_obj_set_style_border_color(textarea_, lv_color_hex(colors::kPrimary), LV_PART_CURSOR);
  lv_obj_add_event_cb(textarea_, onTextChanged, LV_EVENT_VALUE_CHANGED, this);
  lv_group_add_obj(group_, textarea_);

  lv_obj_t* closeBtn = lv_button_create(bar);
  clearChrome(closeBtn);
  lv_obj_set_size(closeBtn, LV_SIZE_CONTENT, 18);
  lv_obj_add_event_cb(
      closeBtn,
      [](lv_event_t* e) {
        auto* self = static_cast<UniversalSearchOverlay*>(lv_event_get_user_data(e));
        if (self != nullptr) {
          self->mgr_->closeUniversalSearch();
        }
      },
      LV_EVENT_CLICKED, this);
  createKeycap(closeBtn, "⌫");

  listCard_ = createGroupedList(root_, 300);

  emptyLbl_ = lv_label_create(root_);
  lv_label_set_text(emptyLbl_, "No matches found");
  lv_obj_set_style_text_font(emptyLbl_, Theme::fontBody12(), 0);
  lv_obj_set_style_text_color(emptyLbl_, lv_color_hex(colors::kTextMuted), 0);
  lv_obj_set_style_pad_left(emptyLbl_, 6, 0);
  lv_obj_set_hidden(emptyLbl_, true);
}

void UniversalSearchOverlay::open(char initialChar) {
  open_ = true;
  lv_textarea_set_text(textarea_, "");
  if (initialChar != '\0') {
    lv_textarea_add_char(textarea_, static_cast<uint32_t>(static_cast<unsigned char>(initialChar)));
  }
  lv_obj_set_hidden(root_, false);
  lv_obj_move_foreground(root_);
  lv_group_focus_obj(textarea_);
  runSearch();
}

void UniversalSearchOverlay::close() {
  if (!open_) {
    return;
  }
  open_ = false;
  lv_obj_set_hidden(root_, true);
}

void UniversalSearchOverlay::runSearch() {
  core::SearchEntry catalog[kCatalogCount];
  for (size_t i = 0; i < kCatalogCount; ++i) {
    catalog[i] = kSearchMeta[i].entry;
  }

  const char* query = lv_textarea_get_text(textarea_);
  core::SearchResult matches[kMaxVisibleResults]{};
  const size_t staticCount =
      core::searchCatalog(catalog, kCatalogCount, query, matches, kMaxVisibleResults);
  selectedIdx_ = 0;

  char luaTitles[kMaxVisibleResults][36]{};
  char luaSlugs[kMaxVisibleResults][33]{};
  size_t luaCount = 0;
  if (mgr_ != nullptr && mgr_->hooks().onQueryLuaApps != nullptr &&
      staticCount < kMaxVisibleResults) {
    luaCount = mgr_->hooks().onQueryLuaApps(query, luaTitles, luaSlugs,
                                            kMaxVisibleResults - staticCount,
                                            mgr_->hooks().luaCtx);
  }
  matchCount_ = staticCount + luaCount;

  lv_obj_clean(listCard_);
  for (size_t i = 0; i < kMaxVisibleResults; ++i) {
    resultRows_[i] = nullptr;
    matchedTargets_[i] = core::ScreenId::Home;
    matchedLuaSlugs_[i][0] = '\0';
  }

  if (matchCount_ == 0) {
    lv_obj_set_hidden(listCard_, true);
    lv_obj_set_hidden(emptyLbl_, false);
    return;
  }

  lv_obj_set_hidden(listCard_, false);
  lv_obj_set_hidden(emptyLbl_, true);

  for (size_t i = 0; i < matchCount_; ++i) {
    const bool isLua = (i >= staticCount);
    const char* rowTitle = "";
    const char* rowCat = "";
    const lv_image_dsc_t* rowIcon = &lily_icon_apps;
    colors::IconHue rowHue = colors::kHueApps;

    if (!isLua) {
      matchedTargets_[i] = matches[i].entry->target;
      const CatalogMeta* meta = findMeta(matchedTargets_[i]);
      rowTitle = meta->entry.title;
      rowCat = meta->entry.category;
      rowIcon = meta->icon;
      rowHue = meta->hue;
    } else {
      const size_t li = i - staticCount;
      matchedTargets_[i] = core::ScreenId::LuaAppRunner;
      snprintf(matchedLuaSlugs_[i], sizeof(matchedLuaSlugs_[i]), "%s", luaSlugs[li]);
      rowTitle = luaTitles[li];
      rowCat = "SD App";
    }

    if (i > 0) {
      lv_obj_t* div = lv_obj_create(listCard_);
      clearChrome(div);
      lv_obj_set_size(div, LV_PCT(100), 1);
      lv_obj_set_style_bg_color(div, lv_color_hex(colors::kDivider), 0);
      lv_obj_set_style_bg_opa(div, LV_OPA_COVER, 0);
    }

    lv_obj_t* row = lv_obj_create(listCard_);
    clearChrome(row);
    lv_obj_set_size(row, LV_PCT(100), 32);
    lv_obj_set_style_pad_left(row, 8, 0);
    lv_obj_set_style_pad_right(row, 8, 0);
    lv_obj_set_style_radius(row, 8, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 8, 0);
    lv_obj_set_clickable(row, true);
    lv_obj_set_user_data(row, reinterpret_cast<void*>(static_cast<uintptr_t>(i)));
    lv_obj_add_event_cb(row, onResultClick, LV_EVENT_CLICKED, this);

    createIconWell(row, rowIcon, rowHue, 20, 6);

    lv_obj_t* titleLbl = lv_label_create(row);
    lv_label_set_text(titleLbl, rowTitle);
    lv_label_set_long_mode(titleLbl, LV_LABEL_LONG_DOT);
    lv_obj_set_flex_grow(titleLbl, 1);
    lv_obj_set_style_text_font(titleLbl, Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(titleLbl, lv_color_hex(colors::kTextPrimary), 0);
    lv_obj_set_event_bubble(titleLbl, true);

    lv_obj_t* catLbl = lv_label_create(row);
    lv_label_set_text(catLbl, rowCat);
    lv_obj_set_style_text_font(catLbl, Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(catLbl, lv_color_hex(colors::kTextSecondary), 0);
    lv_obj_set_event_bubble(catLbl, true);

    lv_obj_t* chev = createTintedIcon(row, &lily_icon_chevron, colors::kTextMuted);
    lv_obj_set_event_bubble(chev, true);

    resultRows_[i] = row;
  }

  highlightSelection();
}

void UniversalSearchOverlay::highlightSelection() {
  for (size_t i = 0; i < matchCount_; ++i) {
    if (resultRows_[i] == nullptr) {
      continue;
    }
    const bool sel = (i == selectedIdx_);
    lv_obj_set_style_bg_color(resultRows_[i], lv_color_hex(colors::kFocusBg), 0);
    lv_obj_set_style_bg_opa(resultRows_[i], sel ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_color(resultRows_[i], lv_color_hex(colors::kPrimary), 0);
    lv_obj_set_style_border_width(resultRows_[i], sel ? 1 : 0, 0);
  }
}

void UniversalSearchOverlay::launchSelected() {
  if (matchCount_ == 0 || selectedIdx_ >= matchCount_ || mgr_ == nullptr) {
    return;
  }
  const core::ScreenId target = matchedTargets_[selectedIdx_];
  char luaSlug[33] = "";
  snprintf(luaSlug, sizeof(luaSlug), "%s", matchedLuaSlugs_[selectedIdx_]);
  mgr_->closeUniversalSearch();
  if (target == core::ScreenId::LuaAppRunner && luaSlug[0] != '\0' &&
      mgr_->hooks().onLaunchLuaApp != nullptr) {
    mgr_->hooks().onLaunchLuaApp(luaSlug, mgr_->hooks().luaCtx);
  } else if (target == core::ScreenId::Home) {
    mgr_->goHome();
  } else {
    mgr_->push(target);
  }
}

bool UniversalSearchOverlay::handleTrackball(core::TrackballAction action, uint8_t steps) {
  (void)steps;
  if (action == core::TrackballAction::Up && matchCount_ > 0) {
    selectedIdx_ = (selectedIdx_ == 0) ? (matchCount_ - 1) : (selectedIdx_ - 1);
    highlightSelection();
  } else if (action == core::TrackballAction::Down && matchCount_ > 0) {
    selectedIdx_ = (selectedIdx_ + 1) % matchCount_;
    highlightSelection();
  } else if (action == core::TrackballAction::Click) {
    launchSelected();
  } else if (action == core::TrackballAction::Hold) {
    mgr_->closeUniversalSearch();
  }
  return true;
}

bool UniversalSearchOverlay::handleKey(uint8_t ascii) {
  if (ascii == 0x1B) {
    mgr_->closeUniversalSearch();
    return true;
  }
  if (ascii == '\r' || ascii == '\n') {
    launchSelected();
    return true;
  }
  if (ascii == '\b' || ascii == 0x7F) {
    const char* txt = lv_textarea_get_text(textarea_);
    if (txt == nullptr || txt[0] == '\0') {
      mgr_->closeUniversalSearch();
      return true;
    }
    return false;  // Let textarea delete last character
  }
  return false;  // Let printable characters type into textarea
}

void UniversalSearchOverlay::onTextChanged(lv_event_t* e) {
  auto* self = static_cast<UniversalSearchOverlay*>(lv_event_get_user_data(e));
  if (self != nullptr && self->open_) {
    self->runSearch();
  }
}

void UniversalSearchOverlay::onResultClick(lv_event_t* e) {
  auto* self = static_cast<UniversalSearchOverlay*>(lv_event_get_user_data(e));
  lv_obj_t* row = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
  if (self != nullptr && row != nullptr) {
    self->selectedIdx_ = static_cast<size_t>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(row)));
    self->launchSelected();
  }
}

void UniversalSearchOverlay::onBackdropClick(lv_event_t* e) {
  auto* self = static_cast<UniversalSearchOverlay*>(lv_event_get_user_data(e));
  if (self != nullptr && lv_event_get_target(e) == self->root_) {
    self->mgr_->closeUniversalSearch();
  }
}

// ---------- ShortcutSheetOverlay ----------

void ShortcutSheetOverlay::create(lv_obj_t* topLayer, ScreenManager& mgr) {
  mgr_ = &mgr;
  group_ = lv_group_create();

  root_ = lv_obj_create(topLayer);
  clearChrome(root_);
  lv_obj_set_size(root_, layout::kScreenW, layout::kScreenH - layout::kStatusBarH);
  lv_obj_set_pos(root_, 0, layout::kStatusBarH);
  lv_obj_set_style_bg_color(root_, lv_color_hex(colors::kSheetBackdrop), 0);
  lv_obj_set_style_bg_opa(root_, LV_OPA_90, 0);
  lv_obj_set_style_pad_all(root_, 8, 0);
  lv_obj_set_clickable(root_, true);
  lv_obj_add_event_cb(root_, onCloseEvent, LV_EVENT_CLICKED, this);
  lv_obj_set_hidden(root_, true);

  lv_obj_t* card = lv_obj_create(root_);
  clearChrome(card);
  lv_obj_set_size(card, 304, 204);
  lv_obj_set_style_radius(card, 14, 0);
  lv_obj_set_style_bg_color(card, lv_color_hex(colors::kSheet), 0);
  lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(card, lv_color_hex(colors::kDivider), 0);
  lv_obj_set_style_border_width(card, 1, 0);
  lv_obj_set_style_pad_all(card, 8, 0);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(card, 6, 0);

  // Header
  lv_obj_t* hdr = lv_obj_create(card);
  clearChrome(hdr);
  lv_obj_set_size(hdr, LV_PCT(100), 22);
  lv_obj_set_flex_flow(hdr, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(hdr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);

  lv_obj_t* title = lv_label_create(hdr);
  lv_label_set_text(title, "Shortcuts & Input");
  lv_obj_set_style_text_font(title, Theme::fontTitle15(), 0);
  lv_obj_set_style_text_color(title, lv_color_hex(colors::kTextPrimary), 0);

  lv_obj_t* closeBtn = lv_button_create(hdr);
  clearChrome(closeBtn);
  lv_obj_set_size(closeBtn, LV_SIZE_CONTENT, 20);
  lv_obj_set_flex_flow(closeBtn, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(closeBtn, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(closeBtn, 4, 0);
  lv_obj_add_event_cb(closeBtn, onCloseEvent, LV_EVENT_CLICKED, this);
  createKeycap(closeBtn, "?");
  lv_obj_t* closeLbl = lv_label_create(closeBtn);
  lv_label_set_text(closeLbl, "Close");
  lv_obj_set_style_text_font(closeLbl, Theme::fontLabel10(), 0);
  lv_obj_set_style_text_color(closeLbl, lv_color_hex(colors::kPrimary), 0);

  scrollBody_ = lv_obj_create(card);
  clearChrome(scrollBody_);
  lv_obj_set_width(scrollBody_, LV_PCT(100));
  lv_obj_set_flex_grow(scrollBody_, 1);
  lv_obj_set_scrollable(scrollBody_, true);
  lv_obj_set_scrollbar_mode(scrollBody_, LV_SCROLLBAR_MODE_AUTO);
  lv_obj_set_flex_flow(scrollBody_, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(scrollBody_, 0, 0);

  struct ShortcutRow {
    const char* keycap;
    const char* input;
    const char* action;
  };
  static constexpr ShortcutRow kRows[] = {
      {nullptr, "Roll trackball", "Move focus / adjust slider"},
      {nullptr, "Click trackball", "Open, toggle, confirm"},
      {nullptr, "Hold trackball", "Home (Quick Ctrl on Home)"},
      {nullptr, "Roll up at top", "Open quick controls"},
      {"⌫", "Delete", "Go back (outside text)"},
      {"↵", "Enter", "Open or send"},
      {nullptr, "Type on Home", "Universal search"},
      {"C", "T / P", "Compose · test TX · GPS"},
      {"S", "Quick Ctrl", "Screen off (OS stays on)"},
      {"?", "Help", "Toggle this sheet"},
      {nullptr, "Touch", "Tap · pull status bar"},
  };

  lv_obj_t* list = createGroupedList(scrollBody_, 286);
  for (size_t i = 0; i < sizeof(kRows) / sizeof(kRows[0]); ++i) {
    if (i > 0) {
      lv_obj_t* div = lv_obj_create(list);
      clearChrome(div);
      lv_obj_set_size(div, LV_PCT(100), 1);
      lv_obj_set_style_bg_color(div, lv_color_hex(colors::kDivider), 0);
      lv_obj_set_style_bg_opa(div, LV_OPA_COVER, 0);
    }
    lv_obj_t* row = lv_obj_create(list);
    clearChrome(row);
    lv_obj_set_size(row, LV_PCT(100), 26);
    lv_obj_set_style_pad_left(row, 8, 0);
    lv_obj_set_style_pad_right(row, 8, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 6, 0);

    lv_obj_t* left = lv_obj_create(row);
    clearChrome(left);
    lv_obj_set_size(left, 118, 22);
    lv_obj_set_flex_flow(left, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(left, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(left, 4, 0);
    if (kRows[i].keycap != nullptr) {
      createKeycap(left, kRows[i].keycap);
    }
    lv_obj_t* inLbl = lv_label_create(left);
    lv_label_set_text(inLbl, kRows[i].input);
    lv_obj_set_style_text_font(inLbl, Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(inLbl, lv_color_hex(colors::kTextPrimary), 0);

    lv_obj_t* actLbl = lv_label_create(row);
    lv_label_set_text(actLbl, kRows[i].action);
    lv_label_set_long_mode(actLbl, LV_LABEL_LONG_DOT);
    lv_obj_set_flex_grow(actLbl, 1);
    lv_obj_set_style_text_font(actLbl, Theme::fontSecondary11(), 0);
    lv_obj_set_style_text_color(actLbl, lv_color_hex(colors::kTextSecondary), 0);
  }
}

void ShortcutSheetOverlay::open() {
  open_ = true;
  lv_obj_scroll_to_y(scrollBody_, 0, LV_ANIM_OFF);
  lv_obj_set_hidden(root_, false);
  lv_obj_move_foreground(root_);
}

void ShortcutSheetOverlay::close() {
  if (!open_) {
    return;
  }
  open_ = false;
  lv_obj_set_hidden(root_, true);
}

bool ShortcutSheetOverlay::handleTrackball(core::TrackballAction action, uint8_t steps) {
  const int32_t delta = 36 * (steps > 0 ? steps : 1);
  if (action == core::TrackballAction::Down) {
    lv_obj_scroll_by_bounded(scrollBody_, 0, -delta, LV_ANIM_ON);
  } else if (action == core::TrackballAction::Up) {
    lv_obj_scroll_by_bounded(scrollBody_, 0, delta, LV_ANIM_ON);
  } else if (action == core::TrackballAction::Click || action == core::TrackballAction::Hold) {
    mgr_->closeShortcuts();
  }
  return true;
}

bool ShortcutSheetOverlay::handleKey(uint8_t ascii) {
  if (ascii == ' ') {
    lv_obj_scroll_by_bounded(scrollBody_, 0, -90, LV_ANIM_ON);
    return true;
  }
  mgr_->closeShortcuts();
  return true;
}

void ShortcutSheetOverlay::onCloseEvent(lv_event_t* e) {
  auto* self = static_cast<ShortcutSheetOverlay*>(lv_event_get_user_data(e));
  if (self != nullptr && self->mgr_ != nullptr) {
    self->mgr_->closeShortcuts();
  }
}

}  // namespace lily::ui
