#if !defined(LILYOS_HEADLESS)
#include "lily/mesh/mesh_screens.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include "lily/ui/components.hpp"
#include "lily/ui/icons.hpp"
#include "lily/ui/theme.hpp"

namespace lily::mesh {

namespace {

using namespace lily::ui;

void clearChrome(lv_obj_t* obj) {
  lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(obj, 0, 0);
  lv_obj_set_style_pad_all(obj, 0, 0);
  lv_obj_set_style_radius(obj, 0, 0);
  lv_obj_set_scrollable(obj, false);
}

class ConversationScreen final : public IScreen {
 public:
  ConversationScreen(MeshService& mesh, radio::RadioService& radio)
      : mesh_(mesh), radio_(radio) {}

  core::ScreenId id() const override { return core::ScreenId::Conversation; }
  const char* title() const override { return "Conversation"; }

  void onCreate(lv_obj_t* root, lv_group_t* group, ScreenManager& mgr) override {
    mgr_ = &mgr;
    group_ = group;
    thread_ = mesh_.selectedThread();

    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(root, 0, 0);
    lv_obj_set_style_pad_row(root, 0, 0);

    // Custom Conversation Header (34px, matches 03_conversation.html)
    lv_obj_t* hdr = lv_obj_create(root);
    clearChrome(hdr);
    lv_obj_set_size(hdr, layout::kScreenW, layout::kHeaderH);
    lv_obj_set_style_pad_left(hdr, 10, 0);
    lv_obj_set_style_pad_right(hdr, 10, 0);
    lv_obj_set_style_border_color(hdr, lv_color_hex(0x1A2124U), 0);
    lv_obj_set_style_border_width(hdr, 1, 0);
    lv_obj_set_style_border_side(hdr, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_flex_flow(hdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(hdr, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(hdr, 8, 0);

    backBtn_ = lv_button_create(hdr);
    clearChrome(backBtn_);
    lv_obj_set_size(backBtn_, 24, 24);
    lv_obj_set_style_radius(backBtn_, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(backBtn_, lv_color_hex(colors::kTile), 0);
    lv_obj_set_style_bg_opa(backBtn_, LV_OPA_COVER, 0);
    lv_obj_set_style_outline_color(backBtn_, lv_color_hex(colors::kPrimary), LV_STATE_FOCUS_KEY);
    lv_obj_set_style_outline_width(backBtn_, 2, LV_STATE_FOCUS_KEY);
    lv_obj_set_style_outline_pad(backBtn_, 1, LV_STATE_FOCUS_KEY);
    lv_obj_add_event_cb(
        backBtn_,
        [](lv_event_t* e) { static_cast<ScreenManager*>(lv_event_get_user_data(e))->pop(); },
        LV_EVENT_CLICKED, &mgr);
    lv_obj_t* bIc = createTintedIcon(backBtn_, &lily_icon_back, colors::kTextPrimary);
    lv_obj_center(bIc);
    lv_obj_set_event_bubble(bIc, true);
    lv_group_add_obj(group, backBtn_);

    // 24x24 avatar / # well
    lv_obj_t* av = lv_obj_create(hdr);
    clearChrome(av);
    lv_obj_set_size(av, 24, 24);
    lv_obj_set_style_radius(av, thread_.isChannel ? LV_RADIUS_CIRCLE : 8, 0);
    lv_obj_set_style_bg_color(
        av, lv_color_hex(thread_.isChannel ? colors::kContainer : colors::kHueMessages.bg), 0);
    lv_obj_set_style_bg_opa(av, LV_OPA_COVER, 0);

    avLbl_ = lv_label_create(av);
    lv_obj_set_style_text_font(avLbl_, Theme::fontKeycap9(), 0);
    lv_obj_set_style_text_color(
        avLbl_, lv_color_hex(thread_.isChannel ? colors::kOnContainer : colors::kHueMessages.fg),
        0);
    lv_obj_center(avLbl_);

    // Title + Subtitle stack
    lv_obj_t* tCol = lv_obj_create(hdr);
    clearChrome(tCol);
    lv_obj_set_flex_grow(tCol, 1);
    lv_obj_set_height(tCol, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(tCol, LV_FLEX_FLOW_COLUMN);

    titleLbl_ = lv_label_create(tCol);
    lv_label_set_long_mode(titleLbl_, LV_LABEL_LONG_DOT);
    lv_obj_set_width(titleLbl_, LV_PCT(100));
    lv_obj_set_style_text_font(titleLbl_, Theme::fontBody13(), 0);
    lv_obj_set_style_text_color(titleLbl_, lv_color_hex(colors::kTextPrimary), 0);

    subLbl_ = lv_label_create(tCol);
    lv_label_set_long_mode(subLbl_, LV_LABEL_LONG_DOT);
    lv_obj_set_width(subLbl_, LV_PCT(100));
    lv_obj_set_style_text_font(subLbl_, Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(subLbl_, lv_color_hex(colors::kTextSecondary), 0);

    // Pin / Favorite button for DM threads (keeps node locked at top of Direct list & immune to eviction)
    if (!thread_.isChannel) {
      pinBtn_ = lv_button_create(hdr);
      clearChrome(pinBtn_);
      lv_obj_set_size(pinBtn_, LV_SIZE_CONTENT, 22);
      lv_obj_set_style_radius(pinBtn_, 11, 0);
      lv_obj_set_style_bg_color(pinBtn_, lv_color_hex(colors::kTile), 0);
      lv_obj_set_style_bg_opa(pinBtn_, LV_OPA_COVER, 0);
      lv_obj_set_style_pad_left(pinBtn_, 7, 0);
      lv_obj_set_style_pad_right(pinBtn_, 7, 0);
      lv_obj_set_style_outline_color(pinBtn_, lv_color_hex(colors::kPrimary), LV_STATE_FOCUS_KEY);
      lv_obj_set_style_outline_width(pinBtn_, 2, LV_STATE_FOCUS_KEY);
      lv_obj_add_event_cb(
          pinBtn_,
          [](lv_event_t* e) {
            static_cast<ConversationScreen*>(lv_event_get_user_data(e))->onPinClick();
          },
          LV_EVENT_CLICKED, this);
      pinLbl_ = lv_label_create(pinBtn_);
      lv_label_set_text(pinLbl_, "Pin");
      lv_obj_set_style_text_font(pinLbl_, Theme::fontKeycap9(), 0);
      lv_obj_set_style_text_color(pinLbl_, lv_color_hex(colors::kTextSecondary), 0);
      lv_obj_center(pinLbl_);
      lv_obj_set_event_bubble(pinLbl_, true);
      lv_group_add_obj(group, pinBtn_);
    }

    // Info button
    infoBtn_ = lv_button_create(hdr);
    clearChrome(infoBtn_);
    lv_obj_set_size(infoBtn_, 24, 24);
    lv_obj_set_style_radius(infoBtn_, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_outline_color(infoBtn_, lv_color_hex(colors::kPrimary), LV_STATE_FOCUS_KEY);
    lv_obj_set_style_outline_width(infoBtn_, 2, LV_STATE_FOCUS_KEY);
    lv_obj_add_event_cb(
        infoBtn_,
        [](lv_event_t* e) {
          static_cast<ConversationScreen*>(lv_event_get_user_data(e))->onInfoClick();
        },
        LV_EVENT_CLICKED, this);
    lv_obj_t* iIc = createTintedIcon(infoBtn_, &lily_icon_info, colors::kTextSecondary);
    lv_obj_center(iIc);
    lv_obj_set_event_bubble(iIc, true);
    lv_group_add_obj(group, infoBtn_);

    // Scrollable message bubble area (150px height)
    msgList_ = lv_obj_create(root);
    clearChrome(msgList_);
    lv_obj_set_size(msgList_, layout::kScreenW, layout::kScreenH - layout::kStatusBarH - layout::kHeaderH - 38);
    lv_obj_set_scrollable(msgList_, true);
    lv_obj_set_scroll_dir(msgList_, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(msgList_, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_pad_top(msgList_, 6, 0);
    lv_obj_set_style_pad_bottom(msgList_, 6, 0);
    lv_obj_set_style_pad_left(msgList_, 10, 0);
    lv_obj_set_style_pad_right(msgList_, 10, 0);
    lv_obj_set_flex_flow(msgList_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(msgList_, 6, 0);

    // Bottom keyboard composer pill + circular bright cyan Send button (38px height)
    lv_obj_t* compBar = lv_obj_create(root);
    clearChrome(compBar);
    lv_obj_set_size(compBar, layout::kScreenW, 38);
    lv_obj_set_style_pad_left(compBar, 10, 0);
    lv_obj_set_style_pad_right(compBar, 10, 0);
    lv_obj_set_style_pad_top(compBar, 4, 0);
    lv_obj_set_style_pad_bottom(compBar, 4, 0);
    lv_obj_set_flex_flow(compBar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(compBar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(compBar, 6, 0);

    lv_obj_t* pill = lv_obj_create(compBar);
    clearChrome(pill);
    lv_obj_set_flex_grow(pill, 1);
    lv_obj_set_height(pill, 30);
    lv_obj_set_style_radius(pill, 15, 0);
    lv_obj_set_style_bg_color(pill, lv_color_hex(colors::kTile), 0);
    lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(pill, lv_color_hex(colors::kPrimary), 0);
    lv_obj_set_style_border_width(pill, 1, 0);
    lv_obj_set_style_pad_left(pill, 10, 0);
    lv_obj_set_style_pad_right(pill, 8, 0);
    lv_obj_set_flex_flow(pill, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(pill, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(pill, 4, 0);

    composer_ = lv_textarea_create(pill);
    lv_textarea_set_one_line(composer_, true);
    lv_textarea_set_max_length(composer_, 160);
    lv_textarea_set_placeholder_text(composer_, "Message...");
    lv_obj_set_flex_grow(composer_, 1);
    lv_obj_set_height(composer_, 24);
    lv_obj_set_style_bg_opa(composer_, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(composer_, 0, 0);
    lv_obj_set_style_pad_top(composer_, 3, 0);
    lv_obj_set_style_pad_bottom(composer_, 2, 0);
    lv_obj_set_style_pad_left(composer_, 0, 0);
    lv_obj_set_style_pad_right(composer_, 0, 0);
    lv_obj_set_style_text_font(composer_, Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(composer_, lv_color_hex(colors::kTextPrimary), 0);
    lv_obj_set_style_text_color(composer_, lv_color_hex(colors::kTextMuted),
                                LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_border_color(composer_, lv_color_hex(colors::kPrimary), LV_PART_CURSOR);
    lv_obj_add_event_cb(
        composer_,
        [](lv_event_t* e) {
          lv_obj_t* ta = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
          if (ta != nullptr) lv_group_focus_obj(ta);
        },
        LV_EVENT_PRESSED, nullptr);
    lv_obj_add_event_cb(
        composer_,
        [](lv_event_t* e) {
          static_cast<ConversationScreen*>(lv_event_get_user_data(e))->updateCounter();
        },
        LV_EVENT_VALUE_CHANGED, this);
    lv_obj_add_event_cb(
        composer_,
        [](lv_event_t* e) {
          static_cast<ConversationScreen*>(lv_event_get_user_data(e))->sendCurrent();
        },
        LV_EVENT_READY, this);
    lv_group_add_obj(group, composer_);

    countLbl_ = lv_label_create(pill);
    lv_label_set_text(countLbl_, "0/160");
    lv_obj_set_style_text_font(countLbl_, Theme::fontKeycap9(), 0);
    lv_obj_set_style_text_color(countLbl_, lv_color_hex(colors::kTextMuted), 0);

    // Bright cyan Send button (NO clearChrome before primaryBtnStyle!)
    sendBtn_ = lv_button_create(compBar);
    lv_obj_set_scrollable(sendBtn_, false);
    lv_obj_add_style(sendBtn_, Theme::primaryBtnStyle(), 0);
    lv_obj_add_style(sendBtn_, Theme::pressedStyle(), LV_STATE_PRESSED);
    lv_obj_set_size(sendBtn_, 46, 30);
    lv_obj_set_style_radius(sendBtn_, 15, 0);
    lv_obj_set_style_pad_all(sendBtn_, 0, 0);
    lv_obj_set_style_outline_color(sendBtn_, lv_color_hex(colors::kWhite), LV_STATE_FOCUS_KEY);
    lv_obj_set_style_outline_width(sendBtn_, 2, LV_STATE_FOCUS_KEY);
    lv_obj_add_event_cb(
        sendBtn_,
        [](lv_event_t* e) {
          static_cast<ConversationScreen*>(lv_event_get_user_data(e))->sendCurrent();
        },
        LV_EVENT_CLICKED, this);

    lv_obj_t* sLbl = lv_label_create(sendBtn_);
    lv_label_set_text(sLbl, "Send");
    lv_obj_set_style_text_font(sLbl, Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(sLbl, lv_color_hex(colors::kOnPrimary), 0);
    lv_obj_center(sLbl);
    lv_obj_set_event_bubble(sLbl, true);
    lv_group_add_obj(group, sendBtn_);

    refreshHeaderAndMessages(true);
    lv_group_focus_obj(composer_);
  }

  void onShow(ScreenManager& mgr) override {
    (void)mgr;
    thread_ = mesh_.selectedThread();
    mesh_.markThreadRead(thread_);
    lastRev_ = 0xFFFFFFFFU;
    hasRenderedOnce_ = false;
    refreshHeaderAndMessages(true);
    if (composer_ != nullptr) {
      lv_group_focus_obj(composer_);
    }
  }

  void onTick(uint32_t nowMs, ScreenManager& mgr) override {
    (void)nowMs;
    const bool showHops = mgr.bsp().settings().showChatHops;
    if (showHops != lastShowHops_) {
      lastShowHops_ = showHops;
      refreshHeaderAndMessages(false);
      return;
    }
    const uint32_t rev = mesh_.revision();
    if (rev != lastRev_) {
      lastRev_ = rev;
      const uint32_t sig = computeThreadSig();
      if (sig != lastThreadSig_) {
        mesh_.markThreadRead(thread_);
        refreshHeaderAndMessages(false);
      }
    }
  }

  bool onTrackball(core::TrackballAction action, uint8_t steps, ScreenManager& mgr) override {
    (void)mgr;
    lv_obj_t* focused = (group_ != nullptr) ? lv_group_get_focused(group_) : nullptr;
    if (focused == composer_) {
      if (action == core::TrackballAction::Up) {
        if (lv_obj_get_scroll_top(msgList_) > 0) {
          lv_obj_scroll_by(msgList_, 0, 32 * static_cast<int32_t>(steps), LV_ANIM_OFF);
          return true;
        }
        lv_group_focus_obj(backBtn_);
        return true;
      }
      if (action == core::TrackballAction::Down) {
        if (lv_obj_get_scroll_bottom(msgList_) > 0) {
          lv_obj_scroll_by(msgList_, 0, -32 * static_cast<int32_t>(steps), LV_ANIM_OFF);
          return true;
        }
        lv_group_focus_obj(sendBtn_);
        return true;
      }
    }
    return false;
  }

 private:
  void onPinClick() {
    if (thread_.isChannel) return;
    const core::MeshPeer* p = mesh_.findPeer(thread_.protocol, thread_.peerNodeId);
    const bool nextPin = (p != nullptr) ? !p->pinned : true;
    if (mesh_.setPeerPinned(thread_.protocol, thread_.peerNodeId, nextPin)) {
      updatePinButton(nextPin);
      if (mgr_ != nullptr) {
        mgr_->showToast(nextPin ? "Pinned to top of Nodes" : "Unpinned node", ToastTone::Success,
                        1600);
      }
    }
  }

  void updatePinButton(bool pinned) {
    if (pinBtn_ == nullptr || pinLbl_ == nullptr) return;
    lv_label_set_text(pinLbl_, pinned ? "Pinned" : "Pin");
    lv_obj_set_style_bg_color(
        pinBtn_, lv_color_hex(pinned ? colors::kPrimary : colors::kTile), 0);
    lv_obj_set_style_text_color(
        pinLbl_, lv_color_hex(pinned ? colors::kOnPrimary : colors::kTextSecondary), 0);
  }

  void updateCounter() {
    const char* txt = lv_textarea_get_text(composer_);
    const size_t n = (txt != nullptr) ? std::strlen(txt) : 0U;
    char buf[16];
    snprintf(buf, sizeof(buf), "%u/160", static_cast<unsigned>(n));
    lv_label_set_text(countLbl_, buf);
  }

  void sendCurrent() {
    const char* txt = lv_textarea_get_text(composer_);
    if (txt == nullptr || txt[0] == '\0') {
      return;
    }

    core::Error err = core::Error::NotFound;
    if (thread_.isChannel) {
      err = mesh_.sendChannelMessage(thread_.channelId, txt);
    } else {
      err = mesh_.sendDirectMessage(thread_.peerNodeId, txt);
    }

    if (err == core::Error::Blocked) {
      mgr_->showToast("Listen only: TX blocked", ToastTone::Warn);
    } else if (err == core::Error::NotInitialized) {
      mgr_->showToast("LoRa radio is off", ToastTone::Warn);
    } else if (err == core::Error::BusBusy) {
      mgr_->showToast("Radio busy, retry", ToastTone::Info);
    } else if (err == core::Error::NotFound && !thread_.isChannel) {
      mgr_->showToast("Need peer ADVERT key first", ToastTone::Warn);
    } else if (err != core::Error::Ok) {
      mgr_->showToast("Send failed", ToastTone::Alert);
    } else {
      lv_textarea_set_text(composer_, "");
      updateCounter();
      // Defer bubble rebuild to onTick() so we never destroy/re-layout LVGL trees
      // synchronously inside LV_EVENT_READY / LV_EVENT_CLICKED callbacks.
      lastRev_ = 0xFFFFFFFFU;
      lastThreadSig_ = 0xFFFFFFFFU;
      hasRenderedOnce_ = false;
    }
  }

  void onInfoClick() {
    if (thread_.isChannel) {
      mgr_->push(core::ScreenId::JoinChannel);
      return;
    }
    const core::MeshPeer* p = mesh_.findPeer(thread_.protocol, thread_.peerNodeId);
    char info[64];
    if (p != nullptr) {
      snprintf(info, sizeof(info), "!%08lx · %s · RSSI %d dBm",
               static_cast<unsigned long>(p->nodeId), p->hasPubKey ? "PKI X25519" : "Ch key",
               static_cast<int>(std::lround(p->lastRssiDbm)));
    } else {
      snprintf(info, sizeof(info), "Node !%08lx", static_cast<unsigned long>(thread_.peerNodeId));
    }
    mgr_->showToast(info, ToastTone::Info, 2800);
  }

  uint32_t computeThreadSig() const {
    uint32_t h = 2166136261U;
    const size_t total = mesh_.messageCount();
    uint32_t cnt = 0;
    for (size_t i = 0; i < total; ++i) {
      const core::MeshMessage* m = mesh_.messageAt(i);
      if (m == nullptr || m->protocol != thread_.protocol) continue;
      if (thread_.isChannel) {
        if (!m->isChannel || m->channelId != thread_.channelId) continue;
      } else {
        if (m->isChannel || m->peerNodeId != thread_.peerNodeId) continue;
      }
      ++cnt;
      h = (h ^ m->seqId) * 16777619U;
      h = (h ^ (static_cast<uint32_t>(m->delivered) | (static_cast<uint32_t>(m->failed) << 1))) *
          16777619U;
    }
    return h ^ (cnt << 16);
  }

  void refreshHeaderAndMessages(bool forceBottom) {
    lastRev_ = mesh_.revision();
    lastThreadSig_ = computeThreadSig();
    const bool wasAtBottom =
        !hasRenderedOnce_ || forceBottom || (lv_obj_get_scroll_bottom(msgList_) <= 28);
    const int32_t savedScrollY = lv_obj_get_scroll_y(msgList_);

    if (thread_.isChannel) {
      const core::MeshChannel* ch = mesh_.findChannelById(thread_.channelId);
      lv_label_set_text(avLbl_, "#");
      lv_label_set_text(titleLbl_, ch != nullptr ? ch->name : "Channel");
      char sub[48];
      if (ch != nullptr) {
        snprintf(sub, sizeof(sub), "%s · 0x%02X · %s",
                 ch->protocol == core::MeshProtocol::MeshCore ? "MeshCore" : "Meshtastic",
                 ch->hashByte, ch->isDefault ? "Primary" : "Custom");
      } else {
        snprintf(sub, sizeof(sub), "Channel");
      }
      lv_label_set_text(subLbl_, sub);
    } else {
      const core::MeshPeer* p = mesh_.findPeer(thread_.protocol, thread_.peerNodeId);
      if (p != nullptr) {
        char sh[5]{};
        snprintf(sh, sizeof(sh), "%.4s", p->shortName);
        lv_label_set_text(avLbl_, sh);
        lv_label_set_text(titleLbl_, p->longName);
        char sub[52];
        snprintf(sub, sizeof(sub), "Direct · %s · %uh · SNR %.1f dB",
                 p->hasPubKey ? "PKI" : "Ch key", static_cast<unsigned>(p->lastHops),
                 static_cast<double>(p->lastSnrDb));
        lv_label_set_text(subLbl_, sub);
        updatePinButton(p->pinned);
      } else {
        lv_label_set_text(avLbl_, "DM");
        char nm[20];
        snprintf(nm, sizeof(nm), "!%08lx", static_cast<unsigned long>(thread_.peerNodeId));
        lv_label_set_text(titleLbl_, nm);
        lv_label_set_text(subLbl_, "Direct message");
        updatePinButton(false);
      }
    }

    lv_obj_clean(msgList_);
    static constexpr size_t kMaxRenderedBubbles = 40;
    const size_t total = mesh_.messageCount();

    // First pass: count matching messages in this thread so we render the latest 40 smoothly
    size_t matchCount = 0;
    for (size_t i = 0; i < total; ++i) {
      const core::MeshMessage* m = mesh_.messageAt(i);
      if (m == nullptr || m->protocol != thread_.protocol) continue;
      if (thread_.isChannel) {
        if (!m->isChannel || m->channelId != thread_.channelId) continue;
      } else {
        if (m->isChannel || m->peerNodeId != thread_.peerNodeId) continue;
      }
      ++matchCount;
    }

    const size_t skipMatches =
        (matchCount > kMaxRenderedBubbles) ? (matchCount - kMaxRenderedBubbles) : 0U;
    if (skipMatches > 0) {
      lv_obj_t* more = lv_label_create(msgList_);
      char moreBuf[64];
      snprintf(moreBuf, sizeof(moreBuf), "Showing latest %u of %u messages",
               static_cast<unsigned>(kMaxRenderedBubbles), static_cast<unsigned>(matchCount));
      lv_label_set_text(more, moreBuf);
      lv_obj_set_width(more, LV_PCT(100));
      lv_obj_set_style_text_align(more, LV_TEXT_ALIGN_CENTER, 0);
      lv_obj_set_style_text_font(more, Theme::fontKeycap9(), 0);
      lv_obj_set_style_text_color(more, lv_color_hex(colors::kTextMuted), 0);
    }

    size_t seen = 0;
    size_t shown = 0;
    for (size_t i = 0; i < total; ++i) {
      const core::MeshMessage* m = mesh_.messageAt(i);
      if (m == nullptr || m->protocol != thread_.protocol) continue;
      if (thread_.isChannel) {
        if (!m->isChannel || m->channelId != thread_.channelId) continue;
      } else {
        if (m->isChannel || m->peerNodeId != thread_.peerNodeId) continue;
      }
      if (seen++ < skipMatches) continue;

      addBubble(*m);
      ++shown;
    }

    if (shown == 0) {
      lv_obj_t* empty = lv_label_create(msgList_);
      lv_label_set_text(
          empty, radio_.metrics().listenOnly
                     ? "No messages yet.\nListen-only mode is ON (RX only)."
                     : "No messages yet.\nType below and press Enter to send over LoRa.");
      lv_label_set_long_mode(empty, LV_LABEL_LONG_WRAP);
      lv_obj_set_width(empty, LV_PCT(100));
      lv_obj_set_style_text_font(empty, Theme::fontSecondary11(), 0);
      lv_obj_set_style_text_color(empty, lv_color_hex(colors::kTextMuted), 0);
      lv_obj_set_style_pad_top(empty, 16, 0);
    } else {
      lv_obj_update_layout(msgList_);
      if (wasAtBottom) {
        lv_obj_scroll_to_y(msgList_, LV_COORD_MAX, LV_ANIM_OFF);
      } else {
        lv_obj_scroll_to_y(msgList_, savedScrollY, LV_ANIM_OFF);
      }
    }
    hasRenderedOnce_ = true;
  }

  void addBubble(const core::MeshMessage& m) {
    lv_obj_t* wrap = lv_obj_create(msgList_);
    clearChrome(wrap);
    lv_obj_clear_flag(wrap, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(wrap, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(wrap, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(wrap, LV_FLEX_ALIGN_START,
                          m.outgoing ? LV_FLEX_ALIGN_END : LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START);
    lv_obj_set_style_pad_row(wrap, 2, 0);

    lv_obj_t* bub = lv_obj_create(wrap);
    clearChrome(bub);
    lv_obj_clear_flag(bub, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(bub, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_max_width(bub, 236, 0);
    lv_obj_set_style_radius(bub, 14, 0);
    lv_obj_set_style_bg_color(bub, lv_color_hex(m.outgoing ? colors::kPrimary : colors::kTile), 0);
    lv_obj_set_style_bg_opa(bub, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_top(bub, 6, 0);
    lv_obj_set_style_pad_bottom(bub, 6, 0);
    lv_obj_set_style_pad_left(bub, 10, 0);
    lv_obj_set_style_pad_right(bub, 10, 0);
    lv_obj_set_flex_flow(bub, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(bub, 2, 0);

    if (!m.outgoing && m.isChannel && m.senderName[0] != '\0') {
      lv_obj_t* sender = lv_label_create(bub);
      lv_label_set_text(sender, m.senderName);
      lv_obj_set_style_text_font(sender, Theme::fontLabel10(), 0);
      lv_obj_set_style_text_color(sender, lv_color_hex(colors::kHueMessages.fg), 0);
    }

    lv_obj_t* body = lv_label_create(bub);
    lv_label_set_text(body, m.text);
    lv_label_set_long_mode(body, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_max_width(body, 214, 0);
    lv_obj_set_style_text_font(body, Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(
        body, lv_color_hex(m.outgoing ? colors::kOnPrimary : colors::kTextPrimary), 0);

    // Metadata line below bubble
    char meta[112];
    uint32_t metaColor = colors::kTextSecondary;
    const bool showHops = (mgr_ != nullptr) ? mgr_->bsp().settings().showChatHops : true;
    lastShowHops_ = showHops;
    if (m.outgoing) {
      if (m.failed) {
        snprintf(meta, sizeof(meta), "TX failed");
        metaColor = colors::kAlert;
      } else if (m.delivered) {
        snprintf(meta, sizeof(meta), "Delivered · %u ms%s", static_cast<unsigned>(m.airtimeMs),
                 m.pkiEncrypted ? " · PKI" : "");
        metaColor = colors::kPrimary;
      } else {
        snprintf(meta, sizeof(meta), "Sent · %u ms%s", static_cast<unsigned>(m.airtimeMs),
                 m.pkiEncrypted ? " · PKI" : "");
        metaColor = colors::kTxFg;
      }
    } else {
      char hopBuf[52]{};
      if (showHops) {
        if (m.hops == 0U) {
          snprintf(hopBuf, sizeof(hopBuf), " · 0 hops (Direct)");
        } else {
          int w = snprintf(hopBuf, sizeof(hopBuf), " · %u hop%s", static_cast<unsigned>(m.hops),
                           m.hops == 1U ? "" : "s");
          const MessageRoute* rt = mesh_.messageRouteBySeq(m.seqId);
          if (rt != nullptr && rt->hopHashCount > 0U && w > 0 && static_cast<size_t>(w) + 8U < sizeof(hopBuf)) {
            if (m.protocol == core::MeshProtocol::Meshtastic) {
              snprintf(hopBuf + w, sizeof(hopBuf) - static_cast<size_t>(w), " (via %02X)",
                       static_cast<unsigned>(rt->hopHashes[0]));
            } else {
              w += snprintf(hopBuf + w, sizeof(hopBuf) - static_cast<size_t>(w), " (");
              const uint8_t showN = (rt->hopHashCount > 4U) ? 4U : rt->hopHashCount;
              for (uint8_t hi = 0; hi < showN; ++hi) {
                if (static_cast<size_t>(w) + 6U >= sizeof(hopBuf)) break;
                w += snprintf(hopBuf + w, sizeof(hopBuf) - static_cast<size_t>(w), "%s%02X",
                              hi > 0U ? ">" : "", static_cast<unsigned>(rt->hopHashes[hi]));
              }
              if (rt->hopHashCount > showN && static_cast<size_t>(w) + 4U < sizeof(hopBuf)) {
                w += snprintf(hopBuf + w, sizeof(hopBuf) - static_cast<size_t>(w), "..");
              }
              snprintf(hopBuf + w, sizeof(hopBuf) - static_cast<size_t>(w), ")");
            }
          }
        }
      }
      const int rssiInt = static_cast<int>(std::lround(m.rssiDbm));
      if (rssiInt < 0) {
        snprintf(meta, sizeof(meta), "RSSI −%d dBm · SNR %.1f%s%s", -rssiInt,
                 static_cast<double>(m.snrDb), hopBuf, m.pkiEncrypted ? " · PKI" : "");
      } else {
        snprintf(meta, sizeof(meta), "RSSI %d dBm · SNR %.1f%s%s", rssiInt,
                 static_cast<double>(m.snrDb), hopBuf, m.pkiEncrypted ? " · PKI" : "");
      }
    }

    lv_obj_t* metaLbl = lv_label_create(wrap);
    lv_label_set_text(metaLbl, meta);
    lv_label_set_long_mode(metaLbl, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_max_width(metaLbl, 250, 0);
    lv_obj_set_style_text_font(metaLbl, Theme::fontKeycap9(), 0);
    lv_obj_set_style_text_color(metaLbl, lv_color_hex(metaColor), 0);
    lv_obj_set_style_pad_left(metaLbl, m.outgoing ? 0 : 4, 0);
    lv_obj_set_style_pad_right(metaLbl, m.outgoing ? 4 : 0, 0);
  }

  MeshService& mesh_;
  radio::RadioService& radio_;
  ScreenManager* mgr_ = nullptr;
  lv_group_t* group_ = nullptr;
  core::ThreadKey thread_{};

  lv_obj_t* backBtn_ = nullptr;
  lv_obj_t* pinBtn_ = nullptr;
  lv_obj_t* pinLbl_ = nullptr;
  lv_obj_t* infoBtn_ = nullptr;
  lv_obj_t* avLbl_ = nullptr;
  lv_obj_t* titleLbl_ = nullptr;
  lv_obj_t* subLbl_ = nullptr;
  lv_obj_t* msgList_ = nullptr;
  lv_obj_t* composer_ = nullptr;
  lv_obj_t* countLbl_ = nullptr;
  lv_obj_t* sendBtn_ = nullptr;
  uint32_t lastRev_ = 0;
  uint32_t lastThreadSig_ = 0;
  bool hasRenderedOnce_ = false;
  bool lastShowHops_ = true;
};

}  // namespace

namespace detail {

ui::IScreen* createConversationScreen(MeshService& mesh, radio::RadioService& radio) {
  return new ConversationScreen(mesh, radio);
}

}  // namespace detail

}  // namespace lily::mesh
#endif
