#if !defined(LILYOS_HEADLESS)
#include "lily/radio/radio_screens.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include "lily/core/link_budget.hpp"
#include "lily/core/radio_regions.hpp"
#include "lily/ui/components.hpp"
#include "lily/ui/icons.hpp"
#include "lily/ui/theme.hpp"

namespace lily::radio {

namespace {

using namespace lily::ui;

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

void formatBandwidthShort(uint32_t bwHz, char* out, size_t cap) {
  if (bwHz == 62500U) {
    snprintf(out, cap, "BW 62.5");
  } else {
    snprintf(out, cap, "BW %lu", static_cast<unsigned long>(bwHz / 1000U));
  }
}

void formatPacketPreview(const RadioPacket& pkt, char* out, size_t cap) {
  if (pkt.len == 0) {
    snprintf(out, cap, "<empty>");
    return;
  }
  bool printable = true;
  for (uint8_t i = 0; i < pkt.len; ++i) {
    if (pkt.data[i] < 0x20 || pkt.data[i] > 0x7E) {
      printable = false;
      break;
    }
  }
  if (printable) {
    const size_t n = (pkt.len < cap - 1) ? pkt.len : (cap - 1);
    std::memcpy(out, pkt.data, n);
    out[n] = '\0';
    return;
  }
  size_t off = 0;
  for (uint8_t i = 0; i < pkt.len && off + 4 < cap; ++i) {
    off += snprintf(out + off, cap - off, "%02X ", pkt.data[i]);
  }
  if (off > 0 && out[off - 1] == ' ') {
    out[off - 1] = '\0';
  }
}

// ============================================================
// 1. RadioLiveScreen (Pixel-accurate 04_radio_live.html)
// ============================================================

class RadioLiveScreen final : public IScreen {
 public:
  explicit RadioLiveScreen(RadioService& radio) : radio_(radio) {}
  core::ScreenId id() const override { return core::ScreenId::Radio; }
  const char* title() const override { return "Radio"; }

