#if !defined(LILYOS_HEADLESS)
#include "lily/conn/conn_screens.hpp"

#include <Arduino.h>
#include <cstdio>
#include <cstring>
#include "lily/ui/components.hpp"
#include "lily/ui/icons.hpp"
#include "lily/ui/theme.hpp"

namespace lily::conn {

namespace {

WifiService* gWifiSvc = nullptr;
BleService* gBleSvc = nullptr;
CompanionBridge* gCompSvc = nullptr;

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
  if (mgr != nullptr) {
    mgr->pop();
  }
}

void syncBleToShellState(ui::ScreenManager& mgr) {
  if (gBleSvc == nullptr) return;
  auto& st = mgr.state();
  st.bluetoothOn = gBleSvc->isEnabled();
  st.bleConnected = gBleSvc->isClientConnected();
  st.bleHidActive = gBleSvc->isEnabled() && gBleSvc->profile() == BleProfile::Keyboard;
  st.bleHidConnected = gBleSvc->isHidConnected();
  snprintf(st.bleLabel, sizeof(st.bleLabel), "%s", bleProfileName(gBleSvc->profile()));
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

// ============================================================
// 1. WifiScreen (2.4 GHz STA Scan, Connect, NVS Saved, NTP, TCP Companion APIs)
// ============================================================

class WifiScreen final : public ui::IScreen {
 public:
  core::ScreenId id() const override { return core::ScreenId::WifiSettings; }
  const char* title() const override { return "Wi-Fi"; }

  void onCreate(lv_obj_t* root, lv_group_t* group, ui::ScreenManager& mgr) override {
    mgr_ = &mgr;
    group_ = group;
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(root, 0, 0);

    const auto hdr = ui::createAppHeader(root, "Wi-Fi", false, goBack, &mgr, group);
    scanHdrBtn_ = makeMiniPill(
        hdr.rightSlot, "Scan", ui::colors::kContainer, ui::colors::kOnContainer,
        [](lv_event_t* e) {
          static_cast<WifiScreen*>(lv_event_get_user_data(e))->triggerScan();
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

    // Control & status card
    lv_obj_t* ctrlCard = ui::createGroupedList(body, 300);

    ui::ListRowSpec enRow{};
    enRow.title = "Wi-Fi";
    enRow.rightKind = ui::RowRightKind::Switch;
    enRow.switchState = (gWifiSvc != nullptr && gWifiSvc->isEnabled());
    enRow.showTopDivider = false;
    enRow.onToggle = onToggleWifi;
    enRow.ctx = this;
    enSwitch_ = ui::addListRow(ctrlCard, enRow, group).toggle;

    ui::ListRowSpec autoRow{};
    autoRow.title = "Auto-connect on boot";
    autoRow.rightKind = ui::RowRightKind::Switch;
    autoRow.switchState = (gWifiSvc != nullptr && gWifiSvc->config().autoConnect);
    autoRow.onToggle = onToggleAutoConnect;
    autoRow.ctx = this;
    ui::addListRow(ctrlCard, autoRow, group);

    // Divider + Live Status strip
    lv_obj_t* div = lv_obj_create(ctrlCard);
    clearChrome(div);
    lv_obj_set_size(div, LV_PCT(100), 1);
    lv_obj_set_style_bg_color(div, lv_color_hex(ui::colors::kDivider), 0);
    lv_obj_set_style_bg_opa(div, LV_OPA_COVER, 0);

    lv_obj_t* stRow = lv_obj_create(ctrlCard);
    clearChrome(stRow);
    lv_obj_set_size(stRow, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_left(stRow, 10, 0);
    lv_obj_set_style_pad_right(stRow, 10, 0);
    lv_obj_set_style_pad_top(stRow, 7, 0);
    lv_obj_set_style_pad_bottom(stRow, 8, 0);
    lv_obj_set_flex_flow(stRow, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(stRow, 4, 0);

    lv_obj_t* stTop = lv_obj_create(stRow);
    clearChrome(stTop);
    lv_obj_set_size(stTop, LV_PCT(100), 16);
    lv_obj_set_flex_flow(stTop, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(stTop, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(stTop, 6, 0);

    stDot_ = lv_obj_create(stTop);
    clearChrome(stDot_);
    lv_obj_set_size(stDot_, 7, 7);
    lv_obj_set_style_radius(stDot_, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(stDot_, LV_OPA_COVER, 0);

    stMainLbl_ = lv_label_create(stTop);
    lv_label_set_long_mode(stMainLbl_, LV_LABEL_LONG_DOT);
    lv_obj_set_flex_grow(stMainLbl_, 1);
    lv_obj_set_style_text_font(stMainLbl_, ui::Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(stMainLbl_, lv_color_hex(ui::colors::kTextPrimary), 0);

    stSubLbl_ = lv_label_create(stRow);
    lv_obj_set_style_text_font(stSubLbl_, ui::Theme::fontMono12(), 0);
    lv_obj_set_style_text_color(stSubLbl_, lv_color_hex(ui::colors::kTextSecondary), 0);

    // Wireless Companion TCP APIs card (shown when connected to Wi-Fi)
    tcpCard_ = lv_obj_create(body);
    clearChrome(tcpCard_);
    lv_obj_set_width(tcpCard_, 300);
    lv_obj_set_height(tcpCard_, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(tcpCard_, 12, 0);
    lv_obj_set_style_bg_color(tcpCard_, lv_color_hex(ui::colors::kGroup), 0);
    lv_obj_set_style_bg_opa(tcpCard_, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(tcpCard_, 9, 0);
    lv_obj_set_flex_flow(tcpCard_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(tcpCard_, 4, 0);
    lv_obj_set_hidden(tcpCard_, true);

    lv_obj_t* tcpHdr = lv_label_create(tcpCard_);
    lv_label_set_text(tcpHdr, "Wireless Companion APIs (TCP)");
    lv_obj_set_style_text_font(tcpHdr, ui::Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(tcpHdr, lv_color_hex(ui::colors::kOnContainer), 0);

    tcpMcLbl_ = lv_label_create(tcpCard_);
    lv_obj_set_style_text_font(tcpMcLbl_, ui::Theme::fontMono12(), 0);
    lv_obj_set_style_text_color(tcpMcLbl_, lv_color_hex(ui::colors::kTextPrimary), 0);

    tcpMtLbl_ = lv_label_create(tcpCard_);
    lv_obj_set_style_text_font(tcpMtLbl_, ui::Theme::fontMono12(), 0);
    lv_obj_set_style_text_color(tcpMtLbl_, lv_color_hex(ui::colors::kTextPrimary), 0);

    lv_obj_t* tcpHint = lv_label_create(tcpCard_);
    lv_label_set_text(tcpHint, "Open meshGO!, Meshtastic, or custom TCP app");
    lv_obj_set_style_text_font(tcpHint, ui::Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(tcpHint, lv_color_hex(ui::colors::kTextSecondary), 0);

    // Connected action buttons row (hidden unless connected)
    connActRow_ = lv_obj_create(body);
    clearChrome(connActRow_);
    lv_obj_set_size(connActRow_, 300, 26);
    lv_obj_set_flex_flow(connActRow_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(connActRow_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(connActRow_, 6, 0);

    makeMiniPill(
        connActRow_, "Get Maps", ui::colors::kPrimary, ui::colors::kOnPrimary,
        [](lv_event_t* e) {
          static_cast<WifiScreen*>(lv_event_get_user_data(e))
              ->mgr_->push(core::ScreenId::MapDownloader);
        },
        this, group);
    makeMiniPill(
        connActRow_, "Sync NTP", ui::colors::kContainer, ui::colors::kOnContainer,
        [](lv_event_t* e) {
          auto* self = static_cast<WifiScreen*>(lv_event_get_user_data(e));
          if (gWifiSvc != nullptr) {
            gWifiSvc->syncNtpNow();
            self->mgr_->showToast("Syncing NTP clock...", ui::ToastTone::Info, 1500);
          }
        },
        this, group);
    makeMiniPill(
        connActRow_, "Disconnect", ui::colors::kTile, ui::colors::kTextPrimary,
        [](lv_event_t*) {
          if (gWifiSvc != nullptr) gWifiSvc->disconnect();
        },
        nullptr, group);
    makeMiniPill(
        connActRow_, "Forget", 0x3B1A24U, 0xFF90ACU,
        [](lv_event_t* e) {
          auto* self = static_cast<WifiScreen*>(lv_event_get_user_data(e));
          if (gWifiSvc != nullptr && gWifiSvc->connectedSsid()[0] != '\0') {
            gWifiSvc->forgetNetwork(gWifiSvc->connectedSsid());
            self->mgr_->showToast("Network forgotten", ui::ToastTone::Info, 1500);
          }
        },
        this, group);

    // Inline password entry card (hidden until user selects an unsaved secured network)
    passCard_ = lv_obj_create(body);
    clearChrome(passCard_);
    lv_obj_set_width(passCard_, 300);
    lv_obj_set_height(passCard_, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(passCard_, 12, 0);
    lv_obj_set_style_bg_color(passCard_, lv_color_hex(0x16262CU), 0);
    lv_obj_set_style_bg_opa(passCard_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(passCard_, 1, 0);
    lv_obj_set_style_border_color(passCard_, lv_color_hex(ui::colors::kPrimary), 0);
    lv_obj_set_style_pad_all(passCard_, 9, 0);
    lv_obj_set_flex_flow(passCard_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(passCard_, 6, 0);
    lv_obj_set_hidden(passCard_, true);

    passTitleLbl_ = lv_label_create(passCard_);
    lv_label_set_text(passTitleLbl_, "Enter Wi-Fi password");
    lv_obj_set_style_text_font(passTitleLbl_, ui::Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(passTitleLbl_, lv_color_hex(ui::colors::kOnContainer), 0);

    passTa_ = lv_textarea_create(passCard_);
    lv_textarea_set_one_line(passTa_, true);
    lv_textarea_set_max_length(passTa_, 63);
    lv_textarea_set_placeholder_text(passTa_, "Password (Enter to connect)");
    lv_obj_set_size(passTa_, LV_PCT(100), 28);
    lv_obj_set_style_radius(passTa_, 8, 0);
    lv_obj_set_style_bg_color(passTa_, lv_color_hex(ui::colors::kTile), 0);
    lv_obj_set_style_bg_opa(passTa_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(passTa_, 1, LV_STATE_FOCUS_KEY);
    lv_obj_set_style_border_color(passTa_, lv_color_hex(ui::colors::kPrimary), LV_STATE_FOCUS_KEY);
    lv_obj_set_style_border_width(passTa_, 0, 0);
    lv_obj_set_style_pad_left(passTa_, 8, 0);
    lv_obj_set_style_pad_right(passTa_, 8, 0);
    lv_obj_set_style_pad_top(passTa_, 6, 0);
    lv_obj_set_style_text_font(passTa_, ui::Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(passTa_, lv_color_hex(ui::colors::kTextPrimary), 0);
    lv_obj_set_style_text_color(passTa_, lv_color_hex(ui::colors::kTextMuted),
                                LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_scroll_on_focus(passTa_, true);
    lv_obj_add_event_cb(
        passTa_,
        [](lv_event_t* e) {
          static_cast<WifiScreen*>(lv_event_get_user_data(e))->submitPassword();
        },
        LV_EVENT_READY, this);
    if (group != nullptr) {
      lv_group_add_obj(group, passTa_);
    }

    lv_obj_t* passBtns = lv_obj_create(passCard_);
    clearChrome(passBtns);
    lv_obj_set_size(passBtns, LV_PCT(100), 26);
    lv_obj_set_flex_flow(passBtns, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(passBtns, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(passBtns, 6, 0);

    makeMiniPill(
        passBtns, "Cancel", ui::colors::kTile, ui::colors::kTextPrimary,
        [](lv_event_t* e) {
          static_cast<WifiScreen*>(lv_event_get_user_data(e))->closePasswordPrompt();
        },
        this, group);
    makeMiniPill(
        passBtns, "Connect", ui::colors::kPrimary, ui::colors::kOnPrimary,
        [](lv_event_t* e) {
          static_cast<WifiScreen*>(lv_event_get_user_data(e))->submitPassword();
        },
        this, group);

    // Nearby networks section
    netHdr_ = ui::createSectionHeader(body, "Nearby networks");
    apCard_ = ui::createGroupedList(body, 300);

    syncStatus();
    rebuildApList();
  }

  void onShow(ui::ScreenManager&) override {
    syncStatus();
    rebuildApList();
  }

  bool onShortcutKey(char ch, ui::ScreenManager&) override {
    if (ch == 's' || ch == 'S') {
      triggerScan();
      return true;
    }
    return false;
  }

  void onTick(uint32_t, ui::ScreenManager&) override {
    if (gWifiSvc == nullptr) return;
    const uint32_t rev = gWifiSvc->revision();
    const uint32_t cRev = gCompSvc != nullptr ? gCompSvc->revision() : 0;
    if (rev != lastRevision_) {
      syncStatus();
      rebuildApList();
    } else if (cRev != lastCompRev_) {
      lastCompRev_ = cRev;
      syncTcpCard();
    }
  }

 private:
  void triggerScan() {
    if (gWifiSvc == nullptr || mgr_ == nullptr) return;
    if (!gWifiSvc->isEnabled()) {
      if (gBleSvc != nullptr && gBleSvc->isEnabled()) {
        gBleSvc->setEnabled(false);
        syncBleToShellState(*mgr_);
      }
      gWifiSvc->setEnabled(true);
      mgr_->state().wifiOn = true;
      mgr_->refreshStatusBar();
    } else {
      gWifiSvc->startScan();
    }
    syncStatus();
    rebuildApList();
  }

  void openPasswordPrompt(const char* ssid, const char* prefill) {
    if (passCard_ == nullptr || passTa_ == nullptr) return;
    snprintf(promptSsid_, sizeof(promptSsid_), "%s", ssid);
    char title[48];
    snprintf(title, sizeof(title), "Join %.32s", promptSsid_);
    lv_label_set_text(passTitleLbl_, title);
    lv_textarea_set_text(passTa_, prefill != nullptr ? prefill : "");
    lv_obj_set_hidden(passCard_, false);
    lv_obj_scroll_to_view(passCard_, LV_ANIM_ON);
    if (group_ != nullptr) {
      lv_group_focus_obj(passTa_);
    }
  }

  void closePasswordPrompt() {
    if (passCard_ != nullptr) {
      lv_obj_set_hidden(passCard_, true);
    }
    promptSsid_[0] = '\0';
  }

  void submitPassword() {
    if (gWifiSvc == nullptr || promptSsid_[0] == '\0' || passTa_ == nullptr) return;
    const char* pass = lv_textarea_get_text(passTa_);
    gWifiSvc->connect(promptSsid_, pass != nullptr ? pass : "");
    closePasswordPrompt();
    syncStatus();
  }

  void syncTcpCard() {
    if (tcpCard_ == nullptr || gWifiSvc == nullptr) return;
    const bool show = gWifiSvc->isConnected();
    lv_obj_set_hidden(tcpCard_, !show);
    if (!show) return;

    const char* ip = gWifiSvc->ipAddress();
    const bool mcConn = (gCompSvc != nullptr && gCompSvc->mcTcpConnected());
    const bool mtConn = (gCompSvc != nullptr && gCompSvc->mtTcpConnected());

    char line1[56];
    snprintf(line1, sizeof(line1), "MeshCore:   %s:5000 %s", ip, mcConn ? "● LIVE" : "· Ready");
    lv_label_set_text(tcpMcLbl_, line1);
    lv_obj_set_style_text_color(
        tcpMcLbl_, lv_color_hex(mcConn ? 0x7FE3A0U : ui::colors::kTextPrimary), 0);

    char line2[56];
    snprintf(line2, sizeof(line2), "Meshtastic: %s:4403 %s", ip, mtConn ? "● LIVE" : "· Ready");
    lv_label_set_text(tcpMtLbl_, line2);
    lv_obj_set_style_text_color(
        tcpMtLbl_, lv_color_hex(mtConn ? 0x7FE3A0U : ui::colors::kTextPrimary), 0);
  }

  void syncStatus() {
    if (gWifiSvc == nullptr) return;
    lastRevision_ = gWifiSvc->revision();
    lastCompRev_ = gCompSvc != nullptr ? gCompSvc->revision() : 0;
    const bool en = gWifiSvc->isEnabled();
    const bool conn = gWifiSvc->isConnected();

    if (enSwitch_ != nullptr) {
      enSwitch_->setChecked(en, false);
    }
    if (scanHdrBtn_ != nullptr) {
      lv_obj_set_hidden(scanHdrBtn_, !en);
    }
    if (connActRow_ != nullptr) {
      lv_obj_set_hidden(connActRow_, !conn);
    }
    if (netHdr_ != nullptr) {
      lv_obj_set_hidden(netHdr_, !en);
    }
    if (apCard_ != nullptr) {
      lv_obj_set_hidden(apCard_, !en);
    }
    if (!en) {
      closePasswordPrompt();
    }

    if (stDot_ != nullptr && stMainLbl_ != nullptr && stSubLbl_ != nullptr) {
      uint32_t dotHex = ui::colors::kTextMuted;
      if (conn) {
        dotHex = 0x7FE3A0U;
        char mainBuf[56];
        snprintf(mainBuf, sizeof(mainBuf), "%s · %d dBm", gWifiSvc->connectedSsid(),
                 static_cast<int>(gWifiSvc->rssiDbm()));
        lv_label_set_text(stMainLbl_, mainBuf);

        char subBuf[56];
        snprintf(subBuf, sizeof(subBuf), "IP %s · %s", gWifiSvc->ipAddress(),
                 gWifiSvc->ntpSynced() ? "NTP OK" : "Syncing NTP...");
        lv_label_set_text(stSubLbl_, subBuf);
        lv_obj_set_hidden(stSubLbl_, false);
      } else {
        if (gWifiSvc->state() == WifiState::Connecting || gWifiSvc->isScanning()) {
          dotHex = ui::colors::kPrimary;
        } else if (gWifiSvc->state() == WifiState::Failed) {
          dotHex = 0xFF7B93U;
        }
        lv_label_set_text(stMainLbl_, gWifiSvc->statusText());
        lv_obj_set_hidden(stSubLbl_, true);
      }
      lv_obj_set_style_bg_color(stDot_, lv_color_hex(dotHex), 0);
    }
    syncTcpCard();
  }

  void rebuildApList() {
    if (apCard_ == nullptr || gWifiSvc == nullptr || !gWifiSvc->isEnabled()) return;
    lv_obj_clean(apCard_);

    const size_t n = gWifiSvc->apCount();
    if (n == 0) {
      lv_obj_t* row = lv_obj_create(apCard_);
      clearChrome(row);
      lv_obj_set_size(row, LV_PCT(100), 38);
      lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
      lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
      lv_obj_t* lbl = lv_label_create(row);
      lv_label_set_text(lbl, gWifiSvc->isScanning() ? "Scanning 2.4 GHz networks..."
                                                    : "No networks found · Tap Scan [S]");
      lv_obj_set_style_text_font(lbl, ui::Theme::fontSecondary11(), 0);
      lv_obj_set_style_text_color(lbl, lv_color_hex(ui::colors::kTextSecondary), 0);
      return;
    }

    const bool conn = gWifiSvc->isConnected();
    const char* curSsid = gWifiSvc->connectedSsid();

    for (size_t i = 0; i < n; ++i) {
      const auto* ap = gWifiSvc->apAt(i);
      if (ap == nullptr) continue;

      if (i > 0) {
        lv_obj_t* div = lv_obj_create(apCard_);
        clearChrome(div);
        lv_obj_set_size(div, LV_PCT(100), 1);
        lv_obj_set_style_bg_color(div, lv_color_hex(ui::colors::kDivider), 0);
        lv_obj_set_style_bg_opa(div, LV_OPA_COVER, 0);
      }

      const bool isJoined = conn && (std::strcmp(curSsid, ap->ssid) == 0);

      lv_obj_t* row = lv_button_create(apCard_);
      clearChrome(row);
      lv_obj_set_size(row, LV_PCT(100), 40);
      lv_obj_set_style_pad_left(row, 10, 0);
      lv_obj_set_style_pad_right(row, 10, 0);
      lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
      lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
      lv_obj_set_style_pad_column(row, 8, 0);
      lv_obj_set_scroll_on_focus(row, true);
      lv_obj_add_style(row, ui::Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
      lv_obj_add_style(row, ui::Theme::pressedStyle(), LV_STATE_PRESSED);
      lv_obj_set_user_data(row, reinterpret_cast<void*>(static_cast<uintptr_t>(i)));
      lv_obj_add_event_cb(row, onApRowClicked, LV_EVENT_CLICKED, this);
      if (group_ != nullptr) {
        lv_group_add_obj(group_, row);
      }

      lv_obj_t* col = lv_obj_create(row);
      clearChrome(col);
      lv_obj_set_height(col, LV_SIZE_CONTENT);
      lv_obj_set_flex_grow(col, 1);
      lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
      lv_obj_set_style_pad_row(col, 1, 0);
      lv_obj_set_event_bubble(col, true);

      lv_obj_t* nameLbl = lv_label_create(col);
      lv_label_set_text(nameLbl, ap->ssid);
      lv_label_set_long_mode(nameLbl, LV_LABEL_LONG_DOT);
      lv_obj_set_width(nameLbl, LV_PCT(100));
      lv_obj_set_style_text_font(nameLbl, ui::Theme::fontBody12(), 0);
      lv_obj_set_style_text_color(
          nameLbl, lv_color_hex(isJoined ? 0x7FE3A0U : ui::colors::kTextPrimary), 0);
      lv_obj_set_event_bubble(nameLbl, true);

      char sub[44];
      snprintf(sub, sizeof(sub), "%d dBm · Ch %u · %s%s", static_cast<int>(ap->rssi),
               static_cast<unsigned>(ap->channel), ap->encrypted ? "WPA" : "Open",
               ap->saved ? " · Saved" : "");
      lv_obj_t* subLbl = lv_label_create(col);
      lv_label_set_text(subLbl, sub);
      lv_obj_set_style_text_font(subLbl, ui::Theme::fontLabel10(), 0);
      lv_obj_set_style_text_color(subLbl, lv_color_hex(ui::colors::kTextSecondary), 0);
      lv_obj_set_event_bubble(subLbl, true);

      lv_obj_t* badge = lv_label_create(row);
      lv_label_set_text(badge, isJoined ? "Joined"
                                        : (ap->saved ? "Connect" : (ap->encrypted ? "Key" : "Open")));
      lv_obj_set_style_text_font(badge, ui::Theme::fontLabel10(), 0);
      lv_obj_set_style_text_color(
          badge, lv_color_hex(isJoined ? 0x7FE3A0U : ui::colors::kOnContainer), 0);
      lv_obj_set_event_bubble(badge, true);
    }
  }

  static void onToggleWifi(bool on, void* ctx) {
    auto* self = static_cast<WifiScreen*>(ctx);
    if (self == nullptr || gWifiSvc == nullptr || self->mgr_ == nullptr) return;
    if (on && gBleSvc != nullptr && gBleSvc->isEnabled()) {
      gBleSvc->setEnabled(false);
      syncBleToShellState(*self->mgr_);
      self->mgr_->showToast("Paused Bluetooth for Wi-Fi", ui::ToastTone::Info, 1800);
    }
    gWifiSvc->setEnabled(on);
    self->mgr_->state().wifiOn = gWifiSvc->isEnabled();
    if (!on) {
      self->mgr_->state().wifiConnected = false;
      self->mgr_->state().wifiSsid[0] = '\0';
    }
    self->mgr_->refreshStatusBar();
    self->syncStatus();
    self->rebuildApList();
  }

  static void onToggleAutoConnect(bool on, void*) {
    if (gWifiSvc != nullptr) {
      gWifiSvc->setAutoConnect(on);
    }
  }

  static void onApRowClicked(lv_event_t* e) {
    auto* self = static_cast<WifiScreen*>(lv_event_get_user_data(e));
    lv_obj_t* target = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    if (self == nullptr || target == nullptr || gWifiSvc == nullptr) return;
    const size_t idx =
        static_cast<size_t>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(target)));
    const auto* ap = gWifiSvc->apAt(idx);
    if (ap == nullptr) return;

    if (!ap->encrypted) {
      self->closePasswordPrompt();
      gWifiSvc->connect(ap->ssid, "");
      self->syncStatus();
      return;
    }

    const char* savedPass = core::conn::findSavedPassword(gWifiSvc->config(), ap->ssid);
    if (savedPass != nullptr && gWifiSvc->state() != WifiState::Failed) {
      self->closePasswordPrompt();
      gWifiSvc->connect(ap->ssid, savedPass);
      self->syncStatus();
    } else {
      self->openPasswordPrompt(ap->ssid, savedPass);
    }
  }

  ui::ScreenManager* mgr_ = nullptr;
  lv_group_t* group_ = nullptr;
  ui::M3Switch* enSwitch_ = nullptr;
  lv_obj_t* scanHdrBtn_ = nullptr;
  lv_obj_t* stDot_ = nullptr;
  lv_obj_t* stMainLbl_ = nullptr;
  lv_obj_t* stSubLbl_ = nullptr;
  lv_obj_t* tcpCard_ = nullptr;
  lv_obj_t* tcpMcLbl_ = nullptr;
  lv_obj_t* tcpMtLbl_ = nullptr;
  lv_obj_t* connActRow_ = nullptr;
  lv_obj_t* passCard_ = nullptr;
  lv_obj_t* passTitleLbl_ = nullptr;
  lv_obj_t* passTa_ = nullptr;
  lv_obj_t* netHdr_ = nullptr;
  lv_obj_t* apCard_ = nullptr;

  char promptSsid_[core::conn::kSsidMaxLen]{};
  uint32_t lastRevision_ = 0;
  uint32_t lastCompRev_ = 0;
};

// ============================================================
// 2. BluetoothScreen (3-Profile Companion BLE + Opt-in HID + Nearby Scan)
//    MeshCore (Default, for meshGO!) | Meshtastic | Keyboard
// ============================================================

class BluetoothScreen final : public ui::IScreen {
 public:
  core::ScreenId id() const override { return core::ScreenId::BluetoothSettings; }
  const char* title() const override { return "Bluetooth"; }

  void onCreate(lv_obj_t* root, lv_group_t* group, ui::ScreenManager& mgr) override {
    mgr_ = &mgr;
    group_ = group;
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(root, 0, 0);

    const auto hdr = ui::createAppHeader(root, "Bluetooth", false, goBack, &mgr, group);

    hdrPill_ = lv_obj_create(hdr.rightSlot);
    clearChrome(hdrPill_);
    lv_obj_set_size(hdrPill_, LV_SIZE_CONTENT, 20);
    lv_obj_set_style_radius(hdrPill_, 10, 0);
    lv_obj_set_style_bg_opa(hdrPill_, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_left(hdrPill_, 7, 0);
    lv_obj_set_style_pad_right(hdrPill_, 7, 0);
    lv_obj_set_flex_flow(hdrPill_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hdrPill_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    hdrPillLbl_ = lv_label_create(hdrPill_);
    lv_obj_set_style_text_font(hdrPillLbl_, ui::Theme::fontLabel10(), 0);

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

    // Card 1: Master Bluetooth toggle + clear 3-profile selector (MeshCore | Meshtastic | Keyboard)
    lv_obj_t* ctrlCard = ui::createGroupedList(body, 300);

    ui::ListRowSpec enRow{};
    enRow.title = "Bluetooth";
    enRow.subtitle = "Off · saves battery";
    enRow.rightKind = ui::RowRightKind::Switch;
    enRow.switchState = (gBleSvc != nullptr && gBleSvc->isEnabled());
    enRow.showTopDivider = false;
    enRow.onToggle = onToggleBle;
    enRow.ctx = this;
    const auto enParts = ui::addListRow(ctrlCard, enRow, group);
    enSwitch_ = enParts.toggle;
    enSubLbl_ = enParts.subtitleLabel;

    lv_obj_t* div = lv_obj_create(ctrlCard);
    clearChrome(div);
    lv_obj_set_size(div, LV_PCT(100), 1);
    lv_obj_set_style_bg_color(div, lv_color_hex(ui::colors::kDivider), 0);
    lv_obj_set_style_bg_opa(div, LV_OPA_COVER, 0);

    lv_obj_t* modeRow = lv_obj_create(ctrlCard);
    clearChrome(modeRow);
    lv_obj_set_size(modeRow, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_left(modeRow, 10, 0);
    lv_obj_set_style_pad_right(modeRow, 10, 0);
    lv_obj_set_style_pad_top(modeRow, 7, 0);
    lv_obj_set_style_pad_bottom(modeRow, 8, 0);
    lv_obj_set_flex_flow(modeRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(modeRow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    lv_obj_t* modeLbl = lv_label_create(modeRow);
    lv_label_set_text(modeLbl, "Profile");
    lv_obj_set_style_text_font(modeLbl, ui::Theme::fontSecondary11(), 0);
    lv_obj_set_style_text_color(modeLbl, lv_color_hex(ui::colors::kTextSecondary), 0);

    static constexpr ui::SegmentedOption kProfileOpts[4] = {
        {"MC"},
        {"MT"},
        {"KB"},
        {"RNode"},
    };
    const size_t initProfile = gBleSvc != nullptr ? static_cast<size_t>(gBleSvc->profile()) : 0U;
    profileSeg_.create(modeRow, kProfileOpts, 4, initProfile, false, onProfileSelected, this,
                       group);

    // Card 2A: Companion App Card (MeshCore / Meshtastic — NO keyboard forwarding!)
    compPanel_ = lv_obj_create(body);
    clearChrome(compPanel_);
    lv_obj_set_width(compPanel_, 300);
    lv_obj_set_height(compPanel_, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(compPanel_, 12, 0);
    lv_obj_set_style_bg_color(compPanel_, lv_color_hex(ui::colors::kGroup), 0);
    lv_obj_set_style_bg_opa(compPanel_, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(compPanel_, 9, 0);
    lv_obj_set_flex_flow(compPanel_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(compPanel_, 5, 0);

    lv_obj_t* compHdrRow = lv_obj_create(compPanel_);
    clearChrome(compHdrRow);
    lv_obj_set_size(compHdrRow, LV_PCT(100), 16);
    lv_obj_set_flex_flow(compHdrRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(compHdrRow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    compTitleLbl_ = lv_label_create(compHdrRow);
    lv_obj_set_style_text_font(compTitleLbl_, ui::Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(compTitleLbl_, lv_color_hex(ui::colors::kTextPrimary), 0);

    compNameLbl_ = lv_label_create(compHdrRow);
    lv_obj_set_style_text_font(compNameLbl_, ui::Theme::fontMono12(), 0);
    lv_obj_set_style_text_color(compNameLbl_, lv_color_hex(ui::colors::kOnContainer), 0);

    compSubLbl_ = lv_label_create(compPanel_);
    lv_label_set_long_mode(compSubLbl_, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(compSubLbl_, LV_PCT(100));
    lv_obj_set_style_text_font(compSubLbl_, ui::Theme::fontSecondary11(), 0);
    lv_obj_set_style_text_color(compSubLbl_, lv_color_hex(ui::colors::kTextSecondary), 0);

    lv_obj_t* compFoot = lv_obj_create(compPanel_);
    clearChrome(compFoot);
    lv_obj_set_size(compFoot, LV_PCT(100), 24);
    lv_obj_set_flex_flow(compFoot, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(compFoot, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    compStatsLbl_ = lv_label_create(compFoot);
    lv_label_set_long_mode(compStatsLbl_, LV_LABEL_LONG_DOT);
    lv_obj_set_flex_grow(compStatsLbl_, 1);
    lv_obj_set_style_text_font(compStatsLbl_, ui::Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(compStatsLbl_, lv_color_hex(ui::colors::kTextMuted), 0);

    lv_obj_t* compBtns = lv_obj_create(compFoot);
    clearChrome(compBtns);
    lv_obj_set_size(compBtns, LV_SIZE_CONTENT, 24);
    lv_obj_set_flex_flow(compBtns, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(compBtns, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(compBtns, 5, 0);

    compDiscBtn_ = makeMiniPill(
        compBtns, "Disconnect", ui::colors::kTile, ui::colors::kTextPrimary,
        [](lv_event_t* e) {
          auto* self = static_cast<BluetoothScreen*>(lv_event_get_user_data(e));
          if (gBleSvc != nullptr) {
            gBleSvc->disconnectClient();
            syncBleToShellState(*self->mgr_);
            self->mgr_->showToast("Disconnected BLE client", ui::ToastTone::Info, 1600);
            self->syncState(false);
          }
        },
        this, group);

    compUnpairBtn_ = makeMiniPill(
        compBtns, "Unpair", 0x3B1A24U, 0xFF90ACU,
        [](lv_event_t* e) {
          auto* self = static_cast<BluetoothScreen*>(lv_event_get_user_data(e));
          if (gBleSvc != nullptr) {
            const auto err = gBleSvc->clearBonds();
            syncBleToShellState(*self->mgr_);
            if (err == core::Error::Ok) {
              self->mgr_->showToast("All pairings cleared", ui::ToastTone::Info, 1800);
            } else {
              self->mgr_->showToast("Unpair failed", ui::ToastTone::Warn, 1800);
            }
            self->syncState(false);
          }
        },
        this, group);

    // Card 2B: Opt-in Wireless Keyboard Card (shown ONLY when Profile == Keyboard)
    hidPanel_ = lv_obj_create(body);
    clearChrome(hidPanel_);
    lv_obj_set_width(hidPanel_, 300);
    lv_obj_set_height(hidPanel_, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(hidPanel_, 12, 0);
    lv_obj_set_style_bg_color(hidPanel_, lv_color_hex(ui::colors::kGroup), 0);
    lv_obj_set_style_bg_opa(hidPanel_, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(hidPanel_, 9, 0);
    lv_obj_set_flex_flow(hidPanel_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(hidPanel_, 6, 0);

    lv_obj_t* hidHdrRow = lv_obj_create(hidPanel_);
    clearChrome(hidHdrRow);
    lv_obj_set_size(hidHdrRow, LV_PCT(100), 16);
    lv_obj_set_flex_flow(hidHdrRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hidHdrRow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    lv_obj_t* hidTitle = lv_label_create(hidHdrRow);
    lv_label_set_text(hidTitle, "Wireless Keyboard (HID)");
    lv_obj_set_style_text_font(hidTitle, ui::Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(hidTitle, lv_color_hex(ui::colors::kTextPrimary), 0);

    hidAddrLbl_ = lv_label_create(hidHdrRow);
    lv_obj_set_style_text_font(hidAddrLbl_, ui::Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(hidAddrLbl_, lv_color_hex(ui::colors::kOnContainer), 0);

    hidSubLbl_ = lv_label_create(hidPanel_);
    lv_label_set_long_mode(hidSubLbl_, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(hidSubLbl_, LV_PCT(100));
    lv_obj_set_style_text_font(hidSubLbl_, ui::Theme::fontSecondary11(), 0);
    lv_obj_set_style_text_color(hidSubLbl_, lv_color_hex(ui::colors::kTextSecondary), 0);

    lv_obj_t* hidBtns = lv_obj_create(hidPanel_);
    clearChrome(hidBtns);
    lv_obj_set_size(hidBtns, LV_PCT(100), 26);
    lv_obj_set_flex_flow(hidBtns, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hidBtns, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(hidBtns, 6, 0);

    typeBtn_ = lv_button_create(hidBtns);
    clearChrome(typeBtn_);
    lv_obj_set_height(typeBtn_, 26);
    lv_obj_set_flex_grow(typeBtn_, 1);
    lv_obj_set_style_radius(typeBtn_, 13, 0);
    lv_obj_set_style_bg_opa(typeBtn_, LV_OPA_COVER, 0);
    lv_obj_set_flex_flow(typeBtn_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(typeBtn_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_add_style(typeBtn_, ui::Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
    lv_obj_add_style(typeBtn_, ui::Theme::pressedStyle(), LV_STATE_PRESSED);
    typeBtnLbl_ = lv_label_create(typeBtn_);
    lv_obj_set_style_text_font(typeBtnLbl_, ui::Theme::fontBody12(), 0);
    lv_obj_set_event_bubble(typeBtnLbl_, true);
    lv_obj_add_event_cb(
        typeBtn_,
        [](lv_event_t* e) {
          static_cast<BluetoothScreen*>(lv_event_get_user_data(e))->toggleTypingCapture();
        },
        LV_EVENT_CLICKED, this);
    if (group != nullptr) {
      lv_group_add_obj(group, typeBtn_);
    }

    hidUnpairBtn_ = makeMiniPill(
        hidBtns, "Unpair", 0x3B1A24U, 0xFF90ACU,
        [](lv_event_t* e) {
          auto* self = static_cast<BluetoothScreen*>(lv_event_get_user_data(e));
          if (gBleSvc != nullptr) {
            self->typingCapture_ = false;
            const auto err = gBleSvc->clearBonds();
            syncBleToShellState(*self->mgr_);
            if (err == core::Error::Ok) {
              self->mgr_->showToast("All pairings cleared", ui::ToastTone::Info, 1800);
            } else {
              self->mgr_->showToast("Unpair failed", ui::ToastTone::Warn, 1800);
            }
            self->syncState(false);
          }
        },
        this, group);

    echoBox_ = lv_obj_create(hidPanel_);
    clearChrome(echoBox_);
    lv_obj_set_width(echoBox_, LV_PCT(100));
    lv_obj_set_height(echoBox_, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(echoBox_, 8, 0);
    lv_obj_set_style_bg_color(echoBox_, lv_color_hex(ui::colors::kTile), 0);
    lv_obj_set_style_bg_opa(echoBox_, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(echoBox_, 7, 0);
    lv_obj_set_flex_flow(echoBox_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(echoBox_, 3, 0);
    lv_obj_set_hidden(echoBox_, true);

    echoHintLbl_ = lv_label_create(echoBox_);
    lv_obj_set_style_text_font(echoHintLbl_, ui::Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(echoHintLbl_, lv_color_hex(ui::colors::kTextSecondary), 0);

    echoTextLbl_ = lv_label_create(echoBox_);
    lv_label_set_long_mode(echoTextLbl_, LV_LABEL_LONG_CLIP);
    lv_obj_set_width(echoTextLbl_, LV_PCT(100));
    lv_obj_set_style_text_font(echoTextLbl_, ui::Theme::fontMono12(), 0);
    lv_obj_set_style_text_color(echoTextLbl_, lv_color_hex(ui::colors::kOnContainer), 0);

    // Nearby Devices section (visible on all profiles when Bluetooth is ON)
    scanPanel_ = lv_obj_create(body);
    clearChrome(scanPanel_);
    lv_obj_set_width(scanPanel_, 300);
    lv_obj_set_height(scanPanel_, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(scanPanel_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(scanPanel_, 5, 0);

    lv_obj_t* scanBar = lv_obj_create(scanPanel_);
    clearChrome(scanBar);
    lv_obj_set_size(scanBar, 300, 24);
    lv_obj_set_flex_flow(scanBar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(scanBar, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    scanHintLbl_ = lv_label_create(scanBar);
    lv_label_set_text(scanHintLbl_, "Nearby devices");
    lv_obj_set_style_text_font(scanHintLbl_, ui::Theme::fontSecondary11(), 0);
    lv_obj_set_style_text_color(scanHintLbl_, lv_color_hex(ui::colors::kTextSecondary), 0);

    scanBtn_ = makeMiniPill(
        scanBar, "Scan [S]", ui::colors::kContainer, ui::colors::kOnContainer,
        [](lv_event_t* e) {
          static_cast<BluetoothScreen*>(lv_event_get_user_data(e))->triggerScan();
        },
        this, group);

    devCard_ = ui::createGroupedList(scanPanel_, 300);

    syncState(true);
  }

  void onShow(ui::ScreenManager&) override { syncState(true); }

  void onHide(ui::ScreenManager&) override { typingCapture_ = false; }

  bool onCaptureRawKey(uint8_t ascii, ui::ScreenManager& mgr) override {
    if (!typingCapture_ || gBleSvc == nullptr || !gBleSvc->isHidConnected()) {
      return false;
    }
    if (ascii == 0x1B) {
      typingCapture_ = false;
      mgr.showToast("Stopped wireless typing", ui::ToastTone::Info, 1400);
      syncState(false);
      return true;
    }
    gBleSvc->sendAsciiKey(ascii);
    syncHidUi();
    return true;
  }

  bool onTrackball(core::TrackballAction action, uint8_t steps, ui::ScreenManager&) override {
    if (!typingCapture_ || gBleSvc == nullptr || !gBleSvc->isHidConnected()) {
      return false;
    }
    if (action == core::TrackballAction::Hold) {
      typingCapture_ = false;
      syncState(false);
      return false;
    }
    const uint8_t reps = steps > 2 ? 2 : (steps == 0 ? 1 : steps);
    for (uint8_t i = 0; i < reps; ++i) {
      gBleSvc->sendTrackballAction(action);
    }
    syncHidUi();
    return true;
  }

  bool onShortcutKey(char ch, ui::ScreenManager&) override {
    if (ch == 's' || ch == 'S') {
      triggerScan();
      return true;
    }
    if ((ch == 't' || ch == 'T') && gBleSvc != nullptr &&
        gBleSvc->profile() == BleProfile::Keyboard) {
      toggleTypingCapture();
      return true;
    }
    return false;
  }

  void onTick(uint32_t nowMs, ui::ScreenManager&) override {
    if (gBleSvc == nullptr) return;
    const uint32_t rev = gBleSvc->revision();
    const uint32_t cRev = gCompSvc != nullptr ? gCompSvc->revision() : 0;
    if (rev != lastRevision_) {
      if (!gBleSvc->isHidConnected() && typingCapture_) {
        typingCapture_ = false;
      }
      const bool allowListRebuild =
          !gBleSvc->isScanning() || ((nowMs - lastListRebuildMs_) >= 450U);
      syncState(allowListRebuild);
      if (allowListRebuild) {
        lastListRebuildMs_ = nowMs;
      }
    } else if (cRev != lastCompRev_) {
      lastCompRev_ = cRev;
      syncCompanionUi();
    }
  }

 private:
  void triggerScan() {
    if (gBleSvc == nullptr || mgr_ == nullptr) return;
    if (!gBleSvc->isEnabled()) {
      if (gWifiSvc != nullptr && gWifiSvc->isEnabled()) {
        gWifiSvc->setEnabled(false);
        mgr_->state().wifiOn = false;
        mgr_->state().wifiConnected = false;
        mgr_->state().wifiSsid[0] = '\0';
      }
      const auto err = gBleSvc->setEnabled(true);
      if (err == core::Error::OutOfMemory) {
        mgr_->showToast("Not enough free RAM for BLE", ui::ToastTone::Warn, 2200);
        return;
      }
      syncBleToShellState(*mgr_);
      mgr_->refreshStatusBar();
    }
    gBleSvc->startScan(5000);
    syncState(true);
  }

  void toggleTypingCapture() {
    if (gBleSvc == nullptr || mgr_ == nullptr) return;
    if (!gBleSvc->isEnabled() || gBleSvc->profile() != BleProfile::Keyboard) {
      mgr_->showToast("Switch profile to Keyboard first", ui::ToastTone::Warn, 1800);
      return;
    }
    if (!gBleSvc->isHidConnected()) {
      mgr_->showToast("Pair 'OffGrid-KB' from phone/PC first", ui::ToastTone::Info, 2200);
      return;
    }
    typingCapture_ = !typingCapture_;
    if (typingCapture_) {
      gBleSvc->clearEcho();
      mgr_->showToast("Typing to host (Esc or Hold exits)", ui::ToastTone::Success, 2000);
    }
    syncHidUi();
  }

  void syncCompanionUi() {
    if (gBleSvc == nullptr || compTitleLbl_ == nullptr || compNameLbl_ == nullptr ||
        compSubLbl_ == nullptr || compStatsLbl_ == nullptr) {
      return;
    }
    const auto prof = gBleSvc->profile();
    const bool conn = gBleSvc->isClientConnected();
    const char* title = "Meshtastic Companion";
    if (prof == BleProfile::MeshCore) title = "MeshCore Companion";
    else if (prof == BleProfile::RNode) title = "Reticulum RNode";
    lv_label_set_text(compTitleLbl_, title);
    lv_label_set_text(compNameLbl_, gBleSvc->advertisedName());

    if (conn) {
      char sub[72];
      snprintf(sub, sizeof(sub), "Connected to %s · Ready",
               gBleSvc->peerAddress()[0] != '\0' ? gBleSvc->peerAddress() : "host");
      lv_label_set_text(compSubLbl_, sub);
      lv_obj_set_style_text_color(compSubLbl_, lv_color_hex(0x7FE3A0U), 0);
    } else if (prof == BleProfile::MeshCore) {
      char sub[96];
      snprintf(sub, sizeof(sub),
               "Open meshGO! or MeshCore app and connect to \"%s\" (BLE NUS).",
               gBleSvc->advertisedName());
      lv_label_set_text(compSubLbl_, sub);
      lv_obj_set_style_text_color(compSubLbl_, lv_color_hex(ui::colors::kTextSecondary), 0);
    } else if (prof == BleProfile::RNode) {
      char sub[104];
      snprintf(sub, sizeof(sub),
               "Pair \"%s\" in Android/Linux BT, then attach in Sideband or Reticulum.",
               gBleSvc->advertisedName());
      lv_label_set_text(compSubLbl_, sub);
      lv_obj_set_style_text_color(compSubLbl_, lv_color_hex(ui::colors::kTextSecondary), 0);
    } else {
      char sub[96];
      snprintf(sub, sizeof(sub),
               "Open Meshtastic app and connect to \"%s\" (BLE GATT).",
               gBleSvc->advertisedName());
      lv_label_set_text(compSubLbl_, sub);
      lv_obj_set_style_text_color(compSubLbl_, lv_color_hex(ui::colors::kTextSecondary), 0);
    }

    const size_t bonds = gBleSvc->bondedCount();
    if (compDiscBtn_ != nullptr) {
      lv_obj_set_hidden(compDiscBtn_, !conn);
    }
    if (compUnpairBtn_ != nullptr) {
      lv_obj_set_hidden(compUnpairBtn_, bonds == 0);
      lv_obj_t* lbl = lv_obj_get_child(compUnpairBtn_, 0);
      if (lbl != nullptr && bonds > 0) {
        char btxt[20];
        snprintf(btxt, sizeof(btxt), "Unpair (%u)", static_cast<unsigned>(bonds));
        lv_label_set_text(lbl, btxt);
      }
    }

    char stats[48];
    if (gCompSvc != nullptr && (gCompSvc->rxCmdCount() > 0 || gCompSvc->txRespCount() > 0)) {
      snprintf(stats, sizeof(stats), "RX %lu cmds · TX %lu pkts",
               static_cast<unsigned long>(gCompSvc->rxCmdCount()),
               static_cast<unsigned long>(gCompSvc->txRespCount()));
    } else if (bonds == 0) {
      snprintf(stats, sizeof(stats), "No paired devices · Open BLE");
    } else {
      snprintf(stats, sizeof(stats), "%u paired device%s", static_cast<unsigned>(bonds),
               bonds == 1 ? "" : "s");
    }
    lv_label_set_text(compStatsLbl_, stats);
  }

  void syncHidUi() {
    if (gBleSvc == nullptr || hidSubLbl_ == nullptr || typeBtn_ == nullptr ||
        typeBtnLbl_ == nullptr || echoBox_ == nullptr) {
      return;
    }
    const bool conn = gBleSvc->isHidConnected();
    const size_t bonds = gBleSvc->bondedCount();
    if (hidUnpairBtn_ != nullptr) {
      lv_obj_set_hidden(hidUnpairBtn_, bonds == 0 && !conn);
      lv_obj_t* lbl = lv_obj_get_child(hidUnpairBtn_, 0);
      if (lbl != nullptr) {
        if (bonds > 0) {
          char btxt[20];
          snprintf(btxt, sizeof(btxt), "Unpair (%u)", static_cast<unsigned>(bonds));
          lv_label_set_text(lbl, btxt);
        } else {
          lv_label_set_text(lbl, "Disconnect");
        }
      }
    }
    if (hidAddrLbl_ != nullptr) {
      lv_label_set_text(hidAddrLbl_, gBleSvc->advertisedName());
    }
    if (conn) {
      char sub[64];
      snprintf(sub, sizeof(sub), "Connected to %s (tap Type to send keys)",
               gBleSvc->peerAddress()[0] != '\0' ? gBleSvc->peerAddress() : "paired device");
      lv_label_set_text(hidSubLbl_, sub);
      lv_obj_set_style_text_color(hidSubLbl_, lv_color_hex(0x7FE3A0U), 0);
    } else {
      lv_label_set_text(hidSubLbl_,
                        "Pair \"OffGrid-KB\" from your phone or PC to type wirelessly.");
      lv_obj_set_style_text_color(hidSubLbl_, lv_color_hex(ui::colors::kTextSecondary), 0);
    }

    if (typingCapture_ && conn) {
      lv_obj_set_style_bg_color(typeBtn_, lv_color_hex(ui::colors::kPrimary), 0);
      lv_obj_set_style_text_color(typeBtnLbl_, lv_color_hex(ui::colors::kOnPrimary), 0);
      lv_label_set_text(typeBtnLbl_, "Stop typing [Esc]");
      lv_obj_set_hidden(echoBox_, false);
      lv_obj_set_style_border_width(echoBox_, 1, 0);
      lv_obj_set_style_border_color(echoBox_, lv_color_hex(ui::colors::kPrimary), 0);
      char hbuf[48];
      snprintf(hbuf, sizeof(hbuf), "LIVE · Trackball=Arrows · %lu keys",
               static_cast<unsigned long>(gBleSvc->sentKeyCount()));
      lv_label_set_text(echoHintLbl_, hbuf);
      const char* echo = gBleSvc->hidEchoText();
      lv_label_set_text(echoTextLbl_, echo[0] != '\0' ? echo : "Start typing on keyboard...");
    } else {
      lv_obj_set_style_bg_color(typeBtn_,
                                lv_color_hex(conn ? ui::colors::kContainer : ui::colors::kTile), 0);
      lv_obj_set_style_text_color(
          typeBtnLbl_,
          lv_color_hex(conn ? ui::colors::kOnContainer : ui::colors::kTextSecondary), 0);
      lv_label_set_text(typeBtnLbl_, conn ? "Type on device [T]" : "Waiting to pair...");
      lv_obj_set_hidden(echoBox_, true);
    }
  }

  void syncState(bool rebuildScanList) {
    if (gBleSvc == nullptr) return;
    lastRevision_ = gBleSvc->revision();
    lastCompRev_ = gCompSvc != nullptr ? gCompSvc->revision() : 0;
    const bool en = gBleSvc->isEnabled();
    const bool conn = gBleSvc->isClientConnected();
    const auto prof = gBleSvc->profile();
    const bool isKb = (prof == BleProfile::Keyboard);

    if (enSwitch_ != nullptr) {
      enSwitch_->setChecked(en, false);
    }
    profileSeg_.setSelected(static_cast<size_t>(prof), false);

    if (enSubLbl_ != nullptr) {
      char sub[48];
      if (!en) {
        snprintf(sub, sizeof(sub), "Off · Profile: %s", bleProfileName(prof));
      } else if (conn) {
        snprintf(sub, sizeof(sub), "Connected · %s", gBleSvc->advertisedName());
      } else {
        snprintf(sub, sizeof(sub), "Discoverable as %s", gBleSvc->advertisedName());
      }
      lv_label_set_text(enSubLbl_, sub);
    }

    // Header badge
    if (hdrPill_ != nullptr && hdrPillLbl_ != nullptr) {
      uint32_t bg = ui::colors::kControlOff;
      uint32_t fg = ui::colors::kTextSecondary;
      const char* txt = "Off";
      if (en) {
        if (conn) {
          bg = 0x163B2DU;
          fg = 0x7AE7B7U;
          txt = "Connected";
        } else {
          bg = ui::colors::kContainer;
          fg = ui::colors::kOnContainer;
          txt = gBleSvc->isScanning() ? "Scanning" : bleProfileName(prof);
        }
      }
      lv_obj_set_style_bg_color(hdrPill_, lv_color_hex(bg), 0);
      lv_obj_set_style_text_color(hdrPillLbl_, lv_color_hex(fg), 0);
      lv_label_set_text(hdrPillLbl_, txt);
    }

    if (compPanel_ != nullptr) {
      lv_obj_set_hidden(compPanel_, !en || isKb);
    }
    if (hidPanel_ != nullptr) {
      lv_obj_set_hidden(hidPanel_, !en || !isKb);
    }
    if (scanPanel_ != nullptr) {
      lv_obj_set_hidden(scanPanel_, !en);
    }

    if (en) {
      if (isKb) {
        syncHidUi();
      } else {
        syncCompanionUi();
      }
      if (scanHintLbl_ != nullptr) {
        lv_label_set_text(scanHintLbl_,
                          gBleSvc->isScanning() ? "Scanning nearby..." : "Nearby devices");
      }
      if (rebuildScanList) {
        rebuildDevices();
      }
    }
  }

  void rebuildDevices() {
    if (devCard_ == nullptr || gBleSvc == nullptr || !gBleSvc->isEnabled()) return;
    lv_obj_clean(devCard_);

    const size_t n = gBleSvc->copyScanDevices(devices_, BleService::kMaxDevices);
    if (n == 0) {
      lv_obj_t* row = lv_obj_create(devCard_);
      clearChrome(row);
      lv_obj_set_size(row, LV_PCT(100), 36);
      lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
      lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
      lv_obj_t* lbl = lv_label_create(row);
      lv_label_set_text(lbl, gBleSvc->isScanning() ? "Scanning for BLE devices..."
                                                   : "Tap Scan [S] to find nearby devices");
      lv_obj_set_style_text_font(lbl, ui::Theme::fontSecondary11(), 0);
      lv_obj_set_style_text_color(lbl, lv_color_hex(ui::colors::kTextSecondary), 0);
      return;
    }

    for (size_t i = 0; i < n; ++i) {
      if (i > 0) {
        lv_obj_t* div = lv_obj_create(devCard_);
        clearChrome(div);
        lv_obj_set_size(div, LV_PCT(100), 1);
        lv_obj_set_style_bg_color(div, lv_color_hex(ui::colors::kDivider), 0);
        lv_obj_set_style_bg_opa(div, LV_OPA_COVER, 0);
      }
      const auto& d = devices_[i];
      lv_obj_t* row = lv_obj_create(devCard_);
      clearChrome(row);
      lv_obj_set_size(row, LV_PCT(100), 38);
      lv_obj_set_style_pad_left(row, 10, 0);
      lv_obj_set_style_pad_right(row, 10, 0);
      lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
      lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
      lv_obj_set_style_pad_column(row, 8, 0);

      lv_obj_t* col = lv_obj_create(row);
      clearChrome(col);
      lv_obj_set_height(col, LV_SIZE_CONTENT);
      lv_obj_set_flex_grow(col, 1);
      lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
      lv_obj_set_style_pad_row(col, 1, 0);

      lv_obj_t* nameLbl = lv_label_create(col);
      lv_label_set_text(nameLbl, d.hasName ? d.name : "Unnamed BLE");
      lv_label_set_long_mode(nameLbl, LV_LABEL_LONG_DOT);
      lv_obj_set_width(nameLbl, LV_PCT(100));
      lv_obj_set_style_text_font(nameLbl, ui::Theme::fontBody12(), 0);
      lv_obj_set_style_text_color(
          nameLbl,
          lv_color_hex(d.hasName ? ui::colors::kTextPrimary : ui::colors::kTextSecondary), 0);

      lv_obj_t* addrLbl = lv_label_create(col);
      lv_label_set_text(addrLbl, d.addr);
      lv_obj_set_style_text_font(addrLbl, ui::Theme::fontLabel10(), 0);
      lv_obj_set_style_text_color(addrLbl, lv_color_hex(ui::colors::kTextMuted), 0);

      char rssiBuf[14];
      snprintf(rssiBuf, sizeof(rssiBuf), "%d dBm", static_cast<int>(d.rssi));
      lv_obj_t* rssiLbl = lv_label_create(row);
      lv_label_set_text(rssiLbl, rssiBuf);
      lv_obj_set_style_text_font(rssiLbl, ui::Theme::fontMono12(), 0);
      lv_obj_set_style_text_color(rssiLbl, lv_color_hex(ui::colors::kOnContainer), 0);
    }
  }

  static void onToggleBle(bool on, void* ctx) {
    auto* self = static_cast<BluetoothScreen*>(ctx);
    if (self == nullptr || gBleSvc == nullptr || self->mgr_ == nullptr) return;
    if (on && gWifiSvc != nullptr && gWifiSvc->isEnabled()) {
      gWifiSvc->setEnabled(false);
      self->mgr_->state().wifiOn = false;
      self->mgr_->state().wifiConnected = false;
      self->mgr_->state().wifiSsid[0] = '\0';
      self->mgr_->showToast("Paused Wi-Fi for Bluetooth", ui::ToastTone::Info, 1800);
    }
    const auto err = gBleSvc->setEnabled(on);
    if (err == core::Error::OutOfMemory) {
      self->mgr_->showToast("Not enough free RAM for BLE", ui::ToastTone::Warn, 2200);
    } else if (err != core::Error::Ok) {
      self->mgr_->showToast("Bluetooth start failed", ui::ToastTone::Alert, 1800);
    }
    self->typingCapture_ = false;
    syncBleToShellState(*self->mgr_);
    self->mgr_->refreshStatusBar();
    self->syncState(true);
  }

  static void onProfileSelected(int32_t idx, void* ctx) {
    auto* self = static_cast<BluetoothScreen*>(ctx);
    if (self == nullptr || gBleSvc == nullptr || self->mgr_ == nullptr) return;
    BleProfile next = BleProfile::MeshCore;
    if (idx == 1) next = BleProfile::Meshtastic;
    else if (idx == 2) next = BleProfile::Keyboard;
    else if (idx == 3) next = BleProfile::RNode;

    self->typingCapture_ = false;
    const auto err = gBleSvc->setProfile(next);
    if (err == core::Error::OutOfMemory) {
      self->mgr_->showToast("Not enough free RAM for BLE", ui::ToastTone::Warn, 2200);
    } else {
      char msg[44];
      snprintf(msg, sizeof(msg), "Bluetooth: %s (%s)", bleProfileName(next),
               gBleSvc->advertisedName());
      self->mgr_->showToast(msg, ui::ToastTone::Info, 1800);
    }
    syncBleToShellState(*self->mgr_);
    self->mgr_->refreshStatusBar();
    self->syncState(true);
  }

  ui::ScreenManager* mgr_ = nullptr;
  lv_group_t* group_ = nullptr;
  lv_obj_t* hdrPill_ = nullptr;
  lv_obj_t* hdrPillLbl_ = nullptr;
  ui::M3Switch* enSwitch_ = nullptr;
  lv_obj_t* enSubLbl_ = nullptr;
  ui::SegmentedControl profileSeg_{};

  lv_obj_t* compPanel_ = nullptr;
  lv_obj_t* compTitleLbl_ = nullptr;
  lv_obj_t* compNameLbl_ = nullptr;
  lv_obj_t* compSubLbl_ = nullptr;
  lv_obj_t* compStatsLbl_ = nullptr;
  lv_obj_t* compDiscBtn_ = nullptr;
  lv_obj_t* compUnpairBtn_ = nullptr;

  lv_obj_t* hidPanel_ = nullptr;
  lv_obj_t* hidAddrLbl_ = nullptr;
  lv_obj_t* hidSubLbl_ = nullptr;
  lv_obj_t* typeBtn_ = nullptr;
  lv_obj_t* typeBtnLbl_ = nullptr;
  lv_obj_t* hidUnpairBtn_ = nullptr;
  lv_obj_t* echoBox_ = nullptr;
  lv_obj_t* echoHintLbl_ = nullptr;
  lv_obj_t* echoTextLbl_ = nullptr;

  lv_obj_t* scanPanel_ = nullptr;
  lv_obj_t* scanBtn_ = nullptr;
  lv_obj_t* scanHintLbl_ = nullptr;
  lv_obj_t* devCard_ = nullptr;

  BleScanEntry devices_[BleService::kMaxDevices]{};
  bool typingCapture_ = false;
  uint32_t lastRevision_ = 0;
  uint32_t lastCompRev_ = 0;
  uint32_t lastListRebuildMs_ = 0;
};

}  // namespace

void registerConnectivityScreens(ui::ScreenManager& mgr,
                                 WifiService& wifi,
                                 BleService& ble,
                                 CompanionBridge& companion) {
  gWifiSvc = &wifi;
  gBleSvc = &ble;
  gCompSvc = &companion;
  mgr.registerScreen(core::ScreenId::WifiSettings,
                     []() -> ui::IScreen* { return new WifiScreen(); });
  mgr.registerScreen(core::ScreenId::BluetoothSettings,
                     []() -> ui::IScreen* { return new BluetoothScreen(); });
}

}  // namespace lily::conn
#endif
