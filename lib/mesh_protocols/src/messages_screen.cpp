#if !defined(LILYOS_HEADLESS)
#include "lily/mesh/mesh_screens.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include "lily/core/radio_regions.hpp"
#include "lily/ui/components.hpp"
#include "lily/ui/icons.hpp"
#include "lily/ui/theme.hpp"

namespace lily::mesh {

namespace {

using namespace lily::ui;

bool gShowChannelsTab = true;

// Theme-independent geometry/flex styles shared across Direct/Channel rows to avoid
// thousands of per-widget inline style allocations when switching tabs on ESP32-S3.
bool gRowStylesInited = false;
lv_style_t gPeerRowStyle;
lv_style_t gPeerColStyle;
lv_style_t gPeerLineStyle;
lv_style_t gPeerAvStyle;

void ensureRowStyles() {
  if (gRowStylesInited) return;
  gRowStylesInited = true;

  lv_style_init(&gPeerRowStyle);
  lv_style_set_bg_opa(&gPeerRowStyle, LV_OPA_TRANSP);
  lv_style_set_border_width(&gPeerRowStyle, 0);
  lv_style_set_radius(&gPeerRowStyle, 12);
  lv_style_set_pad_top(&gPeerRowStyle, 0);
  lv_style_set_pad_bottom(&gPeerRowStyle, 0);
  lv_style_set_pad_left(&gPeerRowStyle, 6);
  lv_style_set_pad_right(&gPeerRowStyle, 8);
  lv_style_set_margin_left(&gPeerRowStyle, 6);
  lv_style_set_margin_right(&gPeerRowStyle, 6);
  lv_style_set_width(&gPeerRowStyle, layout::kScreenW - 12);
  lv_style_set_height(&gPeerRowStyle, 44);
  lv_style_set_layout(&gPeerRowStyle, LV_LAYOUT_FLEX);
  lv_style_set_flex_flow(&gPeerRowStyle, LV_FLEX_FLOW_ROW);
  lv_style_set_flex_main_place(&gPeerRowStyle, LV_FLEX_ALIGN_START);
  lv_style_set_flex_cross_place(&gPeerRowStyle, LV_FLEX_ALIGN_CENTER);
  lv_style_set_flex_track_place(&gPeerRowStyle, LV_FLEX_ALIGN_CENTER);
  lv_style_set_pad_column(&gPeerRowStyle, 9);

  lv_style_init(&gPeerColStyle);
  lv_style_set_bg_opa(&gPeerColStyle, LV_OPA_TRANSP);
  lv_style_set_border_width(&gPeerColStyle, 0);
  lv_style_set_pad_all(&gPeerColStyle, 0);
  lv_style_set_radius(&gPeerColStyle, 0);
  lv_style_set_flex_grow(&gPeerColStyle, 1);
  lv_style_set_height(&gPeerColStyle, LV_SIZE_CONTENT);
  lv_style_set_layout(&gPeerColStyle, LV_LAYOUT_FLEX);
  lv_style_set_flex_flow(&gPeerColStyle, LV_FLEX_FLOW_COLUMN);
  lv_style_set_pad_row(&gPeerColStyle, 1);

  lv_style_init(&gPeerLineStyle);
  lv_style_set_bg_opa(&gPeerLineStyle, LV_OPA_TRANSP);
  lv_style_set_border_width(&gPeerLineStyle, 0);
  lv_style_set_pad_all(&gPeerLineStyle, 0);
  lv_style_set_radius(&gPeerLineStyle, 0);
  lv_style_set_width(&gPeerLineStyle, LV_PCT(100));
  lv_style_set_height(&gPeerLineStyle, LV_SIZE_CONTENT);
  lv_style_set_layout(&gPeerLineStyle, LV_LAYOUT_FLEX);
  lv_style_set_flex_flow(&gPeerLineStyle, LV_FLEX_FLOW_ROW);
  lv_style_set_flex_main_place(&gPeerLineStyle, LV_FLEX_ALIGN_SPACE_BETWEEN);
  lv_style_set_flex_cross_place(&gPeerLineStyle, LV_FLEX_ALIGN_CENTER);
  lv_style_set_flex_track_place(&gPeerLineStyle, LV_FLEX_ALIGN_CENTER);
  lv_style_set_pad_column(&gPeerLineStyle, 6);

  lv_style_init(&gPeerAvStyle);
  lv_style_set_border_width(&gPeerAvStyle, 0);
  lv_style_set_pad_all(&gPeerAvStyle, 0);
  lv_style_set_width(&gPeerAvStyle, 30);
  lv_style_set_height(&gPeerAvStyle, 30);
  lv_style_set_radius(&gPeerAvStyle, 10);
  lv_style_set_bg_opa(&gPeerAvStyle, LV_OPA_COVER);
}

void clearChrome(lv_obj_t* obj) {
  lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(obj, 0, 0);
  lv_obj_set_style_pad_all(obj, 0, 0);
  lv_obj_set_style_radius(obj, 0, 0);
  lv_obj_set_scrollable(obj, false);
}

void goBack(void* ctx) {
  static_cast<ScreenManager*>(ctx)->pop();
}

colors::IconHue peerHueForId(uint32_t nodeId) {
  static constexpr colors::IconHue kHues[4] = {
      colors::kHueMessages,
      colors::kHueSound,
      colors::kHueGps,
      colors::kHueKeyboard,
  };
  return kHues[nodeId & 3U];
}

class MessagesScreen final : public IScreen {
 public:
  MessagesScreen(MeshService& mesh, radio::RadioService& radio) : mesh_(mesh), radio_(radio) {}

  core::ScreenId id() const override { return core::ScreenId::Messages; }
  const char* title() const override { return "Messages"; }