  void onCreate(lv_obj_t* root, lv_group_t* group, ScreenManager& mgr) override {
    mgr_ = &mgr;

    // Header (34 px): Back + "Radio" + [Live | Config] segmented control
    AppHeaderParts hdr = createAppHeader(root, "Radio", false, goBack, &mgr, group);
    lv_obj_set_pos(hdr.root, 0, 0);
    static constexpr SegmentedOption kSeg[2] = {{"Live"}, {"Config"}};
    viewSeg_.create(
        hdr.rightSlot, kSeg, 2, 0, true,
        [](int32_t idx, void* ctx) {
          if (idx == 1) {
            static_cast<ScreenManager*>(ctx)->push(core::ScreenId::RadioConfig);
          }
        },
        &mgr, group);

    // Dual cards row (y=36, h=136)
    lv_obj_t* cardsRow = lv_obj_create(root);
    clearChrome(cardsRow);
    lv_obj_set_size(cardsRow, layout::kScreenW, 136);
    lv_obj_set_pos(cardsRow, 0, 36);
    lv_obj_set_style_pad_left(cardsRow, 10, 0);
    lv_obj_set_style_pad_right(cardsRow, 10, 0);
    lv_obj_set_flex_flow(cardsRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(cardsRow, 6, 0);

    // --- Left card (168x136): Frequency, Chips, TX Power ---
    lv_obj_t* leftCard = lv_obj_create(cardsRow);
    clearChrome(leftCard);
    lv_obj_set_size(leftCard, 168, 136);
    lv_obj_set_style_radius(leftCard, 14, 0);
    lv_obj_set_style_bg_color(leftCard, lv_color_hex(colors::kGroup), 0);
    lv_obj_set_style_bg_opa(leftCard, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_top(leftCard, 9, 0);
    lv_obj_set_style_pad_bottom(leftCard, 9, 0);
    lv_obj_set_style_pad_left(leftCard, 10, 0);
    lv_obj_set_style_pad_right(leftCard, 10, 0);
    lv_obj_set_flex_flow(leftCard, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(leftCard, 2, 0);

    regionSubLbl_ = lv_label_create(leftCard);
    lv_obj_set_style_text_font(regionSubLbl_, Theme::fontSecondary11(), 0);
    lv_obj_set_style_text_color(regionSubLbl_, lv_color_hex(colors::kTextSecondary), 0);

    lv_obj_t* freqRow = lv_obj_create(leftCard);
    clearChrome(freqRow);
    lv_obj_set_size(freqRow, LV_PCT(100), 34);
    lv_obj_set_flex_flow(freqRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(freqRow, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_set_style_pad_column(freqRow, 3, 0);

    freqValLbl_ = lv_label_create(freqRow);
    lv_obj_set_style_text_font(freqValLbl_, Theme::fontReadout30(), 0);
    lv_obj_set_style_text_color(freqValLbl_, lv_color_hex(colors::kTextPrimary), 0);

    lv_obj_t* mhzLbl = lv_label_create(freqRow);
    lv_label_set_text(mhzLbl, "MHz");
    lv_obj_set_style_text_font(mhzLbl, Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(mhzLbl, lv_color_hex(colors::kTextSecondary), 0);
    lv_obj_set_style_pad_bottom(mhzLbl, 5, 0);

    // SF / BW / CR tappable pills -> jump to Config
    lv_obj_t* chipsRow = lv_obj_create(leftCard);
    clearChrome(chipsRow);
    lv_obj_set_size(chipsRow, LV_PCT(100), 24);
    lv_obj_set_style_pad_top(chipsRow, 2, 0);
    lv_obj_set_flex_flow(chipsRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(chipsRow, 4, 0);

    sfChipLbl_ = createMiniChip(chipsRow, "SF11", group);
    bwChipLbl_ = createMiniChip(chipsRow, "BW 250", group);
    crChipLbl_ = createMiniChip(chipsRow, "CR 4/5", group);

    // TX power header + amber expressive bar
    lv_obj_t* txRow = lv_obj_create(leftCard);
    clearChrome(txRow);
    lv_obj_set_size(txRow, LV_PCT(100), 18);
    lv_obj_set_style_pad_top(txRow, 4, 0);
    lv_obj_set_flex_flow(txRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(txRow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    lv_obj_t* txTitle = lv_label_create(txRow);
    lv_label_set_text(txTitle, "TX power");
    lv_obj_set_style_text_font(txTitle, Theme::fontSecondary11(), 0);
    lv_obj_set_style_text_color(txTitle, lv_color_hex(colors::kTextSecondary), 0);

    txPowerLbl_ = lv_label_create(txRow);
    lv_obj_set_style_text_font(txPowerLbl_, Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(txPowerLbl_, lv_color_hex(colors::kTxFg), 0);

    lv_obj_t* txBarWrap = lv_obj_create(leftCard);
    clearChrome(txBarWrap);
    lv_obj_set_size(txBarWrap, LV_PCT(100), 16);
    lv_obj_set_style_pad_top(txBarWrap, 2, 0);
    lv_obj_set_flex_flow(txBarWrap, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(txBarWrap, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(txBarWrap, 3, 0);

    txFill_ = lv_obj_create(txBarWrap);
    clearChrome(txFill_);
    lv_obj_set_size(txFill_, LV_PCT(80), 8);
    lv_obj_set_style_radius(txFill_, 4, 0);
    lv_obj_set_style_bg_color(txFill_, lv_color_hex(colors::kTx), 0);
    lv_obj_set_style_bg_opa(txFill_, LV_OPA_COVER, 0);

    lv_obj_t* txHandle = lv_obj_create(txBarWrap);
    clearChrome(txHandle);
    lv_obj_set_size(txHandle, 3, 14);
    lv_obj_set_style_radius(txHandle, 2, 0);
    lv_obj_set_style_bg_color(txHandle, lv_color_hex(colors::kTextPrimary), 0);
    lv_obj_set_style_bg_opa(txHandle, LV_OPA_COVER, 0);

    lv_obj_t* txTrack = lv_obj_create(txBarWrap);
    clearChrome(txTrack);
    lv_obj_set_height(txTrack, 8);
    lv_obj_set_flex_grow(txTrack, 1);
    lv_obj_set_style_radius(txTrack, 4, 0);
    lv_obj_set_style_bg_color(txTrack, lv_color_hex(colors::kTrack), 0);
    lv_obj_set_style_bg_opa(txTrack, LV_OPA_COVER, 0);

    // --- Right card (126x136): RSSI, SNR, 60-sample Sparkline ---
    lv_obj_t* rightCard = lv_obj_create(cardsRow);
    clearChrome(rightCard);
    lv_obj_set_height(rightCard, 136);
    lv_obj_set_flex_grow(rightCard, 1);
    lv_obj_set_style_radius(rightCard, 14, 0);
    lv_obj_set_style_bg_color(rightCard, lv_color_hex(colors::kGroup), 0);
    lv_obj_set_style_bg_opa(rightCard, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_top(rightCard, 9, 0);
    lv_obj_set_style_pad_bottom(rightCard, 8, 0);
    lv_obj_set_style_pad_left(rightCard, 10, 0);
    lv_obj_set_style_pad_right(rightCard, 10, 0);
    lv_obj_set_flex_flow(rightCard, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(rightCard, 2, 0);

    lv_obj_t* rssiTitle = lv_label_create(rightCard);
    lv_label_set_text(rssiTitle, "RSSI");
    lv_obj_set_style_text_font(rssiTitle, Theme::fontSecondary11(), 0);
    lv_obj_set_style_text_color(rssiTitle, lv_color_hex(colors::kTextSecondary), 0);

    lv_obj_t* rssiValRow = lv_obj_create(rightCard);
    clearChrome(rssiValRow);
    lv_obj_set_size(rssiValRow, LV_PCT(100), 26);
    lv_obj_set_flex_flow(rssiValRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(rssiValRow, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_END);
    lv_obj_set_style_pad_column(rssiValRow, 3, 0);

    rssiValLbl_ = lv_label_create(rssiValRow);
    lv_obj_set_style_text_font(rssiValLbl_, Theme::fontLargeTitle22(), 0);
    lv_obj_set_style_text_color(rssiValLbl_, lv_color_hex(colors::kTextPrimary), 0);

    lv_obj_t* dbmLbl = lv_label_create(rssiValRow);
    lv_label_set_text(dbmLbl, "dBm");
    lv_obj_set_style_text_font(dbmLbl, Theme::fontSecondary11(), 0);
    lv_obj_set_style_text_color(dbmLbl, lv_color_hex(colors::kTextSecondary), 0);
    lv_obj_set_style_pad_bottom(dbmLbl, 2, 0);

    rssiBar_ = createThinMeter(rightCard);

    lv_obj_t* snrRow = lv_obj_create(rightCard);
    clearChrome(snrRow);
    lv_obj_set_size(snrRow, LV_PCT(100), 18);
    lv_obj_set_style_pad_top(snrRow, 4, 0);
    lv_obj_set_flex_flow(snrRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(snrRow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    lv_obj_t* snrTitle = lv_label_create(snrRow);
    lv_label_set_text(snrTitle, "SNR");
    lv_obj_set_style_text_font(snrTitle, Theme::fontSecondary11(), 0);
    lv_obj_set_style_text_color(snrTitle, lv_color_hex(colors::kTextSecondary), 0);

    snrValLbl_ = lv_label_create(snrRow);
    lv_obj_set_style_text_font(snrValLbl_, Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(snrValLbl_, lv_color_hex(colors::kTextPrimary), 0);

    snrBar_ = createThinMeter(rightCard);

    // 106x26 RSSI Sparkline widget with dashed noise-floor reference
    lv_obj_t* sparkBox = lv_obj_create(rightCard);
    clearChrome(sparkBox);
    lv_obj_set_size(sparkBox, kSparkW, kSparkH);
    lv_obj_set_style_margin_top(sparkBox, 5, 0);

    baselinePts_[0] = {0, kSparkH - 2};
    baselinePts_[1] = {kSparkW - 1, kSparkH - 2};
    lv_obj_t* baseLine = lv_line_create(sparkBox);
    lv_line_set_points(baseLine, baselinePts_, 2);
    lv_obj_set_style_line_color(baseLine, lv_color_hex(colors::kControlBorder), 0);
    lv_obj_set_style_line_width(baseLine, 1, 0);
    lv_obj_set_style_line_dash_width(baseLine, 2, 0);
    lv_obj_set_style_line_dash_gap(baseLine, 3, 0);

    sparkLine_ = lv_line_create(sparkBox);
    lv_obj_set_style_line_color(sparkLine_, lv_color_hex(colors::kPrimary), 0);
    lv_obj_set_style_line_width(sparkLine_, 2, 0);
    lv_obj_set_style_line_rounded(sparkLine_, true, 0);

    // --- Bottom live status & Send test [T] bar (y=178, h=36) ---
    lv_obj_t* bottomBar = lv_obj_create(root);
    clearChrome(bottomBar);
    lv_obj_set_size(bottomBar, 300, 36);
    lv_obj_set_pos(bottomBar, 10, 178);
    lv_obj_set_flex_flow(bottomBar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bottomBar, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(bottomBar, 6, 0);

    // Tappable status summary -> opens Raw LoRa Console [L]
    lv_obj_t* statusBtn = lv_button_create(bottomBar);
    clearChrome(statusBtn);
    lv_obj_set_height(statusBtn, 34);
    lv_obj_set_flex_grow(statusBtn, 1);
    lv_obj_set_style_radius(statusBtn, 10, 0);
    lv_obj_set_style_pad_left(statusBtn, 4, 0);
    lv_obj_set_style_pad_right(statusBtn, 4, 0);
    lv_obj_set_flex_flow(statusBtn, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(statusBtn, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START,
                          LV_FLEX_ALIGN_START);
    lv_obj_add_style(statusBtn, Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
    lv_obj_add_event_cb(
        statusBtn,
        [](lv_event_t* e) {
          static_cast<ScreenManager*>(lv_event_get_user_data(e))->push(core::ScreenId::RadioConsole);
        },
        LV_EVENT_CLICKED, &mgr);
    lv_group_add_obj(group, statusBtn);

    lv_obj_t* stTop = lv_obj_create(statusBtn);
    clearChrome(stTop);
    lv_obj_set_size(stTop, LV_PCT(100), 16);
    lv_obj_set_flex_flow(stTop, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(stTop, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(stTop, 5, 0);
    lv_obj_set_event_bubble(stTop, true);

    statusDot_ = lv_obj_create(stTop);
    clearChrome(statusDot_);
    lv_obj_set_size(statusDot_, 7, 7);
    lv_obj_set_style_radius(statusDot_, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(statusDot_, LV_OPA_COVER, 0);
    lv_obj_set_event_bubble(statusDot_, true);

    statusLbl_ = lv_label_create(stTop);
    lv_obj_set_style_text_font(statusLbl_, Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(statusLbl_, lv_color_hex(colors::kTextPrimary), 0);
    lv_obj_set_event_bubble(statusLbl_, true);

    countersLbl_ = lv_label_create(statusBtn);
    lv_obj_set_style_text_font(countersLbl_, Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(countersLbl_, lv_color_hex(colors::kTextSecondary), 0);
    lv_obj_set_event_bubble(countersLbl_, true);

    createActionPill(bottomBar, &lily_icon_radio, "Send test", "T", colors::kTxBg, colors::kTxFg,
                     onSendTestClick, this, group);
  }

  void onShow(ScreenManager& mgr) override {
    viewSeg_.setSelected(0, false);
    refresh(mgr);
  }

  void onTick(uint32_t nowMs, ScreenManager& mgr) override {
    if (nowMs - lastUiMs_ >= 250U) {
      lastUiMs_ = nowMs;
      refresh(mgr);
    }
  }

  bool onShortcutKey(char ch, ScreenManager& mgr) override {
    if (ch == 't' || ch == 'T') {
      onSendTestClick(this);
      return true;
    }
    if (ch == 'l' || ch == 'L') {
      mgr.push(core::ScreenId::RadioConsole);
      return true;
    }
    if (ch == 'c' || ch == 'C') {
      mgr.push(core::ScreenId::RadioConfig);
      return true;
    }
    return false;
  }

 private:
  static constexpr int32_t kSparkW = 104;
  static constexpr int32_t kSparkH = 26;

  lv_obj_t* createMiniChip(lv_obj_t* parent, const char* text, lv_group_t* group) {
    lv_obj_t* btn = lv_button_create(parent);
    clearChrome(btn);
    lv_obj_set_size(btn, LV_SIZE_CONTENT, 22);
    lv_obj_set_style_radius(btn, 7, 0);
    lv_obj_set_style_bg_color(btn, lv_color_hex(colors::kChipBg), 0);
    lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_left(btn, 6, 0);
    lv_obj_set_style_pad_right(btn, 6, 0);
    lv_obj_set_flex_flow(btn, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(btn, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_add_style(btn, Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
    lv_obj_add_event_cb(
        btn,
        [](lv_event_t* e) {
          static_cast<ScreenManager*>(lv_event_get_user_data(e))->push(core::ScreenId::RadioConfig);
        },
        LV_EVENT_CLICKED, mgr_);
    lv_group_add_obj(group, btn);

    lv_obj_t* lbl = lv_label_create(btn);
    lv_label_set_text(lbl, text);
    lv_obj_set_style_text_font(lbl, Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(colors::kChipFg), 0);
    lv_obj_set_event_bubble(lbl, true);
    return lbl;
  }

  lv_obj_t* createThinMeter(lv_obj_t* parent) {
    lv_obj_t* bar = lv_bar_create(parent);
    lv_obj_set_size(bar, LV_PCT(100), 5);
    lv_bar_set_range(bar, 0, 100);
    lv_obj_set_style_radius(bar, 3, LV_PART_MAIN);
    lv_obj_set_style_bg_color(bar, lv_color_hex(colors::kTrack), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_radius(bar, 3, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(bar, lv_color_hex(colors::kPrimary), LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
    return bar;
  }

  void refresh(ScreenManager& mgr) {
    const auto& cfg = radio_.config();
    const auto& m = radio_.metrics();
    const auto& reg = core::regionInfo(cfg.region);
    char buf[40];

    snprintf(buf, sizeof(buf), "%s · %s", core::profileName(cfg.profile), reg.code);
    lv_label_set_text(regionSubLbl_, buf);

    snprintf(buf, sizeof(buf), "%lu.%03lu", static_cast<unsigned long>(cfg.freqKhz / 1000U),
             static_cast<unsigned long>(cfg.freqKhz % 1000U));
    lv_label_set_text(freqValLbl_, buf);

    snprintf(buf, sizeof(buf), "SF%u", cfg.sf);
    lv_label_set_text(sfChipLbl_, buf);
    formatBandwidthShort(cfg.bwHz, buf, sizeof(buf));
    lv_label_set_text(bwChipLbl_, buf);
    snprintf(buf, sizeof(buf), "CR 4/%u", cfg.crDenom);
    lv_label_set_text(crChipLbl_, buf);

    snprintf(buf, sizeof(buf), "%d dBm", static_cast<int>(cfg.txPowerDbm));
    lv_label_set_text(txPowerLbl_, buf);
    int32_t txPct = ((static_cast<int32_t>(cfg.txPowerDbm) + 9) * 100) / 31;
    if (txPct < 8) txPct = 8;
    if (txPct > 90) txPct = 90;
    lv_obj_set_width(txFill_, LV_PCT(txPct));

    // RSSI / SNR readouts (prefer last packet RSSI if we have RX packets, else live noise floor)
    const float rssi = (m.rxCount > 0) ? m.lastRssiDbm : m.instantRssiDbm;
    const int rssiInt = static_cast<int>(std::lround(rssi));
    if (rssiInt < 0) {
      snprintf(buf, sizeof(buf), "−%d", -rssiInt);
    } else {
      snprintf(buf, sizeof(buf), "%d", rssiInt);
    }
    lv_label_set_text(rssiValLbl_, buf);

    int32_t rssiBarVal = static_cast<int32_t>(((rssi + 130.0f) * 100.0f) / 80.0f);
    if (rssiBarVal < 2) rssiBarVal = 2;
    if (rssiBarVal > 100) rssiBarVal = 100;
    lv_bar_set_value(rssiBar_, rssiBarVal, LV_ANIM_OFF);

    if (m.rxCount > 0) {
      if (m.lastSnrDb < 0.0f) {
        snprintf(buf, sizeof(buf), "−%.1f dB", static_cast<double>(-m.lastSnrDb));
      } else {
        snprintf(buf, sizeof(buf), "+%.1f dB", static_cast<double>(m.lastSnrDb));
      }
      int32_t snrVal = static_cast<int32_t>(((m.lastSnrDb + 20.0f) * 100.0f) / 35.0f);
      if (snrVal < 2) snrVal = 2;
      if (snrVal > 100) snrVal = 100;
      lv_bar_set_value(snrBar_, snrVal, LV_ANIM_OFF);
    } else {
      snprintf(buf, sizeof(buf), "-- dB");
      lv_bar_set_value(snrBar_, 0, LV_ANIM_OFF);
    }
    lv_label_set_text(snrValLbl_, buf);

    // Update 60-sample RSSI sparkline
    int8_t hist[RadioService::kRssiHistoryLen]{};
    const size_t n = radio_.copyRssiHistory(hist, RadioService::kRssiHistoryLen);
    if (n >= 2) {
      for (size_t i = 0; i < n; ++i) {
        const int32_t x = static_cast<int32_t>((i * (kSparkW - 1)) / (n - 1));
        int32_t v = hist[i];
        if (v < -128) v = -128;
        if (v > -50) v = -50;
        // Map -128 dBm -> y=23 (bottom), -50 dBm -> y=2 (top)
        const int32_t y = (kSparkH - 3) - ((v + 128) * (kSparkH - 5)) / 78;
        sparkPts_[i] = {x, y};
      }
      lv_line_set_points(sparkLine_, sparkPts_, static_cast<uint32_t>(n));
    } else {
      sparkPts_[0] = {0, kSparkH - 4};
      sparkPts_[1] = {kSparkW - 1, kSparkH - 4};
      lv_line_set_points(sparkLine_, sparkPts_, 2);
    }

    // Bottom status & counters
    if (!m.initialized) {
      lv_obj_set_style_bg_color(statusDot_, lv_color_hex(colors::kAlert), 0);
      lv_label_set_text(statusLbl_, "SX1262 fault");
    } else if (!m.enabled) {
      lv_obj_set_style_bg_color(statusDot_, lv_color_hex(colors::kTextMuted), 0);
      lv_label_set_text(statusLbl_, "Radio sleeping");
    } else if (m.transmitting) {
      lv_obj_set_style_bg_color(statusDot_, lv_color_hex(colors::kTx), 0);
      lv_label_set_text(statusLbl_, "Transmitting...");
    } else if (m.listenOnly) {
      lv_obj_set_style_bg_color(statusDot_, lv_color_hex(colors::kTx), 0);
      lv_label_set_text(statusLbl_, "Listen only");
    } else {
      lv_obj_set_style_bg_color(statusDot_, lv_color_hex(colors::kRx), 0);
      lv_label_set_text(statusLbl_, cfg.powerSaveRx ? "Listening · save" : "Listening · cont");
    }

    snprintf(buf, sizeof(buf), "RX %lu · CRC %lu · TX %lu  [L]",
             static_cast<unsigned long>(m.rxCount), static_cast<unsigned long>(m.crcErrCount),
             static_cast<unsigned long>(m.txCount));
    lv_label_set_text(countersLbl_, buf);
    (void)mgr;
  }

  static void onSendTestClick(void* ctx) {
    auto* self = static_cast<RadioLiveScreen*>(ctx);
    if (self == nullptr || self->mgr_ == nullptr) {
      return;
    }
    const core::Error err = self->radio_.sendTestPing(self->mgr_->bsp().settings().nodeName);
    if (err == core::Error::Blocked) {
      self->mgr_->showToast("Listen only: TX blocked", ToastTone::Warn);
    } else if (err == core::Error::NotInitialized) {
      self->mgr_->showToast("LoRa radio is off", ToastTone::Warn);
    } else if (err == core::Error::BusBusy) {
      self->mgr_->showToast("Radio busy transmitting", ToastTone::Info);
    } else if (err != core::Error::Ok) {
      self->mgr_->showToast("SX1262 TX failed", ToastTone::Alert);
    } else {
      self->mgr_->setTransientLivePill(LivePillMode::Tx, "TX · sending", 4000);
      self->mgr_->showToast("Sending LoRa test ping...", ToastTone::Info, 1500);
    }
  }

  RadioService& radio_;
  ScreenManager* mgr_ = nullptr;
  SegmentedControl viewSeg_{};
  lv_obj_t* regionSubLbl_ = nullptr;
  lv_obj_t* freqValLbl_ = nullptr;
  lv_obj_t* sfChipLbl_ = nullptr;
  lv_obj_t* bwChipLbl_ = nullptr;
  lv_obj_t* crChipLbl_ = nullptr;
  lv_obj_t* txPowerLbl_ = nullptr;
  lv_obj_t* txFill_ = nullptr;
  lv_obj_t* rssiValLbl_ = nullptr;
  lv_obj_t* rssiBar_ = nullptr;
  lv_obj_t* snrValLbl_ = nullptr;
  lv_obj_t* snrBar_ = nullptr;
  lv_obj_t* sparkLine_ = nullptr;
  lv_point_precise_t baselinePts_[2]{};
  lv_point_precise_t sparkPts_[RadioService::kRssiHistoryLen]{};
  lv_obj_t* statusDot_ = nullptr;
  lv_obj_t* statusLbl_ = nullptr;
  lv_obj_t* countersLbl_ = nullptr;
  uint32_t lastUiMs_ = 0;
};

// ============================================================
// 2. RawConsoleScreen (Live RX/TX Packet Log & Raw TX Composer)
// ============================================================

class RawConsoleScreen final : public IScreen {
 public:
  explicit RawConsoleScreen(RadioService& radio) : radio_(radio) {}
  core::ScreenId id() const override { return core::ScreenId::RadioConsole; }
  const char* title() const override { return "LoRa Console"; }

  void onCreate(lv_obj_t* root, lv_group_t* group, ScreenManager& mgr) override {
    mgr_ = &mgr;
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(root, 4, 0);

    AppHeaderParts hdr = createAppHeader(root, "LoRa Console", false, goBack, &mgr, group);
    lv_obj_t* clrBtn = lv_button_create(hdr.rightSlot);
    clearChrome(clrBtn);
    lv_obj_set_size(clrBtn, LV_SIZE_CONTENT, 22);
    lv_obj_set_style_radius(clrBtn, 11, 0);
    lv_obj_set_style_bg_color(clrBtn, lv_color_hex(colors::kTile), 0);
    lv_obj_set_style_bg_opa(clrBtn, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_left(clrBtn, 8, 0);
    lv_obj_set_style_pad_right(clrBtn, 8, 0);
    lv_obj_add_style(clrBtn, Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
    lv_obj_add_event_cb(
        clrBtn,
        [](lv_event_t* e) {
          auto* self = static_cast<RawConsoleScreen*>(lv_event_get_user_data(e));
          self->radio_.clearPacketLog();
          self->lastSeenLogSeq_ = 0xFFFFFFFFU;
          self->rebuildLog();
        },
        LV_EVENT_CLICKED, this);
    lv_obj_t* clrLbl = lv_label_create(clrBtn);
    lv_label_set_text(clrLbl, "Clear");
    lv_obj_set_style_text_font(clrLbl, Theme::fontLabel10(), 0);
    lv_obj_set_style_text_color(clrLbl, lv_color_hex(colors::kTextSecondary), 0);
    lv_obj_center(clrLbl);

    // Log box (300x140)
    lv_obj_t* logWrap = lv_obj_create(root);
    clearChrome(logWrap);
    lv_obj_set_size(logWrap, layout::kScreenW, 140);
    lv_obj_set_style_pad_left(logWrap, 10, 0);
    lv_obj_set_style_pad_right(logWrap, 10, 0);

    logBox_ = lv_obj_create(logWrap);
    clearChrome(logBox_);
    lv_obj_set_size(logBox_, 300, 140);
    lv_obj_set_style_radius(logBox_, 12, 0);
    lv_obj_set_style_bg_color(logBox_, lv_color_hex(colors::kGroup), 0);
    lv_obj_set_style_bg_opa(logBox_, LV_OPA_COVER, 0);
    lv_obj_set_style_pad_all(logBox_, 6, 0);
    lv_obj_set_scrollable(logBox_, true);
    lv_obj_set_scrollbar_mode(logBox_, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_flex_flow(logBox_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(logBox_, 4, 0);

    // Bottom composer row (300x32)
    lv_obj_t* compRow = lv_obj_create(root);
    clearChrome(compRow);
    lv_obj_set_size(compRow, layout::kScreenW, 34);
    lv_obj_set_style_pad_left(compRow, 10, 0);
    lv_obj_set_style_pad_right(compRow, 10, 0);
    lv_obj_set_flex_flow(compRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(compRow, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(compRow, 6, 0);

    input_ = lv_textarea_create(compRow);
    lv_textarea_set_one_line(input_, true);
    lv_textarea_set_max_length(input_, 120);
    lv_textarea_set_placeholder_text(input_, "Type raw LoRa frame...");
    lv_obj_set_flex_grow(input_, 1);
    lv_obj_set_height(input_, 30);
    lv_obj_set_style_radius(input_, 10, 0);
    lv_obj_set_style_bg_color(input_, lv_color_hex(colors::kTile), 0);
    lv_obj_set_style_bg_opa(input_, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(input_, lv_color_hex(colors::kDivider), 0);
    lv_obj_set_style_border_width(input_, 1, 0);
    lv_obj_set_style_border_color(input_, lv_color_hex(colors::kPrimary), LV_STATE_FOCUS_KEY);
    lv_obj_set_style_pad_all(input_, 6, 0);
    lv_obj_set_style_text_font(input_, Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(input_, lv_color_hex(colors::kTextPrimary), 0);
    lv_obj_set_style_text_color(input_, lv_color_hex(colors::kTextMuted),
                                LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_add_event_cb(input_, onInputReady, LV_EVENT_READY, this);
    lv_group_add_obj(group, input_);

    lv_obj_t* sendBtn = lv_button_create(compRow);
    lv_obj_set_scrollable(sendBtn, false);
    lv_obj_add_style(sendBtn, Theme::primaryBtnStyle(), 0);
    lv_obj_add_style(sendBtn, Theme::pressedStyle(), LV_STATE_PRESSED);
    lv_obj_set_size(sendBtn, 56, 30);
    lv_obj_set_style_pad_all(sendBtn, 0, 0);
    lv_obj_set_style_border_color(sendBtn, lv_color_hex(colors::kWhite), LV_STATE_FOCUS_KEY);
    lv_obj_set_style_border_width(sendBtn, 2, LV_STATE_FOCUS_KEY);
    lv_obj_add_event_cb(
        sendBtn,
        [](lv_event_t* e) { static_cast<RawConsoleScreen*>(lv_event_get_user_data(e))->sendText(); },
        LV_EVENT_CLICKED, this);
    lv_obj_t* sLbl = lv_label_create(sendBtn);
    lv_label_set_text(sLbl, "Send");
    lv_obj_set_style_text_font(sLbl, Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(sLbl, lv_color_hex(colors::kOnPrimary), 0);
    lv_obj_center(sLbl);
    lv_group_add_obj(group, sendBtn);
    lv_group_add_obj(group, clrBtn);

    rebuildLog();
  }

  void onTick(uint32_t nowMs, ScreenManager& mgr) override {
    (void)nowMs;
    (void)mgr;
    const auto& m = radio_.metrics();
    const uint32_t sig = m.rxCount + m.crcErrCount + m.txCount + radio_.packetLogCount();
    if (sig != lastSeenLogSeq_) {
      lastSeenLogSeq_ = sig;
      rebuildLog();
    }
  }

 private:
  void sendText() {
    const char* txt = lv_textarea_get_text(input_);
    if (txt == nullptr || txt[0] == '\0') {
      return;
    }
    const core::Error err =
        radio_.transmit(reinterpret_cast<const uint8_t*>(txt), std::strlen(txt));
    if (err == core::Error::Blocked) {
      mgr_->showToast("Listen only: TX blocked", ToastTone::Warn);
    } else if (err == core::Error::NotInitialized) {
      mgr_->showToast("LoRa radio is off", ToastTone::Warn);
    } else if (err == core::Error::BusBusy) {
      mgr_->showToast("Radio busy", ToastTone::Info);
    } else if (err != core::Error::Ok) {
      mgr_->showToast("TX failed", ToastTone::Alert);
    } else {
      lv_textarea_set_text(input_, "");
      mgr_->setTransientLivePill(LivePillMode::Tx, "TX · raw", 4000);
      lastSeenLogSeq_ = 0xFFFFFFFFU;
      rebuildLog();
    }
  }

  void rebuildLog() {
    lv_obj_clean(logBox_);
    const size_t n = radio_.packetLogCount();
    if (n == 0) {
      lv_obj_t* empty = lv_label_create(logBox_);
      lv_label_set_text(empty, "Listening for LoRa frames...\nType below and press Enter to TX.");
      lv_obj_set_style_text_font(empty, Theme::fontSecondary11(), 0);
      lv_obj_set_style_text_color(empty, lv_color_hex(colors::kTextMuted), 0);
      return;
    }
    for (size_t i = 0; i < n; ++i) {
      const RadioPacket* p = radio_.packetLogAt(i);
      if (p == nullptr) {
        continue;
      }
      lv_obj_t* item = lv_obj_create(logBox_);
      clearChrome(item);
      lv_obj_set_size(item, LV_PCT(100), LV_SIZE_CONTENT);
      lv_obj_set_flex_flow(item, LV_FLEX_FLOW_COLUMN);
      lv_obj_set_style_pad_bottom(item, 3, 0);
      if (i > 0) {
        lv_obj_set_style_border_color(item, lv_color_hex(colors::kRowDivider), 0);
        lv_obj_set_style_border_width(item, 1, 0);
        lv_obj_set_style_border_side(item, LV_BORDER_SIDE_TOP, 0);
        lv_obj_set_style_pad_top(item, 3, 0);
      }

      char hdrBuf[44];
      uint32_t hdrColor = colors::kRx;
      if (p->isTx) {
        hdrColor = colors::kTxFg;
        snprintf(hdrBuf, sizeof(hdrBuf), "TX · %u B", p->len);
      } else if (p->crcError) {
        hdrColor = colors::kAlert;
        snprintf(hdrBuf, sizeof(hdrBuf), "CRC ERR · %d dBm · %u B",
                 static_cast<int>(std::lround(p->rssiDbm)), p->len);
      } else {
        snprintf(hdrBuf, sizeof(hdrBuf), "RX · %d dBm · %+.1f dB · %u B",
                 static_cast<int>(std::lround(p->rssiDbm)), static_cast<double>(p->snrDb), p->len);
      }
      lv_obj_t* hLbl = lv_label_create(item);
      lv_label_set_text(hLbl, hdrBuf);
      lv_obj_set_style_text_font(hLbl, Theme::fontLabel10(), 0);
      lv_obj_set_style_text_color(hLbl, lv_color_hex(hdrColor), 0);

      char bodyBuf[72];
      formatPacketPreview(*p, bodyBuf, sizeof(bodyBuf));
      lv_obj_t* bLbl = lv_label_create(item);
      lv_label_set_text(bLbl, bodyBuf);
      lv_label_set_long_mode(bLbl, LV_LABEL_LONG_WRAP);
      lv_obj_set_width(bLbl, LV_PCT(100));
      lv_obj_set_style_text_font(bLbl, Theme::fontMono12(), 0);
      lv_obj_set_style_text_color(bLbl, lv_color_hex(colors::kTextPrimary), 0);
    }
    lv_obj_scroll_to_y(logBox_, LV_COORD_MAX, LV_ANIM_OFF);
  }

  static void onInputReady(lv_event_t* e) {
    auto* self = static_cast<RawConsoleScreen*>(lv_event_get_user_data(e));
    if (self != nullptr) {
      self->sendText();
    }
  }

  RadioService& radio_;
  ScreenManager* mgr_ = nullptr;
  lv_obj_t* logBox_ = nullptr;
  lv_obj_t* input_ = nullptr;
  uint32_t lastSeenLogSeq_ = 0;
};

}  // namespace

namespace detail {

ui::IScreen* createRadioLiveScreen(RadioService& radio) {
  return new RadioLiveScreen(radio);
}

ui::IScreen* createRadioConsoleScreen(RadioService& radio) {
  return new RawConsoleScreen(radio);
}

}  // namespace detail

}  // namespace lily::radio
#endif
