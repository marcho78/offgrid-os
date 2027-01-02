#if !defined(LILYOS_HEADLESS)
#include "lily/radio/radio_screens.hpp"

#include <cmath>
#include <cstdio>
#include "lily/core/link_budget.hpp"
#include "lily/core/radio_regions.hpp"
#include "lily/ui/components.hpp"
#include "lily/ui/theme.hpp"

namespace lily::radio {

namespace {

using namespace lily::ui;

RadioService* gBoundRadio = nullptr;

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

void formatBps(float bps, char* out, size_t cap) {
  if (bps >= 1000.0f) {
    snprintf(out, cap, "%.2f kbps", static_cast<double>(bps / 1000.0f));
  } else {
    snprintf(out, cap, "%ld bps", static_cast<long>(std::lround(bps)));
  }
}

void formatMs(float ms, char* out, size_t cap) {
  if (ms >= 1000.0f) {
    snprintf(out, cap, "%.2f s", static_cast<double>(ms / 1000.0f));
  } else {
    snprintf(out, cap, "%ld ms", static_cast<long>(std::lround(ms)));
  }
}

void formatSignedDbm(float v, char* out, size_t cap) {
  if (v < 0.0f) {
    snprintf(out, cap, "−%.1f dBm", static_cast<double>(-v));
  } else {
    snprintf(out, cap, "%.1f dBm", static_cast<double>(v));
  }
}

void formatDb(float v, char* out, size_t cap) {
  snprintf(out, cap, "%.1f dB", static_cast<double>(v));
}

size_t bwToIndex(uint32_t bwHz) {
  if (bwHz <= 62500U) return 0;
  if (bwHz <= 125000U) return 1;
  if (bwHz <= 250000U) return 2;
  return 3;
}

uint32_t indexToBw(size_t idx) {
  static constexpr uint32_t kBw[4] = {62500U, 125000U, 250000U, 500000U};
  return kBw[idx < 4 ? idx : 1];
}

core::ModemPresetId nextPresetForProfile(core::RadioProfile prof, core::ModemPresetId cur) {
  if (prof == core::RadioProfile::Meshtastic) {
    static constexpr core::ModemPresetId kList[] = {
        core::ModemPresetId::MeshLongFast,     core::ModemPresetId::MeshLongTurbo,
        core::ModemPresetId::MeshLongModerate, core::ModemPresetId::MeshLongSlow,
        core::ModemPresetId::MeshVeryLongSlow, core::ModemPresetId::MeshMediumFast,
        core::ModemPresetId::MeshMediumSlow,   core::ModemPresetId::MeshShortFast,
        core::ModemPresetId::MeshShortSlow,    core::ModemPresetId::MeshShortTurbo,
    };
    constexpr size_t n = sizeof(kList) / sizeof(kList[0]);
    for (size_t i = 0; i < n; ++i) {
      if (kList[i] == cur) return kList[(i + 1) % n];
    }
    return kList[0];
  }
  if (prof == core::RadioProfile::MeshCore) {
    static constexpr core::ModemPresetId kList[] = {
        core::ModemPresetId::MeshCoreUsCa,
        core::ModemPresetId::MeshCoreUsWest,
        core::ModemPresetId::MeshCoreEuUkNarrow,
        core::ModemPresetId::MeshCoreEuUkLongRange,
        core::ModemPresetId::MeshCoreAuNz,
        core::ModemPresetId::MeshCoreNzNarrow,
    };
    constexpr size_t n = sizeof(kList) / sizeof(kList[0]);
    for (size_t i = 0; i < n; ++i) {
      if (kList[i] == cur) return kList[(i + 1) % n];
    }
    return kList[0];
  }
  if (prof == core::RadioProfile::Reticulum) {
    static constexpr core::ModemPresetId kRns[] = {
        core::ModemPresetId::ReticulumDefault,
        core::ModemPresetId::ReticulumColumbaUs,
        core::ModemPresetId::ReticulumUsCommunity,
    };
    constexpr size_t n = sizeof(kRns) / sizeof(kRns[0]);
    for (size_t i = 0; i < n; ++i) {
      if (kRns[i] == cur) return kRns[(i + 1) % n];
    }
    return kRns[0];
  }
  static constexpr core::ModemPresetId kRaw[] = {
      core::ModemPresetId::RawLongRange,
      core::ModemPresetId::RawBalanced,
      core::ModemPresetId::RawFast,
  };
  constexpr size_t n = sizeof(kRaw) / sizeof(kRaw[0]);
  for (size_t i = 0; i < n; ++i) {
    if (kRaw[i] == cur) return kRaw[(i + 1) % n];
  }
  return kRaw[0];
}

// ============================================================
// RadioConfigScreen (Matches 05_radio_config.html 1:1)
// ============================================================

class RadioConfigScreen final : public IScreen {
 public:
  explicit RadioConfigScreen(RadioService& radio) : radio_(radio) {}
  core::ScreenId id() const override { return core::ScreenId::RadioConfig; }
  const char* title() const override { return "Radio Config"; }

