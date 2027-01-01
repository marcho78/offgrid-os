#include "lily/ui/components.hpp"

#include <cstdio>
#include <cstring>

namespace lily::ui {

namespace {

struct CallbackClosure {
  VoidCallback cb = nullptr;
  void* ctx = nullptr;
};

void invokeVoidClosure(lv_event_t* e) {
  auto* c = static_cast<CallbackClosure*>(lv_event_get_user_data(e));
  if (c != nullptr && c->cb != nullptr) {
    c->cb(c->ctx);
  }
}

void deleteClosureOnFree(lv_event_t* e) {
  auto* c = static_cast<CallbackClosure*>(lv_event_get_user_data(e));
  delete c;
}

void attachClickClosure(lv_obj_t* obj, VoidCallback cb, void* ctx) {
  if (cb == nullptr) {
    return;
  }
  auto* closure = new CallbackClosure{cb, ctx};
  lv_obj_add_event_cb(obj, invokeVoidClosure, LV_EVENT_CLICKED, closure);
  lv_obj_add_event_cb(obj, deleteClosureOnFree, LV_EVENT_DELETE, closure);
}

void deleteSwitchOnFree(lv_event_t* e) {
  auto* sw = static_cast<M3Switch*>(lv_event_get_user_data(e));
  delete sw;
}

void toggleSwitchOnRowClick(lv_event_t* e) {
  auto* sw = static_cast<M3Switch*>(lv_event_get_user_data(e));
  if (sw != nullptr) {
    sw->toggle(true);
  }
}

void clearContainerChrome(lv_obj_t* obj) {
  lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(obj, 0, 0);
  lv_obj_set_style_pad_all(obj, 0, 0);
  lv_obj_set_style_radius(obj, 0, 0);
  lv_obj_set_scrollable(obj, false);
}

}  // namespace

// ---------- StatusBar ----------

void StatusBar::create(lv_obj_t* parent, VoidCallback onTap, void* tapCtx) {
  onTap_ = onTap;
  tapCtx_ = tapCtx;
  lastTime_[0] = '\0';
  lastBatPct_ = 0xFF;
  lastBatCharging_ = false;
  lastSigBars_ = 0xFF;
  lastGpsState_ = 0xFF;
  lastSilentState_ = 0xFF;
  lastAgentState_ = 0xFF;
  lastPillMode_ = 0xFF;
  lastPillText_[0] = '\0';

  root_ = lv_obj_create(parent);
  clearContainerChrome(root_);
  lv_obj_set_size(root_, layout::kScreenW, layout::kStatusBarH);
  lv_obj_set_pos(root_, 0, 0);
  lv_obj_set_style_bg_color(root_, lv_color_hex(colors::kGround), 0);
  lv_obj_set_style_bg_opa(root_, Theme::hasWallpaperLoaded() ? LV_OPA_70 : LV_OPA_COVER, 0);
  lv_obj_set_style_pad_left(root_, layout::kMargin, 0);
  lv_obj_set_style_pad_right(root_, layout::kMargin, 0);
  lv_obj_set_flex_flow(root_, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(root_, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_clickable(root_, true);
  lv_obj_add_event_cb(root_, onClicked, LV_EVENT_CLICKED, this);

  // Left cluster: clock + dedicated persistent AI Agent badge (never shadowed by unread/RX-only)
  lv_obj_t* leftCluster = lv_obj_create(root_);
  clearContainerChrome(leftCluster);
  lv_obj_set_size(leftCluster, LV_SIZE_CONTENT, layout::kStatusBarH);
  lv_obj_set_flex_flow(leftCluster, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(leftCluster, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(leftCluster, 6, 0);
  lv_obj_set_event_bubble(leftCluster, true);

  timeLabel_ = lv_label_create(leftCluster);
  lv_label_set_text(timeLabel_, "10:24");
  lv_obj_set_style_text_font(timeLabel_, Theme::fontLabel10(), 0);
  lv_obj_set_style_text_color(timeLabel_, lv_color_hex(colors::kTextPrimary), 0);

  agentPill_ = lv_obj_create(leftCluster);
  clearContainerChrome(agentPill_);
  lv_obj_set_height(agentPill_, 15);
  lv_obj_set_width(agentPill_, LV_SIZE_CONTENT);
  lv_obj_set_style_radius(agentPill_, 8, 0);
  lv_obj_set_style_bg_color(agentPill_, lv_color_hex(colors::kPrimary), 0);
  lv_obj_set_style_bg_opa(agentPill_, LV_OPA_COVER, 0);
  lv_obj_set_style_pad_left(agentPill_, 5, 0);
  lv_obj_set_style_pad_right(agentPill_, 6, 0);
  lv_obj_set_flex_flow(agentPill_, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(agentPill_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(agentPill_, 4, 0);
  lv_obj_set_hidden(agentPill_, true);
  lv_obj_set_event_bubble(agentPill_, true);

  agentDot_ = lv_obj_create(agentPill_);
  clearContainerChrome(agentDot_);
  lv_obj_set_size(agentDot_, 5, 5);
  lv_obj_set_style_radius(agentDot_, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(agentDot_, lv_color_hex(colors::kOnPrimary), 0);
  lv_obj_set_style_bg_opa(agentDot_, LV_OPA_COVER, 0);

  agentLabel_ = lv_label_create(agentPill_);
  lv_label_set_text(agentLabel_, "AI");
  lv_obj_set_style_text_font(agentLabel_, Theme::fontLabel10(), 0);
  lv_obj_set_style_text_color(agentLabel_, lv_color_hex(colors::kOnPrimary), 0);

  // Center dynamic live pill (RX / TX / Msg)
  pill_ = lv_obj_create(root_);
  clearContainerChrome(pill_);
  lv_obj_set_height(pill_, 16);
  lv_obj_set_width(pill_, LV_SIZE_CONTENT);
  lv_obj_set_style_radius(pill_, 8, 0);
  lv_obj_set_style_bg_color(pill_, lv_color_hex(colors::kContainer), 0);
  lv_obj_set_style_bg_opa(pill_, LV_OPA_COVER, 0);
  lv_obj_set_style_pad_left(pill_, 6, 0);
  lv_obj_set_style_pad_right(pill_, 8, 0);
  lv_obj_set_flex_flow(pill_, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(pill_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(pill_, 5, 0);
  lv_obj_set_hidden(pill_, true);
  lv_obj_set_event_bubble(pill_, true);

  pillDot_ = lv_obj_create(pill_);
  clearContainerChrome(pillDot_);
  lv_obj_set_size(pillDot_, 6, 6);
  lv_obj_set_style_radius(pillDot_, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(pillDot_, lv_color_hex(colors::kRx), 0);
  lv_obj_set_style_bg_opa(pillDot_, LV_OPA_COVER, 0);

  pillLabel_ = lv_label_create(pill_);
  lv_label_set_text(pillLabel_, "");
  lv_obj_set_style_text_font(pillLabel_, Theme::fontLabel10(), 0);
  lv_obj_set_style_text_color(pillLabel_, lv_color_hex(colors::kOnContainer), 0);

  // Right status cluster: muted bell (when silent) + signal bars + GPS arrow + battery
  lv_obj_t* rightCluster = lv_obj_create(root_);
  clearContainerChrome(rightCluster);
  lv_obj_set_size(rightCluster, LV_SIZE_CONTENT, layout::kStatusBarH);
  lv_obj_set_flex_flow(rightCluster, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(rightCluster, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(rightCluster, 5, 0);
  lv_obj_set_event_bubble(rightCluster, true);

  silentIcon_ = createTintedIcon(rightCluster, &lily_icon_silent, colors::kTx);
  lv_obj_set_event_bubble(silentIcon_, true);
  lv_obj_set_hidden(silentIcon_, true);

  lv_obj_t* sigWrap = lv_obj_create(rightCluster);
  clearContainerChrome(sigWrap);
  lv_obj_set_size(sigWrap, 14, 10);
  lv_obj_set_flex_flow(sigWrap, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(sigWrap, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
  lv_obj_set_event_bubble(sigWrap, true);
  static constexpr int32_t kBarHeights[4] = {3, 5, 7, 10};
  for (int i = 0; i < 4; ++i) {
    sigBars_[i] = lv_obj_create(sigWrap);
    clearContainerChrome(sigBars_[i]);
    lv_obj_set_size(sigBars_[i], 2, kBarHeights[i]);
    lv_obj_set_style_radius(sigBars_[i], 1, 0);
    lv_obj_set_style_bg_color(sigBars_[i],
                              lv_color_hex(i < 3 ? colors::kTextPrimary : colors::kControlBorder),
                              0);
    lv_obj_set_style_bg_opa(sigBars_[i], LV_OPA_COVER, 0);
  }

  gpsIcon_ = createTintedIcon(rightCluster, &lily_icon_nav_arrow, colors::kPrimary);
  lv_obj_set_event_bubble(gpsIcon_, true);

  lv_obj_t* batWrap = lv_obj_create(rightCluster);
  clearContainerChrome(batWrap);
  lv_obj_set_size(batWrap, LV_SIZE_CONTENT, 12);
  lv_obj_set_flex_flow(batWrap, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(batWrap, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(batWrap, 3, 0);
  lv_obj_set_event_bubble(batWrap, true);

  batLabel_ = lv_label_create(batWrap);
  lv_label_set_text(batLabel_, "82%");
  lv_obj_set_style_text_font(batLabel_, Theme::fontLabel10(), 0);
  lv_obj_set_style_text_color(batLabel_, lv_color_hex(colors::kTextPrimary), 0);

  lv_obj_t* batBody = lv_obj_create(batWrap);
  clearContainerChrome(batBody);
  lv_obj_set_size(batBody, 17, 10);
  lv_obj_set_style_radius(batBody, 2, 0);
  lv_obj_set_style_border_color(batBody, lv_color_hex(colors::kTextSecondary), 0);
  lv_obj_set_style_border_width(batBody, 1, 0);
  lv_obj_set_style_pad_all(batBody, 2, 0);

  batFill_ = lv_obj_create(batBody);
  clearContainerChrome(batFill_);
  lv_obj_set_size(batFill_, 10, 6);
  lv_obj_set_style_radius(batFill_, 1, 0);
  lv_obj_set_style_bg_color(batFill_, lv_color_hex(colors::kTextPrimary), 0);
  lv_obj_set_style_bg_opa(batFill_, LV_OPA_COVER, 0);
}

void StatusBar::onClicked(lv_event_t* e) {
  auto* self = static_cast<StatusBar*>(lv_event_get_user_data(e));
  if (self != nullptr && self->onTap_ != nullptr) {
    self->onTap_(self->tapCtx_);
  }
}

void StatusBar::applyTheme(bool wallpaperActive) {
  if (root_ == nullptr) return;
  lv_obj_set_style_bg_color(root_, lv_color_hex(colors::kGround), 0);
  lv_obj_set_style_bg_opa(root_, wallpaperActive ? LV_OPA_70 : LV_OPA_COVER, 0);
  if (timeLabel_ != nullptr) {
    lv_obj_set_style_text_color(timeLabel_, lv_color_hex(colors::kTextPrimary), 0);
  }
  if (batLabel_ != nullptr) {
    lv_obj_set_style_text_color(batLabel_, lv_color_hex(colors::kTextPrimary), 0);
  }
  // Force next refreshStatusBar() to repaint signal/GPS/silent/battery/agent/pill colors
  lastSigBars_ = 0xFF;
  lastGpsState_ = 0xFF;
  lastSilentState_ = 0xFF;
  lastAgentState_ = 0xFF;
  lastBatPct_ = 0xFF;
  lastPillMode_ = 0xFF;
}

void StatusBar::setTime(const char* hhmm) {
  if (timeLabel_ == nullptr || hhmm == nullptr) return;
  if (std::strcmp(lastTime_, hhmm) == 0) return;
  snprintf(lastTime_, sizeof(lastTime_), "%s", hhmm);
  lv_label_set_text(timeLabel_, hhmm);
}

void StatusBar::setBattery(uint8_t percent, bool charging) {
  const uint8_t p = percent > 100 ? 100 : percent;
  if (p == lastBatPct_ && charging == lastBatCharging_) return;
  lastBatPct_ = p;
  lastBatCharging_ = charging;
  if (batLabel_ != nullptr) {
    char buf[8];
    snprintf(buf, sizeof(buf), "%u%%", p);
    lv_label_set_text(batLabel_, buf);
  }
  if (batFill_ != nullptr) {
    const int32_t w = (static_cast<int32_t>(p) * 13 + 50) / 100;
    lv_obj_set_width(batFill_, w < 1 ? 1 : w);
    uint32_t fillCol = colors::kTextPrimary;
    if (charging) {
      fillCol = colors::kGpsFix;
    } else if (p <= 15) {
      fillCol = colors::kAlert;
    } else if (p <= 30) {
      fillCol = colors::kTx;
    }
    lv_obj_set_style_bg_color(batFill_, lv_color_hex(fillCol), 0);
  }
}

void StatusBar::setSignalBars(uint8_t bars0to4) {
  const uint8_t b = bars0to4 > 4 ? 4 : bars0to4;
  if (b == lastSigBars_) return;
  lastSigBars_ = b;
  for (int i = 0; i < 4; ++i) {
    if (sigBars_[i] != nullptr) {
      lv_obj_set_style_bg_color(
          sigBars_[i], lv_color_hex(i < b ? colors::kTextPrimary : colors::kControlBorder), 0);
    }
  }
}

void StatusBar::setGpsState(bool enabled, bool hasFix) {
  if (gpsIcon_ == nullptr) {
    return;
  }
  const uint8_t st = !enabled ? 0U : (hasFix ? 2U : 1U);
  if (st == lastGpsState_) return;
  lastGpsState_ = st;
  if (!enabled) {
    lv_obj_set_hidden(gpsIcon_, true);
    return;
  }
  lv_obj_set_hidden(gpsIcon_, false);
  lv_obj_set_style_image_recolor(
      gpsIcon_, lv_color_hex(hasFix ? colors::kPrimary : colors::kControlBorder), 0);
}

void StatusBar::setSilent(bool silent) {
  if (silentIcon_ == nullptr) {
    return;
  }
  const uint8_t st = silent ? 1U : 0U;
  if (st == lastSilentState_) return;
  lastSilentState_ = st;
  lv_obj_set_hidden(silentIcon_, !silent);
  if (silent) {
    lv_obj_set_style_image_recolor(silentIcon_, lv_color_hex(colors::kTx), 0);
  }
}

void StatusBar::setAgentActive(bool active) {
  if (agentPill_ == nullptr) return;
  const uint8_t st = active ? 1U : 0U;
  if (st == lastAgentState_) return;
  lastAgentState_ = st;
  lv_obj_set_hidden(agentPill_, !active);
  if (active) {
    lv_obj_set_style_bg_color(agentPill_, lv_color_hex(colors::kPrimary), 0);
    if (agentDot_ != nullptr) {
      lv_obj_set_style_bg_color(agentDot_, lv_color_hex(colors::kOnPrimary), 0);
    }
    if (agentLabel_ != nullptr) {
      lv_obj_set_style_text_color(agentLabel_, lv_color_hex(colors::kOnPrimary), 0);
    }
  }
}

void StatusBar::setLivePill(LivePillMode mode, const char* text) {
  if (pill_ == nullptr) {
    return;
  }
  const bool hide = (mode == LivePillMode::Hidden || text == nullptr || text[0] == '\0');
  const uint8_t effMode = hide ? 0U : static_cast<uint8_t>(mode);
  const char* effText = hide ? "" : text;
  if (effMode == lastPillMode_ && std::strcmp(lastPillText_, effText) == 0) {
    return;
  }
  lastPillMode_ = effMode;
  snprintf(lastPillText_, sizeof(lastPillText_), "%s", effText);
  if (hide) {
    lv_obj_set_hidden(pill_, true);
    return;
  }
  lv_obj_set_hidden(pill_, false);
  lv_label_set_text(pillLabel_, effText);
  if (mode == LivePillMode::Tx) {
    lv_obj_set_style_bg_color(pill_, lv_color_hex(colors::kTxBg), 0);
    lv_obj_set_style_bg_color(pillDot_, lv_color_hex(colors::kTx), 0);
    lv_obj_set_style_text_color(pillLabel_, lv_color_hex(colors::kTxFg), 0);
  } else if (mode == LivePillMode::Message) {
    lv_obj_set_style_bg_color(pill_, lv_color_hex(colors::kHueMessages.bg), 0);
    lv_obj_set_style_bg_color(pillDot_, lv_color_hex(colors::kHueMessages.fg), 0);
    lv_obj_set_style_text_color(pillLabel_, lv_color_hex(colors::kHueMessages.fg), 0);
  } else {
    lv_obj_set_style_bg_color(pill_, lv_color_hex(colors::kContainer), 0);
    lv_obj_set_style_bg_color(pillDot_, lv_color_hex(colors::kRx), 0);
    lv_obj_set_style_text_color(pillLabel_, lv_color_hex(colors::kOnContainer), 0);
  }
}

// ---------- AppHeader & Containers ----------

AppHeaderParts createAppHeader(lv_obj_t* parent,
                               const char* title,
                               bool largeTitle,
                               VoidCallback onBack,
                               void* backCtx,
                               lv_group_t* group) {
  AppHeaderParts parts{};
  parts.root = lv_obj_create(parent);
  clearContainerChrome(parts.root);
  lv_obj_set_size(parts.root, layout::kScreenW, largeTitle ? 36 : layout::kHeaderH);
  lv_obj_set_style_pad_left(parts.root, layout::kMargin, 0);
  lv_obj_set_style_pad_right(parts.root, layout::kMargin, 0);
  lv_obj_set_flex_flow(parts.root, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(parts.root, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(parts.root, 8, 0);

  if (onBack != nullptr) {
    parts.backBtn = lv_button_create(parts.root);
    lv_obj_set_size(parts.backBtn, 24, 24);
    lv_obj_set_style_radius(parts.backBtn, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(parts.backBtn, lv_color_hex(colors::kTile), 0);
    lv_obj_set_style_bg_opa(parts.backBtn, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(parts.backBtn, 0, 0);
    lv_obj_set_style_pad_all(parts.backBtn, 0, 0);
    lv_obj_add_style(parts.backBtn, Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
    lv_obj_add_style(parts.backBtn, Theme::pressedStyle(), LV_STATE_PRESSED);
    lv_obj_t* backIc = createTintedIcon(parts.backBtn, &lily_icon_back, colors::kTextPrimary);
    lv_obj_center(backIc);
    attachClickClosure(parts.backBtn, onBack, backCtx);
    if (group != nullptr) {
      lv_group_add_obj(group, parts.backBtn);
    }
  }

  parts.titleLabel = lv_label_create(parts.root);
  lv_label_set_text(parts.titleLabel, title != nullptr ? title : "");
  lv_obj_set_style_text_font(parts.titleLabel,
                             largeTitle ? Theme::fontLargeTitle22() : Theme::fontHeader20(), 0);
  lv_obj_set_style_text_color(parts.titleLabel, lv_color_hex(colors::kTextPrimary), 0);
  lv_obj_set_flex_grow(parts.titleLabel, 1);

  parts.rightSlot = lv_obj_create(parts.root);
  clearContainerChrome(parts.rightSlot);
  lv_obj_set_size(parts.rightSlot, LV_SIZE_CONTENT, 26);
  lv_obj_set_flex_flow(parts.rightSlot, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(parts.rightSlot, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(parts.rightSlot, 6, 0);

  return parts;
}

lv_obj_t* createSectionHeader(lv_obj_t* parent, const char* title) {
  lv_obj_t* lbl = lv_label_create(parent);
  lv_label_set_text(lbl, title != nullptr ? title : "");
  lv_obj_set_style_text_font(lbl, Theme::fontSecondary11(), 0);
  lv_obj_set_style_text_color(lbl, lv_color_hex(colors::kTextSecondary), 0);
  lv_obj_set_style_pad_left(lbl, 4, 0);
  lv_obj_set_style_pad_top(lbl, 10, 0);
  lv_obj_set_style_pad_bottom(lbl, 4, 0);
  return lbl;
}

lv_obj_t* createGroupedList(lv_obj_t* parent, int32_t widthPx) {
  lv_obj_t* card = lv_obj_create(parent);
  lv_obj_add_style(card, Theme::groupCardStyle(), 0);
  lv_obj_set_width(card, widthPx);
  lv_obj_set_height(card, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(card, 0, 0);
  lv_obj_set_scrollable(card, false);
  return card;
}

lv_obj_t* createIconWell(lv_obj_t* parent,
                         const lv_image_dsc_t* icon,
                         colors::IconHue hue,
                         int32_t sizePx,
                         int32_t radiusPx) {
  lv_obj_t* box = lv_obj_create(parent);
  clearContainerChrome(box);
  lv_obj_set_size(box, sizePx, sizePx);
  lv_obj_set_style_radius(box, radiusPx, 0);
  lv_obj_set_style_bg_color(box, lv_color_hex(hue.bg), 0);
  lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
  lv_obj_set_event_bubble(box, true);
  if (icon != nullptr) {
    lv_obj_t* ic = createTintedIcon(box, icon, hue.fg);
    lv_obj_center(ic);
    lv_obj_set_event_bubble(ic, true);
  }
  return box;
}

lv_obj_t* createKeycap(lv_obj_t* parent, const char* label) {
  lv_obj_t* cap = lv_obj_create(parent);
  lv_obj_set_scrollable(cap, false);
  lv_obj_add_style(cap, Theme::keycapStyle(), 0);
  lv_obj_set_size(cap, LV_SIZE_CONTENT, 15);
  lv_obj_set_style_min_width(cap, 15, 0);
  lv_obj_set_flex_flow(cap, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(cap, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_event_bubble(cap, true);

  lv_obj_t* lbl = lv_label_create(cap);
  lv_label_set_text(lbl, label != nullptr ? label : "");
  lv_obj_set_style_text_font(lbl, Theme::fontKeycap9(), 0);
  lv_obj_set_style_text_color(lbl, lv_color_hex(colors::kTextPrimary), 0);
  lv_obj_set_event_bubble(lbl, true);
  return cap;
}

// ---------- M3Switch ----------

lv_obj_t* M3Switch::create(lv_obj_t* parent, bool initialOn, BoolCallback onChange, void* ctx) {
  checked_ = initialOn;
  onChange_ = onChange;
  ctx_ = ctx;

  root_ = lv_obj_create(parent);
  clearContainerChrome(root_);
  lv_obj_set_size(root_, 36, 20);
  lv_obj_set_style_radius(root_, 10, 0);
  lv_obj_set_style_pad_left(root_, 3, 0);
  lv_obj_set_style_pad_right(root_, 3, 0);
  lv_obj_set_flex_flow(root_, LV_FLEX_FLOW_ROW);
  lv_obj_set_clickable(root_, true);
  lv_obj_add_event_cb(root_, onEvent, LV_EVENT_CLICKED, this);

  thumb_ = lv_obj_create(root_);
  clearContainerChrome(thumb_);
  lv_obj_set_style_radius(thumb_, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_opa(thumb_, LV_OPA_COVER, 0);
  lv_obj_set_event_bubble(thumb_, true);

  checkIcon_ = createTintedIcon(thumb_, &lily_icon_check, colors::kOnPrimary);
  lv_obj_center(checkIcon_);
  lv_obj_set_event_bubble(checkIcon_, true);

  syncVisuals();
  return root_;
}

void M3Switch::setChecked(bool on, bool notify) {
  if (checked_ == on) {
    return;
  }
  checked_ = on;
  syncVisuals();
  if (notify && onChange_ != nullptr) {
    onChange_(checked_, ctx_);
  }
}

void M3Switch::toggle(bool notify) {
  setChecked(!checked_, notify);
}

void M3Switch::syncVisuals() {
  if (root_ == nullptr) {
    return;
  }
  if (checked_) {
    lv_obj_set_flex_align(root_, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_bg_color(root_, lv_color_hex(colors::kPrimary), 0);
    lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(root_, 0, 0);
    lv_obj_set_size(thumb_, 16, 16);
    lv_obj_set_style_bg_color(thumb_, lv_color_hex(colors::kWhite), 0);
    lv_obj_set_hidden(checkIcon_, false);
  } else {
    lv_obj_set_flex_align(root_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_bg_color(root_, lv_color_hex(colors::kControlOff), 0);
    lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(root_, lv_color_hex(colors::kControlBorder), 0);
    lv_obj_set_style_border_width(root_, 2, 0);
    lv_obj_set_size(thumb_, 12, 12);
    lv_obj_set_style_bg_color(thumb_, lv_color_hex(0x8A9AA0U), 0);
    lv_obj_set_hidden(checkIcon_, true);
  }
}

void M3Switch::onEvent(lv_event_t* e) {
  auto* self = static_cast<M3Switch*>(lv_event_get_user_data(e));
  if (self != nullptr) {
    self->toggle(true);
  }
}

// ---------- Grouped ListRow ----------

ListRowParts addListRow(lv_obj_t* groupCard, const ListRowSpec& spec, lv_group_t* group) {
  ListRowParts parts{};
  const uint32_t existingChildren = lv_obj_get_child_count(groupCard);

  if (spec.showTopDivider && existingChildren > 0) {
    lv_obj_t* div = lv_obj_create(groupCard);
    clearContainerChrome(div);
    lv_obj_set_size(div, LV_PCT(100), 1);
    lv_obj_set_style_bg_color(div, lv_color_hex(colors::kDivider), 0);
    lv_obj_set_style_bg_opa(div, LV_OPA_COVER, 0);
  }

  const bool interactive =
      (spec.onClick != nullptr || spec.rightKind == RowRightKind::Switch || group != nullptr);

  parts.row = lv_obj_create(groupCard);
  clearContainerChrome(parts.row);
  lv_obj_set_width(parts.row, LV_PCT(100));
  lv_obj_set_height(parts.row, spec.subtitle != nullptr ? layout::kTwoLineRowH : layout::kRowH);
  lv_obj_set_style_pad_left(parts.row, 10, 0);
  lv_obj_set_style_pad_right(parts.row, 10, 0);
  lv_obj_set_flex_flow(parts.row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(parts.row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(parts.row, 9, 0);

  if (interactive) {
    lv_obj_set_clickable(parts.row, true);
    lv_obj_set_scroll_on_focus(parts.row, true);
    lv_obj_add_style(parts.row, Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
    lv_obj_add_style(parts.row, Theme::pressedStyle(), LV_STATE_PRESSED);
    if (group != nullptr) {
      lv_group_add_obj(group, parts.row);
    }
  }

  if (spec.icon != nullptr) {
    createIconWell(parts.row, spec.icon, spec.hue, 22, 6);
  }

  lv_obj_t* textCol = lv_obj_create(parts.row);
  clearContainerChrome(textCol);
  lv_obj_set_height(textCol, LV_SIZE_CONTENT);
  lv_obj_set_flex_grow(textCol, 1);
  lv_obj_set_flex_flow(textCol, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(textCol, 1, 0);
  lv_obj_set_event_bubble(textCol, true);

  parts.titleLabel = lv_label_create(textCol);
  lv_label_set_text(parts.titleLabel, spec.title != nullptr ? spec.title : "");
  lv_label_set_long_mode(parts.titleLabel, LV_LABEL_LONG_DOT);
  lv_obj_set_width(parts.titleLabel, LV_PCT(100));
  lv_obj_set_style_text_font(parts.titleLabel, Theme::fontBody13(), 0);
  lv_obj_set_style_text_color(parts.titleLabel, lv_color_hex(colors::kTextPrimary), 0);

  if (spec.subtitle != nullptr) {
    parts.subtitleLabel = lv_label_create(textCol);
    lv_label_set_text(parts.subtitleLabel, spec.subtitle);
    lv_label_set_long_mode(parts.subtitleLabel, LV_LABEL_LONG_DOT);
    lv_obj_set_width(parts.subtitleLabel, LV_PCT(100));
    lv_obj_set_style_text_font(parts.subtitleLabel, Theme::fontSecondary11(), 0);
    lv_obj_set_style_text_color(parts.subtitleLabel, lv_color_hex(colors::kTextSecondary), 0);
  }

  if (spec.rightKind == RowRightKind::ValueChevron || spec.rightKind == RowRightKind::ValueOnly) {
    if (spec.value != nullptr) {
      parts.valueLabel = lv_label_create(parts.row);
      lv_label_set_text(parts.valueLabel, spec.value);
      lv_obj_set_style_text_font(parts.valueLabel,
                                 spec.monoValue ? Theme::fontMono12() : Theme::fontBody12(), 0);
      lv_obj_set_style_text_color(parts.valueLabel, lv_color_hex(colors::kTextSecondary), 0);
      lv_obj_set_event_bubble(parts.valueLabel, true);
    }
  }

  if (spec.rightKind == RowRightKind::Chevron || spec.rightKind == RowRightKind::ValueChevron) {
    lv_obj_t* chev = createTintedIcon(parts.row, &lily_icon_chevron, colors::kTextMuted);
    lv_obj_set_event_bubble(chev, true);
  } else if (spec.rightKind == RowRightKind::Switch) {
    auto* sw = new M3Switch();
    sw->create(parts.row, spec.switchState, spec.onToggle, spec.ctx);
    // Clicking anywhere on the row toggles the switch cleanly
    lv_obj_set_clickable(sw->root(), false);
    lv_obj_set_event_bubble(sw->root(), true);
    lv_obj_add_event_cb(parts.row, toggleSwitchOnRowClick, LV_EVENT_CLICKED, sw);
    lv_obj_add_event_cb(parts.row, deleteSwitchOnFree, LV_EVENT_DELETE, sw);
    parts.toggle = sw;
  }

  if (spec.onClick != nullptr && spec.rightKind != RowRightKind::Switch) {
    attachClickClosure(parts.row, spec.onClick, spec.ctx);
  }

  return parts;
}

// ---------- ExpressiveSlider ----------

lv_obj_t* ExpressiveSlider::create(lv_obj_t* parent,
                                   int32_t minVal,
                                   int32_t maxVal,
                                   int32_t initialVal,
                                   uint32_t fillColorHex,
                                   bool quickPillStyle,
                                   const lv_image_dsc_t* icon,
                                   const char* label,
                                   IntCallback onChange,
                                   void* ctx,
                                   lv_group_t* group) {
  min_ = minVal;
  max_ = maxVal > minVal ? maxVal : (minVal + 1);
  value_ = initialVal < min_ ? min_ : (initialVal > max_ ? max_ : initialVal);
  quickPill_ = quickPillStyle;
  onChange_ = onChange;
  ctx_ = ctx;

  root_ = lv_obj_create(parent);
  clearContainerChrome(root_);
  lv_obj_set_width(root_, LV_PCT(100));
  lv_obj_set_height(root_, quickPill_ ? 26 : 18);
  lv_obj_set_flex_flow(root_, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(root_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(root_, 3, 0);
  lv_obj_set_clickable(root_, true);
  lv_obj_set_scroll_on_focus(root_, true);
  lv_obj_set_user_flag(root_, kUserFlagHorizontalSlider, true);
  lv_obj_set_style_radius(root_, quickPill_ ? 13 : 6, LV_STATE_FOCUS_KEY);
  lv_obj_set_style_outline_color(root_, lv_color_hex(colors::kPrimary), LV_STATE_FOCUS_KEY);
  lv_obj_set_style_outline_width(root_, 2, LV_STATE_FOCUS_KEY);
  lv_obj_set_style_outline_pad(root_, 1, LV_STATE_FOCUS_KEY);
  lv_obj_add_event_cb(root_, onEvent, LV_EVENT_PRESSING, this);
  lv_obj_add_event_cb(root_, onEvent, LV_EVENT_PRESSED, this);
  lv_obj_add_event_cb(root_, onEvent, LV_EVENT_KEY, this);
  if (group != nullptr) {
    lv_group_add_obj(group, root_);
  }

  fillBar_ = lv_obj_create(root_);
  clearContainerChrome(fillBar_);
  lv_obj_set_height(fillBar_, quickPill_ ? 26 : 10);
  lv_obj_set_style_radius(fillBar_, quickPill_ ? 13 : 5, 0);
  lv_obj_set_style_bg_color(fillBar_, lv_color_hex(fillColorHex), 0);
  lv_obj_set_style_bg_opa(fillBar_, LV_OPA_COVER, 0);
  lv_obj_set_event_bubble(fillBar_, true);

  if (quickPill_) {
    lv_obj_set_flex_flow(fillBar_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(fillBar_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_left(fillBar_, 8, 0);
    lv_obj_set_style_pad_column(fillBar_, 6, 0);
    if (icon != nullptr) {
      lv_obj_t* ic = createTintedIcon(fillBar_, icon, colors::kOnPrimary);
      lv_obj_set_event_bubble(ic, true);
    }
    if (label != nullptr) {
      lv_obj_t* lbl = lv_label_create(fillBar_);
      lv_label_set_text(lbl, label);
      lv_obj_set_style_text_font(lbl, Theme::fontLabel10(), 0);
      lv_obj_set_style_text_color(lbl, lv_color_hex(colors::kOnPrimary), 0);
      lv_obj_set_event_bubble(lbl, true);
    }
  }

  handle_ = lv_obj_create(root_);
  clearContainerChrome(handle_);
  lv_obj_set_size(handle_, quickPill_ ? 4 : 3, quickPill_ ? 20 : 18);
  lv_obj_set_style_radius(handle_, 2, 0);
  lv_obj_set_style_bg_color(handle_, lv_color_hex(colors::kTextPrimary), 0);
  lv_obj_set_style_bg_opa(handle_, LV_OPA_COVER, 0);
  lv_obj_set_event_bubble(handle_, true);

  trackBar_ = lv_obj_create(root_);
  clearContainerChrome(trackBar_);
  lv_obj_set_height(trackBar_, quickPill_ ? 26 : 10);
  lv_obj_set_flex_grow(trackBar_, 1);
  lv_obj_set_style_radius(trackBar_, quickPill_ ? 13 : 5, 0);
  lv_obj_set_style_bg_color(trackBar_,
                            lv_color_hex(quickPill_ ? colors::kControlOff : colors::kTrack), 0);
  lv_obj_set_style_bg_opa(trackBar_, LV_OPA_COVER, 0);
  lv_obj_set_event_bubble(trackBar_, true);

  if (quickPill_) {
    lv_obj_set_flex_flow(trackBar_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(trackBar_, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_right(trackBar_, 9, 0);
    pctLabel_ = lv_label_create(trackBar_);
    lv_obj_set_style_text_font(pctLabel_, Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(pctLabel_, lv_color_hex(colors::kTextSecondary), 0);
    lv_obj_set_event_bubble(pctLabel_, true);
  } else {
    lv_obj_set_flex_flow(trackBar_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(trackBar_, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_right(trackBar_, 3, 0);
    lv_obj_t* stopDot = lv_obj_create(trackBar_);
    clearContainerChrome(stopDot);
    lv_obj_set_size(stopDot, 4, 4);
    lv_obj_set_style_radius(stopDot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(stopDot, lv_color_hex(fillColorHex), 0);
    lv_obj_set_style_bg_opa(stopDot, LV_OPA_COVER, 0);
  }

  syncVisuals();
  return root_;
}

void ExpressiveSlider::setValue(int32_t val, bool notify) {
  const int32_t clamped = val < min_ ? min_ : (val > max_ ? max_ : val);
  if (value_ == clamped && !notify) {
    syncVisuals();
    return;
  }
  const bool changed = (value_ != clamped);
  value_ = clamped;
  syncVisuals();
  if (notify && changed && onChange_ != nullptr) {
    onChange_(value_, ctx_);
  }
}

void ExpressiveSlider::syncVisuals() {
  if (fillBar_ == nullptr) {
    return;
  }
  const int32_t span = max_ - min_;
  int32_t pct = span > 0 ? ((value_ - min_) * 100) / span : 0;
  // Keep Quick Controls label and right percentage readable across 0..100%
  const int32_t visualPct = quickPill_ ? (pct < 30 ? 30 : (pct > 82 ? 82 : pct))
                                       : (pct < 6 ? 6 : (pct > 92 ? 92 : pct));
  lv_obj_set_width(fillBar_, LV_PCT(visualPct));
  if (pctLabel_ != nullptr) {
    char buf[8];
    snprintf(buf, sizeof(buf), "%ld%%", static_cast<long>(value_));
    lv_label_set_text(pctLabel_, buf);
  }
}

void ExpressiveSlider::applyFromTouchX(int32_t localX) {
  const int32_t w = lv_obj_get_width(root_);
  if (w <= 0) {
    return;
  }
  int32_t clampedX = localX < 0 ? 0 : (localX > w ? w : localX);
  int32_t raw = min_ + ((clampedX * (max_ - min_) + w / 2) / w);
  // Snap to clean increments of 5 when range is 0..100
  if (max_ - min_ >= 50) {
    raw = ((raw + 2) / 5) * 5;
  }
  setValue(raw, true);
}

void ExpressiveSlider::onEvent(lv_event_t* e) {
  auto* self = static_cast<ExpressiveSlider*>(lv_event_get_user_data(e));
  if (self == nullptr) {
    return;
  }
  const lv_event_code_t code = lv_event_get_code(e);
  if (code == LV_EVENT_PRESSED || code == LV_EVENT_PRESSING) {
    lv_indev_t* indev = lv_indev_active();
    if (indev != nullptr && lv_indev_get_type(indev) == LV_INDEV_TYPE_POINTER) {
      lv_point_t pt{};
      lv_indev_get_point(indev, &pt);
      lv_area_t area{};
      lv_obj_get_coords(self->root_, &area);
      self->applyFromTouchX(pt.x - area.x1);
    }
  } else if (code == LV_EVENT_KEY) {
    const uint32_t key = lv_event_get_key(e);
    const int32_t step = (self->max_ - self->min_ >= 50) ? 10 : 1;
    if (key == LV_KEY_RIGHT || key == LV_KEY_UP || key == '+' || key == '=') {
      self->setValue(self->value_ + step, true);
    } else if (key == LV_KEY_LEFT || key == LV_KEY_DOWN || key == '-') {
      self->setValue(self->value_ - step, true);
    } else if (key == LV_KEY_ENTER) {
      // Quick cycle step on click when trackball-focused
      const int32_t enterStep = (self->max_ - self->min_ >= 50) ? 20 : 1;
      int32_t next = self->value_ + enterStep;
      if (next > self->max_) {
        next = self->min_;
      }
      self->setValue(next, true);
    }
  }
}

// ---------- SegmentedControl ----------

lv_obj_t* SegmentedControl::create(lv_obj_t* parent,
                                   const SegmentedOption* options,
                                   size_t count,
                                   size_t initialIndex,
                                   bool showCheckOnActive,
                                   IntCallback onSelect,
                                   void* ctx,
                                   lv_group_t* group) {
  count_ = count > kMaxOptions ? kMaxOptions : count;
  selected_ = initialIndex < count_ ? initialIndex : 0;
  showCheck_ = showCheckOnActive;
  onSelect_ = onSelect;
  ctx_ = ctx;

  root_ = lv_obj_create(parent);
  clearContainerChrome(root_);
  lv_obj_set_height(root_, 24);
  lv_obj_set_width(root_, LV_SIZE_CONTENT);
  lv_obj_set_style_radius(root_, 12, 0);
  lv_obj_set_style_bg_color(root_, lv_color_hex(colors::kTile), 0);
  lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);
  lv_obj_set_style_pad_all(root_, 2, 0);
  lv_obj_set_flex_flow(root_, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_column(root_, 2, 0);

  for (size_t i = 0; i < count_; ++i) {
    btns_[i] = lv_button_create(root_);
    clearContainerChrome(btns_[i]);
    lv_obj_set_height(btns_[i], 20);
    lv_obj_set_width(btns_[i], LV_SIZE_CONTENT);
    lv_obj_set_style_min_width(btns_[i], 36, 0);
    lv_obj_set_style_pad_left(btns_[i], 7, 0);
    lv_obj_set_style_pad_right(btns_[i], 7, 0);
    lv_obj_set_style_radius(btns_[i], 10, 0);
    lv_obj_set_flex_flow(btns_[i], LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(btns_[i], LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(btns_[i], 3, 0);
    lv_obj_set_style_border_color(btns_[i], lv_color_hex(colors::kPrimary), LV_STATE_FOCUS_KEY);
    lv_obj_set_style_border_width(btns_[i], 1, LV_STATE_FOCUS_KEY);
    lv_obj_set_user_data(btns_[i], reinterpret_cast<void*>(static_cast<uintptr_t>(i)));
    lv_obj_add_event_cb(btns_[i], onSegmentClick, LV_EVENT_CLICKED, this);
    if (group != nullptr) {
      lv_group_add_obj(group, btns_[i]);
    }

    checks_[i] = createTintedIcon(btns_[i], &lily_icon_check, colors::kOnContainer);
    lv_obj_set_event_bubble(checks_[i], true);

    labels_[i] = lv_label_create(btns_[i]);
    lv_label_set_text(labels_[i], options[i].label);
    lv_obj_set_style_text_font(labels_[i], Theme::fontLabel10(), 0);
    lv_obj_set_event_bubble(labels_[i], true);
  }

  syncVisuals();
  return root_;
}

void SegmentedControl::setSelected(size_t index, bool notify) {
  if (index >= count_) {
    return;
  }
  const bool changed = (selected_ != index);
  selected_ = index;
  syncVisuals();
  if (notify && changed && onSelect_ != nullptr) {
    onSelect_(static_cast<int32_t>(selected_), ctx_);
  }
}

void SegmentedControl::syncVisuals() {
  for (size_t i = 0; i < count_; ++i) {
    const bool active = (i == selected_);
    lv_obj_set_style_bg_color(btns_[i], lv_color_hex(colors::kContainer), 0);
    lv_obj_set_style_bg_opa(btns_[i], active ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    lv_obj_set_style_text_color(
        labels_[i], lv_color_hex(active ? colors::kOnContainer : colors::kTextSecondary), 0);
    if (showCheck_ && active) {
      lv_obj_set_hidden(checks_[i], false);
    } else {
      lv_obj_set_hidden(checks_[i], true);
    }
  }
}

void SegmentedControl::onSegmentClick(lv_event_t* e) {
  auto* self = static_cast<SegmentedControl*>(lv_event_get_user_data(e));
  lv_obj_t* target = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
  if (self != nullptr && target != nullptr) {
    const size_t idx = static_cast<size_t>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(target)));
    self->setSelected(idx, true);
  }
}

// ---------- Chips, Action Pills, FAB, StagedChangesBar ----------

lv_obj_t* createFilterChip(lv_obj_t* parent,
                           const char* label,
                           bool selected,
                           VoidCallback onClick,
                           void* ctx,
                           lv_group_t* group) {
  lv_obj_t* chip = lv_button_create(parent);
  clearContainerChrome(chip);
  lv_obj_set_height(chip, 24);
  lv_obj_set_width(chip, LV_SIZE_CONTENT);
  lv_obj_set_style_radius(chip, 8, 0);
  lv_obj_set_style_pad_left(chip, 8, 0);
  lv_obj_set_style_pad_right(chip, 8, 0);
  lv_obj_set_flex_flow(chip, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(chip, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(chip, 4, 0);
  lv_obj_add_style(chip, Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);

  if (selected) {
    lv_obj_set_style_bg_color(chip, lv_color_hex(colors::kChipBg), 0);
    lv_obj_set_style_bg_opa(chip, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(chip, 0, 0);
    createTintedIcon(chip, &lily_icon_check, colors::kChipFg);
  } else {
    lv_obj_set_style_bg_opa(chip, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_color(chip, lv_color_hex(colors::kChipBorder), 0);
    lv_obj_set_style_border_width(chip, 1, 0);
  }

  lv_obj_t* lbl = lv_label_create(chip);
  lv_label_set_text(lbl, label != nullptr ? label : "");
  lv_obj_set_style_text_font(lbl, Theme::fontLabel10(), 0);
  lv_obj_set_style_text_color(lbl, lv_color_hex(selected ? colors::kChipFg : colors::kTextPrimary),
                              0);

  attachClickClosure(chip, onClick, ctx);
  if (group != nullptr) {
    lv_group_add_obj(group, chip);
  }
  return chip;
}

lv_obj_t* createActionPill(lv_obj_t* parent,
                           const lv_image_dsc_t* icon,
                           const char* label,
                           const char* keycapText,
                           uint32_t bgHex,
                           uint32_t fgHex,
                           VoidCallback onClick,
                           void* ctx,
                           lv_group_t* group) {
  lv_obj_t* btn = lv_button_create(parent);
  clearContainerChrome(btn);
  lv_obj_set_height(btn, 30);
  lv_obj_set_width(btn, LV_SIZE_CONTENT);
  lv_obj_set_style_radius(btn, 15, 0);
  lv_obj_set_style_bg_color(btn, lv_color_hex(bgHex), 0);
  lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
  lv_obj_set_style_pad_left(btn, 10, 0);
  lv_obj_set_style_pad_right(btn, keycapText ? 6 : 12, 0);
  lv_obj_set_flex_flow(btn, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(btn, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(btn, 6, 0);
  lv_obj_add_style(btn, Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
  lv_obj_add_style(btn, Theme::pressedStyle(), LV_STATE_PRESSED);

  if (icon != nullptr) {
    createTintedIcon(btn, icon, fgHex);
  }
  lv_obj_t* lbl = lv_label_create(btn);
  lv_label_set_text(lbl, label != nullptr ? label : "");
  lv_obj_set_style_text_font(lbl, Theme::fontBody12(), 0);
  lv_obj_set_style_text_color(lbl, lv_color_hex(fgHex), 0);
  if (keycapText != nullptr) {
    createKeycap(btn, keycapText);
  }

  attachClickClosure(btn, onClick, ctx);
  if (group != nullptr) {
    lv_group_add_obj(group, btn);
  }
  return btn;
}

lv_obj_t* createFabButton(lv_obj_t* parent,
                          const lv_image_dsc_t* icon,
                          const char* keycapText,
                          VoidCallback onClick,
                          void* ctx,
                          lv_group_t* group) {
  lv_obj_t* fab = lv_button_create(parent);
  clearContainerChrome(fab);
  lv_obj_set_size(fab, 40, 40);
  lv_obj_set_style_radius(fab, 13, 0);
  lv_obj_set_style_bg_color(fab, lv_color_hex(colors::kContainer), 0);
  lv_obj_set_style_bg_opa(fab, LV_OPA_COVER, 0);
  lv_obj_add_style(fab, Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
  lv_obj_add_style(fab, Theme::pressedStyle(), LV_STATE_PRESSED);
  lv_obj_set_overflow_visible(fab, true);

  if (icon != nullptr) {
    lv_obj_t* ic = createTintedIcon(fab, icon, colors::kOnContainer);
    lv_obj_center(ic);
  }
  if (keycapText != nullptr) {
    lv_obj_t* cap = createKeycap(fab, keycapText);
    lv_obj_align(cap, LV_ALIGN_TOP_LEFT, -4, -4);
  }

  attachClickClosure(fab, onClick, ctx);
  if (group != nullptr) {
    lv_group_add_obj(group, fab);
  }
  return fab;
}

StagedBarParts createStagedChangesBar(lv_obj_t* parent,
                                      VoidCallback onRevert,
                                      VoidCallback onApply,
                                      void* ctx,
                                      lv_group_t* group) {
  StagedBarParts parts{};
  parts.root = lv_obj_create(parent);
  clearContainerChrome(parts.root);
  lv_obj_set_size(parts.root, layout::kScreenW - 16, 46);
  lv_obj_align(parts.root, LV_ALIGN_BOTTOM_MID, 0, -8);
  lv_obj_set_style_radius(parts.root, 16, 0);
  lv_obj_set_style_bg_color(parts.root, lv_color_hex(colors::kFloatingBar), 0);
  lv_obj_set_style_bg_opa(parts.root, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(parts.root, lv_color_hex(colors::kFloatingBorder), 0);
  lv_obj_set_style_border_width(parts.root, 1, 0);
  lv_obj_set_style_pad_left(parts.root, 12, 0);
  lv_obj_set_style_pad_right(parts.root, 6, 0);
  lv_obj_set_flex_flow(parts.root, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(parts.root, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(parts.root, 6, 0);

  lv_obj_t* col = lv_obj_create(parts.root);
  clearContainerChrome(col);
  lv_obj_set_height(col, LV_SIZE_CONTENT);
  lv_obj_set_flex_grow(col, 1);
  lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);

  parts.titleLabel = lv_label_create(col);
  lv_label_set_text(parts.titleLabel, "1 change staged");
  lv_obj_set_style_text_font(parts.titleLabel, Theme::fontBody12(), 0);
  lv_obj_set_style_text_color(parts.titleLabel, lv_color_hex(colors::kTextPrimary), 0);

  lv_obj_t* sub = lv_label_create(col);
  lv_label_set_text(sub, "Peers must match");
  lv_obj_set_style_text_font(sub, Theme::fontLabel10(), 0);
  lv_obj_set_style_text_color(sub, lv_color_hex(colors::kTextSecondary), 0);

  parts.revertBtn = lv_button_create(parts.root);
  clearContainerChrome(parts.revertBtn);
  lv_obj_set_size(parts.revertBtn, LV_SIZE_CONTENT, 30);
  lv_obj_set_style_pad_left(parts.revertBtn, 9, 0);
  lv_obj_set_style_pad_right(parts.revertBtn, 9, 0);
  lv_obj_set_style_radius(parts.revertBtn, 15, 0);
  lv_obj_set_style_bg_color(parts.revertBtn, lv_color_hex(colors::kTile), 0);
  lv_obj_set_style_bg_opa(parts.revertBtn, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(parts.revertBtn, lv_color_hex(colors::kControlBorder), 0);
  lv_obj_set_style_border_width(parts.revertBtn, 1, 0);
  lv_obj_add_style(parts.revertBtn, Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
  lv_obj_add_style(parts.revertBtn, Theme::pressedStyle(), LV_STATE_PRESSED);
  lv_obj_t* revLbl = lv_label_create(parts.revertBtn);
  lv_label_set_text(revLbl, "Revert");
  lv_obj_set_style_text_font(revLbl, Theme::fontBody12(), 0);
  lv_obj_set_style_text_color(revLbl, lv_color_hex(colors::kPrimary), 0);
  lv_obj_set_event_bubble(revLbl, true);
  lv_obj_center(revLbl);
  attachClickClosure(parts.revertBtn, onRevert, ctx);

  parts.applyBtn = lv_button_create(parts.root);
  lv_obj_set_scrollable(parts.applyBtn, false);
  lv_obj_add_style(parts.applyBtn, Theme::primaryBtnStyle(), 0);
  lv_obj_add_style(parts.applyBtn, Theme::pressedStyle(), LV_STATE_PRESSED);
  lv_obj_set_size(parts.applyBtn, LV_SIZE_CONTENT, 30);
  lv_obj_set_style_pad_top(parts.applyBtn, 0, 0);
  lv_obj_set_style_pad_bottom(parts.applyBtn, 0, 0);
  lv_obj_set_style_pad_left(parts.applyBtn, 12, 0);
  lv_obj_set_style_pad_right(parts.applyBtn, 8, 0);
  lv_obj_set_flex_flow(parts.applyBtn, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(parts.applyBtn, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(parts.applyBtn, 5, 0);
  lv_obj_set_style_border_color(parts.applyBtn, lv_color_hex(colors::kWhite), LV_STATE_FOCUS_KEY);
  lv_obj_set_style_border_width(parts.applyBtn, 2, LV_STATE_FOCUS_KEY);
  lv_obj_t* appLbl = lv_label_create(parts.applyBtn);
  lv_label_set_text(appLbl, "Save");
  lv_obj_set_style_text_font(appLbl, Theme::fontBody12(), 0);
  lv_obj_set_style_text_color(appLbl, lv_color_hex(colors::kOnPrimary), 0);
  lv_obj_set_event_bubble(appLbl, true);
  createKeycap(parts.applyBtn, "S");
  attachClickClosure(parts.applyBtn, onApply, ctx);

  if (group != nullptr) {
    lv_group_add_obj(group, parts.revertBtn);
    lv_group_add_obj(group, parts.applyBtn);
  }
  return parts;
}

// ---------- VerticalVolumePill ----------

lv_obj_t* VerticalVolumePill::create(lv_obj_t* parent,
                                     int32_t initialPct,
                                     IntCallback onChange,
                                     void* ctx,
                                     lv_group_t* group) {
  value_ = initialPct < 0 ? 0 : (initialPct > 100 ? 100 : initialPct);
  onChange_ = onChange;
  ctx_ = ctx;

  root_ = lv_obj_create(parent);
  clearContainerChrome(root_);
  lv_obj_set_size(root_, 62, 156);
  lv_obj_set_style_radius(root_, 22, 0);
  lv_obj_set_style_bg_color(root_, lv_color_hex(colors::kTile), 0);
  lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);
  lv_obj_set_style_pad_all(root_, 4, 0);
  lv_obj_set_flex_flow(root_, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(root_, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(root_, 3, 0);
  lv_obj_set_clickable(root_, true);
  lv_obj_set_scroll_on_focus(root_, true);
  lv_obj_set_user_flag(root_, kUserFlagVerticalSlider, true);
  lv_obj_set_style_outline_color(root_, lv_color_hex(colors::kPrimary), LV_STATE_FOCUS_KEY);
  lv_obj_set_style_outline_width(root_, 2, LV_STATE_FOCUS_KEY);
  lv_obj_set_style_outline_pad(root_, 2, LV_STATE_FOCUS_KEY);
  lv_obj_add_event_cb(root_, onEvent, LV_EVENT_PRESSED, this);
  lv_obj_add_event_cb(root_, onEvent, LV_EVENT_PRESSING, this);
  lv_obj_add_event_cb(root_, onEvent, LV_EVENT_KEY, this);
  if (group != nullptr) {
    lv_group_add_obj(group, root_);
  }

  lv_obj_t* topSlot = lv_obj_create(root_);
  clearContainerChrome(topSlot);
  lv_obj_set_width(topSlot, LV_PCT(100));
  lv_obj_set_flex_grow(topSlot, 1);
  lv_obj_set_flex_flow(topSlot, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(topSlot, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_top(topSlot, 6, 0);
  lv_obj_set_event_bubble(topSlot, true);

  pctLabel_ = lv_label_create(topSlot);
  lv_obj_set_style_text_font(pctLabel_, Theme::fontBody13(), 0);
  lv_obj_set_style_text_color(pctLabel_, lv_color_hex(colors::kTextPrimary), 0);
  lv_obj_set_event_bubble(pctLabel_, true);

  lv_obj_t* handle = lv_obj_create(root_);
  clearContainerChrome(handle);
  lv_obj_set_size(handle, 30, 3);
  lv_obj_set_style_radius(handle, 2, 0);
  lv_obj_set_style_bg_color(handle, lv_color_hex(colors::kTextPrimary), 0);
  lv_obj_set_style_bg_opa(handle, LV_OPA_COVER, 0);
  lv_obj_set_event_bubble(handle, true);

  fillBox_ = lv_obj_create(root_);
  clearContainerChrome(fillBox_);
  lv_obj_set_width(fillBox_, LV_PCT(100));
  lv_obj_set_style_radius(fillBox_, 16, 0);
  lv_obj_set_style_bg_color(fillBox_, lv_color_hex(colors::kPrimary), 0);
  lv_obj_set_style_bg_opa(fillBox_, LV_OPA_COVER, 0);
  lv_obj_set_flex_flow(fillBox_, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(fillBox_, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_bottom(fillBox_, 10, 0);
  lv_obj_set_event_bubble(fillBox_, true);

  lv_obj_t* spk = createTintedIcon(fillBox_, &lily_icon_sound, colors::kOnPrimary);
  lv_obj_set_event_bubble(spk, true);

  syncVisuals();
  return root_;
}

void VerticalVolumePill::setValue(int32_t pct, bool notify) {
  const int32_t clamped = pct < 0 ? 0 : (pct > 100 ? 100 : pct);
  const bool changed = (value_ != clamped);
  value_ = clamped;
  syncVisuals();
  if (notify && changed && onChange_ != nullptr) {
    onChange_(value_, ctx_);
  }
}

void VerticalVolumePill::syncVisuals() {
  if (fillBox_ == nullptr) {
    return;
  }
  // Inner height = 156 - 8 pad - 3 handle - 6 gaps = 139 px; keep [30..108] px so % and icon stay clear
  const int32_t fillH = 30 + (value_ * 78) / 100;
  lv_obj_set_height(fillBox_, fillH);
  lv_obj_set_style_bg_color(
      fillBox_, lv_color_hex(value_ == 0 ? colors::kControlOff : colors::kPrimary), 0);
  if (pctLabel_ != nullptr) {
    char buf[8];
    snprintf(buf, sizeof(buf), "%ld%%", static_cast<long>(value_));
    lv_label_set_text(pctLabel_, buf);
  }
}

void VerticalVolumePill::applyFromTouchY(int32_t localY) {
  const int32_t h = lv_obj_get_height(root_);
  if (h <= 0) {
    return;
  }
  const int32_t clampedY = localY < 0 ? 0 : (localY > h ? h : localY);
  int32_t raw = ((h - clampedY) * 100 + h / 2) / h;
  raw = ((raw + 2) / 5) * 5;
  setValue(raw, true);
}

void VerticalVolumePill::onEvent(lv_event_t* e) {
  auto* self = static_cast<VerticalVolumePill*>(lv_event_get_user_data(e));
  if (self == nullptr) {
    return;
  }
  const lv_event_code_t code = lv_event_get_code(e);
  if (code == LV_EVENT_PRESSED || code == LV_EVENT_PRESSING) {
    lv_indev_t* indev = lv_indev_active();
    if (indev != nullptr && lv_indev_get_type(indev) == LV_INDEV_TYPE_POINTER) {
      lv_point_t pt{};
      lv_indev_get_point(indev, &pt);
      lv_area_t area{};
      lv_obj_get_coords(self->root_, &area);
      self->applyFromTouchY(pt.y - area.y1);
    }
  } else if (code == LV_EVENT_KEY) {
    const uint32_t key = lv_event_get_key(e);
    if (key == LV_KEY_UP || key == '+' || key == '=') {
      self->setValue(self->value_ + 10, true);
    } else if (key == LV_KEY_DOWN || key == '-') {
      self->setValue(self->value_ - 10, true);
    } else if (key == LV_KEY_ENTER) {
      self->setValue(self->value_ == 0 ? 60 : 0, true);
    }
  }
}

// ---------- ToastBanner ----------

void ToastBanner::create(lv_obj_t* parent) {
  root_ = lv_obj_create(parent);
  clearContainerChrome(root_);
  lv_obj_set_size(root_, LV_SIZE_CONTENT, 28);
  lv_obj_set_style_max_width(root_, layout::kScreenW - 24, 0);
  lv_obj_set_style_radius(root_, 14, 0);
  lv_obj_set_style_bg_color(root_, lv_color_hex(colors::kFloatingBar), 0);
  lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);
  lv_obj_set_style_border_color(root_, lv_color_hex(colors::kFloatingBorder), 0);
  lv_obj_set_style_border_width(root_, 1, 0);
  lv_obj_set_style_pad_left(root_, 10, 0);
  lv_obj_set_style_pad_right(root_, 12, 0);
  lv_obj_set_flex_flow(root_, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(root_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(root_, 6, 0);
  lv_obj_align(root_, LV_ALIGN_BOTTOM_MID, 0, -10);
  lv_obj_set_clickable(root_, false);
  lv_obj_set_hidden(root_, true);

  dot_ = lv_obj_create(root_);
  clearContainerChrome(dot_);
  lv_obj_set_size(dot_, 6, 6);
  lv_obj_set_style_radius(dot_, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(dot_, lv_color_hex(colors::kPrimary), 0);
  lv_obj_set_style_bg_opa(dot_, LV_OPA_COVER, 0);

  label_ = lv_label_create(root_);
  lv_label_set_text(label_, "");
  lv_obj_set_style_text_font(label_, Theme::fontBody12(), 0);
  lv_obj_set_style_text_color(label_, lv_color_hex(colors::kTextPrimary), 0);
}

void ToastBanner::show(const char* text, ToastTone tone, uint32_t durationMs) {
  if (root_ == nullptr || text == nullptr) {
    return;
  }
  uint32_t dotCol = colors::kPrimary;
  if (tone == ToastTone::Success) {
    dotCol = colors::kGpsFix;
  } else if (tone == ToastTone::Warn) {
    dotCol = colors::kTx;
  } else if (tone == ToastTone::Alert) {
    dotCol = colors::kAlert;
  }
  lv_obj_set_style_bg_color(dot_, lv_color_hex(dotCol), 0);
  lv_label_set_text(label_, text);
  lv_obj_set_hidden(root_, false);
  lv_obj_move_foreground(root_);
  hideAtMs_ = lv_tick_get() + durationMs;
  active_ = true;
}

void ToastBanner::hide() {
  if (root_ != nullptr) {
    lv_obj_set_hidden(root_, true);
  }
  active_ = false;
}

void ToastBanner::tick() {
  if (!active_) {
    return;
  }
  if (static_cast<int32_t>(lv_tick_get() - hideAtMs_) >= 0) {
    hide();
  }
}

}  // namespace lily::ui
