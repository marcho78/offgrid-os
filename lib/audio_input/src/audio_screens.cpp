#include "lily/audio/audio_screens.hpp"

#include <Arduino.h>
#include <cstdio>
#include <cstring>
#include "lily/ui/components.hpp"
#include "lily/ui/icons.hpp"
#include "lily/ui/theme.hpp"

namespace lily::audio {

namespace {

AudioService* gAudioSvc = nullptr;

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

void formatKeycapText(uint8_t ascii, char out[6]) {
  if (ascii == ' ') {
    std::strcpy(out, "SP");
  } else if (ascii == '\r' || ascii == '\n') {
    std::strcpy(out, "EN");
  } else if (ascii == '\b' || ascii == 0x7F) {
    std::strcpy(out, "BS");
  } else if (ascii == 0x1B) {
    std::strcpy(out, "ES");
  } else if (ascii >= 'a' && ascii <= 'z') {
    out[0] = static_cast<char>(ascii - ('a' - 'A'));
    out[1] = '\0';
  } else if (ascii >= 0x21 && ascii <= 0x7E) {
    out[0] = static_cast<char>(ascii);
    out[1] = '\0';
  } else {
    snprintf(out, 6, "%02X", static_cast<unsigned>(ascii));
  }
}

const char* trackballSpeedLabel(uint8_t speed) {
  switch (speed) {
    case 1:
      return "Slow · 1 of 5";
    case 2:
      return "Gentle · 2 of 5";
    case 3:
      return "Normal · 3 of 5";
    case 4:
      return "Quick · 4 of 5";
    default:
      return "Fast · 5 of 5";
  }
}

void formatHoldMs(uint16_t holdMs, char out[12]) {
  const unsigned tenths = (static_cast<unsigned>(holdMs) + 50U) / 100U;
  snprintf(out, 12, "%u.%u s", tenths / 10U, tenths % 10U);
}

// ============================================================
// 1. SoundScreen (1:1 to 08_sound.html + Memos header button)
// ============================================================

class SoundScreen final : public ui::IScreen {
 public:
  core::ScreenId id() const override { return core::ScreenId::Sound; }
  const char* title() const override { return "Sound"; }