  void onCreate(lv_obj_t* root, lv_group_t* group, ScreenManager& mgr) override {
    mgr_ = &mgr;
    group_ = group;

    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(root, 0, 0);
    lv_obj_set_style_pad_row(root, 0, 0);

    // Header: Back + "Messages" + [Direct | Channels] segmented control
    AppHeaderParts hdr = createAppHeader(root, "Messages", false, goBack, &mgr, group);
    lv_obj_set_style_text_font(hdr.titleLabel, Theme::fontHeader20(), 0);

    static constexpr SegmentedOption kTabs[2] = {{"Direct"}, {"Channels"}};
    tabs_.create(hdr.rightSlot, kTabs, 2, gShowChannelsTab ? 1U : 0U, true, onTabChange, this,
                 group);

    // Sub-bar: 1-tap Network Switcher pill (Meshtastic <-> MeshCore) + Announce [A] pill
    lv_obj_t* subBar = lv_obj_create(root);
    clearChrome(subBar);
    lv_obj_set_size(subBar, layout::kScreenW, 24);
    lv_obj_set_style_pad_left(subBar, 10, 0);
    lv_obj_set_style_pad_right(subBar, 10, 0);
    lv_obj_set_flex_flow(subBar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(subBar, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(subBar, 6, 0);

    lv_obj_t* protoBtn = lv_button_create(subBar);
    clearChrome(protoBtn);
    lv_obj_set_size(protoBtn, LV_SIZE_CONTENT, 20);
    lv_obj_set_style_radius(protoBtn, 10, 0);
    lv_obj_set_style_bg_color(protoBtn, lv_color_hex(colors::kTile), 0);
    lv_obj_set_style_bg_opa(protoBtn, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(protoBtn, lv_color_hex(colors::kPrimary), 0);
    lv_obj_set_style_border_width(protoBtn, 1, 0);
    lv_obj_set_style_pad_left(protoBtn, 8, 0);
    lv_obj_set_style_pad_right(protoBtn, 8, 0);
    lv_obj_set_style_outline_color(protoBtn, lv_color_hex(colors::kWhite), LV_STATE_FOCUS_KEY);
    lv_obj_set_style_outline_width(protoBtn, 2, LV_STATE_FOCUS_KEY);
    lv_obj_set_style_outline_pad(protoBtn, 1, LV_STATE_FOCUS_KEY);
    lv_obj_add_event_cb(
        protoBtn,
        [](lv_event_t* e) {
          static_cast<MessagesScreen*>(lv_event_get_user_data(e))->toggleNetworkProfile();
        },
        LV_EVENT_CLICKED, this);

    protoLbl_ = lv_label_create(protoBtn);
    lv_obj_set_style_text_font(protoLbl_, Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(protoLbl_, lv_color_hex(colors::kOnContainer), 0);
    lv_obj_center(protoLbl_);
    lv_obj_set_event_bubble(protoLbl_, true);
    lv_group_add_obj(group, protoBtn);

    lv_obj_t* annBtn = lv_button_create(subBar);
    clearChrome(annBtn);
    lv_obj_set_size(annBtn, LV_SIZE_CONTENT, 20);
    lv_obj_set_style_radius(annBtn, 10, 0);
    lv_obj_set_style_bg_color(annBtn, lv_color_hex(colors::kContainer), 0);
    lv_obj_set_style_bg_opa(annBtn, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_left(annBtn, 8, 0);
    lv_obj_set_style_pad_right(annBtn, 8, 0);
    lv_obj_set_style_outline_color(annBtn, lv_color_hex(colors::kPrimary), LV_STATE_FOCUS_KEY);
    lv_obj_set_style_outline_width(annBtn, 2, LV_STATE_FOCUS_KEY);
    lv_obj_set_style_outline_pad(annBtn, 1, LV_STATE_FOCUS_KEY);
    lv_obj_add_event_cb(
        annBtn,
        [](lv_event_t* e) {
          static_cast<MessagesScreen*>(lv_event_get_user_data(e))->triggerAnnounce();
        },
        LV_EVENT_CLICKED, this);

    lv_obj_t* annLbl = lv_label_create(annBtn);
    lv_label_set_text(annLbl, "Announce [A]");
    lv_obj_set_style_text_font(annLbl, Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(annLbl, lv_color_hex(colors::kOnContainer), 0);
    lv_obj_center(annLbl);
    lv_obj_set_event_bubble(annLbl, true);
    lv_group_add_obj(group, annBtn);

    // Scrollable thread list
    listBox_ = lv_obj_create(root);
    clearChrome(listBox_);
    lv_obj_set_size(listBox_, layout::kScreenW, layout::kScreenH - layout::kStatusBarH - 58);
    lv_obj_set_scrollable(listBox_, true);
    lv_obj_set_scroll_dir(listBox_, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(listBox_, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_pad_top(listBox_, 2, 0);
    lv_obj_set_style_pad_bottom(listBox_, 54, 0);
    lv_obj_set_flex_flow(listBox_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(listBox_, 2, 0);

    // Floating [C] FAB -> Join Channel / Discover
    lv_obj_t* fab = createFabButton(root, &lily_icon_edit, "C", onFabClick, this, group);
    lv_obj_set_floating(fab, true);
    lv_obj_align(fab, LV_ALIGN_BOTTOM_RIGHT, -10, -8);

    ensureRowStyles();
    directLimit_ = kInitialDirectRows;
    rebuild();
  }

  void onShow(ScreenManager& mgr) override {
    (void)mgr;
    mesh_.syncDefaultMeshtasticChannel();
    if (lastRev_ != mesh_.revision()) {
      directLimit_ = kInitialDirectRows;
      rebuild();
    }
  }

  void onTick(uint32_t nowMs, ScreenManager& mgr) override {
    (void)mgr;
    lastTickMs_ = nowMs;
    if (mesh_.revision() != lastRev_) {
      if (listBox_ != nullptr && lv_obj_is_scrolling(listBox_)) {
        return;
      }
      const uint16_t curUnread = mesh_.totalUnreadCount();
      const uint32_t minIntervalMs = gShowChannelsTab ? 3000U : 5000U;
      // Always throttle background RF header churn (prevents CPU livelock on busy meshes)
      // while refreshing immediately whenever an actual unread message arrives.
      if (curUnread != lastUnread_ || (nowMs - lastRebuildMs_) >= minIntervalMs) {
        lastUnread_ = curUnread;
        lastRebuildMs_ = nowMs;
        rebuild();
      }
    }
  }

  bool onShortcutKey(char ch, ScreenManager& mgr) override {
    if (ch == 'c' || ch == 'C') {
      mgr.push(core::ScreenId::JoinChannel);
      return true;
    }
    if (ch == 'a' || ch == 'A') {
      triggerAnnounce();
      return true;
    }
    if (ch == 'f' || ch == 'F') {
      if (!gShowChannelsTab) {
        toggleFocusedPeerPin();
        return true;
      }
    }
    if (ch == 'i' || ch == 'I') {
      mgr.push(core::ScreenId::NodeIdentity);
      return true;
    }
    if (ch == 'm' || ch == 'M') {
      toggleNetworkProfile();
      return true;
    }
    if (ch == '1') {
      tabs_.setSelected(0, true);
      return true;
    }
    if (ch == '2') {
      tabs_.setSelected(1, true);
      return true;
    }
    return false;
  }

 private:
  void toggleNetworkProfile() {
    uint8_t next = 1U;  // Meshtastic -> MeshCore -> Reticulum -> Meshtastic
    if (mesh_.activeProtocol() == core::MeshProtocol::MeshCore) {
      next = 3U;
    } else if (mesh_.activeProtocol() == core::MeshProtocol::Reticulum) {
      next = 0U;
    }
    if (mgr_ != nullptr && mgr_->hooks().onRadioProfileSwitched != nullptr) {
      mgr_->hooks().onRadioProfileSwitched(next, mgr_->hooks().radioCtx);
    } else {
      const auto p = (next == 1U) ? core::RadioProfile::MeshCore
                                  : ((next == 3U) ? core::RadioProfile::Reticulum
                                                  : core::RadioProfile::Meshtastic);
      radio_.switchProfile(p);
      mesh_.syncDefaultMeshtasticChannel();
    }
    if (next == 3U) {
      gShowChannelsTab = false;
      tabs_.setSelected(1, false);
    }
    rebuild();
  }

  void triggerAnnounce() {
    const core::Error err = mesh_.sendAnnounce();
    if (err == core::Error::Blocked) {
      mgr_->showToast("Listen only: TX blocked", ToastTone::Warn);
    } else if (err == core::Error::NotInitialized) {
      mgr_->showToast("LoRa radio is off", ToastTone::Warn);
    } else if (err == core::Error::BusBusy) {
      mgr_->showToast("Radio busy, retry", ToastTone::Info);
    } else if (err != core::Error::Ok) {
      mgr_->showToast("Announce failed", ToastTone::Warn);
    } else {
      const char* msg = "NodeInfo broadcast sent";
      if (mesh_.activeProtocol() == core::MeshProtocol::MeshCore) {
        msg = "MeshCore ADVERT sent";
      } else if (mesh_.activeProtocol() == core::MeshProtocol::Reticulum) {
        msg = "Reticulum LXMF announce sent";
      }
      mgr_->showToast(msg, ToastTone::Success, 1800);
    }
  }

  void toggleFocusedPeerPin() {
    if (group_ == nullptr || listBox_ == nullptr) return;
    lv_obj_t* foc = lv_group_get_focused(group_);
    if (foc == nullptr || lv_obj_get_parent(foc) != listBox_) return;
    const uint32_t nodeId =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(foc)));
    if (nodeId == 0U) return;
    const core::MeshProtocol proto = mesh_.activeProtocol();
    const core::MeshPeer* p = mesh_.findPeer(proto, nodeId);
    if (p == nullptr) return;
    const bool nextPin = !p->pinned;
    char nm[28]{};
    snprintf(nm, sizeof(nm), "%.27s", p->longName);
    if (mesh_.setPeerPinned(proto, nodeId, nextPin)) {
      char toastBuf[48];
      snprintf(toastBuf, sizeof(toastBuf), "%s %s", nextPin ? "Pinned" : "Unpinned", nm);
      mgr_->showToast(toastBuf, ToastTone::Success, 1600);
      rebuild();
    }
  }

  void rebuild(bool resetScroll = false) {
    lastRev_ = mesh_.revision();
    lastUnread_ = mesh_.totalUnreadCount();
    lastRebuildMs_ = lastTickMs_;
    const core::MeshProtocol proto = mesh_.activeProtocol();
    const auto& rc = radio_.config();

    const char* protoStr = "Meshtastic";
    if (proto == core::MeshProtocol::MeshCore) protoStr = "MeshCore";
    else if (proto == core::MeshProtocol::Reticulum) protoStr = "Reticulum";
    char subBuf[40];
    snprintf(subBuf, sizeof(subBuf), "%s · %lu.%03lu [M]", protoStr,
             static_cast<unsigned long>(rc.freqKhz / 1000U),
             static_cast<unsigned long>(rc.freqKhz % 1000U));
    lv_label_set_text(protoLbl_, subBuf);

    // Preserve scroll position and focused peer across live background updates
    const int32_t savedScrollY =
        (!resetScroll && listBox_ != nullptr) ? lv_obj_get_scroll_y(listBox_) : 0;
    uint32_t focusedPeerId = 0U;
    if (!resetScroll && !gShowChannelsTab && group_ != nullptr && listBox_ != nullptr) {
      lv_obj_t* foc = lv_group_get_focused(group_);
      if (foc != nullptr && lv_obj_get_parent(foc) == listBox_) {
        focusedPeerId =
            static_cast<uint32_t>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(foc)));
      }
    }

    lv_obj_clean(listBox_);
    if (gShowChannelsTab) {
      buildChannelsTab(proto);
      if (resetScroll && listBox_ != nullptr) {
        lv_obj_scroll_to_y(listBox_, 0, LV_ANIM_OFF);
      }
    } else {
      buildDirectTab(proto, focusedPeerId);
      if (listBox_ != nullptr) {
        if (savedScrollY > 0) {
          lv_obj_update_layout(listBox_);
          lv_obj_scroll_to_y(listBox_, savedScrollY, LV_ANIM_OFF);
        } else {
          lv_obj_scroll_to_y(listBox_, 0, LV_ANIM_OFF);
        }
      }
    }
  }

  void buildChannelsTab(core::MeshProtocol proto) {
    if (proto == core::MeshProtocol::Reticulum) {
      char rnsHex[33]{};
      mesh_.formatReticulumDestHex(rnsHex);
      lv_obj_t* card = lv_obj_create(listBox_);
      clearChrome(card);
      lv_obj_set_size(card, layout::kScreenW - 20, LV_SIZE_CONTENT);
      lv_obj_set_style_margin_left(card, 10, 0);
      lv_obj_set_style_margin_top(card, 8, 0);
      lv_obj_set_style_radius(card, 12, 0);
      lv_obj_set_style_bg_color(card, lv_color_hex(colors::kGroup), 0);
      lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
      lv_obj_set_style_pad_all(card, 10, 0);
      lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
      lv_obj_set_style_pad_row(card, 4, 0);

      lv_obj_t* t = lv_label_create(card);
      lv_label_set_text(t, "Reticulum LXMF Standalone");
      lv_obj_set_style_text_font(t, Theme::fontBody13(), 0);
      lv_obj_set_style_text_color(t, lv_color_hex(colors::kPrimary), 0);

      char addrBuf[48];
      snprintf(addrBuf, sizeof(addrBuf), "Addr: %.32s", rnsHex);
      lv_obj_t* a = lv_label_create(card);
      lv_label_set_text(a, addrBuf);
      lv_label_set_long_mode(a, LV_LABEL_LONG_WRAP);
      lv_obj_set_width(a, layout::kScreenW - 44);
      lv_obj_set_style_text_font(a, Theme::fontLabel10(), 0);
      lv_obj_set_style_text_color(a, lv_color_hex(colors::kTextPrimary), 0);

      char stBuf[64];
      snprintf(stBuf, sizeof(stBuf), "Stamp: %s · Press [A] Announce · [2] Direct DMs",
               mesh_.reticulumStampReady() ? "Ready" : "Mining...");
      lv_obj_t* sub = lv_label_create(card);
      lv_label_set_text(sub, stBuf);
      lv_label_set_long_mode(sub, LV_LABEL_LONG_WRAP);
      lv_obj_set_width(sub, layout::kScreenW - 44);
      lv_obj_set_style_text_font(sub, Theme::fontLabel10(), 0);
      lv_obj_set_style_text_color(sub, lv_color_hex(colors::kTextSecondary), 0);
      return;
    }
    size_t shown = 0;
    for (size_t i = 0; i < mesh_.channelCount(); ++i) {
      const core::MeshChannel* ch = mesh_.channelAt(i);
      if (ch == nullptr || ch->protocol != proto) continue;

      lv_obj_t* row = lv_button_create(listBox_);
      clearChrome(row);
      lv_obj_set_size(row, layout::kScreenW - 12, 44);
      lv_obj_set_style_margin_left(row, 6, 0);
      lv_obj_set_style_margin_right(row, 6, 0);
      lv_obj_set_style_radius(row, 12, 0);
      lv_obj_set_style_pad_left(row, 6, 0);
      lv_obj_set_style_pad_right(row, 8, 0);
      lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
      lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
      lv_obj_set_style_pad_column(row, 9, 0);
      lv_obj_add_style(row, Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
      lv_obj_add_style(row, Theme::pressedStyle(), LV_STATE_PRESSED);
      if (shown > 0) {
        lv_obj_set_style_border_color(row, lv_color_hex(colors::kRowDivider), 0);
        lv_obj_set_style_border_width(row, 1, 0);
        lv_obj_set_style_border_side(row, LV_BORDER_SIDE_TOP, 0);
      }
      lv_obj_set_user_data(row, reinterpret_cast<void*>(static_cast<uintptr_t>(ch->id)));
      lv_obj_add_event_cb(row, onChannelClick, LV_EVENT_CLICKED, this);

      // Circular # badge
      lv_obj_t* badge = lv_obj_create(row);
      clearChrome(badge);
      lv_obj_set_size(badge, 30, 30);
      lv_obj_set_style_radius(badge, LV_RADIUS_CIRCLE, 0);
      lv_obj_set_style_bg_color(badge,
                                lv_color_hex(ch->isDefault ? colors::kContainer : colors::kTile),
                                0);
      lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, 0);
      lv_obj_set_event_bubble(badge, true);

      lv_obj_t* hashLbl = lv_label_create(badge);
      lv_label_set_text(hashLbl, "#");
      lv_obj_set_style_text_font(hashLbl, Theme::fontBody13(), 0);
      lv_obj_set_style_text_color(
          hashLbl, lv_color_hex(ch->isDefault ? colors::kOnContainer : colors::kTextPrimary), 0);
      lv_obj_center(hashLbl);
      lv_obj_set_event_bubble(hashLbl, true);

      // Text column
      lv_obj_t* col = lv_obj_create(row);
      clearChrome(col);
      lv_obj_set_flex_grow(col, 1);
      lv_obj_set_height(col, LV_SIZE_CONTENT);
      lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
      lv_obj_set_style_pad_row(col, 1, 0);
      lv_obj_set_event_bubble(col, true);

      lv_obj_t* topLine = lv_obj_create(col);
      clearChrome(topLine);
      lv_obj_set_size(topLine, LV_PCT(100), LV_SIZE_CONTENT);
      lv_obj_set_flex_flow(topLine, LV_FLEX_FLOW_ROW);
      lv_obj_set_flex_align(topLine, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                            LV_FLEX_ALIGN_CENTER);
      lv_obj_set_style_pad_column(topLine, 6, 0);
      lv_obj_set_event_bubble(topLine, true);

      lv_obj_t* nameLbl = lv_label_create(topLine);
      lv_label_set_text(nameLbl, ch->name);
      lv_label_set_long_mode(nameLbl, LV_LABEL_LONG_DOT);
      lv_obj_set_flex_grow(nameLbl, 1);
      lv_obj_set_style_text_font(nameLbl, Theme::fontBody13(), 0);
      lv_obj_set_style_text_color(nameLbl, lv_color_hex(colors::kTextPrimary), 0);
      lv_obj_set_event_bubble(nameLbl, true);

      char tagBuf[18];
      snprintf(tagBuf, sizeof(tagBuf), ch->isDefault ? "0x%02X · Pri" : "0x%02X", ch->hashByte);
      lv_obj_t* tagLbl = lv_label_create(topLine);
      lv_label_set_text(tagLbl, tagBuf);
      lv_obj_set_style_text_font(tagLbl, Theme::fontLabel10(), 0);
      lv_obj_set_style_text_color(
          tagLbl, lv_color_hex(ch->unread > 0 ? colors::kOnContainer : colors::kTextSecondary), 0);
      lv_obj_set_event_bubble(tagLbl, true);

      lv_obj_t* botLine = lv_obj_create(col);
      lv_obj_set_scrollable(botLine, false);
      lv_obj_add_style(botLine, &gPeerLineStyle, 0);
      lv_obj_set_event_bubble(botLine, true);

      lv_obj_t* prevLbl = lv_label_create(botLine);
      lv_label_set_text(prevLbl, ch->lastPreview[0] != '\0' ? ch->lastPreview
                                                            : "Listening · Tap to chat");
      lv_label_set_long_mode(prevLbl, LV_LABEL_LONG_DOT);
      lv_obj_set_flex_grow(prevLbl, 1);
      lv_obj_set_style_text_font(prevLbl, Theme::fontSecondary11(), 0);
      lv_obj_set_style_text_color(
          prevLbl, lv_color_hex(ch->unread > 0 ? colors::kTextPrimary : colors::kTextSecondary), 0);
      lv_obj_set_event_bubble(prevLbl, true);

      if (ch->unread > 0) {
        addUnreadBadge(botLine, ch->unread);
      }

      lv_group_add_obj(group_, row);
      ++shown;
    }

    // "+ Join or Discover Channel" CTA row
    size_t namedHints = 0;
    size_t privateHints = 0;
    for (size_t i = 0; i < mesh_.heardHintCount(); ++i) {
      const auto* h = mesh_.heardHintAt(i);
      if (h != nullptr && h->protocol == proto) {
        if (h->suggestedName[0] != '\0') {
          ++namedHints;
        } else {
          ++privateHints;
        }
      }
    }

    lv_obj_t* joinRow = lv_button_create(listBox_);
    clearChrome(joinRow);
    lv_obj_set_size(joinRow, layout::kScreenW - 20, 40);
    lv_obj_set_style_margin_left(joinRow, 10, 0);
    lv_obj_set_style_margin_top(joinRow, 6, 0);
    lv_obj_set_style_radius(joinRow, 12, 0);
    lv_obj_set_style_bg_color(joinRow, lv_color_hex(colors::kGroup), 0);
    lv_obj_set_style_bg_opa(joinRow, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_left(joinRow, 8, 0);
    lv_obj_set_style_pad_right(joinRow, 10, 0);
    lv_obj_set_flex_flow(joinRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(joinRow, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(joinRow, 8, 0);
    lv_obj_add_style(joinRow, Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
    lv_obj_add_style(joinRow, Theme::pressedStyle(), LV_STATE_PRESSED);
    lv_obj_add_event_cb(
        joinRow,
        [](lv_event_t* e) {
          static_cast<MessagesScreen*>(lv_event_get_user_data(e))
              ->mgr_->push(core::ScreenId::JoinChannel);
        },
        LV_EVENT_CLICKED, this);

    lv_obj_t* plusCircle = lv_obj_create(joinRow);
    clearChrome(plusCircle);
    lv_obj_set_size(plusCircle, 24, 24);
    lv_obj_set_style_radius(plusCircle, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(plusCircle, lv_color_hex(colors::kContainer), 0);
    lv_obj_set_style_bg_opa(plusCircle, LV_OPA_COVER, 0);
    lv_obj_set_event_bubble(plusCircle, true);

    lv_obj_t* plusLbl = lv_label_create(plusCircle);
    lv_label_set_text(plusLbl, "+");
    lv_obj_set_style_text_font(plusLbl, Theme::fontBody13(), 0);
    lv_obj_set_style_text_color(plusLbl, lv_color_hex(colors::kPrimary), 0);
    lv_obj_center(plusLbl);
    lv_obj_set_event_bubble(plusLbl, true);

    lv_obj_t* jCol = lv_obj_create(joinRow);
    clearChrome(jCol);
    lv_obj_set_flex_grow(jCol, 1);
    lv_obj_set_height(jCol, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(jCol, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_event_bubble(jCol, true);

    lv_obj_t* jTitle = lv_label_create(jCol);
    lv_label_set_text(jTitle, "Join or Discover Channel");
    lv_obj_set_style_text_font(jTitle, Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(jTitle, lv_color_hex(colors::kOnContainer), 0);
    lv_obj_set_event_bubble(jTitle, true);

    char jSubBuf[64];
    if (namedHints > 0) {
      snprintf(jSubBuf, sizeof(jSubBuf), "%u public channel%s found on air",
               static_cast<unsigned>(namedHints), namedHints == 1 ? "" : "s");
    } else if (privateHints > 0) {
      snprintf(jSubBuf, sizeof(jSubBuf), "%u private/unlisted active · enter name/key",
               static_cast<unsigned>(privateHints));
    } else {
      snprintf(jSubBuf, sizeof(jSubBuf),
               proto == core::MeshProtocol::MeshCore ? "Join #hashtag or PSK channel"
                                                     : "Add channel name & PSK");
    }
    lv_obj_t* jSub = lv_label_create(jCol);
    lv_label_set_text(jSub, jSubBuf);
    lv_obj_set_style_text_font(jSub, Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(
        jSub, lv_color_hex(namedHints > 0 ? colors::kPrimary : colors::kTextSecondary), 0);
    lv_obj_set_event_bubble(jSub, true);

    lv_obj_t* chev = createTintedIcon(joinRow, &lily_icon_chevron, colors::kTextMuted);
    lv_obj_set_event_bubble(chev, true);
    lv_group_add_obj(group_, joinRow);
  }

  void buildDirectTab(core::MeshProtocol proto, uint32_t restoreFocusNodeId = 0U) {
    // Rank peers: Pinned -> Unread -> Active DM history -> Named/PKI -> Anonymous "Node XXXX"
    // On MeshCore, unpinned Repeater/Sensor infrastructure stays grouped underneath People & Rooms.
    auto isInfra = [](const core::MeshPeer* p) {
      return p != nullptr && !p->pinned && p->protocol == core::MeshProtocol::MeshCore &&
             (p->nodeRole == static_cast<uint8_t>(core::meshcore::NodeRole::Repeater) ||
              p->nodeRole == static_cast<uint8_t>(core::meshcore::NodeRole::Sensor));
    };
    auto peerRank = [&](const core::MeshPeer* p) -> uint8_t {
      if (p == nullptr) return 9U;
      if (isInfra(p)) return 5U;
      return core::meshPeerDisplayRank(*p);
    };

    uint16_t idxs[MeshService::kMaxPeers]{};
    size_t count = 0;
    for (size_t i = 0; i < mesh_.peerCount(); ++i) {
      const auto* p = mesh_.peerAt(i);
      if (p != nullptr && p->protocol == proto) {
        idxs[count++] = static_cast<uint16_t>(i);
      }
    }
    for (size_t i = 0; i < count; ++i) {
      for (size_t j = i + 1; j < count; ++j) {
        const auto* a = mesh_.peerAt(idxs[i]);
        const auto* b = mesh_.peerAt(idxs[j]);
        const uint8_t ra = peerRank(a);
        const uint8_t rb = peerRank(b);
        if (rb < ra || (rb == ra && b->lastHeardSec > a->lastHeardSec)) {
          const uint16_t tmp = idxs[i];
          idxs[i] = idxs[j];
          idxs[j] = tmp;
        }
      }
    }

    if (count == 0) {
      lv_obj_t* card = lv_obj_create(listBox_);
      lv_obj_set_scrollable(card, false);
      lv_obj_add_style(card, Theme::groupCardStyle(), 0);
      lv_obj_set_size(card, layout::kScreenW - 20, LV_SIZE_CONTENT);
      lv_obj_set_style_margin_left(card, 10, 0);
      lv_obj_set_style_margin_top(card, 6, 0);
      lv_obj_set_style_pad_all(card, 12, 0);
      lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
      lv_obj_set_style_pad_row(card, 4, 0);

      lv_obj_t* t = lv_label_create(card);
      lv_label_set_text(t, "No nodes heard yet");
      lv_obj_set_style_text_font(t, Theme::fontBody13(), 0);
      lv_obj_set_style_text_color(t, lv_color_hex(colors::kTextPrimary), 0);

      lv_obj_t* d = lv_label_create(card);
      lv_label_set_text(
          d, "Nodes appear here automatically as NodeInfo or messages arrive on air. Press A to announce yourself.");
      lv_label_set_long_mode(d, LV_LABEL_LONG_WRAP);
      lv_obj_set_width(d, LV_PCT(100));
      lv_obj_set_style_text_font(d, Theme::fontSecondary11(), 0);
      lv_obj_set_style_text_color(d, lv_color_hex(colors::kTextSecondary), 0);
      return;
    }

    bool showedPinnedHdr = false;
    bool showedPeopleHdr = false;
    bool showedAnonHdr = false;
    bool showedInfraHdr = false;
    size_t rowInGroup = 0;
    size_t renderedTotal = 0;
    size_t infraShown = 0;
    size_t anonShown = 0;
    size_t remainingCount = 0;
    static constexpr size_t kMaxInfraRows = 24;
    static constexpr size_t kMaxAnonRows = 20;

    for (size_t k = 0; k < count; ++k) {
      const core::MeshPeer* p = mesh_.peerAt(idxs[k]);
      if (p == nullptr) continue;

      const bool infra = isInfra(p);
      const bool anon = !p->pinned && !infra && core::isAnonymousPeerStub(*p);
      if (infra && infraShown >= kMaxInfraRows) continue;
      if (anon && anonShown >= kMaxAnonRows) continue;

      // Always render all Pinned + Unread peers; paginate the rest so switching to Direct
      // stays instant (<20ms) even with 160 active peers on busy regional meshes.
      const bool mustShow = p->pinned || p->unread > 0U;
      if (!mustShow && renderedTotal >= directLimit_) {
        ++remainingCount;
        continue;
      }

      if (p->pinned && !showedPinnedHdr) {
        showedPinnedHdr = true;
        rowInGroup = 0;
        lv_obj_t* hdr = createSectionHeader(listBox_, "PINNED FAVORITES  [F TO UNPIN]");
        lv_obj_set_style_margin_left(hdr, 10, 0);
      } else if (!p->pinned && !infra && !anon && !showedPeopleHdr) {
        showedPeopleHdr = true;
        rowInGroup = 0;
        lv_obj_t* hdr = createSectionHeader(
            listBox_,
            proto == core::MeshProtocol::MeshCore ? "PEOPLE & ROOMS  [F TO PIN]"
                                                  : "NAMED NODES & DMS  [F TO PIN]");
        lv_obj_set_style_margin_left(hdr, 10, 0);
      } else if (anon && !showedAnonHdr) {
        showedAnonHdr = true;
        rowInGroup = 0;
        lv_obj_t* hdr = createSectionHeader(listBox_, "RECENT UNNAMED NODES");
        lv_obj_set_style_margin_left(hdr, 10, 0);
      } else if (infra && !showedInfraHdr) {
        showedInfraHdr = true;
        rowInGroup = 0;
        lv_obj_t* hdr = createSectionHeader(listBox_, "REPEATERS & RELAYS (MESH INFRA)");
        lv_obj_set_style_margin_left(hdr, 10, 0);
      }
      if (infra) ++infraShown;
      if (anon) ++anonShown;
      ++renderedTotal;

      lv_obj_t* row = lv_button_create(listBox_);
      lv_obj_set_scrollable(row, false);
      lv_obj_add_style(row, &gPeerRowStyle, 0);
      lv_obj_add_style(row, Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
      lv_obj_add_style(row, Theme::pressedStyle(), LV_STATE_PRESSED);
      if (rowInGroup > 0) {
        lv_obj_set_style_border_color(row, lv_color_hex(colors::kRowDivider), 0);
        lv_obj_set_style_border_width(row, 1, 0);
        lv_obj_set_style_border_side(row, LV_BORDER_SIDE_TOP, 0);
      }
      ++rowInGroup;
      lv_obj_set_user_data(row, reinterpret_cast<void*>(static_cast<uintptr_t>(p->nodeId)));
      lv_obj_add_event_cb(row, onPeerClick, LV_EVENT_CLICKED, this);

      // Rounded-10 initials avatar
      const auto hue = peerHueForId(p->nodeId);
      lv_obj_t* av = lv_obj_create(row);
      lv_obj_set_scrollable(av, false);
      lv_obj_add_style(av, &gPeerAvStyle, 0);
      lv_obj_set_style_bg_color(av, lv_color_hex(hue.bg), 0);
      lv_obj_set_event_bubble(av, true);

      char initBuf[5]{};
      snprintf(initBuf, sizeof(initBuf), "%.4s", p->shortName);
      lv_obj_t* avLbl = lv_label_create(av);
      lv_label_set_text(avLbl, initBuf);
      lv_obj_set_style_text_font(avLbl, Theme::fontKeycap9(), 0);
      lv_obj_set_style_text_color(avLbl, lv_color_hex(hue.fg), 0);
      lv_obj_center(avLbl);
      lv_obj_set_event_bubble(avLbl, true);

      // Text column
      lv_obj_t* col = lv_obj_create(row);
      lv_obj_set_scrollable(col, false);
      lv_obj_add_style(col, &gPeerColStyle, 0);
      lv_obj_set_event_bubble(col, true);

      lv_obj_t* topLine = lv_obj_create(col);
      lv_obj_set_scrollable(topLine, false);
      lv_obj_add_style(topLine, &gPeerLineStyle, 0);
      lv_obj_set_event_bubble(topLine, true);

      lv_obj_t* nameLbl = lv_label_create(topLine);
      char nameBuf[36];
      if (p->pinned) {
        snprintf(nameBuf, sizeof(nameBuf), "* %.27s", p->longName);
      } else {
        snprintf(nameBuf, sizeof(nameBuf), "%.27s", p->longName);
      }
      lv_label_set_text(nameLbl, nameBuf);
      lv_label_set_long_mode(nameLbl, LV_LABEL_LONG_DOT);
      lv_obj_set_flex_grow(nameLbl, 1);
      lv_obj_set_style_text_font(nameLbl, Theme::fontBody13(), 0);
      lv_obj_set_style_text_color(
          nameLbl, lv_color_hex(p->pinned ? colors::kPrimary : colors::kTextPrimary), 0);
      lv_obj_set_event_bubble(nameLbl, true);

      char metaBuf[28];
      const int rssiInt = static_cast<int>(std::lround(p->lastRssiDbm));
      uint32_t metaColor = colors::kTextSecondary;
      if (p->protocol == core::MeshProtocol::MeshCore && p->nodeRole != 0) {
        snprintf(metaBuf, sizeof(metaBuf), "%s · %uh · %d",
                 core::meshcore::nodeRoleLabel(p->nodeRole), static_cast<unsigned>(p->lastHops),
                 rssiInt);
        metaColor = (p->nodeRole == static_cast<uint8_t>(core::meshcore::NodeRole::RoomServer))
                        ? colors::kPrimary
                        : ((p->nodeRole == static_cast<uint8_t>(core::meshcore::NodeRole::Repeater))
                               ? colors::kTxFg
                               : colors::kGpsFg);
      } else if (p->hasPubKey) {
        snprintf(metaBuf, sizeof(metaBuf), "PKI · %uh · %d", static_cast<unsigned>(p->lastHops),
                 rssiInt);
        metaColor = colors::kGpsFg;
      } else {
        snprintf(metaBuf, sizeof(metaBuf), "%uh · %d dBm", static_cast<unsigned>(p->lastHops),
                 rssiInt);
      }
      lv_obj_t* metaLbl = lv_label_create(topLine);
      lv_label_set_text(metaLbl, metaBuf);
      lv_obj_set_style_text_font(metaLbl, Theme::fontLabel10(), 0);
      lv_obj_set_style_text_color(metaLbl, lv_color_hex(metaColor), 0);
      lv_obj_set_event_bubble(metaLbl, true);

      lv_obj_t* botLine = lv_obj_create(col);
      lv_obj_set_scrollable(botLine, false);
      lv_obj_add_style(botLine, &gPeerLineStyle, 0);
      lv_obj_set_event_bubble(botLine, true);

      char fallbackPrev[40];
      if (p->protocol == core::MeshProtocol::MeshCore &&
          p->nodeRole == static_cast<uint8_t>(core::meshcore::NodeRole::Repeater)) {
        snprintf(fallbackPrev, sizeof(fallbackPrev), "Mesh relay repeater · extends range");
      } else if (p->protocol == core::MeshProtocol::MeshCore &&
                 p->nodeRole == static_cast<uint8_t>(core::meshcore::NodeRole::RoomServer)) {
        snprintf(fallbackPrev, sizeof(fallbackPrev), "Room server · group bulletin board");
      } else if (p->protocol == core::MeshProtocol::MeshCore &&
                 p->nodeRole == static_cast<uint8_t>(core::meshcore::NodeRole::Sensor)) {
        snprintf(fallbackPrev, sizeof(fallbackPrev), "Telemetry sensor beacon");
      } else {
        snprintf(fallbackPrev, sizeof(fallbackPrev), "!%08lx · Tap to DM",
                 static_cast<unsigned long>(p->nodeId));
      }
      const bool useRoleHint =
          (p->protocol == core::MeshProtocol::MeshCore &&
           (p->nodeRole == static_cast<uint8_t>(core::meshcore::NodeRole::Repeater) ||
            p->nodeRole == static_cast<uint8_t>(core::meshcore::NodeRole::Sensor)) &&
           p->unread == 0);
      lv_obj_t* prevLbl = lv_label_create(botLine);
      lv_label_set_text(prevLbl, (!useRoleHint && p->lastPreview[0] != '\0') ? p->lastPreview
                                                                             : fallbackPrev);
      lv_label_set_long_mode(prevLbl, LV_LABEL_LONG_DOT);
      lv_obj_set_flex_grow(prevLbl, 1);
      lv_obj_set_style_text_font(prevLbl, Theme::fontSecondary11(), 0);
      lv_obj_set_style_text_color(
          prevLbl, lv_color_hex(p->unread > 0 ? colors::kTextPrimary : colors::kTextSecondary), 0);
      lv_obj_set_event_bubble(prevLbl, true);

      if (p->unread > 0) {
        addUnreadBadge(botLine, p->unread);
      }

      lv_group_add_obj(group_, row);
      if (restoreFocusNodeId != 0U && p->nodeId == restoreFocusNodeId) {
        lv_group_focus_obj(row);
      }
    }

    if (remainingCount > 0 && directLimit_ < kMaxDirectRows) {
      lv_obj_t* moreBtn = lv_button_create(listBox_);
      clearChrome(moreBtn);
      lv_obj_set_size(moreBtn, layout::kScreenW - 20, 34);
      lv_obj_set_style_margin_left(moreBtn, 10, 0);
      lv_obj_set_style_margin_top(moreBtn, 6, 0);
      lv_obj_set_style_radius(moreBtn, 10, 0);
      lv_obj_set_style_bg_color(moreBtn, lv_color_hex(colors::kTile), 0);
      lv_obj_set_style_bg_opa(moreBtn, LV_OPA_COVER, 0);
      lv_obj_add_style(moreBtn, Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
      lv_obj_add_style(moreBtn, Theme::pressedStyle(), LV_STATE_PRESSED);
      lv_obj_add_event_cb(
          moreBtn,
          [](lv_event_t* e) {
            auto* self = static_cast<MessagesScreen*>(lv_event_get_user_data(e));
            if (self == nullptr) return;
            self->directLimit_ += kDirectPageStep;
            if (self->directLimit_ > kMaxDirectRows) self->directLimit_ = kMaxDirectRows;
            self->rebuild(false);
          },
          LV_EVENT_CLICKED, this);

      char moreBuf[48];
      snprintf(moreBuf, sizeof(moreBuf), "Show more nodes (%u more)",
               static_cast<unsigned>(remainingCount));
      lv_obj_t* lbl = lv_label_create(moreBtn);
      lv_label_set_text(lbl, moreBuf);
      lv_obj_set_style_text_font(lbl, Theme::fontBody12(), 0);
      lv_obj_set_style_text_color(lbl, lv_color_hex(colors::kPrimary), 0);
      lv_obj_center(lbl);
      lv_obj_set_event_bubble(lbl, true);
      lv_group_add_obj(group_, moreBtn);
    } else if (remainingCount > 0) {
      char capBuf[56];
      snprintf(capBuf, sizeof(capBuf), "Showing top %u of %u nodes · Pin favorites with [F]",
               static_cast<unsigned>(renderedTotal), static_cast<unsigned>(count));
      lv_obj_t* capLbl = lv_label_create(listBox_);
      lv_label_set_text(capLbl, capBuf);
      lv_obj_set_width(capLbl, layout::kScreenW - 20);
      lv_obj_set_style_margin_left(capLbl, 10, 0);
      lv_obj_set_style_margin_top(capLbl, 6, 0);
      lv_obj_set_style_text_align(capLbl, LV_TEXT_ALIGN_CENTER, 0);
      lv_obj_set_style_text_font(capLbl, Theme::fontKeycap9(), 0);
      lv_obj_set_style_text_color(capLbl, lv_color_hex(colors::kTextMuted), 0);
    }
  }

  static void addUnreadBadge(lv_obj_t* parent, uint16_t unread) {
    lv_obj_t* b = lv_obj_create(parent);
    clearChrome(b);
    lv_obj_set_size(b, LV_SIZE_CONTENT, 16);
    lv_obj_set_style_min_width(b, 16, 0);
    lv_obj_set_style_radius(b, 8, 0);
    lv_obj_set_style_bg_color(b, lv_color_hex(colors::kPrimary), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_left(b, 5, 0);
    lv_obj_set_style_pad_right(b, 5, 0);
    lv_obj_set_event_bubble(b, true);

    char cnt[8];
    snprintf(cnt, sizeof(cnt), "%u", static_cast<unsigned>(unread > 99 ? 99 : unread));
    lv_obj_t* lbl = lv_label_create(b);
    lv_label_set_text(lbl, cnt);
    lv_obj_set_style_text_font(lbl, Theme::fontKeycap9(), 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(colors::kOnPrimary), 0);
    lv_obj_center(lbl);
    lv_obj_set_event_bubble(lbl, true);
  }

  static void onTabChange(int32_t idx, void* ctx) {
    auto* self = static_cast<MessagesScreen*>(ctx);
    if (self == nullptr) return;
    gShowChannelsTab = (idx == 1);
    self->directLimit_ = kInitialDirectRows;
    self->rebuild(true);
  }

  static void onFabClick(void* ctx) {
    auto* self = static_cast<MessagesScreen*>(ctx);
    if (self != nullptr && self->mgr_ != nullptr) {
      self->mgr_->push(core::ScreenId::JoinChannel);
    }
  }

  static void onChannelClick(lv_event_t* e) {
    auto* self = static_cast<MessagesScreen*>(lv_event_get_user_data(e));
    lv_obj_t* row = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    if (self == nullptr || row == nullptr) return;
    const uint8_t chId = static_cast<uint8_t>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(row)));
    self->mesh_.setSelectedThread(core::ThreadKey{self->mesh_.activeProtocol(), true, chId, 0});
    self->mgr_->push(core::ScreenId::Conversation);
  }

  static void onPeerClick(lv_event_t* e) {
    auto* self = static_cast<MessagesScreen*>(lv_event_get_user_data(e));
    lv_obj_t* row = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    if (self == nullptr || row == nullptr) return;
    const uint32_t nodeId =
        static_cast<uint32_t>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(row)));
    self->mesh_.setSelectedThread(core::ThreadKey{self->mesh_.activeProtocol(), false, 0, nodeId});
    self->mgr_->push(core::ScreenId::Conversation);
  }

  static constexpr size_t kInitialDirectRows = 24;
  static constexpr size_t kDirectPageStep = 24;
  static constexpr size_t kMaxDirectRows = 96;

  MeshService& mesh_;
  radio::RadioService& radio_;
  ScreenManager* mgr_ = nullptr;
  lv_group_t* group_ = nullptr;
  SegmentedControl tabs_{};
  lv_obj_t* protoLbl_ = nullptr;
  lv_obj_t* listBox_ = nullptr;
  size_t directLimit_ = kInitialDirectRows;
  uint32_t lastRev_ = 0;
  uint32_t lastTickMs_ = 0;
  uint32_t lastRebuildMs_ = 0;
  uint16_t lastUnread_ = 0;
};

}  // namespace

namespace detail {

ui::IScreen* createMessagesScreen(MeshService& mesh, radio::RadioService& radio) {
  return new MessagesScreen(mesh, radio);
}

}  // namespace detail

}  // namespace lily::mesh
#endif