  void onCreate(lv_obj_t* root, lv_group_t* group, ScreenManager& mgr) override {
    mgr_ = &mgr;
    group_ = group;
    stagedInGroup_ = false;
    applied_ = radio_.config();
    staged_ = applied_;

    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(root, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_row(root, 0, 0);

    // Header: Back + "Radio" + [Live | Config] segmented control
    AppHeaderParts hdr = createAppHeader(root, "Radio", false, goBack, &mgr, group);
    static constexpr SegmentedOption kViewOpts[2] = {{"Live"}, {"Config"}};
    viewSeg_.create(
        hdr.rightSlot, kViewOpts, 2, 1, true,
        [](int32_t idx, void* ctx) {
          if (idx == 0) {
            static_cast<ScreenManager*>(ctx)->pop();
          }
        },
        &mgr, group);

    // Scrollable body (resizes cleanly above docked StagedChangesBar when changes are staged)
    lv_obj_t* body = lv_obj_create(root);
    clearChrome(body);
    lv_obj_set_width(body, layout::kScreenW);
    lv_obj_set_flex_grow(body, 1);
    lv_obj_set_scrollable(body, true);
    lv_obj_set_scroll_dir(body, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(body, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_pad_left(body, 10, 0);
    lv_obj_set_style_pad_right(body, 10, 0);
    lv_obj_set_style_pad_top(body, 2, 0);
    lv_obj_set_style_pad_bottom(body, 12, 0);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(body, 4, 0);

    // 1. Protocol & Preset
    createSectionHeader(body, "Protocol & Preset");
    static constexpr SegmentedOption kProfOpts[4] = {
        {"Meshtastic"}, {"MeshCore"}, {"Raw"}, {"Reticulum"}};
    profileSeg_.create(body, kProfOpts, 4, static_cast<size_t>(staged_.profile), false,
                       onProfileSelect, this, group);
    lv_obj_set_width(profileSeg_.root(), 300);

    lv_obj_t* presetCard = createGroupedList(body);
    ListRowSpec pRow{};
    pRow.title = "Modem preset";
    pRow.value = "LongFast";
    pRow.rightKind = RowRightKind::ValueChevron;
    pRow.showTopDivider = false;
    pRow.onClick = onCyclePreset;
    pRow.ctx = this;
    presetRow_ = addListRow(presetCard, pRow, group);

    // 2. Frequency & Region
    createSectionHeader(body, "Frequency");
    lv_obj_t* freqCard = createGroupedList(body);

    ListRowSpec regSpec{};
    regSpec.title = "Region";
    regSpec.value = "US 902-928 MHz";
    regSpec.rightKind = RowRightKind::ValueChevron;
    regSpec.showTopDivider = false;
    regSpec.onClick = onCycleRegion;
    regSpec.ctx = this;
    regionRow_ = addListRow(freqCard, regSpec, group);

    // Frequency direct entry + fine stepper row
    addDivider(freqCard);
    lv_obj_t* freqStepRow = createInlineRow(freqCard, "Freq (MHz)");
    createFreqEditor(freqStepRow, group);

    // Selectable tuning step (1 kHz .. 1 MHz)
    addDivider(freqCard);
    lv_obj_t* stepRow = createInlineRow(freqCard, "Step");
    static constexpr SegmentedOption kStepOpts[4] = {{"1k"}, {"25k"}, {"125k"}, {"1M"}};
    stepSeg_.create(stepRow, kStepOpts, 4, freqStepIdx_, false, onStepSelect, this, group);

    // 3. Modulation
    createSectionHeader(body, "Modulation");
    lv_obj_t* modCard = createGroupedList(body);

    lv_obj_t* bwRow = createInlineRow(modCard, "BW (kHz)");
    static constexpr SegmentedOption kBwOpts[4] = {{"62.5"}, {"125"}, {"250"}, {"500"}};
    bwSeg_.create(bwRow, kBwOpts, 4, bwToIndex(staged_.bwHz), false, onBwSelect, this, group);

    addDivider(modCard);
    lv_obj_t* sfRow = createInlineRow(modCard, "Spreading factor");
    createStepperPill(sfRow, &sfValLbl_, onSfDown, onSfUp, this, group);

    addDivider(modCard);
    lv_obj_t* crRow = createInlineRow(modCard, "Coding rate");
    static constexpr SegmentedOption kCrOpts[4] = {{"4/5"}, {"4/6"}, {"4/7"}, {"4/8"}};
    crSeg_.create(crRow, kCrOpts, 4, staged_.crDenom - 5, false, onCrSelect, this, group);

    addDivider(modCard);
    ListRowSpec ldroSpec{};
    ldroSpec.title = "Low data rate opt.";
    ldroSpec.value = "Auto · Off";
    ldroSpec.rightKind = RowRightKind::ValueOnly;
    ldroSpec.showTopDivider = false;
    ldroRow_ = addListRow(modCard, ldroSpec, nullptr);

    // 4. Live 2x2 Link Estimate Grid (32-byte packet)
    createSectionHeader(body, "Link estimate · 32-byte packet");
    lv_obj_t* estGrid = lv_obj_create(body);
    clearChrome(estGrid);
    lv_obj_set_size(estGrid, 300, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(estGrid, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(estGrid, 6, 0);

    static constexpr const char* kStatNames[4] = {"Bitrate", "Airtime", "Sensitivity", "Link budget"};
    for (int r = 0; r < 2; ++r) {
      lv_obj_t* row = lv_obj_create(estGrid);
      clearChrome(row);
      lv_obj_set_size(row, 300, 56);
      lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
      lv_obj_set_style_pad_column(row, 6, 0);
      for (int c = 0; c < 2; ++c) {
        const int idx = r * 2 + c;
        lv_obj_t* card = lv_obj_create(row);
        clearChrome(card);
        lv_obj_set_size(card, 147, 56);
        lv_obj_set_style_radius(card, 12, 0);
        lv_obj_set_style_bg_color(card, lv_color_hex(colors::kGroup), 0);
        lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
        lv_obj_set_style_pad_top(card, 6, 0);
        lv_obj_set_style_pad_bottom(card, 5, 0);
        lv_obj_set_style_pad_left(card, 10, 0);
        lv_obj_set_style_pad_right(card, 8, 0);
        lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(card, 1, 0);

        lv_obj_t* lbl = lv_label_create(card);
        lv_label_set_text(lbl, kStatNames[idx]);
        lv_obj_set_style_text_font(lbl, Theme::fontLabel10(), 0);
        lv_obj_set_style_text_color(lbl, lv_color_hex(colors::kTextSecondary), 0);

        statValLbl_[idx] = lv_label_create(card);
        lv_obj_set_style_text_font(statValLbl_[idx], Theme::fontTitle15(), 0);
        lv_obj_set_style_text_color(statValLbl_[idx], lv_color_hex(colors::kTextPrimary), 0);

        statWasLbl_[idx] = lv_label_create(card);
        lv_obj_set_style_text_font(statWasLbl_[idx], Theme::fontLabel10(), 0);
        lv_obj_set_style_text_color(statWasLbl_[idx], lv_color_hex(colors::kTextSecondary), 0);
      }
    }

    // 5. Transmit Group
    createSectionHeader(body, "Transmit");
    lv_obj_t* txCard = createGroupedList(body);

    lv_obj_t* pwrWrap = lv_obj_create(txCard);
    clearChrome(pwrWrap);
    lv_obj_set_size(pwrWrap, LV_PCT(100), 54);
    lv_obj_set_style_pad_left(pwrWrap, 10, 0);
    lv_obj_set_style_pad_right(pwrWrap, 10, 0);
    lv_obj_set_style_pad_top(pwrWrap, 7, 0);
    lv_obj_set_flex_flow(pwrWrap, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(pwrWrap, 6, 0);

    lv_obj_t* pwrHdr = lv_obj_create(pwrWrap);
    clearChrome(pwrHdr);
    lv_obj_set_size(pwrHdr, LV_PCT(100), 18);
    lv_obj_set_flex_flow(pwrHdr, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(pwrHdr, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    lv_obj_t* pwrTitle = lv_label_create(pwrHdr);
    lv_label_set_text(pwrTitle, "TX power");
    lv_obj_set_style_text_font(pwrTitle, Theme::fontBody13(), 0);
    lv_obj_set_style_text_color(pwrTitle, lv_color_hex(colors::kTextPrimary), 0);

    txPowerLbl_ = lv_label_create(pwrHdr);
    lv_obj_set_style_text_font(txPowerLbl_, Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(txPowerLbl_, lv_color_hex(colors::kTxFg), 0);

    txPowerSlider_.create(pwrWrap, -9, 22, staged_.txPowerDbm, colors::kTx, false, nullptr, nullptr,
                          onTxPowerChange, this, group);

    ListRowSpec preSpec{};
    preSpec.title = "Preamble";
    preSpec.value = "16 symbols";
    preSpec.rightKind = RowRightKind::ValueChevron;
    preSpec.onClick = onCyclePreamble;
    preSpec.ctx = this;
    preambleRow_ = addListRow(txCard, preSpec, group);

    ListRowSpec swSpec{};
    swSpec.title = "Sync word";
    swSpec.value = "0x2B · Meshtastic";
    swSpec.monoValue = true;
    swSpec.rightKind = RowRightKind::ValueChevron;
    swSpec.onClick = onCycleSyncWord;
    swSpec.ctx = this;
    syncRow_ = addListRow(txCard, swSpec, group);

    // 6. Receive Group
    createSectionHeader(body, "Receive");
    lv_obj_t* rxCard = createGroupedList(body);

    lv_obj_t* rxRow = createInlineRow(rxCard, "RX mode");
    static constexpr SegmentedOption kRxOpts[2] = {{"Continuous"}, {"Save"}};
    rxModeSeg_.create(rxRow, kRxOpts, 2, staged_.powerSaveRx ? 1 : 0, false, onRxModeSelect, this,
                      group);

    ListRowSpec boostSpec{};
    boostSpec.title = "Boosted RX gain";
    boostSpec.subtitle = "More sensitivity, slightly more current";
    boostSpec.rightKind = RowRightKind::Switch;
    boostSpec.switchState = staged_.boostedRxGain;
    boostSpec.onToggle = [](bool on, void* c) {
      auto* s = static_cast<RadioConfigScreen*>(c);
      s->staged_.boostedRxGain = on;
      s->refreshUi();
    };
    boostSpec.ctx = this;
    boostRow_ = addListRow(rxCard, boostSpec, group);

    ListRowSpec crcSpec{};
    crcSpec.title = "CRC check";
    crcSpec.rightKind = RowRightKind::Switch;
    crcSpec.switchState = staged_.crcEnabled;
    crcSpec.onToggle = [](bool on, void* c) {
      auto* s = static_cast<RadioConfigScreen*>(c);
      s->staged_.crcEnabled = on;
      s->refreshUi();
    };
    crcSpec.ctx = this;
    crcRow_ = addListRow(rxCard, crcSpec, group);

    ListRowSpec iqSpec{};
    iqSpec.title = "Invert IQ";
    iqSpec.rightKind = RowRightKind::Switch;
    iqSpec.switchState = staged_.invertIq;
    iqSpec.onToggle = [](bool on, void* c) {
      auto* s = static_cast<RadioConfigScreen*>(c);
      s->staged_.invertIq = on;
      s->refreshUi();
    };
    iqSpec.ctx = this;
    iqRow_ = addListRow(rxCard, iqSpec, group);

    // Always-visible Save & Apply action at the bottom of the scroll list
    lv_obj_t* saveFooter = lv_obj_create(body);
    clearChrome(saveFooter);
    lv_obj_set_size(saveFooter, 300, 42);
    lv_obj_set_style_pad_top(saveFooter, 8, 0);
    lv_obj_set_flex_flow(saveFooter, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(saveFooter, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    bottomSaveBtn_ = lv_button_create(saveFooter);
    lv_obj_set_scrollable(bottomSaveBtn_, false);
    lv_obj_add_style(bottomSaveBtn_, Theme::primaryBtnStyle(), 0);
    lv_obj_add_style(bottomSaveBtn_, Theme::pressedStyle(), LV_STATE_PRESSED);
    lv_obj_set_size(bottomSaveBtn_, 300, 34);
    lv_obj_set_style_pad_all(bottomSaveBtn_, 0, 0);
    lv_obj_set_style_radius(bottomSaveBtn_, 17, 0);
    lv_obj_set_flex_flow(bottomSaveBtn_, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bottomSaveBtn_, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(bottomSaveBtn_, 6, 0);
    lv_obj_set_style_border_color(bottomSaveBtn_, lv_color_hex(colors::kWhite), LV_STATE_FOCUS_KEY);
    lv_obj_set_style_border_width(bottomSaveBtn_, 2, LV_STATE_FOCUS_KEY);
    lv_obj_add_event_cb(
        bottomSaveBtn_,
        [](lv_event_t* e) { onApply(lv_event_get_user_data(e)); },
        LV_EVENT_CLICKED, this);

    bottomSaveLbl_ = lv_label_create(bottomSaveBtn_);
    lv_label_set_text(bottomSaveLbl_, "Save & Apply to Radio");
    lv_obj_set_style_text_font(bottomSaveLbl_, Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(bottomSaveLbl_, lv_color_hex(colors::kOnPrimary), 0);
    lv_obj_set_event_bubble(bottomSaveLbl_, true);
    createKeycap(bottomSaveBtn_, "S");
    if (group != nullptr) {
      lv_group_add_obj(group, bottomSaveBtn_);
    }

    // Docked Revert / Save Bar (flex footer in root; shrinks body cleanly so rows are never covered)
    stagedBar_ = createStagedChangesBar(root, onRevert, onApply, this, nullptr);
    lv_obj_set_height(stagedBar_.root, 44);
    lv_obj_set_style_margin_top(stagedBar_.root, 3, 0);
    lv_obj_set_style_margin_bottom(stagedBar_.root, 4, 0);

    refreshUi();
  }

  bool onShortcutKey(char ch, ScreenManager& mgr) override {
    (void)mgr;
    if (ch == 's' || ch == 'S') {
      onApply(this);
      return true;
    }
    if ((ch == 'r' || ch == 'R') && core::countRadioConfigDiffs(staged_, applied_) > 0) {
      onRevert(this);
      return true;
    }
    return false;
  }

 private:
  void addDivider(lv_obj_t* card) {
    lv_obj_t* div = lv_obj_create(card);
    clearChrome(div);
    lv_obj_set_size(div, LV_PCT(100), 1);
    lv_obj_set_style_bg_color(div, lv_color_hex(colors::kDivider), 0);
    lv_obj_set_style_bg_opa(div, LV_OPA_COVER, 0);
  }

  lv_obj_t* createInlineRow(lv_obj_t* card, const char* title) {
    lv_obj_t* row = lv_obj_create(card);
    clearChrome(row);
    lv_obj_set_size(row, LV_PCT(100), 36);
    lv_obj_set_style_pad_left(row, 10, 0);
    lv_obj_set_style_pad_right(row, 8, 0);
    lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(row, 6, 0);

    lv_obj_t* lbl = lv_label_create(row);
    lv_label_set_text(lbl, title);
    lv_obj_set_style_text_font(lbl, Theme::fontBody13(), 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(colors::kTextPrimary), 0);
    return row;
  }

  lv_obj_t* createStepperPill(lv_obj_t* parent,
                              lv_obj_t** outValLbl,
                              lv_event_cb_t onDec,
                              lv_event_cb_t onInc,
                              void* ctx,
                              lv_group_t* group) {
    lv_obj_t* pill = lv_obj_create(parent);
    clearChrome(pill);
    lv_obj_set_size(pill, 100, 24);
    lv_obj_set_style_radius(pill, 12, 0);
    lv_obj_set_style_bg_color(pill, lv_color_hex(colors::kControlOff), 0);
    lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
    lv_obj_set_flex_flow(pill, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(pill, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    auto makeBtn = [&](const char* txt, lv_event_cb_t cb) {
      lv_obj_t* b = lv_button_create(pill);
      clearChrome(b);
      lv_obj_set_size(b, 26, 24);
      lv_obj_set_style_radius(b, 12, 0);
      lv_obj_add_style(b, Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
      lv_obj_add_style(b, Theme::pressedStyle(), LV_STATE_PRESSED);
      lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ctx);
      lv_obj_t* l = lv_label_create(b);
      lv_label_set_text(l, txt);
      lv_obj_set_style_text_font(l, Theme::fontBody13(), 0);
      lv_obj_set_style_text_color(l, lv_color_hex(colors::kTextPrimary), 0);
      lv_obj_center(l);
      if (group != nullptr) {
        lv_group_add_obj(group, b);
      }
    };

    makeBtn("−", onDec);

    *outValLbl = lv_label_create(pill);
    lv_obj_set_style_text_font(*outValLbl, Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(*outValLbl, lv_color_hex(colors::kOnContainer), 0);

    makeBtn("+", onInc);
    return pill;
  }

  void createFreqEditor(lv_obj_t* parent, lv_group_t* group) {
    lv_obj_t* wrap = lv_obj_create(parent);
    clearChrome(wrap);
    lv_obj_set_size(wrap, 146, 28);
    lv_obj_set_flex_flow(wrap, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(wrap, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(wrap, 4, 0);

    auto makeStepBtn = [&](const char* txt, lv_event_cb_t cb) {
      lv_obj_t* b = lv_button_create(wrap);
      clearChrome(b);
      lv_obj_set_size(b, 26, 26);
      lv_obj_set_style_radius(b, 13, 0);
      lv_obj_set_style_bg_color(b, lv_color_hex(colors::kControlOff), 0);
      lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
      lv_obj_add_style(b, Theme::rowFocusStyle(), LV_STATE_FOCUS_KEY);
      lv_obj_add_style(b, Theme::pressedStyle(), LV_STATE_PRESSED);
      lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, this);
      lv_obj_t* l = lv_label_create(b);
      lv_label_set_text(l, txt);
      lv_obj_set_style_text_font(l, Theme::fontBody13(), 0);
      lv_obj_set_style_text_color(l, lv_color_hex(colors::kTextPrimary), 0);
      lv_obj_center(l);
      if (group != nullptr) {
        lv_group_add_obj(group, b);
      }
    };

    makeStepBtn("−", onFreqDown);

    freqInput_ = lv_textarea_create(wrap);
    lv_textarea_set_one_line(freqInput_, true);
    lv_textarea_set_max_length(freqInput_, 8);
    lv_textarea_set_accepted_chars(freqInput_, "0123456789.");
    lv_obj_set_size(freqInput_, 86, 26);
    lv_obj_set_scroll_on_focus(freqInput_, true);
    lv_obj_set_style_radius(freqInput_, 8, 0);
    lv_obj_set_style_bg_color(freqInput_, lv_color_hex(colors::kControlOff), 0);
    lv_obj_set_style_bg_opa(freqInput_, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(freqInput_, lv_color_hex(colors::kFocusBg), LV_STATE_FOCUSED);
    lv_obj_set_style_bg_color(freqInput_, lv_color_hex(colors::kFocusBg), LV_STATE_FOCUS_KEY);
    lv_obj_set_style_border_color(freqInput_, lv_color_hex(colors::kControlBorder), 0);
    lv_obj_set_style_border_width(freqInput_, 1, 0);
    lv_obj_set_style_border_color(freqInput_, lv_color_hex(colors::kPrimary), LV_STATE_FOCUSED);
    lv_obj_set_style_border_width(freqInput_, 2, LV_STATE_FOCUSED);
    lv_obj_set_style_border_color(freqInput_, lv_color_hex(colors::kPrimary), LV_STATE_FOCUS_KEY);
    lv_obj_set_style_border_width(freqInput_, 2, LV_STATE_FOCUS_KEY);
    lv_obj_set_style_pad_top(freqInput_, 4, 0);
    lv_obj_set_style_pad_bottom(freqInput_, 4, 0);
    lv_obj_set_style_pad_left(freqInput_, 4, 0);
    lv_obj_set_style_pad_right(freqInput_, 4, 0);
    lv_obj_set_style_text_font(freqInput_, Theme::fontMono12(), 0);
    lv_obj_set_style_text_color(freqInput_, lv_color_hex(colors::kOnContainer), 0);
    lv_obj_set_style_text_align(freqInput_, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_border_color(freqInput_, lv_color_hex(colors::kPrimary), LV_PART_CURSOR);
    lv_obj_add_event_cb(freqInput_, onFreqInputPressed, LV_EVENT_PRESSED, this);
    lv_obj_add_event_cb(freqInput_, onFreqInputFocused, LV_EVENT_FOCUSED, this);
    lv_obj_add_event_cb(freqInput_, onFreqInputInsert, LV_EVENT_INSERT, this);
    lv_obj_add_event_cb(freqInput_, onFreqInputChanged, LV_EVENT_VALUE_CHANGED, this);
    lv_obj_add_event_cb(freqInput_, onFreqInputReady, LV_EVENT_READY, this);
    lv_obj_add_event_cb(freqInput_, onFreqInputDefocused, LV_EVENT_DEFOCUSED, this);
    if (group != nullptr) {
      lv_group_add_obj(group, freqInput_);
    }

    makeStepBtn("+", onFreqUp);
  }

  void syncFreqTextField() {
    if (freqInput_ == nullptr) {
      return;
    }
    char buf[16];
    snprintf(buf, sizeof(buf), "%lu.%03lu", static_cast<unsigned long>(staged_.freqKhz / 1000U),
             static_cast<unsigned long>(staged_.freqKhz % 1000U));
    updatingFreqText_ = true;
    lv_textarea_set_text(freqInput_, buf);
    lv_textarea_set_cursor_pos(freqInput_, LV_TEXTAREA_CURSOR_LAST);
    updatingFreqText_ = false;
    freqPristine_ = true;
  }

  void commitFreqInput(bool showToastOnError) {
    if (freqInput_ == nullptr) {
      return;
    }
    const char* txt = lv_textarea_get_text(freqInput_);
    uint32_t khz = 0;
    if (core::parseFrequencyKhz(txt, khz)) {
      bool switchedWide = false;
      if (!core::isFrequencyInRegion(staged_.region, khz)) {
        staged_.region = core::RegionId::Wideband;
        switchedWide = true;
      }
      staged_.freqKhz = khz;
      refreshUi(true);
      if (switchedWide && showToastOnError && mgr_ != nullptr) {
        mgr_->showToast("Region -> WIDE for custom freq", ToastTone::Info, 1800);
      }
    } else {
      if (showToastOnError && mgr_ != nullptr) {
        mgr_->showToast("Enter 150.000-960.000 MHz", ToastTone::Warn, 2000);
      }
      syncFreqTextField();
    }
  }

  void refreshUi(bool syncFreqText = true) {
    staged_ = core::sanitizeRadioConfig(staged_);
    staged_.preset = core::detectMatchingPreset(staged_);

    profileSeg_.setSelected(static_cast<size_t>(staged_.profile), false);
    stepSeg_.setSelected(freqStepIdx_, false);
    bwSeg_.setSelected(bwToIndex(staged_.bwHz), false);
    crSeg_.setSelected(staged_.crDenom - 5, false);
    rxModeSeg_.setSelected(staged_.powerSaveRx ? 1 : 0, false);
    txPowerSlider_.setValue(staged_.txPowerDbm, false);

    if (boostRow_.toggle != nullptr) boostRow_.toggle->setChecked(staged_.boostedRxGain, false);
    if (crcRow_.toggle != nullptr) crcRow_.toggle->setChecked(staged_.crcEnabled, false);
    if (iqRow_.toggle != nullptr) iqRow_.toggle->setChecked(staged_.invertIq, false);

    char buf[36];
    lv_label_set_text(presetRow_.valueLabel, core::presetInfo(staged_.preset).shortName);
    lv_label_set_text(regionRow_.valueLabel, core::regionInfo(staged_.region).label);

    if (syncFreqText) {
      syncFreqTextField();
    }

    snprintf(buf, sizeof(buf), "SF %u", staged_.sf);
    lv_label_set_text(sfValLbl_, buf);

    snprintf(buf, sizeof(buf), "%d dBm", static_cast<int>(staged_.txPowerDbm));
    lv_label_set_text(txPowerLbl_, buf);

    snprintf(buf, sizeof(buf), "%u symbols", staged_.preambleLen);
    lv_label_set_text(preambleRow_.valueLabel, buf);

    lv_label_set_text(syncRow_.valueLabel, core::syncWordLabel(staged_.syncWord));

    // Compute live vs staged Semtech SX1262 link budget
    const auto nowEst = core::computeLinkBudget(staged_.bwHz, staged_.sf, staged_.crDenom,
                                                staged_.txPowerDbm, staged_.preambleLen, 32,
                                                staged_.crcEnabled);
    const auto liveEst = core::computeLinkBudget(applied_.bwHz, applied_.sf, applied_.crDenom,
                                                 applied_.txPowerDbm, applied_.preambleLen, 32,
                                                 applied_.crcEnabled);

    lv_label_set_text(ldroRow_.valueLabel, nowEst.ldroRequired ? "Auto · On" : "Auto · Off");

    const uint8_t diffs = core::countRadioConfigDiffs(staged_, applied_);
    const bool dirty = (diffs > 0);

    auto updateStat = [&](int idx, const char* nowStr, const char* liveStr, bool changed,
                          bool better) {
      lv_label_set_text(statValLbl_[idx], nowStr);
      if (dirty && changed) {
        char wasBuf[28];
        snprintf(wasBuf, sizeof(wasBuf), "Live: %s", liveStr);
        lv_label_set_text(statWasLbl_[idx], wasBuf);
        lv_obj_set_style_text_color(statValLbl_[idx], lv_color_hex(better ? 0x8BE6F8U : colors::kTx),
                                    0);
      } else {
        lv_label_set_text(statWasLbl_[idx], "Live");
        lv_obj_set_style_text_color(statValLbl_[idx], lv_color_hex(colors::kTextPrimary), 0);
      }
    };

    char nowBps[20], liveBps[20];
    formatBps(nowEst.bitrateBps, nowBps, sizeof(nowBps));
    formatBps(liveEst.bitrateBps, liveBps, sizeof(liveBps));
    updateStat(0, nowBps, liveBps, std::fabs(nowEst.bitrateBps - liveEst.bitrateBps) > 1.0f,
               nowEst.bitrateBps > liveEst.bitrateBps);

    char nowMs[20], liveMs[20];
    formatMs(nowEst.airtimeMs, nowMs, sizeof(nowMs));
    formatMs(liveEst.airtimeMs, liveMs, sizeof(liveMs));
    updateStat(1, nowMs, liveMs, std::fabs(nowEst.airtimeMs - liveEst.airtimeMs) > 0.5f,
               nowEst.airtimeMs < liveEst.airtimeMs);

    char nowSens[20], liveSens[20];
    formatSignedDbm(nowEst.sensitivityDbm, nowSens, sizeof(nowSens));
    formatSignedDbm(liveEst.sensitivityDbm, liveSens, sizeof(liveSens));
    updateStat(2, nowSens, liveSens, std::fabs(nowEst.sensitivityDbm - liveEst.sensitivityDbm) > 0.05f,
               nowEst.sensitivityDbm < liveEst.sensitivityDbm);

    char nowBud[20], liveBud[20];
    formatDb(nowEst.linkBudgetDb, nowBud, sizeof(nowBud));
    formatDb(liveEst.linkBudgetDb, liveBud, sizeof(liveBud));
    updateStat(3, nowBud, liveBud, std::fabs(nowEst.linkBudgetDb - liveEst.linkBudgetDb) > 0.05f,
               nowEst.linkBudgetDb > liveEst.linkBudgetDb);

    if (dirty) {
      snprintf(buf, sizeof(buf), "%u change%s staged", diffs, diffs == 1 ? "" : "s");
      lv_label_set_text(stagedBar_.titleLabel, buf);
      lv_obj_set_hidden(stagedBar_.root, false);
      if (bottomSaveLbl_ != nullptr) {
        lv_label_set_text(bottomSaveLbl_, "Save & Apply Changes");
      }
      if (!stagedInGroup_ && group_ != nullptr) {
        lv_group_add_obj(group_, stagedBar_.revertBtn);
        lv_group_add_obj(group_, stagedBar_.applyBtn);
        stagedInGroup_ = true;
      }
    } else {
      if (stagedInGroup_) {
        lv_group_remove_obj(stagedBar_.revertBtn);
        lv_group_remove_obj(stagedBar_.applyBtn);
        stagedInGroup_ = false;
      }
      lv_obj_set_hidden(stagedBar_.root, true);
      if (bottomSaveLbl_ != nullptr) {
        lv_label_set_text(bottomSaveLbl_, "Saved · Re-apply to Radio");
      }
    }
  }

  static void onProfileSelect(int32_t idx, void* ctx) {
    auto* self = static_cast<RadioConfigScreen*>(ctx);
    const auto prof = static_cast<core::RadioProfile>(idx);
    self->staged_ = self->radio_.savedProfileConfig(prof);
    self->staged_.profile = prof;
    self->refreshUi();
  }

  static void onCyclePreset(void* ctx) {
    auto* self = static_cast<RadioConfigScreen*>(ctx);
    const auto next = nextPresetForProfile(self->staged_.profile, self->staged_.preset);
    core::applyPresetToConfig(self->staged_, next);
    self->refreshUi();
  }

  static uint32_t stepKhzForIndex(size_t idx) {
    static constexpr uint32_t kSteps[4] = {1U, 25U, 125U, 1000U};
    return kSteps[idx < 4 ? idx : 1];
  }

  static void onStepSelect(int32_t idx, void* ctx) {
    auto* self = static_cast<RadioConfigScreen*>(ctx);
    if (idx >= 0 && idx < 4) {
      self->freqStepIdx_ = static_cast<size_t>(idx);
    }
  }

  static void onFreqInputPressed(lv_event_t* e) {
    auto* self = static_cast<RadioConfigScreen*>(lv_event_get_user_data(e));
    if (self != nullptr && self->freqInput_ != nullptr) {
      lv_group_focus_obj(self->freqInput_);
    }
  }

  static void onFreqInputFocused(lv_event_t* e) {
    auto* self = static_cast<RadioConfigScreen*>(lv_event_get_user_data(e));
    if (self != nullptr && self->freqInput_ != nullptr) {
      self->freqPristine_ = true;
      lv_textarea_set_cursor_pos(self->freqInput_, LV_TEXTAREA_CURSOR_LAST);
    }
  }

  static void onFreqInputInsert(lv_event_t* e) {
    auto* self = static_cast<RadioConfigScreen*>(lv_event_get_user_data(e));
    if (self == nullptr || self->updatingFreqText_) {
      return;
    }
    const char* txt = static_cast<const char*>(lv_event_get_param(e));
    if (txt == nullptr || txt[0] == '\0') {
      return;
    }
    if (txt[0] == static_cast<char>(LV_KEY_DEL)) {
      self->freqPristine_ = false;
      return;
    }
    if ((txt[0] >= '0' && txt[0] <= '9') || txt[0] == '.') {
      if (self->freqPristine_) {
        self->freqPristine_ = false;
        self->updatingFreqText_ = true;
        lv_textarea_set_text(self->freqInput_, "");
        self->updatingFreqText_ = false;
      }
    }
  }

  static void onFreqInputChanged(lv_event_t* e) {
    auto* self = static_cast<RadioConfigScreen*>(lv_event_get_user_data(e));
    if (self == nullptr || self->updatingFreqText_) {
      return;
    }
    uint32_t khz = 0;
    if (core::parseFrequencyKhz(lv_textarea_get_text(self->freqInput_), khz)) {
      if (!core::isFrequencyInRegion(self->staged_.region, khz)) {
        self->staged_.region = core::RegionId::Wideband;
      }
      if (self->staged_.freqKhz != khz) {
        self->staged_.freqKhz = khz;
        self->refreshUi(false);
      }
    }
  }

  static void onFreqInputReady(lv_event_t* e) {
    auto* self = static_cast<RadioConfigScreen*>(lv_event_get_user_data(e));
    if (self != nullptr) {
      self->commitFreqInput(true);
    }
  }

  static void onFreqInputDefocused(lv_event_t* e) {
    auto* self = static_cast<RadioConfigScreen*>(lv_event_get_user_data(e));
    if (self != nullptr) {
      self->commitFreqInput(false);
    }
  }

  static void onCycleRegion(void* ctx) {
    auto* self = static_cast<RadioConfigScreen*>(ctx);
    const size_t nextIdx = (static_cast<size_t>(self->staged_.region) + 1U) % core::regionCount();
    self->staged_.region = static_cast<core::RegionId>(nextIdx);
    self->staged_.channelSlot = 0;
    if (!core::isFrequencyInRegion(self->staged_.region, self->staged_.freqKhz)) {
      const auto& p = core::presetInfo(self->staged_.preset);
      self->staged_.freqKhz = core::computeMeshtasticSlotFreqKhz(self->staged_.region,
                                                                 self->staged_.bwHz, 0,
                                                                 p.presetChannelName);
    }
    self->refreshUi();
  }

  static void onFreqDown(lv_event_t* e) {
    auto* self = static_cast<RadioConfigScreen*>(lv_event_get_user_data(e));
    const auto& r = core::regionInfo(self->staged_.region);
    const uint32_t step = stepKhzForIndex(self->freqStepIdx_);
    if (self->staged_.freqKhz >= r.freqStartKhz + step) {
      self->staged_.freqKhz -= step;
    } else {
      self->staged_.freqKhz = r.freqStartKhz;
    }
    self->refreshUi();
  }

  static void onFreqUp(lv_event_t* e) {
    auto* self = static_cast<RadioConfigScreen*>(lv_event_get_user_data(e));
    const auto& r = core::regionInfo(self->staged_.region);
    const uint32_t step = stepKhzForIndex(self->freqStepIdx_);
    if (self->staged_.freqKhz + step <= r.freqEndKhz) {
      self->staged_.freqKhz += step;
    } else {
      self->staged_.freqKhz = r.freqEndKhz;
    }
    self->refreshUi();
  }

  static void onBwSelect(int32_t idx, void* ctx) {
    auto* self = static_cast<RadioConfigScreen*>(ctx);
    self->staged_.bwHz = indexToBw(static_cast<size_t>(idx));
    self->refreshUi();
  }

  static void onSfDown(lv_event_t* e) {
    auto* self = static_cast<RadioConfigScreen*>(lv_event_get_user_data(e));
    if (self->staged_.sf > 5) {
      --self->staged_.sf;
      self->refreshUi();
    }
  }

  static void onSfUp(lv_event_t* e) {
    auto* self = static_cast<RadioConfigScreen*>(lv_event_get_user_data(e));
    if (self->staged_.sf < 12) {
      ++self->staged_.sf;
      self->refreshUi();
    }
  }

  static void onCrSelect(int32_t idx, void* ctx) {
    auto* self = static_cast<RadioConfigScreen*>(ctx);
    self->staged_.crDenom = static_cast<uint8_t>(5 + idx);
    self->refreshUi();
  }

  static void onTxPowerChange(int32_t val, void* ctx) {
    auto* self = static_cast<RadioConfigScreen*>(ctx);
    self->staged_.txPowerDbm = static_cast<int8_t>(val);
    self->refreshUi();
  }

  static void onCyclePreamble(void* ctx) {
    auto* self = static_cast<RadioConfigScreen*>(ctx);
    static constexpr uint16_t kPre[4] = {8, 12, 16, 32};
    for (int i = 0; i < 4; ++i) {
      if (self->staged_.preambleLen == kPre[i]) {
        self->staged_.preambleLen = kPre[(i + 1) % 4];
        self->refreshUi();
        return;
      }
    }
    self->staged_.preambleLen = 16;
    self->refreshUi();
  }

  static void onCycleSyncWord(void* ctx) {
    auto* self = static_cast<RadioConfigScreen*>(ctx);
    if (self->staged_.syncWord == 0x2B) {
      self->staged_.syncWord = 0x12;
    } else if (self->staged_.syncWord == 0x12) {
      self->staged_.syncWord = 0x34;
    } else {
      self->staged_.syncWord = 0x2B;
    }
    self->refreshUi();
  }

  static void onRxModeSelect(int32_t idx, void* ctx) {
    auto* self = static_cast<RadioConfigScreen*>(ctx);
    self->staged_.powerSaveRx = (idx == 1);
    self->refreshUi();
  }

  static void onRevert(void* ctx) {
    auto* self = static_cast<RadioConfigScreen*>(ctx);
    self->staged_ = self->applied_;
    self->refreshUi();
    self->mgr_->showToast("Staged changes reverted", ToastTone::Info);
  }

  static void onApply(void* ctx) {
    auto* self = static_cast<RadioConfigScreen*>(ctx);
    self->commitFreqInput(false);
    const core::Error err = self->radio_.applyConfig(self->staged_, true);
    if (err == core::Error::Ok) {
      self->applied_ = self->radio_.config();
      self->staged_ = self->applied_;
      self->mgr_->state().loraFreqKhz = self->applied_.freqKhz;
      self->mgr_->state().loraSf = self->applied_.sf;
      self->mgr_->state().loraProfile = static_cast<uint8_t>(self->applied_.profile);
      self->mgr_->refreshStatusBar();
      self->refreshUi();
      self->mgr_->showToast("Radio config applied & saved", ToastTone::Success);
    } else {
      self->mgr_->showToast("Failed to configure SX1262", ToastTone::Alert);
    }
  }

  RadioService& radio_;
  ScreenManager* mgr_ = nullptr;
  lv_group_t* group_ = nullptr;
  bool stagedInGroup_ = false;
  core::RadioConfig applied_{};
  core::RadioConfig staged_{};

  SegmentedControl viewSeg_{};
  SegmentedControl profileSeg_{};
  SegmentedControl stepSeg_{};
  SegmentedControl bwSeg_{};
  SegmentedControl crSeg_{};
  SegmentedControl rxModeSeg_{};
  ExpressiveSlider txPowerSlider_{};

  ListRowParts presetRow_{};
  ListRowParts regionRow_{};
  ListRowParts ldroRow_{};
  ListRowParts preambleRow_{};
  ListRowParts syncRow_{};
  ListRowParts boostRow_{};
  ListRowParts crcRow_{};
  ListRowParts iqRow_{};

  lv_obj_t* freqInput_ = nullptr;
  size_t freqStepIdx_ = 1;  // Default 25 kHz step
  bool freqPristine_ = true;
  bool updatingFreqText_ = false;
  lv_obj_t* sfValLbl_ = nullptr;
  lv_obj_t* txPowerLbl_ = nullptr;
  lv_obj_t* statValLbl_[4]{};
  lv_obj_t* statWasLbl_[4]{};
  lv_obj_t* bottomSaveBtn_ = nullptr;
  lv_obj_t* bottomSaveLbl_ = nullptr;
  StagedBarParts stagedBar_{};
};

}  // namespace

namespace detail {

ui::IScreen* createRadioConfigScreen(RadioService& radio) {
  return new RadioConfigScreen(radio);
}

}  // namespace detail

void registerRadioScreens(ui::ScreenManager& mgr, RadioService& radio) {
  gBoundRadio = &radio;
  mgr.registerScreen(core::ScreenId::Radio, []() -> ui::IScreen* {
    return detail::createRadioLiveScreen(*gBoundRadio);
  });
  mgr.registerScreen(core::ScreenId::RadioConfig, []() -> ui::IScreen* {
    return detail::createRadioConfigScreen(*gBoundRadio);
  });
  mgr.registerScreen(core::ScreenId::RadioConsole, []() -> ui::IScreen* {
    return detail::createRadioConsoleScreen(*gBoundRadio);
  });
}

}  // namespace lily::radio
#endif