  void onCreate(lv_obj_t* root, lv_group_t* group, ui::ScreenManager& mgr) override {
    mgr_ = &mgr;
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(root, 0, 0);

    const auto hdr = ui::createAppHeader(root, "Sound", false, goBack, &mgr, group);

    // Compact "Silent" toggle pill in header (shortcut [S])
    silentBtn_ = lv_button_create(hdr.rightSlot);
    clearChrome(silentBtn_);
    lv_obj_set_size(silentBtn_, LV_SIZE_CONTENT, 22);
    lv_obj_set_style_radius(silentBtn_, 11, 0);
    lv_obj_set_style_bg_opa(silentBtn_, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_left(silentBtn_, 7, 0);
    lv_obj_set_style_pad_right(silentBtn_, 7, 0);
    lv_obj_set_flex_flow(silentBtn_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(silentBtn_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(silentBtn_, 4, 0);
    lv_obj_add_style(silentBtn_, ui::Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
    lv_obj_add_style(silentBtn_, ui::Theme::pressedStyle(), LV_STATE_PRESSED);

    silentIcon_ = ui::createTintedIcon(silentBtn_, &lily_icon_silent, ui::colors::kTextSecondary);
    lv_obj_set_event_bubble(silentIcon_, true);

    silentLbl_ = lv_label_create(silentBtn_);
    lv_label_set_text(silentLbl_, "Silent");
    lv_obj_set_style_text_font(silentLbl_, ui::Theme::fontLabel10(), 0);
    lv_obj_set_event_bubble(silentLbl_, true);

    lv_obj_add_event_cb(
        silentBtn_,
        [](lv_event_t* e) { onToggleSilent(lv_event_get_user_data(e)); },
        LV_EVENT_CLICKED, this);
    if (group != nullptr) {
      lv_group_add_obj(group, silentBtn_);
    }

    // Compact "Memos" pill in right header slot (shortcut [M])
    lv_obj_t* memosBtn = lv_button_create(hdr.rightSlot);
    clearChrome(memosBtn);
    lv_obj_set_size(memosBtn, LV_SIZE_CONTENT, 22);
    lv_obj_set_style_radius(memosBtn, 11, 0);
    lv_obj_set_style_bg_color(memosBtn, lv_color_hex(ui::colors::kContainer), 0);
    lv_obj_set_style_bg_opa(memosBtn, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_left(memosBtn, 8, 0);
    lv_obj_set_style_pad_right(memosBtn, 8, 0);
    lv_obj_set_flex_flow(memosBtn, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(memosBtn, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_add_style(memosBtn, ui::Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
    lv_obj_add_style(memosBtn, ui::Theme::pressedStyle(), LV_STATE_PRESSED);

    lv_obj_t* memosLbl = lv_label_create(memosBtn);
    lv_label_set_text(memosLbl, "Memos");
    lv_obj_set_style_text_font(memosLbl, ui::Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(memosLbl, lv_color_hex(ui::colors::kOnContainer), 0);
    lv_obj_set_event_bubble(memosLbl, true);
    lv_obj_add_event_cb(
        memosBtn,
        [](lv_event_t* e) {
          static_cast<ui::ScreenManager*>(lv_event_get_user_data(e))
              ->push(core::ScreenId::VoiceMemos);
        },
        LV_EVENT_CLICKED, &mgr);
    if (group != nullptr) {
      lv_group_add_obj(group, memosBtn);
    }

    lv_obj_t* rowWrap = lv_obj_create(root);
    clearChrome(rowWrap);
    lv_obj_set_size(rowWrap, ui::layout::kScreenW, 186);
    lv_obj_set_style_pad_left(rowWrap, 10, 0);
    lv_obj_set_style_pad_right(rowWrap, 10, 0);
    lv_obj_set_style_pad_top(rowWrap, 4, 0);
    lv_obj_set_flex_flow(rowWrap, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(rowWrap, 8, 0);

    // Left column: 62x156 VerticalVolumePill + "Volume" caption
    lv_obj_t* leftCol = lv_obj_create(rowWrap);
    clearChrome(leftCol);
    lv_obj_set_size(leftCol, 64, 178);
    lv_obj_set_flex_flow(leftCol, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(leftCol, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(leftCol, 4, 0);

    volPill_.create(leftCol, mgr.bsp().settings().volumePct, onVolChange, this, group);

    lv_obj_t* vLbl = lv_label_create(leftCol);
    lv_label_set_text(vLbl, "Volume");
    lv_obj_set_style_text_font(vLbl, ui::Theme::fontSecondary11(), 0);
    lv_obj_set_style_text_color(vLbl, lv_color_hex(ui::colors::kTextSecondary), 0);

    // Right column: Grouped list (4 rows) + Play test tone pink pill
    lv_obj_t* rightCol = lv_obj_create(rowWrap);
    clearChrome(rightCol);
    lv_obj_set_height(rightCol, 178);
    lv_obj_set_flex_grow(rightCol, 1);
    lv_obj_set_flex_flow(rightCol, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(rightCol, 6, 0);

    lv_obj_t* card = ui::createGroupedList(rightCol, 228);

    const auto cfg = gAudioSvc != nullptr ? gAudioSvc->config() : core::audio::defaultAudioConfig();

    ui::ListRowSpec msgTone{};
    msgTone.title = "Message tone";
    msgTone.value = core::audio::messageToneName(cfg.msgTone);
    msgTone.rightKind = ui::RowRightKind::ValueChevron;
    msgTone.showTopDivider = false;
    msgTone.onClick = onCycleMsgTone;
    msgTone.ctx = this;
    msgToneVal_ = ui::addListRow(card, msgTone, group).valueLabel;

    ui::ListRowSpec chTone{};
    chTone.title = "Channel tone";
    chTone.value = core::audio::channelToneName(cfg.channelTone);
    chTone.rightKind = ui::RowRightKind::ValueChevron;
    chTone.onClick = onCycleChanTone;
    chTone.ctx = this;
    chanToneVal_ = ui::addListRow(card, chTone, group).valueLabel;

    ui::ListRowSpec clicksRow{};
    clicksRow.title = "Key clicks";
    clicksRow.rightKind = ui::RowRightKind::Switch;
    clicksRow.switchState = mgr.bsp().settings().keyClicks;
    clicksRow.onToggle = onToggleClicks;
    clicksRow.ctx = this;
    ui::addListRow(card, clicksRow, group);

    ui::ListRowSpec quietRow{};
    quietRow.title = "Quiet hours";
    quietRow.subtitle = "22:00-07:00 · priority rings";
    quietRow.rightKind = ui::RowRightKind::Switch;
    quietRow.switchState = mgr.bsp().settings().quietHours;
    quietRow.onToggle = onToggleQuiet;
    quietRow.ctx = this;
    ui::addListRow(card, quietRow, group);

    lv_obj_t* testBtn = ui::createActionPill(
        rightCol, &lily_icon_sound, "Play test tone", nullptr, ui::colors::kHueSound.bg,
        ui::colors::kHueSound.fg, onPlayTestTone, this, group);
    lv_obj_set_width(testBtn, LV_PCT(100));
    lv_obj_set_height(testBtn, 26);
  }

  void onShow(ui::ScreenManager& mgr) override {
    volPill_.setValue(mgr.bsp().settings().volumePct, false);
    if (gAudioSvc != nullptr) {
      mgr.state().silent = gAudioSvc->isSilent();
      const auto& cfg = gAudioSvc->config();
      if (msgToneVal_ != nullptr) {
        lv_label_set_text(msgToneVal_, core::audio::messageToneName(cfg.msgTone));
      }
      if (chanToneVal_ != nullptr) {
        lv_label_set_text(chanToneVal_, core::audio::channelToneName(cfg.channelTone));
      }
    }
    syncSilentPill();
  }

  void onHide(ui::ScreenManager& mgr) override {
    if (dirty_) {
      mgr.persistSettings();
      dirty_ = false;
    }
  }

  bool onShortcutKey(char ch, ui::ScreenManager& mgr) override {
    if (ch == 's' || ch == 'S') {
      onToggleSilent(this);
      return true;
    }
    if (ch == 'm' || ch == 'M') {
      mgr.push(core::ScreenId::VoiceMemos);
      return true;
    }
    if (ch == 't' || ch == 'T') {
      onPlayTestTone(this);
      return true;
    }
    if (ch == '+' || ch == '=') {
      volPill_.setValue(volPill_.value() + 10, true);
      return true;
    }
    if (ch == '-') {
      volPill_.setValue(volPill_.value() - 10, true);
      return true;
    }
    return false;
  }

 private:
  void syncSilentPill() {
    if (silentBtn_ == nullptr || mgr_ == nullptr) return;
    const bool silent = mgr_->state().silent;
    lv_obj_set_style_bg_color(
        silentBtn_, lv_color_hex(silent ? ui::colors::kTxBg : ui::colors::kTile), 0);
    if (silentIcon_ != nullptr) {
      lv_obj_set_style_image_recolor(
          silentIcon_, lv_color_hex(silent ? ui::colors::kTx : ui::colors::kTextSecondary), 0);
    }
    if (silentLbl_ != nullptr) {
      lv_label_set_text(silentLbl_, silent ? "Muted" : "Silent");
      lv_obj_set_style_text_color(
          silentLbl_, lv_color_hex(silent ? ui::colors::kTxFg : ui::colors::kTextSecondary), 0);
    }
  }

  static void onToggleSilent(void* ctx) {
    auto* self = static_cast<SoundScreen*>(ctx);
    if (self == nullptr || self->mgr_ == nullptr) return;
    const bool next = !self->mgr_->state().silent;
    self->mgr_->state().silent = next;
    if (gAudioSvc != nullptr) {
      gAudioSvc->setSilent(next);
    }
    self->syncSilentPill();
    self->mgr_->refreshStatusBar();
  }

  static void onVolChange(int32_t val, void* ctx) {
    auto* self = static_cast<SoundScreen*>(ctx);
    if (self == nullptr || self->mgr_ == nullptr) return;
    const uint8_t pct = static_cast<uint8_t>(val < 0 ? 0 : (val > 100 ? 100 : val));
    self->mgr_->bsp().settings().volumePct = pct;
    self->dirty_ = true;
    if (gAudioSvc != nullptr) {
      gAudioSvc->setVolumePct(pct);
      if (pct > 0 && self->mgr_->state().silent) {
        self->mgr_->state().silent = false;
        gAudioSvc->setSilent(false);
        self->syncSilentPill();
        self->mgr_->refreshStatusBar();
      }
    }
  }

  static void onCycleMsgTone(void* ctx) {
    auto* self = static_cast<SoundScreen*>(ctx);
    if (self == nullptr || gAudioSvc == nullptr) return;
    auto cfg = gAudioSvc->config();
    const uint8_t next = (static_cast<uint8_t>(cfg.msgTone) + 1U) % 5U;
    cfg.msgTone = static_cast<core::audio::MessageTone>(next);
    gAudioSvc->applyConfig(cfg, true);
    if (self->msgToneVal_ != nullptr) {
      lv_label_set_text(self->msgToneVal_, core::audio::messageToneName(cfg.msgTone));
    }
    gAudioSvc->previewMessageTone(cfg.msgTone);
  }

  static void onCycleChanTone(void* ctx) {
    auto* self = static_cast<SoundScreen*>(ctx);
    if (self == nullptr || gAudioSvc == nullptr) return;
    auto cfg = gAudioSvc->config();
    const uint8_t next = (static_cast<uint8_t>(cfg.channelTone) + 1U) % 5U;
    cfg.channelTone = static_cast<core::audio::ChannelTone>(next);
    gAudioSvc->applyConfig(cfg, true);
    if (self->chanToneVal_ != nullptr) {
      lv_label_set_text(self->chanToneVal_, core::audio::channelToneName(cfg.channelTone));
    }
    gAudioSvc->previewChannelTone(cfg.channelTone);
  }

  static void onToggleClicks(bool on, void* ctx) {
    auto* self = static_cast<SoundScreen*>(ctx);
    if (self == nullptr || self->mgr_ == nullptr) return;
    self->mgr_->bsp().settings().keyClicks = on;
    self->mgr_->persistSettings();
    if (on && gAudioSvc != nullptr) {
      gAudioSvc->playSystemSound(core::audio::SystemSound::KeyClick, true);
    }
  }

  static void onToggleQuiet(bool on, void* ctx) {
    auto* self = static_cast<SoundScreen*>(ctx);
    if (self == nullptr || self->mgr_ == nullptr) return;
    self->mgr_->bsp().settings().quietHours = on;
    self->mgr_->persistSettings();
  }

  static void onPlayTestTone(void* ctx) {
    auto* self = static_cast<SoundScreen*>(ctx);
    if (self == nullptr || self->mgr_ == nullptr) return;
    if (gAudioSvc == nullptr || !gAudioSvc->speakerReady()) {
      self->mgr_->showToast("MAX98357A speaker not ready", ui::ToastTone::Alert, 2000);
      return;
    }
    gAudioSvc->playSystemSound(core::audio::SystemSound::TestTone, true);
  }

  ui::ScreenManager* mgr_ = nullptr;
  ui::VerticalVolumePill volPill_{};
  lv_obj_t* silentBtn_ = nullptr;
  lv_obj_t* silentIcon_ = nullptr;
  lv_obj_t* silentLbl_ = nullptr;
  lv_obj_t* msgToneVal_ = nullptr;
  lv_obj_t* chanToneVal_ = nullptr;
  bool dirty_ = false;
};

// ============================================================
// 2. VoiceMemosScreen (ES7210 Mic Recorder + SD WAV Player)
// ============================================================

class VoiceMemosScreen final : public ui::IScreen {
 public:
  static constexpr size_t kMaxEntries = 16;

  core::ScreenId id() const override { return core::ScreenId::VoiceMemos; }
  const char* title() const override { return "Voice Memos"; }

  void onCreate(lv_obj_t* root, lv_group_t* group, ui::ScreenManager& mgr) override {
    mgr_ = &mgr;
    group_ = group;
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(root, 0, 0);

    const auto hdr = ui::createAppHeader(root, "Voice Memos", false, goBack, &mgr, group);

    // ES7210 Mic readiness badge
    const bool micOk = (gAudioSvc != nullptr && gAudioSvc->micDetected());
    lv_obj_t* micPill = lv_obj_create(hdr.rightSlot);
    clearChrome(micPill);
    lv_obj_set_size(micPill, LV_SIZE_CONTENT, 20);
    lv_obj_set_style_radius(micPill, 10, 0);
    lv_obj_set_style_bg_color(micPill, lv_color_hex(micOk ? 0x163B2DU : ui::colors::kControlOff),
                              0);
    lv_obj_set_style_bg_opa(micPill, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_left(micPill, 7, 0);
    lv_obj_set_style_pad_right(micPill, 7, 0);
    lv_obj_set_flex_flow(micPill, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(micPill, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    lv_obj_t* micLbl = lv_label_create(micPill);
    lv_label_set_text(micLbl, micOk ? "Mic ready" : "No mic");
    lv_obj_set_style_text_font(micLbl, ui::Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(micLbl,
                                lv_color_hex(micOk ? 0x7AE7B7U : ui::colors::kTextSecondary), 0);

    // Scrollable main column
    lv_obj_t* body = lv_obj_create(root);
    clearChrome(body);
    lv_obj_set_size(body, ui::layout::kScreenW, 186);
    lv_obj_set_scrollable(body, true);
    lv_obj_set_scroll_dir(body, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(body, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_pad_left(body, 10, 0);
    lv_obj_set_style_pad_right(body, 10, 0);
    lv_obj_set_style_pad_top(body, 4, 0);
    lv_obj_set_style_pad_bottom(body, 12, 0);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(body, 6, 0);

    // Recorder card
    lv_obj_t* recCard = lv_obj_create(body);
    clearChrome(recCard);
    lv_obj_set_width(recCard, 300);
    lv_obj_set_height(recCard, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(recCard, 12, 0);
    lv_obj_set_style_bg_color(recCard, lv_color_hex(ui::colors::kGroup), 0);
    lv_obj_set_style_bg_opa(recCard, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(recCard, 9, 0);
    lv_obj_set_flex_flow(recCard, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(recCard, 6, 0);

    lv_obj_t* statusRow = lv_obj_create(recCard);
    clearChrome(statusRow);
    lv_obj_set_size(statusRow, LV_PCT(100), 16);
    lv_obj_set_flex_flow(statusRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(statusRow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    statusLbl_ = lv_label_create(statusRow);
    lv_label_set_text(statusLbl_, micOk ? "Ready · 16 kHz WAV" : "ES7210 mic unavailable");
    lv_obj_set_style_text_font(statusLbl_, ui::Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(statusLbl_, lv_color_hex(ui::colors::kTextPrimary), 0);

    timerLbl_ = lv_label_create(statusRow);
    lv_label_set_text(timerLbl_, "00:00 / 01:00");
    lv_obj_set_style_text_font(timerLbl_, ui::Theme::fontMono12(), 0);
    lv_obj_set_style_text_color(timerLbl_, lv_color_hex(ui::colors::kOnContainer), 0);

    // Live VU meter bar
    lv_obj_t* vuTrack = lv_obj_create(recCard);
    clearChrome(vuTrack);
    lv_obj_set_size(vuTrack, LV_PCT(100), 8);
    lv_obj_set_style_radius(vuTrack, 4, 0);
    lv_obj_set_style_bg_color(vuTrack, lv_color_hex(ui::colors::kControlOff), 0);
    lv_obj_set_style_bg_opa(vuTrack, LV_OPA_COVER, 0);

    vuFill_ = lv_obj_create(vuTrack);
    clearChrome(vuFill_);
    lv_obj_set_size(vuFill_, 0, 8);
    lv_obj_set_style_radius(vuFill_, 4, 0);
    lv_obj_set_style_bg_color(vuFill_, lv_color_hex(ui::colors::kPrimary), 0);
    lv_obj_set_style_bg_opa(vuFill_, LV_OPA_COVER, 0);

    // Action row: Record/Stop pill + Stop playback pill
    lv_obj_t* actRow = lv_obj_create(recCard);
    clearChrome(actRow);
    lv_obj_set_size(actRow, LV_PCT(100), 28);
    lv_obj_set_flex_flow(actRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(actRow, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(actRow, 8, 0);

    recBtn_ = lv_button_create(actRow);
    clearChrome(recBtn_);
    lv_obj_set_height(recBtn_, 28);
    lv_obj_set_flex_grow(recBtn_, 1);
    lv_obj_set_style_radius(recBtn_, 14, 0);
    lv_obj_set_style_bg_color(recBtn_, lv_color_hex(ui::colors::kHueSound.bg), 0);
    lv_obj_set_style_bg_opa(recBtn_, LV_OPA_COVER, 0);
    lv_obj_set_flex_flow(recBtn_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(recBtn_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(recBtn_, 6, 0);
    lv_obj_add_style(recBtn_, ui::Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
    lv_obj_add_style(recBtn_, ui::Theme::pressedStyle(), LV_STATE_PRESSED);

    recBtnLbl_ = lv_label_create(recBtn_);
    lv_label_set_text(recBtnLbl_, "Record memo");
    lv_obj_set_style_text_font(recBtnLbl_, ui::Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(recBtnLbl_, lv_color_hex(ui::colors::kHueSound.fg), 0);
    lv_obj_set_event_bubble(recBtnLbl_, true);
    ui::createKeycap(recBtn_, "R");

    lv_obj_add_event_cb(
        recBtn_,
        [](lv_event_t* e) {
          static_cast<VoiceMemosScreen*>(lv_event_get_user_data(e))->toggleRecord();
        },
        LV_EVENT_CLICKED, this);
    if (group != nullptr) {
      lv_group_add_obj(group, recBtn_);
    }

    stopPlayBtn_ = lv_button_create(actRow);
    clearChrome(stopPlayBtn_);
    lv_obj_set_size(stopPlayBtn_, 74, 28);
    lv_obj_set_style_radius(stopPlayBtn_, 14, 0);
    lv_obj_set_style_bg_color(stopPlayBtn_, lv_color_hex(ui::colors::kTile), 0);
    lv_obj_set_style_bg_opa(stopPlayBtn_, LV_OPA_COVER, 0);
    lv_obj_set_flex_flow(stopPlayBtn_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(stopPlayBtn_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_add_style(stopPlayBtn_, ui::Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
    lv_obj_add_style(stopPlayBtn_, ui::Theme::pressedStyle(), LV_STATE_PRESSED);

    lv_obj_t* spLbl = lv_label_create(stopPlayBtn_);
    lv_label_set_text(spLbl, "Stop");
    lv_obj_set_style_text_font(spLbl, ui::Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(spLbl, lv_color_hex(ui::colors::kTextPrimary), 0);
    lv_obj_set_event_bubble(spLbl, true);
    lv_obj_add_event_cb(
        stopPlayBtn_,
        [](lv_event_t*) {
          if (gAudioSvc != nullptr) {
            gAudioSvc->stopPlayback();
          }
        },
        LV_EVENT_CLICKED, nullptr);
    if (group != nullptr) {
      lv_group_add_obj(group, stopPlayBtn_);
    }

    ui::createSectionHeader(body, "Recordings & sounds");
    listCard_ = ui::createGroupedList(body, 300);

    rebuildList();
    syncLiveIndicators();
  }

  void onShow(ui::ScreenManager&) override {
    rebuildList();
    syncLiveIndicators();
  }

  void onHide(ui::ScreenManager&) override {
    if (gAudioSvc != nullptr && gAudioSvc->isRecording()) {
      gAudioSvc->stopRecording();
    }
  }

  bool onShortcutKey(char ch, ui::ScreenManager&) override {
    if (ch == 'r' || ch == 'R') {
      toggleRecord();
      return true;
    }
    if (ch == 's' || ch == 'S') {
      if (gAudioSvc != nullptr) {
        if (gAudioSvc->isRecording()) {
          gAudioSvc->stopRecording();
        } else {
          gAudioSvc->stopPlayback();
        }
      }
      return true;
    }
    return false;
  }

  void onTick(uint32_t, ui::ScreenManager&) override {
    if (gAudioSvc == nullptr) return;
    const uint32_t rev = gAudioSvc->revision();
    if (rev != lastRevision_) {
      rebuildList();
    }
    syncLiveIndicators();
  }

 private:
  void toggleRecord() {
    if (gAudioSvc == nullptr || mgr_ == nullptr) return;
    if (gAudioSvc->isRecording()) {
      gAudioSvc->stopRecording();
      mgr_->showToast("Saving voice memo...", ui::ToastTone::Info, 1400);
      return;
    }
    const auto err = gAudioSvc->startRecording();
    if (err == core::Error::Unsupported) {
      mgr_->showToast("ES7210 mic not detected", ui::ToastTone::Alert, 2000);
    } else if (err == core::Error::NoMedia) {
      mgr_->showToast("Insert MicroSD card to record", ui::ToastTone::Warn, 2000);
    } else if (err != core::Error::Ok) {
      mgr_->showToast("Could not start recording", ui::ToastTone::Alert, 1800);
    }
  }

  void syncLiveIndicators() {
    if (gAudioSvc == nullptr || statusLbl_ == nullptr || timerLbl_ == nullptr ||
        vuFill_ == nullptr || recBtn_ == nullptr || recBtnLbl_ == nullptr) {
      return;
    }
    const bool rec = gAudioSvc->isRecording();
    const bool play = gAudioSvc->isPlaying();
    const uint8_t vu = rec ? gAudioSvc->liveVuPct() : 0U;

    lv_obj_set_width(vuFill_, LV_PCT(vu));
    lv_obj_set_style_bg_color(vuFill_, lv_color_hex(rec ? 0xFF6B8AU : ui::colors::kPrimary), 0);

    if (rec) {
      const uint32_t sec = gAudioSvc->recordElapsedMs() / 1000U;
      char tbuf[20];
      snprintf(tbuf, sizeof(tbuf), "%02lu:%02lu / 01:00", static_cast<unsigned long>(sec / 60U),
               static_cast<unsigned long>(sec % 60U));
      lv_label_set_text(timerLbl_, tbuf);
      lv_label_set_text(statusLbl_, "Recording...");
      lv_obj_set_style_bg_color(recBtn_, lv_color_hex(0xFF5A7AU), 0);
      lv_obj_set_style_text_color(recBtnLbl_, lv_color_hex(0x18040BU), 0);
      lv_label_set_text(recBtnLbl_, "Stop recording");
    } else {
      lv_label_set_text(timerLbl_, "00:00 / 01:00");
      if (play && gAudioSvc->activePath()[0] != '\0') {
        const char* base = std::strrchr(gAudioSvc->activePath(), '/');
        char sbuf[40];
        snprintf(sbuf, sizeof(sbuf), "Playing %s", base != nullptr ? (base + 1) : "WAV");
        lv_label_set_text(statusLbl_, sbuf);
      } else if (!gAudioSvc->micDetected()) {
        lv_label_set_text(statusLbl_, "Playback ready · no mic");
      } else if (mgr_ != nullptr && !mgr_->bsp().storage().sdMounted()) {
        lv_label_set_text(statusLbl_, "Insert MicroSD for memos");
      } else {
        lv_label_set_text(statusLbl_, "Ready · 16 kHz WAV");
      }
      lv_obj_set_style_bg_color(recBtn_, lv_color_hex(ui::colors::kHueSound.bg), 0);
      lv_obj_set_style_text_color(recBtnLbl_, lv_color_hex(ui::colors::kHueSound.fg), 0);
      lv_label_set_text(recBtnLbl_, "Record memo");
    }

    if (stopPlayBtn_ != nullptr) {
      lv_obj_set_hidden(stopPlayBtn_, !play);
    }
  }

  void rebuildList() {
    if (listCard_ == nullptr || gAudioSvc == nullptr) return;
    lastRevision_ = gAudioSvc->revision();
    lv_obj_clean(listCard_);

    entryCount_ = gAudioSvc->listAudioFiles(entries_, kMaxEntries);
    if (entryCount_ == 0) {
      lv_obj_t* emptyRow = lv_obj_create(listCard_);
      clearChrome(emptyRow);
      lv_obj_set_size(emptyRow, LV_PCT(100), 42);
      lv_obj_set_style_pad_left(emptyRow, 10, 0);
      lv_obj_set_style_pad_right(emptyRow, 10, 0);
      lv_obj_set_flex_flow(emptyRow, LV_FLEX_FLOW_ROW);
      lv_obj_set_flex_align(emptyRow, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                            LV_FLEX_ALIGN_CENTER);

      lv_obj_t* lbl = lv_label_create(emptyRow);
      lv_label_set_text(lbl, "No WAV files yet · Record [R] or add /sounds/*.wav");
      lv_obj_set_style_text_font(lbl, ui::Theme::fontSecondary11(), 0);
      lv_obj_set_style_text_color(lbl, lv_color_hex(ui::colors::kTextSecondary), 0);
      return;
    }

    const bool playing = gAudioSvc->isPlaying();
    const char* curPath = gAudioSvc->activePath();

    for (size_t i = 0; i < entryCount_; ++i) {
      if (i > 0) {
        lv_obj_t* div = lv_obj_create(listCard_);
        clearChrome(div);
        lv_obj_set_size(div, LV_PCT(100), 1);
        lv_obj_set_style_bg_color(div, lv_color_hex(ui::colors::kDivider), 0);
        lv_obj_set_style_bg_opa(div, LV_OPA_COVER, 0);
      }

      const auto& e = entries_[i];
      const bool isThisPlaying = playing && (std::strcmp(curPath, e.fullPath) == 0);

      lv_obj_t* row = lv_obj_create(listCard_);
      clearChrome(row);
      lv_obj_set_size(row, LV_PCT(100), 40);
      lv_obj_set_style_pad_left(row, 10, 0);
      lv_obj_set_style_pad_right(row, 8, 0);
      lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
      lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
      lv_obj_set_style_pad_column(row, 6, 0);

      // Left tappable play button covering title + subtitle
      lv_obj_t* playArea = lv_button_create(row);
      clearChrome(playArea);
      lv_obj_set_height(playArea, 36);
      lv_obj_set_flex_grow(playArea, 1);
      lv_obj_set_style_radius(playArea, 8, 0);
      lv_obj_set_style_pad_left(playArea, 4, 0);
      lv_obj_set_style_pad_right(playArea, 4, 0);
      lv_obj_set_flex_flow(playArea, LV_FLEX_FLOW_COLUMN);
      lv_obj_set_flex_align(playArea, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START,
                            LV_FLEX_ALIGN_START);
      lv_obj_set_style_pad_row(playArea, 1, 0);
      lv_obj_set_scroll_on_focus(playArea, true);
      lv_obj_add_style(playArea, ui::Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
      lv_obj_add_style(playArea, ui::Theme::pressedStyle(), LV_STATE_PRESSED);
      lv_obj_set_user_data(playArea, reinterpret_cast<void*>(static_cast<uintptr_t>(i)));
      lv_obj_add_event_cb(playArea, onPlayRowClicked, LV_EVENT_CLICKED, this);
      if (group_ != nullptr) {
        lv_group_add_obj(group_, playArea);
      }

      lv_obj_t* nameLbl = lv_label_create(playArea);
      lv_label_set_text(nameLbl, e.name);
      lv_label_set_long_mode(nameLbl, LV_LABEL_LONG_DOT);
      lv_obj_set_width(nameLbl, LV_PCT(100));
      lv_obj_set_style_text_font(nameLbl, ui::Theme::fontBody12(), 0);
      lv_obj_set_style_text_color(
          nameLbl, lv_color_hex(isThisPlaying ? ui::colors::kPrimary : ui::colors::kTextPrimary),
          0);
      lv_obj_set_event_bubble(nameLbl, true);

      char sub[40];
      const uint32_t kb = (e.sizeBytes + 512U) / 1024U;
      const uint32_t approxSec = e.sizeBytes > 44U ? ((e.sizeBytes - 44U) / 32000U) : 0U;
      if (e.isMemo) {
        snprintf(sub, sizeof(sub), "%s · %lu KB · ~%lus", isThisPlaying ? "Playing" : "Memo",
                 static_cast<unsigned long>(kb), static_cast<unsigned long>(approxSec));
      } else {
        snprintf(sub, sizeof(sub), "%s · %lu KB", isThisPlaying ? "Playing" : "Sound",
                 static_cast<unsigned long>(kb));
      }

      lv_obj_t* subLbl = lv_label_create(playArea);
      lv_label_set_text(subLbl, sub);
      lv_obj_set_style_text_font(subLbl, ui::Theme::fontLabel10(), 0);
      lv_obj_set_style_text_color(subLbl, lv_color_hex(ui::colors::kTextSecondary), 0);
      lv_obj_set_event_bubble(subLbl, true);

      // Compact Play/Stop badge
      lv_obj_t* tag = lv_obj_create(row);
      clearChrome(tag);
      lv_obj_set_size(tag, LV_SIZE_CONTENT, 20);
      lv_obj_set_style_radius(tag, 10, 0);
      lv_obj_set_style_pad_left(tag, 7, 0);
      lv_obj_set_style_pad_right(tag, 7, 0);
      lv_obj_set_style_bg_color(
          tag, lv_color_hex(isThisPlaying ? ui::colors::kPrimary : ui::colors::kContainer), 0);
      lv_obj_set_style_bg_opa(tag, LV_OPA_COVER, 0);
      lv_obj_set_flex_flow(tag, LV_FLEX_FLOW_ROW);
      lv_obj_set_flex_align(tag, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
      lv_obj_set_clickable(tag, true);
      lv_obj_set_user_data(tag, reinterpret_cast<void*>(static_cast<uintptr_t>(i)));
      lv_obj_add_event_cb(tag, onPlayRowClicked, LV_EVENT_CLICKED, this);

      lv_obj_t* tagLbl = lv_label_create(tag);
      lv_label_set_text(tagLbl, isThisPlaying ? "Stop" : "Play");
      lv_obj_set_style_text_font(tagLbl, ui::Theme::fontLabel10(), 0);
      lv_obj_set_style_text_color(
          tagLbl, lv_color_hex(isThisPlaying ? ui::colors::kOnPrimary : ui::colors::kOnContainer),
          0);
      lv_obj_set_event_bubble(tagLbl, true);

      if (e.isMemo) {
        lv_obj_t* delBtn = lv_button_create(row);
        clearChrome(delBtn);
        lv_obj_set_size(delBtn, 32, 22);
        lv_obj_set_style_radius(delBtn, 11, 0);
        lv_obj_set_style_bg_color(delBtn, lv_color_hex(0x3B1A24U), 0);
        lv_obj_set_style_bg_opa(delBtn, LV_OPA_COVER, 0);
        lv_obj_set_flex_flow(delBtn, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(delBtn, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER);
        lv_obj_add_style(delBtn, ui::Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
        lv_obj_add_style(delBtn, ui::Theme::pressedStyle(), LV_STATE_PRESSED);
        lv_obj_set_user_data(delBtn, reinterpret_cast<void*>(static_cast<uintptr_t>(i)));
        lv_obj_add_event_cb(delBtn, onDeleteRowClicked, LV_EVENT_CLICKED, this);
        if (group_ != nullptr) {
          lv_group_add_obj(group_, delBtn);
        }

        lv_obj_t* delLbl = lv_label_create(delBtn);
        lv_label_set_text(delLbl, "Del");
        lv_obj_set_style_text_font(delLbl, ui::Theme::fontLabel10(), 0);
        lv_obj_set_style_text_color(delLbl, lv_color_hex(0xFF90ACU), 0);
        lv_obj_set_event_bubble(delLbl, true);
      }
    }
  }

  static void onPlayRowClicked(lv_event_t* e) {
    auto* self = static_cast<VoiceMemosScreen*>(lv_event_get_user_data(e));
    lv_obj_t* target = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    if (self == nullptr || target == nullptr || gAudioSvc == nullptr) return;
    const size_t idx =
        static_cast<size_t>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(target)));
    if (idx >= self->entryCount_) return;
    const char* path = self->entries_[idx].fullPath;
    if (gAudioSvc->isPlaying() && std::strcmp(gAudioSvc->activePath(), path) == 0) {
      gAudioSvc->stopPlayback();
    } else {
      const auto err = gAudioSvc->playWavFile(path);
      if (err != core::Error::Ok && self->mgr_ != nullptr) {
        self->mgr_->showToast("Unable to play WAV file", ui::ToastTone::Alert, 1800);
      }
    }
  }

  static void onDeleteRowClicked(lv_event_t* e) {
    auto* self = static_cast<VoiceMemosScreen*>(lv_event_get_user_data(e));
    lv_obj_t* target = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    if (self == nullptr || target == nullptr || gAudioSvc == nullptr) return;
    const size_t idx =
        static_cast<size_t>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(target)));
    if (idx >= self->entryCount_) return;
    const auto err = gAudioSvc->deleteAudioFile(self->entries_[idx].fullPath);
    if (err == core::Error::Ok && self->mgr_ != nullptr) {
      self->mgr_->showToast("Memo deleted", ui::ToastTone::Info, 1300);
    }
    self->rebuildList();
  }

  ui::ScreenManager* mgr_ = nullptr;
  lv_group_t* group_ = nullptr;
  lv_obj_t* statusLbl_ = nullptr;
  lv_obj_t* timerLbl_ = nullptr;
  lv_obj_t* vuFill_ = nullptr;
  lv_obj_t* recBtn_ = nullptr;
  lv_obj_t* recBtnLbl_ = nullptr;
  lv_obj_t* stopPlayBtn_ = nullptr;
  lv_obj_t* listCard_ = nullptr;

  AudioFileEntry entries_[kMaxEntries]{};
  size_t entryCount_ = 0;
  uint32_t lastRevision_ = 0;
};

// ============================================================
// 3. KeyboardTrackballScreen (1:1 to 11_keyboard_trackball.html)
// ============================================================

class KeyboardTrackballScreen final : public ui::IScreen {
 public:
  core::ScreenId id() const override { return core::ScreenId::KeyboardSettings; }
  const char* title() const override { return "Keyboard & trackball"; }

  void onCreate(lv_obj_t* root, lv_group_t* group, ui::ScreenManager& mgr) override {
    mgr_ = &mgr;
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(root, 0, 0);

    ui::createAppHeader(root, "Keyboard & trackball", false, goBack, &mgr, group);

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
    lv_obj_set_style_pad_row(body, 4, 0);

    auto& settings = mgr.bsp().settings();
    const auto audioCfg =
        gAudioSvc != nullptr ? gAudioSvc->config() : core::audio::defaultAudioConfig();

    // ----- Test Area Card (11_keyboard_trackball.html) -----
    lv_obj_t* testCard = lv_obj_create(body);
    clearChrome(testCard);
    lv_obj_set_width(testCard, 300);
    lv_obj_set_height(testCard, LV_SIZE_CONTENT);
    lv_obj_set_style_radius(testCard, 14, 0);
    lv_obj_set_style_bg_color(testCard, lv_color_hex(ui::colors::kGroup), 0);
    lv_obj_set_style_bg_opa(testCard, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_left(testCard, 10, 0);
    lv_obj_set_style_pad_right(testCard, 10, 0);
    lv_obj_set_style_pad_top(testCard, 7, 0);
    lv_obj_set_style_pad_bottom(testCard, 8, 0);
    lv_obj_set_flex_flow(testCard, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(testCard, 5, 0);

    lv_obj_t* testHdr = lv_obj_create(testCard);
    clearChrome(testHdr);
    lv_obj_set_size(testHdr, LV_PCT(100), 17);
    lv_obj_set_flex_flow(testHdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(testHdr, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(testHdr, 6, 0);

    lv_obj_t* taTitle = lv_label_create(testHdr);
    lv_label_set_text(taTitle, "Test area");
    lv_obj_set_flex_grow(taTitle, 1);
    lv_obj_set_style_text_font(taTitle, ui::Theme::fontSecondary11(), 0);
    lv_obj_set_style_text_color(taTitle, lv_color_hex(ui::colors::kTextSecondary), 0);

    lv_obj_t* lastLbl = lv_label_create(testHdr);
    lv_label_set_text(lastLbl, "Last key");
    lv_obj_set_style_text_font(lastLbl, ui::Theme::fontSecondary11(), 0);
    lv_obj_set_style_text_color(lastLbl, lv_color_hex(ui::colors::kTextSecondary), 0);

    lv_obj_t* capBox = lv_obj_create(testHdr);
    lv_obj_set_scrollable(capBox, false);
    lv_obj_add_style(capBox, ui::Theme::keycapStyle(), 0);
    lv_obj_set_size(capBox, LV_SIZE_CONTENT, 16);
    lv_obj_set_style_min_width(capBox, 18, 0);
    lv_obj_set_flex_flow(capBox, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(capBox, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    keycapLbl_ = lv_label_create(capBox);
    lv_label_set_text(keycapLbl_, "--");
    lv_obj_set_style_text_font(keycapLbl_, ui::Theme::fontKeycap9(), 0);
    lv_obj_set_style_text_color(keycapLbl_, lv_color_hex(ui::colors::kTextPrimary), 0);

    hexLbl_ = lv_label_create(testHdr);
    lv_label_set_text(hexLbl_, "0x--");
    lv_obj_set_style_text_font(hexLbl_, ui::Theme::fontMono12(), 0);
    lv_obj_set_style_text_color(hexLbl_, lv_color_hex(ui::colors::kOnContainer), 0);

    testTa_ = lv_textarea_create(testCard);
    lv_textarea_set_one_line(testTa_, true);
    lv_textarea_set_max_length(testTa_, 64);
    lv_textarea_set_placeholder_text(testTa_, "Type here to test keys");
    lv_obj_set_size(testTa_, LV_PCT(100), 28);
    lv_obj_set_style_radius(testTa_, 8, 0);
    lv_obj_set_style_bg_color(testTa_, lv_color_hex(ui::colors::kTile), 0);
    lv_obj_set_style_bg_opa(testTa_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(testTa_, 1, LV_STATE_FOCUS_KEY);
    lv_obj_set_style_border_color(testTa_, lv_color_hex(ui::colors::kPrimary), LV_STATE_FOCUS_KEY);
    lv_obj_set_style_border_width(testTa_, 0, 0);
    lv_obj_set_style_pad_left(testTa_, 9, 0);
    lv_obj_set_style_pad_right(testTa_, 9, 0);
    lv_obj_set_style_pad_top(testTa_, 6, 0);
    lv_obj_set_style_pad_bottom(testTa_, 4, 0);
    lv_obj_set_style_text_font(testTa_, ui::Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(testTa_, lv_color_hex(ui::colors::kTextPrimary), 0);
    lv_obj_set_style_text_color(testTa_, lv_color_hex(ui::colors::kTextMuted),
                                LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_border_color(
        testTa_, lv_color_hex(ui::colors::kPrimary),
        static_cast<lv_style_selector_t>(LV_PART_CURSOR) |
            static_cast<lv_style_selector_t>(LV_STATE_FOCUSED));
    lv_obj_set_scroll_on_focus(testTa_, true);
    if (group != nullptr) {
      lv_group_add_obj(group, testTa_);
    }

    // ----- Section 1: Backlight -----
    ui::createSectionHeader(body, "Backlight");
    lv_obj_t* blCard = ui::createGroupedList(body, 300);

    // Brightness slider row
    lv_obj_t* brRow = lv_obj_create(blCard);
    clearChrome(brRow);
    lv_obj_set_size(brRow, LV_PCT(100), 54);
    lv_obj_set_style_pad_left(brRow, 10, 0);
    lv_obj_set_style_pad_right(brRow, 10, 0);
    lv_obj_set_style_pad_top(brRow, 8, 0);
    lv_obj_set_flex_flow(brRow, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(brRow, 7, 0);

    lv_obj_t* brTop = lv_obj_create(brRow);
    clearChrome(brTop);
    lv_obj_set_size(brTop, LV_PCT(100), 16);
    lv_obj_set_flex_flow(brTop, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(brTop, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    lv_obj_t* brTitle = lv_label_create(brTop);
    lv_label_set_text(brTitle, "Brightness");
    lv_obj_set_style_text_font(brTitle, ui::Theme::fontBody13(), 0);
    lv_obj_set_style_text_color(brTitle, lv_color_hex(ui::colors::kTextPrimary), 0);

    char brBuf[8];
    snprintf(brBuf, sizeof(brBuf), "%u%%", static_cast<unsigned>(settings.kbBrightnessPct));
    kbBrValLbl_ = lv_label_create(brTop);
    lv_label_set_text(kbBrValLbl_, brBuf);
    lv_obj_set_style_text_font(kbBrValLbl_, ui::Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(kbBrValLbl_, lv_color_hex(ui::colors::kOnContainer), 0);

    kbBrSlider_.create(brRow, 0, 100, settings.kbBrightnessPct, ui::colors::kPrimary, false,
                       nullptr, nullptr, onKbBrightnessChanged, this, group);

    // Divider
    lv_obj_t* blDiv = lv_obj_create(blCard);
    clearChrome(blDiv);
    lv_obj_set_size(blDiv, LV_PCT(100), 1);
    lv_obj_set_style_bg_color(blDiv, lv_color_hex(ui::colors::kDivider), 0);
    lv_obj_set_style_bg_opa(blDiv, LV_OPA_COVER, 0);

    // Turn off after row
    lv_obj_t* toRow = lv_obj_create(blCard);
    clearChrome(toRow);
    lv_obj_set_size(toRow, LV_PCT(100), 36);
    lv_obj_set_style_pad_left(toRow, 10, 0);
    lv_obj_set_style_pad_right(toRow, 8, 0);
    lv_obj_set_flex_flow(toRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(toRow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    lv_obj_t* toLbl = lv_label_create(toRow);
    lv_label_set_text(toLbl, "Turn off after");
    lv_obj_set_style_text_font(toLbl, ui::Theme::fontBody13(), 0);
    lv_obj_set_style_text_color(toLbl, lv_color_hex(ui::colors::kTextPrimary), 0);

    static const ui::SegmentedOption kTimeoutOpts[4] = {{"5 s"}, {"15 s"}, {"30 s"}, {"Never"}};
    size_t toIdx = 1;
    if (settings.kbTimeoutSec == 0) {
      toIdx = 3;
    } else if (settings.kbTimeoutSec <= 5) {
      toIdx = 0;
    } else if (settings.kbTimeoutSec <= 15) {
      toIdx = 1;
    } else {
      toIdx = 2;
    }
    kbTimeoutSeg_.create(toRow, kTimeoutOpts, 4, toIdx, false, onKbTimeoutSelected, this, group);

    // ----- Section 2: Typing -----
    ui::createSectionHeader(body, "Typing");
    lv_obj_t* typCard = ui::createGroupedList(body, 300);

    ui::ListRowSpec repRow{};
    repRow.title = "Key repeat";
    repRow.value = core::audio::keyRepeatLabel(audioCfg.keyRepeat);
    repRow.rightKind = ui::RowRightKind::ValueChevron;
    repRow.showTopDivider = false;
    repRow.onClick = onCycleKeyRepeat;
    repRow.ctx = this;
    keyRepeatValLbl_ = ui::addListRow(typCard, repRow, group).valueLabel;

    ui::ListRowSpec autoCapRow{};
    autoCapRow.title = "Auto-capitalize";
    autoCapRow.rightKind = ui::RowRightKind::Switch;
    autoCapRow.switchState = settings.kbAutoCap;
    autoCapRow.onToggle = onToggleAutoCap;
    autoCapRow.ctx = this;
    ui::addListRow(typCard, autoCapRow, group);

    ui::ListRowSpec dblSpRow{};
    dblSpRow.title = "Double space for period";
    dblSpRow.rightKind = ui::RowRightKind::Switch;
    dblSpRow.switchState = settings.kbDoubleSpacePeriod;
    dblSpRow.onToggle = onToggleDoubleSpace;
    dblSpRow.ctx = this;
    ui::addListRow(typCard, dblSpRow, group);

    ui::ListRowSpec symRow{};
    symRow.title = "Symbol lock";
    symRow.subtitle = "Double-tap alt to stay on symbols";
    symRow.rightKind = ui::RowRightKind::Switch;
    symRow.switchState = audioCfg.symbolLock;
    symRow.onToggle = onToggleSymbolLock;
    symRow.ctx = this;
    ui::addListRow(typCard, symRow, group);

    // ----- Section 3: Trackball -----
    ui::createSectionHeader(body, "Trackball");
    lv_obj_t* tbCard = ui::createGroupedList(body, 300);

    lv_obj_t* spdRow = lv_obj_create(tbCard);
    clearChrome(spdRow);
    lv_obj_set_size(spdRow, LV_PCT(100), 54);
    lv_obj_set_style_pad_left(spdRow, 10, 0);
    lv_obj_set_style_pad_right(spdRow, 10, 0);
    lv_obj_set_style_pad_top(spdRow, 8, 0);
    lv_obj_set_flex_flow(spdRow, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(spdRow, 7, 0);

    lv_obj_t* spdTop = lv_obj_create(spdRow);
    clearChrome(spdTop);
    lv_obj_set_size(spdTop, LV_PCT(100), 16);
    lv_obj_set_flex_flow(spdTop, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(spdTop, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    lv_obj_t* spdTitle = lv_label_create(spdTop);
    lv_label_set_text(spdTitle, "Speed");
    lv_obj_set_style_text_font(spdTitle, ui::Theme::fontBody13(), 0);
    lv_obj_set_style_text_color(spdTitle, lv_color_hex(ui::colors::kTextPrimary), 0);

    tbSpeedValLbl_ = lv_label_create(spdTop);
    lv_label_set_text(tbSpeedValLbl_, trackballSpeedLabel(settings.trackballSpeed));
    lv_obj_set_style_text_font(tbSpeedValLbl_, ui::Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(tbSpeedValLbl_, lv_color_hex(ui::colors::kOnContainer), 0);

    tbSpeedSlider_.create(spdRow, 1, 5, settings.trackballSpeed, ui::colors::kPrimary, false,
                          nullptr, nullptr, onTbSpeedChanged, this, group);

    ui::ListRowSpec accelRow{};
    accelRow.title = "Acceleration";
    accelRow.subtitle = "Faster rolls move further";
    accelRow.rightKind = ui::RowRightKind::Switch;
    accelRow.switchState = settings.trackballAccel;
    accelRow.onToggle = onToggleTbAccel;
    accelRow.ctx = this;
    ui::addListRow(tbCard, accelRow, group);

    char holdBuf[12];
    formatHoldMs(settings.trackballHoldMs, holdBuf);
    ui::ListRowSpec holdRow{};
    holdRow.title = "Hold for actions";
    holdRow.value = holdBuf;
    holdRow.rightKind = ui::RowRightKind::ValueChevron;
    holdRow.onClick = onCycleTbHold;
    holdRow.ctx = this;
    tbHoldValLbl_ = ui::addListRow(tbCard, holdRow, group).valueLabel;
  }

  void onRawKeyObserved(uint8_t ascii) override {
    if (keycapLbl_ != nullptr) {
      char cap[6];
      formatKeycapText(ascii, cap);
      lv_label_set_text(keycapLbl_, cap);
    }
    if (hexLbl_ != nullptr) {
      char hex[8];
      snprintf(hex, sizeof(hex), "0x%02X", static_cast<unsigned>(ascii));
      lv_label_set_text(hexLbl_, hex);
    }
  }

  void onHide(ui::ScreenManager& mgr) override {
    if (dirty_) {
      mgr.persistSettings();
      dirty_ = false;
    }
  }

 private:
  void applyTrackballLive() {
    if (mgr_ == nullptr) return;
    const auto& s = mgr_->bsp().settings();
    mgr_->bsp().trackball().configure(s.trackballSpeed, s.trackballAccel, s.trackballHoldMs);
  }

  static void onKbBrightnessChanged(int32_t val, void* ctx) {
    auto* self = static_cast<KeyboardTrackballScreen*>(ctx);
    if (self == nullptr || self->mgr_ == nullptr) return;
    const uint8_t pct = static_cast<uint8_t>(val < 0 ? 0 : (val > 100 ? 100 : val));
    self->mgr_->bsp().settings().kbBrightnessPct = pct;
    self->mgr_->bsp().keyboard().setBacklight(pct);
    self->dirty_ = true;
    if (self->kbBrValLbl_ != nullptr) {
      char buf[8];
      snprintf(buf, sizeof(buf), "%u%%", static_cast<unsigned>(pct));
      lv_label_set_text(self->kbBrValLbl_, buf);
    }
  }

  static void onKbTimeoutSelected(int32_t idx, void* ctx) {
    auto* self = static_cast<KeyboardTrackballScreen*>(ctx);
    if (self == nullptr || self->mgr_ == nullptr) return;
    static constexpr uint16_t kTimeouts[4] = {5, 15, 30, 0};
    const size_t i = (idx >= 0 && idx < 4) ? static_cast<size_t>(idx) : 1U;
    self->mgr_->bsp().settings().kbTimeoutSec = kTimeouts[i];
    self->mgr_->bsp().keyboard().setBacklightTimeout(kTimeouts[i]);
    self->mgr_->persistSettings();
  }

  static void onCycleKeyRepeat(void* ctx) {
    auto* self = static_cast<KeyboardTrackballScreen*>(ctx);
    if (self == nullptr || gAudioSvc == nullptr) return;
    auto cfg = gAudioSvc->config();
    const uint8_t next = (static_cast<uint8_t>(cfg.keyRepeat) + 1U) % 4U;
    cfg.keyRepeat = static_cast<core::audio::KeyRepeatPreset>(next);
    gAudioSvc->applyConfig(cfg, true);
    if (self->keyRepeatValLbl_ != nullptr) {
      lv_label_set_text(self->keyRepeatValLbl_, core::audio::keyRepeatLabel(cfg.keyRepeat));
    }
  }

  static void onToggleAutoCap(bool on, void* ctx) {
    auto* self = static_cast<KeyboardTrackballScreen*>(ctx);
    if (self == nullptr || self->mgr_ == nullptr) return;
    self->mgr_->bsp().settings().kbAutoCap = on;
    self->mgr_->persistSettings();
  }

  static void onToggleDoubleSpace(bool on, void* ctx) {
    auto* self = static_cast<KeyboardTrackballScreen*>(ctx);
    if (self == nullptr || self->mgr_ == nullptr) return;
    self->mgr_->bsp().settings().kbDoubleSpacePeriod = on;
    self->mgr_->persistSettings();
  }

  static void onToggleSymbolLock(bool on, void* ctx) {
    auto* self = static_cast<KeyboardTrackballScreen*>(ctx);
    if (self == nullptr || gAudioSvc == nullptr) return;
    auto cfg = gAudioSvc->config();
    cfg.symbolLock = on;
    gAudioSvc->applyConfig(cfg, true);
  }

  static void onTbSpeedChanged(int32_t val, void* ctx) {
    auto* self = static_cast<KeyboardTrackballScreen*>(ctx);
    if (self == nullptr || self->mgr_ == nullptr) return;
    const uint8_t spd = static_cast<uint8_t>(val < 1 ? 1 : (val > 5 ? 5 : val));
    self->mgr_->bsp().settings().trackballSpeed = spd;
    self->applyTrackballLive();
    self->dirty_ = true;
    if (self->tbSpeedValLbl_ != nullptr) {
      lv_label_set_text(self->tbSpeedValLbl_, trackballSpeedLabel(spd));
    }
  }

  static void onToggleTbAccel(bool on, void* ctx) {
    auto* self = static_cast<KeyboardTrackballScreen*>(ctx);
    if (self == nullptr || self->mgr_ == nullptr) return;
    self->mgr_->bsp().settings().trackballAccel = on;
    self->applyTrackballLive();
    self->mgr_->persistSettings();
  }

  static void onCycleTbHold(void* ctx) {
    auto* self = static_cast<KeyboardTrackballScreen*>(ctx);
    if (self == nullptr || self->mgr_ == nullptr) return;
    static constexpr uint16_t kHoldOpts[4] = {300, 500, 800, 1000};
    const uint16_t cur = self->mgr_->bsp().settings().trackballHoldMs;
    size_t nextIdx = 1;
    for (size_t i = 0; i < 4; ++i) {
      if (cur <= kHoldOpts[i]) {
        nextIdx = (i + 1U) % 4U;
        break;
      }
    }
    self->mgr_->bsp().settings().trackballHoldMs = kHoldOpts[nextIdx];
    self->applyTrackballLive();
    self->mgr_->persistSettings();
    if (self->tbHoldValLbl_ != nullptr) {
      char buf[12];
      formatHoldMs(kHoldOpts[nextIdx], buf);
      lv_label_set_text(self->tbHoldValLbl_, buf);
    }
  }

  ui::ScreenManager* mgr_ = nullptr;
  lv_obj_t* keycapLbl_ = nullptr;
  lv_obj_t* hexLbl_ = nullptr;
  lv_obj_t* testTa_ = nullptr;
  lv_obj_t* kbBrValLbl_ = nullptr;
  ui::ExpressiveSlider kbBrSlider_{};
  ui::SegmentedControl kbTimeoutSeg_{};
  lv_obj_t* keyRepeatValLbl_ = nullptr;
  lv_obj_t* tbSpeedValLbl_ = nullptr;
  ui::ExpressiveSlider tbSpeedSlider_{};
  lv_obj_t* tbHoldValLbl_ = nullptr;
  bool dirty_ = false;
};

}  // namespace

void registerAudioInputScreens(ui::ScreenManager& mgr, AudioService& audio) {
  gAudioSvc = &audio;
  mgr.registerScreen(core::ScreenId::Sound, []() -> ui::IScreen* { return new SoundScreen(); });
  mgr.registerScreen(core::ScreenId::VoiceMemos,
                     []() -> ui::IScreen* { return new VoiceMemosScreen(); });
  mgr.registerScreen(core::ScreenId::KeyboardSettings,
                     []() -> ui::IScreen* { return new KeyboardTrackballScreen(); });
}

}  // namespace lily::audio
