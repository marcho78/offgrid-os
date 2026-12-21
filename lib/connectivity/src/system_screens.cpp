#if !defined(LILYOS_HEADLESS)
#include "lily/conn/conn_screens.hpp"

#include <Arduino.h>
#include <Preferences.h>
#include <SD.h>
#include <cstdio>
#include <cstring>
#include <esp_app_format.h>
#include <esp_heap_caps.h>
#include <esp_image_format.h>
#include <esp_ota_ops.h>
#include <lgfx/utility/lgfx_qrcode.h>
#include "lily/core/connectivity_types.hpp"
#include "lily/core/radio_regions.hpp"
#include "lily/core/settings_model.hpp"
#include "lily/core/version.hpp"
#include "lily/ui/components.hpp"
#include "lily/ui/icons.hpp"
#include "lily/ui/logo.hpp"
#include "lily/ui/theme.hpp"

namespace lily::conn {

namespace {

radio::RadioService* gSysRadio = nullptr;
mesh::MeshService* gSysMesh = nullptr;
gps::GpsService* gSysGps = nullptr;
audio::AudioService* gSysAudio = nullptr;
WifiService* gSysWifi = nullptr;
BleService* gSysBle = nullptr;
CompanionBridge* gSysComp = nullptr;
WebConsoleServer* gSysWeb = nullptr;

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

lv_obj_t* makeScrollBody(lv_obj_t* root) {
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
  return body;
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

lv_obj_t* addKvRow(lv_obj_t* card,
                   const char* title,
                   const char* val,
                   bool mono,
                   bool divider,
                   lv_group_t* group) {
  ui::ListRowSpec row{};
  row.title = title;
  row.value = val;
  row.monoValue = mono;
  row.rightKind = ui::RowRightKind::ValueOnly;
  row.showTopDivider = divider;
  return ui::addListRow(card, row, group).valueLabel;
}

void formatHexPrefix(const uint8_t* bytes, size_t nBytes, char* out, size_t cap) {
  static const char kHex[] = "0123456789abcdef";
  size_t w = 0;
  for (size_t i = 0; i < nBytes && w + 2 < cap; ++i) {
    out[w++] = kHex[(bytes[i] >> 4) & 0x0FU];
    out[w++] = kHex[bytes[i] & 0x0FU];
  }
  out[w] = '\0';
}

// ============================================================
// 1. NodeIdentityScreen (Live Node Name, Keys & Mesh Advert)
// ============================================================

class NodeIdentityScreen final : public ui::IScreen {
 public:
  core::ScreenId id() const override { return core::ScreenId::NodeIdentity; }
  const char* title() const override { return "Node Identity"; }

  void onCreate(lv_obj_t* root, lv_group_t* group, ui::ScreenManager& mgr) override {
    mgr_ = &mgr;
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(root, 0, 0);

    const auto hdr = ui::createAppHeader(root, "Node Identity", false, goBack, &mgr, group);
    makeMiniPill(
        hdr.rightSlot, "Advert [B]", ui::colors::kContainer, ui::colors::kOnContainer,
        [](lv_event_t* e) {
          static_cast<NodeIdentityScreen*>(lv_event_get_user_data(e))->broadcastAdvert();
        },
        this, group);

    lv_obj_t* body = makeScrollBody(root);

    // Card 1: Editable Node Name
    lv_obj_t* nameCard = lv_obj_create(body);
    clearChrome(nameCard);
    lv_obj_set_width(nameCard, 300);
    lv_obj_set_height(nameCard, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(nameCard, 12, 0);
    lv_obj_set_style_bg_color(nameCard, lv_color_hex(ui::colors::kGroup), 0);
    lv_obj_set_style_bg_opa(nameCard, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(nameCard, 9, 0);
    lv_obj_set_flex_flow(nameCard, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(nameCard, 6, 0);

    lv_obj_t* nameLbl = lv_label_create(nameCard);
    lv_label_set_text(nameLbl, "Node display name");
    lv_obj_set_style_text_font(nameLbl, ui::Theme::fontSecondary11(), 0);
    lv_obj_set_style_text_color(nameLbl, lv_color_hex(ui::colors::kTextSecondary), 0);

    lv_obj_t* editRow = lv_obj_create(nameCard);
    clearChrome(editRow);
    lv_obj_set_size(editRow, LV_PCT(100), 28);
    lv_obj_set_flex_flow(editRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(editRow, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(editRow, 6, 0);

    nameTa_ = lv_textarea_create(editRow);
    lv_textarea_set_one_line(nameTa_, true);
    lv_textarea_set_max_length(nameTa_, 15);
    lv_textarea_set_text(nameTa_, mgr.bsp().settings().nodeName);
    lv_obj_set_height(nameTa_, 28);
    lv_obj_set_flex_grow(nameTa_, 1);
    lv_obj_set_style_radius(nameTa_, 8, 0);
    lv_obj_set_style_bg_color(nameTa_, lv_color_hex(ui::colors::kTile), 0);
    lv_obj_set_style_bg_opa(nameTa_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(nameTa_, 0, 0);
    lv_obj_set_style_border_width(nameTa_, 1, LV_STATE_FOCUS_KEY);
    lv_obj_set_style_border_color(nameTa_, lv_color_hex(ui::colors::kPrimary), LV_STATE_FOCUS_KEY);
    lv_obj_set_style_pad_left(nameTa_, 8, 0);
    lv_obj_set_style_pad_right(nameTa_, 8, 0);
    lv_obj_set_style_pad_top(nameTa_, 6, 0);
    lv_obj_set_style_text_font(nameTa_, ui::Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(nameTa_, lv_color_hex(ui::colors::kTextPrimary), 0);
    lv_obj_add_event_cb(
        nameTa_,
        [](lv_event_t* e) {
          static_cast<NodeIdentityScreen*>(lv_event_get_user_data(e))->saveNodeName();
        },
        LV_EVENT_READY, this);
    if (group != nullptr) lv_group_add_obj(group, nameTa_);

    makeMiniPill(
        editRow, "Save", ui::colors::kPrimary, ui::colors::kOnPrimary,
        [](lv_event_t* e) {
          static_cast<NodeIdentityScreen*>(lv_event_get_user_data(e))->saveNodeName();
        },
        this, group);

    lv_obj_t* nameHint = lv_label_create(nameCard);
    lv_label_set_text(nameHint, "Used on Meshtastic, MeshCore & BLE companion");
    lv_obj_set_style_text_font(nameHint, ui::Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(nameHint, lv_color_hex(ui::colors::kTextMuted), 0);

    // Card 2: Cryptographic Identity & Keys
    ui::createSectionHeader(body, "Keys & mesh identity");
    lv_obj_t* idCard = ui::createGroupedList(body, 300);

    char mtId[16] = "—";
    char shortName[8] = "—";
    char mcKey[24] = "—";
    char xKey[24] = "—";
    char stats[32] = "—";

    if (gSysMesh != nullptr) {
      const auto& id = gSysMesh->identity();
      snprintf(mtId, sizeof(mtId), "!%08lx", static_cast<unsigned long>(id.meshtasticNodeId));
      char sn[5]{};
      gSysMesh->formatShortName(sn);
      snprintf(shortName, sizeof(shortName), "%s", sn);
      char hex8[18]{};
      formatHexPrefix(id.ed25519Pub, 8, hex8, sizeof(hex8));
      snprintf(mcKey, sizeof(mcKey), "%s...", hex8);
      formatHexPrefix(id.x25519Pub, 8, hex8, sizeof(hex8));
      snprintf(xKey, sizeof(xKey), "%s...", hex8);
      snprintf(stats, sizeof(stats), "%u ch · %u peers",
               static_cast<unsigned>(gSysMesh->channelCount()),
               static_cast<unsigned>(gSysMesh->peerCount()));
    }

    addKvRow(idCard, "Meshtastic ID", mtId, true, false, group);
    shortLbl_ = addKvRow(idCard, "Short name", shortName, true, true, group);
    addKvRow(idCard, "MeshCore Ed25519", mcKey, true, true, group);
    addKvRow(idCard, "Meshtastic X25519", xKey, true, true, group);
    addKvRow(idCard, "Known mesh", stats, false, true, group);
  }

  bool onShortcutKey(char ch, ui::ScreenManager&) override {
    if (ch == 'b' || ch == 'B') {
      broadcastAdvert();
      return true;
    }
    return false;
  }

 private:
  void saveNodeName() {
    if (mgr_ == nullptr || nameTa_ == nullptr) return;
    const char* raw = lv_textarea_get_text(nameTa_);
    auto next = mgr_->bsp().settings();
    snprintf(next.nodeName, sizeof(next.nodeName), "%s", raw != nullptr ? raw : "");
    next = core::sanitizeSettings(next);
    mgr_->bsp().settings() = next;
    mgr_->bsp().settingsStore().save(next);
    lv_textarea_set_text(nameTa_, next.nodeName);

    if (gSysBle != nullptr) {
      gSysBle->refreshDeviceName();
    }
    if (gSysMesh != nullptr && shortLbl_ != nullptr) {
      char sn[5]{};
      gSysMesh->formatShortName(sn);
      lv_label_set_text(shortLbl_, sn);
    }
    mgr_->showToast("Node name saved", ui::ToastTone::Success, 1600);
  }

  void broadcastAdvert() {
    if (mgr_ == nullptr || gSysMesh == nullptr) return;
    const auto err = gSysMesh->sendAnnounce();
    if (err == core::Error::Ok) {
      mgr_->showToast("Mesh announce sent", ui::ToastTone::Success, 1800);
    } else if (err == core::Error::Blocked) {
      mgr_->showToast("TX blocked (listen only / radio off)", ui::ToastTone::Warn, 2000);
    } else {
      mgr_->showToast("Announce failed", ui::ToastTone::Alert, 1800);
    }
  }

  ui::ScreenManager* mgr_ = nullptr;
  lv_obj_t* nameTa_ = nullptr;
  lv_obj_t* shortLbl_ = nullptr;
};

// ============================================================
// 2. BatteryScreen (Live Telemetry, Bar, Runtime & Power Toggles)
// ============================================================

class BatteryScreen final : public ui::IScreen {
 public:
  core::ScreenId id() const override { return core::ScreenId::BatterySettings; }
  const char* title() const override { return "Battery"; }

  void onCreate(lv_obj_t* root, lv_group_t* group, ui::ScreenManager& mgr) override {
    mgr_ = &mgr;
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(root, 0, 0);
    ui::createAppHeader(root, "Battery", false, goBack, &mgr, group);

    lv_obj_t* body = makeScrollBody(root);

    // Hero card
    lv_obj_t* hero = lv_obj_create(body);
    clearChrome(hero);
    lv_obj_set_width(hero, 300);
    lv_obj_set_height(hero, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(hero, 12, 0);
    lv_obj_set_style_bg_color(hero, lv_color_hex(ui::colors::kGroup), 0);
    lv_obj_set_style_bg_opa(hero, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(hero, 10, 0);
    lv_obj_set_flex_flow(hero, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(hero, 6, 0);

    lv_obj_t* topRow = lv_obj_create(hero);
    clearChrome(topRow);
    lv_obj_set_size(topRow, LV_PCT(100), 26);
    lv_obj_set_flex_flow(topRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(topRow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    pctLbl_ = lv_label_create(topRow);
    lv_obj_set_style_text_font(pctLbl_, ui::Theme::fontHeader20(), 0);
    lv_obj_set_style_text_color(pctLbl_, lv_color_hex(ui::colors::kTextPrimary), 0);

    statePill_ = lv_obj_create(topRow);
    clearChrome(statePill_);
    lv_obj_set_size(statePill_, LV_SIZE_CONTENT, 20);
    lv_obj_set_style_radius(statePill_, 10, 0);
    lv_obj_set_style_bg_opa(statePill_, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_left(statePill_, 8, 0);
    lv_obj_set_style_pad_right(statePill_, 8, 0);
    lv_obj_set_flex_flow(statePill_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(statePill_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    stateLbl_ = lv_label_create(statePill_);
    lv_obj_set_style_text_font(stateLbl_, ui::Theme::fontLabel10(), 0);

    batBar_ = lv_bar_create(hero);
    lv_obj_set_size(batBar_, LV_PCT(100), 8);
    lv_bar_set_range(batBar_, 0, 100);
    lv_obj_set_style_radius(batBar_, 4, LV_PART_MAIN);
    lv_obj_set_style_bg_color(batBar_, lv_color_hex(ui::colors::kTrack), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(batBar_, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(batBar_, 4, LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(batBar_, LV_OPA_COVER, LV_PART_INDICATOR);

    metaLbl_ = lv_label_create(hero);
    lv_obj_set_style_text_font(metaLbl_, ui::Theme::fontMono12(), 0);
    lv_obj_set_style_text_color(metaLbl_, lv_color_hex(ui::colors::kTextSecondary), 0);

    // Quick Power Toggles
    ui::createSectionHeader(body, "Power consumers");
    lv_obj_t* pwrCard = ui::createGroupedList(body, 300);

    ui::ListRowSpec loraRow{};
    loraRow.title = "LoRa radio (SX1262)";
    loraRow.rightKind = ui::RowRightKind::Switch;
    loraRow.switchState = mgr.state().loraOn;
    loraRow.showTopDivider = false;
    loraRow.onToggle = [](bool on, void* ctx) {
      auto* self = static_cast<BatteryScreen*>(ctx);
      if (self->mgr_->hooks().onLoraEnabledChanged != nullptr) {
        self->mgr_->hooks().onLoraEnabledChanged(on, self->mgr_->hooks().radioCtx);
      }
      self->syncTelemetry();
    };
    loraRow.ctx = this;
    loraSw_ = ui::addListRow(pwrCard, loraRow, group).toggle;

    ui::ListRowSpec gpsRow{};
    gpsRow.title = "GNSS receiver";
    gpsRow.rightKind = ui::RowRightKind::Switch;
    gpsRow.switchState = mgr.state().gpsOn;
    gpsRow.onToggle = [](bool on, void* ctx) {
      auto* self = static_cast<BatteryScreen*>(ctx);
      if (self->mgr_->hooks().onGpsEnabledChanged != nullptr) {
        self->mgr_->hooks().onGpsEnabledChanged(on, self->mgr_->hooks().gpsCtx);
      }
      self->syncTelemetry();
    };
    gpsRow.ctx = this;
    gpsSw_ = ui::addListRow(pwrCard, gpsRow, group).toggle;

    ui::ListRowSpec wifiRow{};
    wifiRow.title = "Wi-Fi";
    wifiRow.rightKind = ui::RowRightKind::Switch;
    wifiRow.switchState = mgr.state().wifiOn;
    wifiRow.onToggle = [](bool on, void* ctx) {
      auto* self = static_cast<BatteryScreen*>(ctx);
      if (self->mgr_->hooks().onWifiEnabledChanged != nullptr) {
        self->mgr_->hooks().onWifiEnabledChanged(on, self->mgr_->hooks().connCtx);
      }
      self->syncTelemetry();
    };
    wifiRow.ctx = this;
    wifiSw_ = ui::addListRow(pwrCard, wifiRow, group).toggle;

    ui::ListRowSpec bleRow{};
    bleRow.title = "Bluetooth";
    bleRow.rightKind = ui::RowRightKind::Switch;
    bleRow.switchState = mgr.state().bluetoothOn;
    bleRow.onToggle = [](bool on, void* ctx) {
      auto* self = static_cast<BatteryScreen*>(ctx);
      if (self->mgr_->hooks().onBluetoothEnabledChanged != nullptr) {
        self->mgr_->hooks().onBluetoothEnabledChanged(on, self->mgr_->hooks().connCtx);
      }
      self->syncTelemetry();
    };
    bleRow.ctx = this;
    bleSw_ = ui::addListRow(pwrCard, bleRow, group).toggle;

    syncTelemetry();
  }

  void onShow(ui::ScreenManager&) override { syncTelemetry(); }

  void onTick(uint32_t nowMs, ui::ScreenManager&) override {
    if ((nowMs - lastSyncMs_) >= 2000U) {
      lastSyncMs_ = nowMs;
      syncTelemetry();
    }
  }

 private:
  void syncTelemetry() {
    if (mgr_ == nullptr) return;
    const auto bat = mgr_->bsp().power().readBattery();
    const auto& st = mgr_->state();

    char pbuf[10];
    snprintf(pbuf, sizeof(pbuf), "%u%%", static_cast<unsigned>(bat.percent));
    lv_label_set_text(pctLbl_, pbuf);
    lv_bar_set_value(batBar_, bat.percent, LV_ANIM_OFF);

    const uint32_t barCol = bat.percent <= 15U ? 0xFF7B93U
                                               : (bat.chargingGuess ? 0x7FE3A0U : ui::colors::kPrimary);
    lv_obj_set_style_bg_color(batBar_, lv_color_hex(barCol), LV_PART_INDICATOR);

    if (bat.chargingGuess) {
      lv_obj_set_style_bg_color(statePill_, lv_color_hex(0x163B2DU), 0);
      lv_obj_set_style_text_color(stateLbl_, lv_color_hex(0x7AE7B7U), 0);
      lv_label_set_text(stateLbl_, bat.percent >= 99U ? "USB / Full" : "Charging");
    } else {
      lv_obj_set_style_bg_color(statePill_, lv_color_hex(ui::colors::kContainer), 0);
      lv_obj_set_style_text_color(stateLbl_, lv_color_hex(ui::colors::kOnContainer), 0);
      lv_label_set_text(stateLbl_, "On Battery");
    }

    // Rough mA draw estimate for T-Deck Plus 2000 mAh LiPo
    uint32_t ma = 115U + (mgr_->bsp().settings().displayBrightnessPct * 60U) / 100U;
    if (st.loraOn) ma += 15U;
    if (st.gpsOn) ma += 25U;
    if (st.wifiOn) ma += 95U;
    if (st.bluetoothOn) ma += 45U;
    const uint32_t remMah = (2000U * bat.percent) / 100U;
    const uint32_t mins = (remMah * 60U) / (ma > 0 ? ma : 150U);

    char mbuf[56];
    if (bat.chargingGuess) {
      snprintf(mbuf, sizeof(mbuf), "%u mV · ~%lu mA draw · External power",
               static_cast<unsigned>(bat.millivolts), static_cast<unsigned long>(ma));
    } else {
      snprintf(mbuf, sizeof(mbuf), "%u mV · ~%luh %02lum est (~%lu mA)",
               static_cast<unsigned>(bat.millivolts), static_cast<unsigned long>(mins / 60U),
               static_cast<unsigned long>(mins % 60U), static_cast<unsigned long>(ma));
    }
    lv_label_set_text(metaLbl_, mbuf);

    if (loraSw_ != nullptr) loraSw_->setChecked(st.loraOn, false);
    if (gpsSw_ != nullptr) gpsSw_->setChecked(st.gpsOn, false);
    if (wifiSw_ != nullptr) wifiSw_->setChecked(st.wifiOn, false);
    if (bleSw_ != nullptr) bleSw_->setChecked(st.bluetoothOn, false);
  }

  ui::ScreenManager* mgr_ = nullptr;
  lv_obj_t* pctLbl_ = nullptr;
  lv_obj_t* statePill_ = nullptr;
  lv_obj_t* stateLbl_ = nullptr;
  lv_obj_t* batBar_ = nullptr;
  lv_obj_t* metaLbl_ = nullptr;
  ui::M3Switch* loraSw_ = nullptr;
  ui::M3Switch* gpsSw_ = nullptr;
  ui::M3Switch* wifiSw_ = nullptr;
  ui::M3Switch* bleSw_ = nullptr;
  uint32_t lastSyncMs_ = 0;
};

// ============================================================
// 3. StorageScreen (SD + LittleFS Bars, Folders & Shortcuts)
// ============================================================

class StorageScreen final : public ui::IScreen {
 public:
  core::ScreenId id() const override { return core::ScreenId::StorageSettings; }
  const char* title() const override { return "Storage"; }

  void onCreate(lv_obj_t* root, lv_group_t* group, ui::ScreenManager& mgr) override {
    mgr_ = &mgr;
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(root, 0, 0);
    ui::createAppHeader(root, "Storage", false, goBack, &mgr, group);

    lv_obj_t* body = makeScrollBody(root);

    // Card 1: MicroSD & LittleFS usage bars
    lv_obj_t* volCard = lv_obj_create(body);
    clearChrome(volCard);
    lv_obj_set_width(volCard, 300);
    lv_obj_set_height(volCard, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(volCard, 12, 0);
    lv_obj_set_style_bg_color(volCard, lv_color_hex(ui::colors::kGroup), 0);
    lv_obj_set_style_bg_opa(volCard, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(volCard, 9, 0);
    lv_obj_set_flex_flow(volCard, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(volCard, 5, 0);

    sdTitleLbl_ = lv_label_create(volCard);
    lv_obj_set_style_text_font(sdTitleLbl_, ui::Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(sdTitleLbl_, lv_color_hex(ui::colors::kTextPrimary), 0);

    sdBar_ = makeBar(volCard, ui::colors::kPrimary);

    sdSubLbl_ = lv_label_create(volCard);
    lv_obj_set_style_text_font(sdSubLbl_, ui::Theme::fontMono12(), 0);
    lv_obj_set_style_text_color(sdSubLbl_, lv_color_hex(ui::colors::kTextSecondary), 0);

    lv_obj_t* sp = lv_obj_create(volCard);
    clearChrome(sp);
    lv_obj_set_size(sp, LV_PCT(100), 1);
    lv_obj_set_style_bg_color(sp, lv_color_hex(ui::colors::kDivider), 0);
    lv_obj_set_style_bg_opa(sp, LV_OPA_COVER, 0);

    lfsTitleLbl_ = lv_label_create(volCard);
    lv_label_set_text(lfsTitleLbl_, "Internal Flash (LittleFS)");
    lv_obj_set_style_text_font(lfsTitleLbl_, ui::Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(lfsTitleLbl_, lv_color_hex(ui::colors::kTextPrimary), 0);

    lfsBar_ = makeBar(volCard, 0x7FE3A0U);

    lfsSubLbl_ = lv_label_create(volCard);
    lv_obj_set_style_text_font(lfsSubLbl_, ui::Theme::fontMono12(), 0);
    lv_obj_set_style_text_color(lfsSubLbl_, lv_color_hex(ui::colors::kTextSecondary), 0);

    // Quick action pills
    lv_obj_t* actRow = lv_obj_create(body);
    clearChrome(actRow);
    lv_obj_set_size(actRow, 300, 26);
    lv_obj_set_flex_flow(actRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(actRow, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(actRow, 6, 0);

    makeMiniPill(
        actRow, "Browse Files", ui::colors::kPrimary, ui::colors::kOnPrimary,
        [](lv_event_t* e) {
          static_cast<ui::ScreenManager*>(lv_event_get_user_data(e))->push(core::ScreenId::FilesApp);
        },
        &mgr, group);
    makeMiniPill(
        actRow, "Offline Maps", ui::colors::kContainer, ui::colors::kOnContainer,
        [](lv_event_t* e) {
          static_cast<ui::ScreenManager*>(lv_event_get_user_data(e))
              ->push(core::ScreenId::MapDownloader);
        },
        &mgr, group);
    makeMiniPill(
        actRow, "Voice Memos", ui::colors::kTile, ui::colors::kTextPrimary,
        [](lv_event_t* e) {
          static_cast<ui::ScreenManager*>(lv_event_get_user_data(e))
              ->push(core::ScreenId::VoiceMemos);
        },
        &mgr, group);

    // Folder summary
    ui::createSectionHeader(body, "SD Card folders");
    lv_obj_t* dirCard = ui::createGroupedList(body, 300);
    dirLbls_[0] = addKvRow(dirCard, "/maps", "—", true, false, group);
    dirLbls_[1] = addKvRow(dirCard, "/memos", "—", true, true, group);
    dirLbls_[2] = addKvRow(dirCard, "/notes", "—", true, true, group);
    dirLbls_[3] = addKvRow(dirCard, "/apps", "—", true, true, group);

    refreshStats();
  }

  void onShow(ui::ScreenManager&) override { refreshStats(); }

 private:
  static lv_obj_t* makeBar(lv_obj_t* parent, uint32_t colHex) {
    lv_obj_t* b = lv_bar_create(parent);
    lv_obj_set_size(b, LV_PCT(100), 6);
    lv_bar_set_range(b, 0, 100);
    lv_obj_set_style_radius(b, 3, LV_PART_MAIN);
    lv_obj_set_style_bg_color(b, lv_color_hex(ui::colors::kTrack), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(b, 3, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(b, lv_color_hex(colHex), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_PART_INDICATOR);
    return b;
  }

  static int countTopEntriesLocked(const char* path) {
    if (!SD.exists(path)) return -1;
    File d = SD.open(path);
    if (!d || !d.isDirectory()) {
      if (d) d.close();
      return -1;
    }
    int count = 0;
    File f = d.openNextFile();
    while (f && count < 99) {
      const char* n = f.name();
      const char* b = std::strrchr(n, '/');
      b = b ? (b + 1) : n;
      if (b[0] != '\0' && b[0] != '.') ++count;
      f.close();
      f = d.openNextFile();
    }
    d.close();
    return count;
  }

  void refreshStats() {
    if (mgr_ == nullptr) return;
    const auto st = mgr_->bsp().storage().stats();

    if (st.sdMounted) {
      lv_label_set_text(sdTitleLbl_, "MicroSD Card (FAT32)");
      const int32_t sdPct =
          st.sdTotalBytes > 0 ? static_cast<int32_t>((st.sdUsedBytes * 100ULL) / st.sdTotalBytes)
                              : 0;
      lv_bar_set_value(sdBar_, sdPct, LV_ANIM_OFF);
      char usedS[18]{}, freeS[18]{}, totS[18]{};
      core::conn::formatByteSize(st.sdUsedBytes, usedS, sizeof(usedS));
      core::conn::formatByteSize(st.sdFreeBytes(), freeS, sizeof(freeS));
      core::conn::formatByteSize(st.sdTotalBytes, totS, sizeof(totS));
      char sbuf[76];
      snprintf(sbuf, sizeof(sbuf), "%s used · %s free (%s)", usedS, freeS, totS);
      lv_label_set_text(sdSubLbl_, sbuf);
    } else {
      lv_label_set_text(sdTitleLbl_, "MicroSD Card · Not inserted");
      lv_bar_set_value(sdBar_, 0, LV_ANIM_OFF);
      lv_label_set_text(sdSubLbl_, "Insert FAT32 MicroSD for maps, memos & apps");
    }

    const int32_t lfsPct = st.littlefsTotalBytes > 0
                               ? static_cast<int32_t>((st.littlefsUsedBytes * 100ULL) /
                                                      st.littlefsTotalBytes)
                               : 0;
    lv_bar_set_value(lfsBar_, lfsPct, LV_ANIM_OFF);
    char lUsed[18]{}, lTot[18]{};
    core::conn::formatByteSize(st.littlefsUsedBytes, lUsed, sizeof(lUsed));
    core::conn::formatByteSize(st.littlefsTotalBytes, lTot, sizeof(lTot));
    char lbuf[64];
    snprintf(lbuf, sizeof(lbuf), "%s used of %s (%ld%%)", lUsed, lTot, static_cast<long>(lfsPct));
    lv_label_set_text(lfsSubLbl_, lbuf);

    static constexpr const char* kDirs[4] = {"/maps", "/memos", "/notes", "/apps"};
    static constexpr const char* kUnits[4] = {"styles", "files", "notes", "apps"};
    if (st.sdMounted) {
      bsp::SpiGuard guard(mgr_->bsp().spi(), 300);
      if (guard.acquired()) {
        for (int i = 0; i < 4; ++i) {
          const int c = countTopEntriesLocked(kDirs[i]);
          char dbuf[24];
          if (c < 0) {
            snprintf(dbuf, sizeof(dbuf), "Empty");
          } else {
            snprintf(dbuf, sizeof(dbuf), "%d %s", c, kUnits[i]);
          }
          lv_label_set_text(dirLbls_[i], dbuf);
        }
      }
    } else {
      for (int i = 0; i < 4; ++i) {
        lv_label_set_text(dirLbls_[i], "No SD");
      }
    }
  }

  ui::ScreenManager* mgr_ = nullptr;
  lv_obj_t* sdTitleLbl_ = nullptr;
  lv_obj_t* sdBar_ = nullptr;
  lv_obj_t* sdSubLbl_ = nullptr;
  lv_obj_t* lfsTitleLbl_ = nullptr;
  lv_obj_t* lfsBar_ = nullptr;
  lv_obj_t* lfsSubLbl_ = nullptr;
  lv_obj_t* dirLbls_[4]{};
};

// ============================================================
// 4. Live AboutScreen (Off Grid OS 0.8.0 · Devsec AI + QR Links)
// ============================================================

class LiveAboutScreen final : public ui::IScreen {
 public:
  core::ScreenId id() const override { return core::ScreenId::AboutSettings; }
  const char* title() const override { return "About"; }

  void onCreate(lv_obj_t* root, lv_group_t* group, ui::ScreenManager& mgr) override {
    root_ = root;
    group_ = group;
    mgr_ = &mgr;
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(root, 0, 0);
    ui::createAppHeader(root, "About", false, goBack, &mgr, group);

    lv_obj_t* body = makeScrollBody(root);

    // 1. Hero Brand Lockup Card (Custom Emblem + Off Grid OS + by Devsec AI)
    lv_obj_t* hero = ui::createGroupedList(body, 300);
    lv_obj_set_style_pad_all(hero, 10, 0);
    lv_obj_set_flex_flow(hero, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hero, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(hero, 11, 0);

    lv_obj_t* logoImg = lv_image_create(hero);
    lv_image_set_src(logoImg, &offgrid_logo_36);

    lv_obj_t* heroCol = lv_obj_create(hero);
    clearChrome(heroCol);
    lv_obj_set_flex_grow(heroCol, 1);
    lv_obj_set_height(heroCol, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(heroCol, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(heroCol, 2, 0);

    lv_obj_t* titleRow = lv_obj_create(heroCol);
    clearChrome(titleRow);
    lv_obj_set_size(titleRow, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(titleRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(titleRow, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(titleRow, 6, 0);

    lv_obj_t* osTitle = lv_label_create(titleRow);
    lv_label_set_text(osTitle, "Off Grid OS");
    lv_obj_set_style_text_font(osTitle, ui::Theme::fontTitle15(), 0);
    lv_obj_set_style_text_color(osTitle, lv_color_hex(ui::colors::kTextPrimary), 0);

    lv_obj_t* verChip = lv_obj_create(titleRow);
    clearChrome(verChip);
    lv_obj_set_size(verChip, LV_SIZE_CONTENT, 16);
    lv_obj_set_style_radius(verChip, 8, 0);
    lv_obj_set_style_bg_color(verChip, lv_color_hex(ui::colors::kContainer), 0);
    lv_obj_set_style_bg_opa(verChip, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_left(verChip, 6, 0);
    lv_obj_set_style_pad_right(verChip, 6, 0);
    lv_obj_t* verLbl = lv_label_create(verChip);
    char verBuf[24];
    snprintf(verBuf, sizeof(verBuf), "v%s", core::kOsVersion);
    lv_label_set_text(verLbl, verBuf);
    lv_obj_set_style_text_font(verLbl, ui::Theme::fontKeycap9(), 0);
    lv_obj_set_style_text_color(verLbl, lv_color_hex(ui::colors::kPrimary), 0);
    lv_obj_center(verLbl);

    lv_obj_t* byLbl = lv_label_create(heroCol);
    lv_label_set_text(byLbl, "by Devsec AI");
    lv_obj_set_style_text_font(byLbl, ui::Theme::fontSecondary11(), 0);
    lv_obj_set_style_text_color(byLbl, lv_color_hex(ui::colors::kTextSecondary), 0);

    // 2. Creator & Links Card (Tap either row for scannable QR code)
    ui::createSectionHeader(body, "CREATOR & LINKS");
    lv_obj_t* linksCard = ui::createGroupedList(body, 300);

    ui::ListRowSpec xRow{};
    xRow.title = "X · @devsec_ai";
    xRow.subtitle = "x.com/devsec_ai · Tap for QR";
    xRow.value = "QR";
    xRow.icon = &lily_icon_messages;
    xRow.hue = ui::colors::kHueMessages;
    xRow.rightKind = ui::RowRightKind::ValueChevron;
    xRow.showTopDivider = false;
    xRow.onClick = [](void* c) {
      static_cast<LiveAboutScreen*>(c)->openQrModal("@devsec_ai on X", "x.com/devsec_ai",
                                                    "https://x.com/devsec_ai");
    };
    xRow.ctx = this;
    ui::addListRow(linksCard, xRow, group);

    ui::ListRowSpec webRow{};
    webRow.title = "Website";
    webRow.subtitle = "offgrid.devsecai.sh · Tap for QR";
    webRow.value = "QR";
    webRow.icon = &lily_icon_wifi;
    webRow.hue = ui::colors::kHueApps;
    webRow.rightKind = ui::RowRightKind::ValueChevron;
    webRow.showTopDivider = true;
    webRow.onClick = [](void* c) {
      static_cast<LiveAboutScreen*>(c)->openQrModal("Off Grid OS Site", "offgrid.devsecai.sh",
                                                    "https://offgrid.devsecai.sh");
    };
    webRow.ctx = this;
    ui::addListRow(linksCard, webRow, group);

    // 3. Hardware & Live Diagnostics Card
    ui::createSectionHeader(body, "DEVICE & SYSTEM");
    lv_obj_t* card = ui::createGroupedList(body, 300);

    addKvRow(card, "OS", core::kOsTitleVersion, false, false, group);
    const esp_partition_t* runPart = esp_ota_get_running_partition();
    const esp_partition_t* otherPart = esp_ota_get_next_update_partition(nullptr);
    char slotBuf[32];
    snprintf(slotBuf, sizeof(slotBuf), "%s · %s", runPart ? runPart->label : "app0",
             core::kOsBuildDate);
    addKvRow(card, "OTA Slot", slotBuf, true, true, group);

    // On-device firmware rollback row (works with zero Wi-Fi / BLE / PC!)
    otherPart_ = nullptr;
    otherLabel_[0] = '\0';
    otherVer_[0] = '\0';
    if (otherPart != nullptr && isStandbyBootable(otherPart)) {
      otherPart_ = otherPart;
      snprintf(otherLabel_, sizeof(otherLabel_), "%s", otherPart->label);
      readSlotVersion(otherPart, otherVer_, sizeof(otherVer_));
      char rbSub[64];
      snprintf(rbSub, sizeof(rbSub), "Switch to %s (%s) · Offline", otherLabel_, otherVer_);
      ui::ListRowSpec rbRow{};
      rbRow.title = "Rollback Firmware";
      rbRow.subtitle = rbSub;
      rbRow.value = "Switch";
      rbRow.icon = &lily_icon_info;
      rbRow.hue = ui::colors::kHueRadio;
      rbRow.rightKind = ui::RowRightKind::ValueChevron;
      rbRow.showTopDivider = true;
      rbRow.onClick = [](void* c) {
        static_cast<LiveAboutScreen*>(c)->openRollbackModal();
      };
      rbRow.ctx = this;
      ui::addListRow(card, rbRow, group);
    } else {
      addKvRow(card, "Standby", "Empty (ready for OTA)", false, true, group);
    }
    addKvRow(card, "Device", "LILYGO T-Deck Plus", false, true, group);
    addKvRow(card, "SoC", "ESP32-S3 · 240 MHz", true, true, group);

    char stor[28];
    snprintf(stor, sizeof(stor), "%lu MB Flash · %lu MB PS",
             static_cast<unsigned long>(mgr.state().flashMb),
             static_cast<unsigned long>(mgr.state().psramMb));
    addKvRow(card, "Memory", stor, true, true, group);

    ramLbl_ = addKvRow(card, "Free RAM", "—", true, true, group);
    radioLbl_ = addKvRow(card, "LoRa Radio", "—", true, true, group);
    gpsLbl_ = addKvRow(card, "GNSS", "—", true, true, group);

    char aud[28];
    if (gSysAudio != nullptr) {
      snprintf(aud, sizeof(aud), "Spk %s · Mic %s", gSysAudio->speakerReady() ? "OK" : "ERR",
               gSysAudio->micDetected() ? "OK" : "NONE");
    } else {
      snprintf(aud, sizeof(aud), "—");
    }
    addKvRow(card, "Audio", aud, true, true, group);

    connLbl_ = addKvRow(card, "Wireless", "—", true, true, group);
    uptimeLbl_ = addKvRow(card, "Uptime", "00:00:00", true, true, group);

    refreshLive();
  }

  void onShow(ui::ScreenManager&) override { refreshLive(); }

  void onDestroy() override {
    closeQrModal();
    closeRollbackModal();
  }

  bool onCaptureRawKey(uint8_t ascii, ui::ScreenManager&) override {
    if (rbModal_ != nullptr && ascii == 0x1B) {
      closeRollbackModal();
      return true;
    }
    if (qrModal_ != nullptr && (ascii == 0x1B || ascii == '\r' || ascii == '\n')) {
      closeQrModal();
      return true;
    }
    return false;
  }

  void onTick(uint32_t nowMs, ui::ScreenManager&) override {
    if ((nowMs - lastMs_) >= 1000U) {
      lastMs_ = nowMs;
      refreshLive();
    }
  }

 private:
  void openQrModal(const char* heading, const char* displayUrl, const char* fullUrl) {
    closeQrModal();
    if (root_ == nullptr) return;

    constexpr uint8_t kQrVer = 3;  // 29x29 modules (holds up to 53 bytes ECC_LOW)
    constexpr int32_t kScale = 3;  // 29*3 = 87 px + 2*10 quiet zone = 107 -> 108x108 canvas
    constexpr int32_t kCanvasSz = 108;

    const uint16_t modBytes = lgfx_qrcode_getBufferSize(kQrVer);
    auto* modBuf = static_cast<uint8_t*>(std::malloc(modBytes));
    qrBuf_ = static_cast<uint16_t*>(heap_caps_malloc(
        static_cast<size_t>(kCanvasSz) * static_cast<size_t>(kCanvasSz) * sizeof(uint16_t),
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (modBuf == nullptr || qrBuf_ == nullptr) {
      std::free(modBuf);
      closeQrModal();
      return;
    }

    QRCode qr{};
    const bool ok = (lgfx_qrcode_initText(&qr, modBuf, kQrVer, ECC_LOW, fullUrl) == 0);

    // Fill crisp pure-white quiet zone
    const size_t totalPx = static_cast<size_t>(kCanvasSz) * static_cast<size_t>(kCanvasSz);
    for (size_t i = 0; i < totalPx; ++i) {
      qrBuf_[i] = 0xFFFFU;
    }
    if (ok) {
      const int32_t pad = (kCanvasSz - static_cast<int32_t>(qr.size) * kScale) / 2;
      for (uint8_t y = 0; y < qr.size; ++y) {
        for (uint8_t x = 0; x < qr.size; ++x) {
          if (lgfx_qrcode_getModule(&qr, x, y)) {
            for (int32_t dy = 0; dy < kScale; ++dy) {
              for (int32_t dx = 0; dx < kScale; ++dx) {
                const int32_t px = pad + static_cast<int32_t>(x) * kScale + dx;
                const int32_t py = pad + static_cast<int32_t>(y) * kScale + dy;
                if (px >= 0 && py >= 0 && px < kCanvasSz && py < kCanvasSz) {
                  qrBuf_[static_cast<size_t>(py) * static_cast<size_t>(kCanvasSz) +
                         static_cast<size_t>(px)] = 0x0000U;
                }
              }
            }
          }
        }
      }
    }
    std::free(modBuf);

    // Floating dark overlay modal inside root_ (320 x 220)
    qrModal_ = lv_obj_create(root_);
    clearChrome(qrModal_);
    lv_obj_set_floating(qrModal_, true);
    lv_obj_set_size(qrModal_, 320, 220);
    lv_obj_set_pos(qrModal_, 0, 0);
    lv_obj_set_style_bg_color(qrModal_, lv_color_hex(ui::colors::kSheetBackdrop), 0);
    lv_obj_set_style_bg_opa(qrModal_, LV_OPA_80, 0);
    lv_obj_set_clickable(qrModal_, true);
    lv_obj_add_event_cb(
        qrModal_,
        [](lv_event_t* e) { static_cast<LiveAboutScreen*>(lv_event_get_user_data(e))->closeQrModal(); },
        LV_EVENT_CLICKED, this);

    lv_obj_t* card = lv_obj_create(qrModal_);
    clearChrome(card);
    lv_obj_set_size(card, 286, 140);
    lv_obj_center(card);
    lv_obj_set_style_radius(card, 16, 0);
    lv_obj_set_style_bg_color(card, lv_color_hex(ui::colors::kGroup), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(ui::colors::kDivider), 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_pad_all(card, 12, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(card, 12, 0);

    lv_obj_t* qrFrame = lv_obj_create(card);
    clearChrome(qrFrame);
    lv_obj_set_size(qrFrame, kCanvasSz, kCanvasSz);
    lv_obj_set_style_radius(qrFrame, 8, 0);
    lv_obj_set_style_clip_corner(qrFrame, true, 0);

    lv_obj_t* canvas = lv_canvas_create(qrFrame);
    lv_canvas_set_buffer(canvas, qrBuf_, kCanvasSz, kCanvasSz, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_size(canvas, kCanvasSz, kCanvasSz);

    lv_obj_t* infoCol = lv_obj_create(card);
    clearChrome(infoCol);
    lv_obj_set_flex_grow(infoCol, 1);
    lv_obj_set_height(infoCol, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(infoCol, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(infoCol, 4, 0);

    lv_obj_t* hLbl = lv_label_create(infoCol);
    lv_label_set_text(hLbl, heading);
    lv_obj_set_style_text_font(hLbl, ui::Theme::fontTitle15(), 0);
    lv_obj_set_style_text_color(hLbl, lv_color_hex(ui::colors::kTextPrimary), 0);

    lv_obj_t* uLbl = lv_label_create(infoCol);
    lv_label_set_text(uLbl, displayUrl);
    lv_label_set_long_mode(uLbl, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(uLbl, 140);
    lv_obj_set_style_text_font(uLbl, ui::Theme::fontSecondary11(), 0);
    lv_obj_set_style_text_color(uLbl, lv_color_hex(ui::colors::kPrimary), 0);

    lv_obj_t* hintLbl = lv_label_create(infoCol);
    lv_label_set_text(hintLbl, "Scan with phone camera");
    lv_obj_set_style_text_font(hintLbl, ui::Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(hintLbl, lv_color_hex(ui::colors::kTextSecondary), 0);

    lv_obj_t* closeBtn = ui::createActionPill(
        infoCol, nullptr, "Close", "Esc", ui::colors::kTile, ui::colors::kTextPrimary,
        [](void* c) { static_cast<LiveAboutScreen*>(c)->closeQrModal(); }, this, group_);
    if (closeBtn != nullptr && group_ != nullptr) {
      lv_obj_set_style_margin_top(closeBtn, 4, 0);
      lv_group_focus_obj(closeBtn);
    }
  }

  void closeQrModal() {
    if (qrModal_ != nullptr) {
      lv_obj_delete(qrModal_);
      qrModal_ = nullptr;
    }
    if (qrBuf_ != nullptr) {
      heap_caps_free(qrBuf_);
      qrBuf_ = nullptr;
    }
  }

  static bool isStandbyBootable(const esp_partition_t* part) {
    if (part == nullptr) return false;
    esp_ota_img_states_t st = ESP_OTA_IMG_UNDEFINED;
    esp_ota_get_state_partition(part, &st);
    if (st == ESP_OTA_IMG_INVALID || st == ESP_OTA_IMG_ABORTED) return false;
    esp_app_desc_t desc{};
    if (esp_ota_get_partition_description(part, &desc) != ESP_OK) return false;
    auto* meta = static_cast<esp_image_metadata_t*>(
        heap_caps_calloc(1, sizeof(esp_image_metadata_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (meta == nullptr) return false;
    const esp_partition_pos_t pos{part->address, part->size};
    const esp_err_t err = esp_image_verify(ESP_IMAGE_VERIFY_SILENT, &pos, meta);
    free(meta);
    return err == ESP_OK;
  }

  static void readSlotVersion(const esp_partition_t* part, char* out, size_t cap) {
    snprintf(out, cap, "prev build");
    if (part == nullptr) return;
    Preferences prefs;
    if (!prefs.begin(core::kOtaNvsNamespace, true)) return;
    const char* key = (part->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_1) ? "slot1" : "slot0";
    core::OtaSlotMeta m{};
    if (prefs.isKey(key) && prefs.getBytes(key, &m, sizeof(m)) == sizeof(m) &&
        m.magic == core::kOtaSlotMetaMagic && m.version[0] != '\0') {
      snprintf(out, cap, "v%s", m.version);
    }
    prefs.end();
  }

  void openRollbackModal() {
    closeRollbackModal();
    if (root_ == nullptr || otherPart_ == nullptr) return;

    rbModal_ = lv_obj_create(root_);
    clearChrome(rbModal_);
    lv_obj_set_size(rbModal_, ui::layout::kScreenW, ui::layout::kScreenH - ui::layout::kStatusBarH);
    lv_obj_set_pos(rbModal_, 0, 0);
    lv_obj_set_style_bg_color(rbModal_, lv_color_hex(0x000000U), 0);
    lv_obj_set_style_bg_opa(rbModal_, LV_OPA_80, 0);
    lv_obj_set_clickable(rbModal_, true);

    lv_obj_t* sheet = lv_obj_create(rbModal_);
    clearChrome(sheet);
    lv_obj_set_size(sheet, 276, LV_SIZE_CONTENT);
    lv_obj_center(sheet);
    lv_obj_set_style_radius(sheet, 16, 0);
    lv_obj_set_style_bg_color(sheet, lv_color_hex(ui::colors::kGroup), 0);
    lv_obj_set_style_bg_opa(sheet, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(sheet, lv_color_hex(ui::colors::kDivider), 0);
    lv_obj_set_style_border_width(sheet, 1, 0);
    lv_obj_set_style_pad_all(sheet, 14, 0);
    lv_obj_set_flex_flow(sheet, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(sheet, 8, 0);

    char hdr[64];
    snprintf(hdr, sizeof(hdr), "Rollback to %s (%s)?", otherLabel_, otherVer_);
    lv_obj_t* tLbl = lv_label_create(sheet);
    lv_label_set_text(tLbl, hdr);
    lv_obj_set_style_text_font(tLbl, ui::Theme::fontTitle15(), 0);
    lv_obj_set_style_text_color(tLbl, lv_color_hex(ui::colors::kTextPrimary), 0);

    lv_obj_t* sLbl = lv_label_create(sheet);
    lv_label_set_text(sLbl, "Your Wi-Fi, BLE, keys, channels, and maps stay intact.");
    lv_label_set_long_mode(sLbl, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(sLbl, 246);
    lv_obj_set_style_text_font(sLbl, ui::Theme::fontSecondary11(), 0);
    lv_obj_set_style_text_color(sLbl, lv_color_hex(ui::colors::kTextSecondary), 0);

    lv_obj_t* btnRow = lv_obj_create(sheet);
    clearChrome(btnRow);
    lv_obj_set_size(btnRow, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(btnRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(btnRow, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(btnRow, 8, 0);

    lv_obj_t* cancelBtn = ui::createActionPill(
        btnRow, nullptr, "Cancel", "Esc", ui::colors::kTile, ui::colors::kTextPrimary,
        [](void* c) { static_cast<LiveAboutScreen*>(c)->closeRollbackModal(); }, this, group_);
    ui::createActionPill(
        btnRow, nullptr, "Rollback", nullptr, ui::colors::kAlert, ui::colors::kWhite,
        [](void* c) { static_cast<LiveAboutScreen*>(c)->executeRollback(); }, this, group_);
    if (cancelBtn != nullptr && group_ != nullptr) {
      lv_group_focus_obj(cancelBtn);
    }
  }

  void closeRollbackModal() {
    if (rbModal_ != nullptr) {
      lv_obj_delete(rbModal_);
      rbModal_ = nullptr;
    }
  }

  void executeRollback() {
    if (otherPart_ == nullptr) return;
    if (esp_ota_set_boot_partition(otherPart_) != ESP_OK) {
      closeRollbackModal();
      if (mgr_ != nullptr) mgr_->showToast("Rollback failed", ui::ToastTone::Alert);
      return;
    }
    if (gSysMesh != nullptr) gSysMesh->flushPersistence();
    Serial.printf("[OTA] On-device rollback -> %s (%s), rebooting...\n", otherLabel_, otherVer_);
    delay(60);
    ESP.restart();
  }

  void refreshLive() {
    char buf[40];
    snprintf(buf, sizeof(buf), "%luK int · %luK PS",
             static_cast<unsigned long>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024UL),
             static_cast<unsigned long>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024UL));
    lv_label_set_text(ramLbl_, buf);

    if (gSysRadio != nullptr) {
      const auto& rc = gSysRadio->config();
      snprintf(buf, sizeof(buf), "SX1262 · %lu.%03lu MHz",
               static_cast<unsigned long>(rc.freqKhz / 1000U),
               static_cast<unsigned long>(rc.freqKhz % 1000U));
      lv_label_set_text(radioLbl_, buf);
    }

    if (gSysGps != nullptr) {
      const auto& snap = gSysGps->snapshot();
      if (snap.hasFix) {
        snprintf(buf, sizeof(buf), "%s · %uD (%u sats)", gSysGps->chipName(),
                 static_cast<unsigned>(snap.fixMode), static_cast<unsigned>(snap.satsUsed));
      } else {
        snprintf(buf, sizeof(buf), "%s · %s", gSysGps->chipName(),
                 gSysGps->config().enabled ? "Searching" : "Off");
      }
      lv_label_set_text(gpsLbl_, buf);
    }

    if (gSysWifi != nullptr && gSysWifi->isConnected()) {
      snprintf(buf, sizeof(buf), "Wi-Fi %s", gSysWifi->ipAddress());
    } else if (gSysBle != nullptr && gSysBle->isEnabled()) {
      snprintf(buf, sizeof(buf), "BLE %s", bleProfileName(gSysBle->profile()));
    } else {
      snprintf(buf, sizeof(buf), "Wi-Fi / BLE Off");
    }
    lv_label_set_text(connLbl_, buf);

    const uint32_t sec = millis() / 1000U;
    snprintf(buf, sizeof(buf), "%02lu:%02lu:%02lu", static_cast<unsigned long>(sec / 3600U),
             static_cast<unsigned long>((sec % 3600U) / 60U), static_cast<unsigned long>(sec % 60U));
    lv_label_set_text(uptimeLbl_, buf);
  }

  lv_obj_t* root_ = nullptr;
  lv_group_t* group_ = nullptr;
  ui::ScreenManager* mgr_ = nullptr;
  lv_obj_t* ramLbl_ = nullptr;
  lv_obj_t* radioLbl_ = nullptr;
  lv_obj_t* gpsLbl_ = nullptr;
  lv_obj_t* connLbl_ = nullptr;
  lv_obj_t* uptimeLbl_ = nullptr;
  lv_obj_t* qrModal_ = nullptr;
  lv_obj_t* rbModal_ = nullptr;
  uint16_t* qrBuf_ = nullptr;
  const esp_partition_t* otherPart_ = nullptr;
  char otherLabel_[12]{};
  char otherVer_[24]{};
  uint32_t lastMs_ = 0;
};

// ============================================================================
// 5. Web Console Screen (Settings -> Web Console: URL, QR Code, PIN, SoftAP)
// ============================================================================
class WebConsoleScreen final : public ui::IScreen {
 public:
  core::ScreenId id() const override { return core::ScreenId::WebConsole; }
  const char* title() const override { return "Web Console"; }

  void onCreate(lv_obj_t* root, lv_group_t* group, ui::ScreenManager& mgr) override {
    root_ = root;
    group_ = group;
    mgr_ = &mgr;
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(root, 0, 0);

    auto hdr = ui::createAppHeader(root, "Web Console", false, goBack, &mgr, group);
    statusBadge_ = lv_label_create(hdr.rightSlot);
    lv_obj_set_style_text_font(statusBadge_, ui::Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(statusBadge_, lv_color_hex(ui::colors::kRx), 0);

    lv_obj_t* body = makeScrollBody(root);

    // Hero URL + Scan QR card
    lv_obj_t* hero = ui::createGroupedList(body);
    lv_obj_set_style_pad_all(hero, 12, 0);
    lv_obj_set_style_pad_row(hero, 4, 0);

    urlLbl_ = lv_label_create(hero);
    lv_obj_set_style_text_font(urlLbl_, ui::Theme::fontTitle15(), 0);
    lv_obj_set_style_text_color(urlLbl_, lv_color_hex(ui::colors::kPrimary), 0);

    mdnsLbl_ = lv_label_create(hero);
    lv_obj_set_style_text_font(mdnsLbl_, ui::Theme::fontSecondary11(), 0);
    lv_obj_set_style_text_color(mdnsLbl_, lv_color_hex(ui::colors::kTextSecondary), 0);

    pinInfoLbl_ = lv_label_create(hero);
    lv_obj_set_style_text_font(pinInfoLbl_, ui::Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(pinInfoLbl_, lv_color_hex(ui::colors::kTextMuted), 0);

    lv_obj_t* btnRow = lv_obj_create(hero);
    clearChrome(btnRow);
    lv_obj_set_size(btnRow, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_margin_top(btnRow, 6, 0);
    lv_obj_set_flex_flow(btnRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(btnRow, 8, 0);

    ui::createActionPill(
        btnRow, nullptr, "Show QR Code", "Q", ui::colors::kPrimary, ui::colors::kOnPrimary,
        [](void* c) { static_cast<WebConsoleScreen*>(c)->openQrModal(); }, this, group);

    // Controls group
    ui::createSectionHeader(body, "ACCESS & SECURITY");
    lv_obj_t* ctrlCard = ui::createGroupedList(body);

    ui::ListRowSpec webSpec{};
    webSpec.title = "Web Console";
    webSpec.subtitle = "HTTP :80 + mDNS (.local)";
    webSpec.rightKind = ui::RowRightKind::Switch;
    webSpec.switchState = gSysWeb != nullptr && gSysWeb->config().enabled;
    webSpec.showTopDivider = false;
    webSpec.onToggle = [](bool on, void* c) {
      auto* self = static_cast<WebConsoleScreen*>(c);
      if (gSysWeb != nullptr) {
        gSysWeb->setEnabled(on);
        self->refreshLive();
        self->mgr_->showToast(on ? "Web Console enabled" : "Web Console paused",
                              on ? ui::ToastTone::Success : ui::ToastTone::Info);
      }
    };
    webSpec.ctx = this;
    webSw_ = ui::addListRow(ctrlCard, webSpec, group).toggle;

    ui::ListRowSpec pinSpec{};
    pinSpec.title = "PIN Lock";
    pinSpec.subtitle = "Require passcode in browser";
    pinSpec.rightKind = ui::RowRightKind::Switch;
    pinSpec.switchState = gSysWeb != nullptr && gSysWeb->config().pinEnabled;
    pinSpec.showTopDivider = true;
    pinSpec.onToggle = [](bool on, void* c) {
      auto* self = static_cast<WebConsoleScreen*>(c);
      if (gSysWeb != nullptr) {
        gSysWeb->setPinEnabled(on);
        self->refreshLive();
        char msg[40];
        snprintf(msg, sizeof(msg), on ? "PIN Lock ON (%s)" : "PIN Lock OFF",
                 gSysWeb->config().pin);
        self->mgr_->showToast(msg, ui::ToastTone::Info);
      }
    };
    pinSpec.ctx = this;
    pinSw_ = ui::addListRow(ctrlCard, pinSpec, group).toggle;

    ui::ListRowSpec apSpec{};
    apSpec.title = "Field Hotspot (SoftAP)";
    apSpec.subtitle = "Direct AP at 192.168.4.1";
    apSpec.rightKind = ui::RowRightKind::Switch;
    apSpec.switchState = gSysWifi != nullptr && gSysWifi->isSoftApActive();
    apSpec.showTopDivider = true;
    apSpec.onToggle = [](bool on, void* c) {
      auto* self = static_cast<WebConsoleScreen*>(c);
      if (gSysWifi != nullptr) {
        if (on && gSysBle != nullptr && gSysBle->isEnabled()) {
          gSysBle->setEnabled(false);
        }
        const char* pass = (gSysWeb != nullptr) ? gSysWeb->config().apPass : "offgrid88";
        gSysWifi->setSoftApEnabled(on, nullptr, pass);
        self->refreshLive();
        self->mgr_->showToast(on ? "Hotspot active: 192.168.4.1" : "Hotspot stopped",
                              on ? ui::ToastTone::Success : ui::ToastTone::Info);
      }
    };
    apSpec.ctx = this;
    apSw_ = ui::addListRow(ctrlCard, apSpec, group).toggle;

    ui::ListRowSpec mirSpec{};
    mirSpec.title = "Screen Mirror";
    mirSpec.subtitle = "Live view + keyboard/mouse control";
    mirSpec.rightKind = ui::RowRightKind::Switch;
    mirSpec.switchState = gSysWeb != nullptr && gSysWeb->config().mirrorEnabled;
    mirSpec.showTopDivider = true;
    mirSpec.onToggle = [](bool on, void* c) {
      auto* self = static_cast<WebConsoleScreen*>(c);
      if (gSysWeb != nullptr) {
        gSysWeb->setMirrorEnabled(on);
        self->refreshLive();
        self->mgr_->showToast(on ? "Screen Mirror enabled" : "Screen Mirror disabled",
                              on ? ui::ToastTone::Success : ui::ToastTone::Info);
      }
    };
    mirSpec.ctx = this;
    mirrorSw_ = ui::addListRow(ctrlCard, mirSpec, group).toggle;

    refreshLive();
  }

  void onShow(ui::ScreenManager&) override { refreshLive(); }

  void onTick(uint32_t nowMs, ui::ScreenManager&) override {
    if ((nowMs - lastMs_) >= 1000U) {
      lastMs_ = nowMs;
      refreshLive();
    }
  }

  bool onShortcutKey(char ch, ui::ScreenManager&) override {
    if (ch == 'q' || ch == 'Q') {
      if (qrModal_ != nullptr) closeQrModal();
      else openQrModal();
      return true;
    }
    return false;
  }

  bool onTrackball(core::TrackballAction action, uint8_t, ui::ScreenManager&) override {
    if (qrModal_ != nullptr &&
        (action == core::TrackballAction::Hold || action == core::TrackballAction::Click)) {
      closeQrModal();
      return true;
    }
    return false;
  }

  void onDestroy() override { closeQrModal(); }

 private:
  void openQrModal() {
    closeQrModal();
    if (root_ == nullptr || gSysWeb == nullptr) return;
    char url[48]{};
    gSysWeb->formatUrl(url, sizeof(url));

    static constexpr int32_t kCanvasSz = 108;
    static constexpr int32_t kScale = 3;
    qrBuf_ = static_cast<uint16_t*>(
        heap_caps_malloc(static_cast<size_t>(kCanvasSz * kCanvasSz) * sizeof(uint16_t),
                         MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (qrBuf_ == nullptr) return;
    for (int32_t i = 0; i < kCanvasSz * kCanvasSz; ++i) qrBuf_[i] = 0xFFFFU;

    QRCode qr{};
    const uint16_t bufSz = lgfx_qrcode_getBufferSize(4);
    uint8_t* modBuf = static_cast<uint8_t*>(std::malloc(bufSz));
    if (modBuf != nullptr) {
      if (lgfx_qrcode_initText(&qr, modBuf, 4, 0, url) == 0) {
        const int32_t pad = (kCanvasSz - static_cast<int32_t>(qr.size) * kScale) / 2;
        for (uint8_t y = 0; y < qr.size; ++y) {
          for (uint8_t x = 0; x < qr.size; ++x) {
            if (lgfx_qrcode_getModule(&qr, x, y)) {
              for (int32_t dy = 0; dy < kScale; ++dy) {
                for (int32_t dx = 0; dx < kScale; ++dx) {
                  const int32_t px = pad + static_cast<int32_t>(x) * kScale + dx;
                  const int32_t py = pad + static_cast<int32_t>(y) * kScale + dy;
                  if (px >= 0 && py >= 0 && px < kCanvasSz && py < kCanvasSz) {
                    qrBuf_[static_cast<size_t>(py) * static_cast<size_t>(kCanvasSz) +
                           static_cast<size_t>(px)] = 0x0000U;
                  }
                }
              }
            }
          }
        }
      }
      std::free(modBuf);
    }

    qrModal_ = lv_obj_create(root_);
    clearChrome(qrModal_);
    lv_obj_set_floating(qrModal_, true);
    lv_obj_set_size(qrModal_, 320, 220);
    lv_obj_set_pos(qrModal_, 0, 0);
    lv_obj_set_style_bg_color(qrModal_, lv_color_hex(ui::colors::kSheetBackdrop), 0);
    lv_obj_set_style_bg_opa(qrModal_, LV_OPA_80, 0);
    lv_obj_set_clickable(qrModal_, true);
    lv_obj_add_event_cb(
        qrModal_,
        [](lv_event_t* e) { static_cast<WebConsoleScreen*>(lv_event_get_user_data(e))->closeQrModal(); },
        LV_EVENT_CLICKED, this);

    lv_obj_t* card = lv_obj_create(qrModal_);
    clearChrome(card);
    lv_obj_set_size(card, 288, 142);
    lv_obj_center(card);
    lv_obj_set_style_radius(card, 16, 0);
    lv_obj_set_style_bg_color(card, lv_color_hex(ui::colors::kGroup), 0);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(ui::colors::kDivider), 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_pad_all(card, 12, 0);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(card, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(card, 12, 0);

    lv_obj_t* qrFrame = lv_obj_create(card);
    clearChrome(qrFrame);
    lv_obj_set_size(qrFrame, kCanvasSz, kCanvasSz);
    lv_obj_set_style_radius(qrFrame, 8, 0);
    lv_obj_set_style_clip_corner(qrFrame, true, 0);

    lv_obj_t* canvas = lv_canvas_create(qrFrame);
    lv_canvas_set_buffer(canvas, qrBuf_, kCanvasSz, kCanvasSz, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_size(canvas, kCanvasSz, kCanvasSz);

    lv_obj_t* col = lv_obj_create(card);
    clearChrome(col);
    lv_obj_set_flex_grow(col, 1);
    lv_obj_set_height(col, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(col, 4, 0);

    lv_obj_t* hLbl = lv_label_create(col);
    lv_label_set_text(hLbl, "Open Console");
    lv_obj_set_style_text_font(hLbl, ui::Theme::fontTitle15(), 0);
    lv_obj_set_style_text_color(hLbl, lv_color_hex(ui::colors::kTextPrimary), 0);

    lv_obj_t* uLbl = lv_label_create(col);
    lv_label_set_text(uLbl, url);
    lv_label_set_long_mode(uLbl, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(uLbl, 142);
    lv_obj_set_style_text_font(uLbl, ui::Theme::fontSecondary11(), 0);
    lv_obj_set_style_text_color(uLbl, lv_color_hex(ui::colors::kPrimary), 0);

    char hint[48];
    if (gSysWeb->config().pinEnabled) {
      snprintf(hint, sizeof(hint), "PIN: %s", gSysWeb->config().pin);
    } else {
      snprintf(hint, sizeof(hint), "Scan on phone/laptop");
    }
    lv_obj_t* pLbl = lv_label_create(col);
    lv_label_set_text(pLbl, hint);
    lv_obj_set_style_text_font(pLbl, ui::Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(pLbl, lv_color_hex(ui::colors::kTextSecondary), 0);

    lv_obj_t* closeBtn = ui::createActionPill(
        col, nullptr, "Close", "Esc", ui::colors::kTile, ui::colors::kTextPrimary,
        [](void* c) { static_cast<WebConsoleScreen*>(c)->closeQrModal(); }, this, group_);
    if (closeBtn != nullptr && group_ != nullptr) {
      lv_obj_set_style_margin_top(closeBtn, 4, 0);
      lv_group_focus_obj(closeBtn);
    }
  }

  void closeQrModal() {
    if (qrModal_ != nullptr) {
      lv_obj_delete(qrModal_);
      qrModal_ = nullptr;
    }
    if (qrBuf_ != nullptr) {
      heap_caps_free(qrBuf_);
      qrBuf_ = nullptr;
    }
  }

  void refreshLive() {
    if (gSysWeb == nullptr) return;
    const auto& cfg = gSysWeb->config();
    const bool running = gSysWeb->isRunning();

    lv_label_set_text(statusBadge_, running ? "LIVE :80" : (cfg.enabled ? "WAIT WIFI" : "OFF"));
    lv_obj_set_style_text_color(
        statusBadge_, lv_color_hex(running ? ui::colors::kRx : ui::colors::kTextMuted), 0);

    char url[48]{};
    gSysWeb->formatUrl(url, sizeof(url));
    lv_label_set_text(urlLbl_, running ? url : "Connect Wi-Fi or Hotspot");

    char mdns[64]{};
    if (gSysWifi != nullptr && gSysWifi->isSoftApActive()) {
      snprintf(mdns, sizeof(mdns), "AP: %.24s (pass: %.16s)", gSysWifi->softApSsid(),
               cfg.apPass[0] ? cfg.apPass : "open");
    } else {
      snprintf(mdns, sizeof(mdns), "mDNS: http://%.24s.local/", cfg.hostname);
    }
    lv_label_set_text(mdnsLbl_, mdns);

    char pinStr[56]{};
    if (cfg.pinEnabled) {
      snprintf(pinStr, sizeof(pinStr), "PIN %s · Mirror %s · %lu reqs", cfg.pin,
               cfg.mirrorEnabled ? "ON" : "OFF",
               static_cast<unsigned long>(gSysWeb->requestCount()));
    } else {
      snprintf(pinStr, sizeof(pinStr), "PIN Off · Mirror %s · %lu reqs",
               cfg.mirrorEnabled ? "ON" : "OFF",
               static_cast<unsigned long>(gSysWeb->requestCount()));
    }
    lv_label_set_text(pinInfoLbl_, pinStr);

    if (webSw_ != nullptr) {
      webSw_->setChecked(cfg.enabled, false);
    }
    if (pinSw_ != nullptr) {
      pinSw_->setChecked(cfg.pinEnabled, false);
    }
    if (apSw_ != nullptr && gSysWifi != nullptr) {
      apSw_->setChecked(gSysWifi->isSoftApActive(), false);
    }
    if (mirrorSw_ != nullptr) {
      mirrorSw_->setChecked(cfg.mirrorEnabled, false);
    }
  }

  lv_obj_t* root_ = nullptr;
  lv_group_t* group_ = nullptr;
  ui::ScreenManager* mgr_ = nullptr;
  lv_obj_t* statusBadge_ = nullptr;
  lv_obj_t* urlLbl_ = nullptr;
  lv_obj_t* mdnsLbl_ = nullptr;
  lv_obj_t* pinInfoLbl_ = nullptr;
  ui::M3Switch* webSw_ = nullptr;
  ui::M3Switch* pinSw_ = nullptr;
  ui::M3Switch* apSw_ = nullptr;
  ui::M3Switch* mirrorSw_ = nullptr;
  lv_obj_t* qrModal_ = nullptr;
  uint16_t* qrBuf_ = nullptr;
  uint32_t lastMs_ = 0;
};

}  // namespace

void registerSystemSettingsScreens(ui::ScreenManager& mgr,
                                   radio::RadioService& radio,
                                   mesh::MeshService& mesh,
                                   gps::GpsService& gps,
                                   audio::AudioService& audio,
                                   WifiService& wifi,
                                   BleService& ble,
                                   CompanionBridge& companion,
                                   WebConsoleServer* webConsole) {
  gSysRadio = &radio;
  gSysMesh = &mesh;
  gSysGps = &gps;
  gSysAudio = &audio;
  gSysWifi = &wifi;
  gSysBle = &ble;
  gSysComp = &companion;
  gSysWeb = webConsole;
  mgr.registerScreen(core::ScreenId::NodeIdentity,
                     []() -> ui::IScreen* { return new NodeIdentityScreen(); });
  mgr.registerScreen(core::ScreenId::BatterySettings,
                     []() -> ui::IScreen* { return new BatteryScreen(); });
  mgr.registerScreen(core::ScreenId::StorageSettings,
                     []() -> ui::IScreen* { return new StorageScreen(); });
  mgr.registerScreen(core::ScreenId::AboutSettings,
                     []() -> ui::IScreen* { return new LiveAboutScreen(); });
  mgr.registerScreen(core::ScreenId::WebConsole,
                     []() -> ui::IScreen* { return new WebConsoleScreen(); });
}

}  // namespace lily::conn
#endif
