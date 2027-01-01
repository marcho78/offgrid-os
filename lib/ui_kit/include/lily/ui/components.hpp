#pragma once

#include <cstddef>
#include <cstdint>
#include <lvgl.h>
#include "lily/ui/icons.hpp"
#include "lily/ui/theme.hpp"

namespace lily::ui {

inline constexpr uint32_t kUserFlagHorizontalSlider = 0U;
inline constexpr uint32_t kUserFlagVerticalSlider = 1U;

using VoidCallback = void (*)(void* ctx);
using BoolCallback = void (*)(bool value, void* ctx);
using IntCallback = void (*)(int32_t value, void* ctx);

enum class LivePillMode : uint8_t {
  Hidden = 0,
  Rx,
  Tx,
  Message,
};

class StatusBar {
 public:
  void create(lv_obj_t* parent, VoidCallback onTap = nullptr, void* tapCtx = nullptr);
  void setTime(const char* hhmm);
  void setBattery(uint8_t percent, bool charging = false);
  void setSignalBars(uint8_t bars0to4);
  void setGpsState(bool enabled, bool hasFix);
  void setSilent(bool silent);
  void setAgentActive(bool active);
  void setLivePill(LivePillMode mode, const char* text);
  void applyTheme(bool wallpaperActive);
  lv_obj_t* root() const { return root_; }

 private:
  static void onClicked(lv_event_t* e);

  lv_obj_t* root_ = nullptr;
  lv_obj_t* timeLabel_ = nullptr;
  lv_obj_t* agentPill_ = nullptr;
  lv_obj_t* agentDot_ = nullptr;
  lv_obj_t* agentLabel_ = nullptr;
  lv_obj_t* pill_ = nullptr;
  lv_obj_t* pillDot_ = nullptr;
  lv_obj_t* pillLabel_ = nullptr;
  lv_obj_t* silentIcon_ = nullptr;
  lv_obj_t* sigBars_[4]{};
  lv_obj_t* gpsIcon_ = nullptr;
  lv_obj_t* batLabel_ = nullptr;
  lv_obj_t* batFill_ = nullptr;
  VoidCallback onTap_ = nullptr;
  void* tapCtx_ = nullptr;

  // Cached visual state to avoid redundant LVGL invalidations every 3s when idle
  char lastTime_[12]{};
  uint8_t lastBatPct_ = 0xFF;
  bool lastBatCharging_ = false;
  uint8_t lastSigBars_ = 0xFF;
  uint8_t lastGpsState_ = 0xFF;  // 0=off, 1=searching, 2=fix
  uint8_t lastSilentState_ = 0xFF;
  uint8_t lastAgentState_ = 0xFF;
  uint8_t lastPillMode_ = 0xFF;
  char lastPillText_[28]{};
};

struct AppHeaderParts {
  lv_obj_t* root = nullptr;
  lv_obj_t* backBtn = nullptr;
  lv_obj_t* titleLabel = nullptr;
  lv_obj_t* rightSlot = nullptr;
};

AppHeaderParts createAppHeader(lv_obj_t* parent,
                               const char* title,
                               bool largeTitle,
                               VoidCallback onBack,
                               void* backCtx,
                               lv_group_t* group = nullptr);

lv_obj_t* createSectionHeader(lv_obj_t* parent, const char* title);
lv_obj_t* createGroupedList(lv_obj_t* parent, int32_t widthPx = 300);

lv_obj_t* createIconWell(lv_obj_t* parent,
                         const lv_image_dsc_t* icon,
                         colors::IconHue hue,
                         int32_t sizePx = 22,
                         int32_t radiusPx = 6);

lv_obj_t* createKeycap(lv_obj_t* parent, const char* label);

class M3Switch {
 public:
  lv_obj_t* create(lv_obj_t* parent,
                   bool initialOn,
                   BoolCallback onChange = nullptr,
                   void* ctx = nullptr);
  void setChecked(bool on, bool notify = false);
  bool isChecked() const { return checked_; }
  void toggle(bool notify = true);
  lv_obj_t* root() const { return root_; }

 private:
  void syncVisuals();
  static void onEvent(lv_event_t* e);

  lv_obj_t* root_ = nullptr;
  lv_obj_t* thumb_ = nullptr;
  lv_obj_t* checkIcon_ = nullptr;
  bool checked_ = false;
  BoolCallback onChange_ = nullptr;
  void* ctx_ = nullptr;
};

enum class RowRightKind : uint8_t {
  None = 0,
  Chevron,
  ValueChevron,
  ValueOnly,
  Switch,
};

struct ListRowSpec {
  const char* title = "";
  const char* subtitle = nullptr;
  const char* value = nullptr;
  bool monoValue = false;
  const lv_image_dsc_t* icon = nullptr;
  colors::IconHue hue = colors::kHueSystem;
  RowRightKind rightKind = RowRightKind::Chevron;
  bool switchState = false;
  bool showTopDivider = true;
  VoidCallback onClick = nullptr;
  BoolCallback onToggle = nullptr;
  void* ctx = nullptr;
};

struct ListRowParts {
  lv_obj_t* row = nullptr;
  lv_obj_t* titleLabel = nullptr;
  lv_obj_t* subtitleLabel = nullptr;
  lv_obj_t* valueLabel = nullptr;
  M3Switch* toggle = nullptr;  // Owned by row user-data deletion hook when rightKind == Switch
};

ListRowParts addListRow(lv_obj_t* groupCard, const ListRowSpec& spec, lv_group_t* group = nullptr);

class ExpressiveSlider {
 public:
  // style: false = standard 10px bar with end-stop dot; true = Quick Controls 26px labelled bar
  lv_obj_t* create(lv_obj_t* parent,
                   int32_t minVal,
                   int32_t maxVal,
                   int32_t initialVal,
                   uint32_t fillColorHex,
                   bool quickPillStyle,
                   const lv_image_dsc_t* icon = nullptr,
                   const char* label = nullptr,
                   IntCallback onChange = nullptr,
                   void* ctx = nullptr,
                   lv_group_t* group = nullptr);

  void setValue(int32_t val, bool notify = false);
  int32_t value() const { return value_; }
  lv_obj_t* root() const { return root_; }

 private:
  void syncVisuals();
  void applyFromTouchX(int32_t localX);
  static void onEvent(lv_event_t* e);

  lv_obj_t* root_ = nullptr;
  lv_obj_t* fillBar_ = nullptr;
  lv_obj_t* handle_ = nullptr;
  lv_obj_t* trackBar_ = nullptr;
  lv_obj_t* pctLabel_ = nullptr;
  int32_t min_ = 0;
  int32_t max_ = 100;
  int32_t value_ = 50;
  bool quickPill_ = false;
  IntCallback onChange_ = nullptr;
  void* ctx_ = nullptr;
};

struct SegmentedOption {
  const char* label;
};

class SegmentedControl {
 public:
  lv_obj_t* create(lv_obj_t* parent,
                   const SegmentedOption* options,
                   size_t count,
                   size_t initialIndex,
                   bool showCheckOnActive,
                   IntCallback onSelect = nullptr,
                   void* ctx = nullptr,
                   lv_group_t* group = nullptr);

  void setSelected(size_t index, bool notify = false);
  size_t selected() const { return selected_; }
  lv_obj_t* root() const { return root_; }

 private:
  void syncVisuals();
  static void onSegmentClick(lv_event_t* e);

  static constexpr size_t kMaxOptions = 4;
  lv_obj_t* root_ = nullptr;
  lv_obj_t* btns_[kMaxOptions]{};
  lv_obj_t* labels_[kMaxOptions]{};
  lv_obj_t* checks_[kMaxOptions]{};
  size_t count_ = 0;
  size_t selected_ = 0;
  bool showCheck_ = false;
  IntCallback onSelect_ = nullptr;
  void* ctx_ = nullptr;
};

lv_obj_t* createFilterChip(lv_obj_t* parent,
                           const char* label,
                           bool selected,
                           VoidCallback onClick,
                           void* ctx,
                           lv_group_t* group = nullptr);

lv_obj_t* createActionPill(lv_obj_t* parent,
                           const lv_image_dsc_t* icon,
                           const char* label,
                           const char* keycapText,
                           uint32_t bgHex,
                           uint32_t fgHex,
                           VoidCallback onClick,
                           void* ctx,
                           lv_group_t* group = nullptr);

lv_obj_t* createFabButton(lv_obj_t* parent,
                          const lv_image_dsc_t* icon,
                          const char* keycapText,
                          VoidCallback onClick,
                          void* ctx,
                          lv_group_t* group = nullptr);

struct StagedBarParts {
  lv_obj_t* root = nullptr;
  lv_obj_t* titleLabel = nullptr;
  lv_obj_t* revertBtn = nullptr;
  lv_obj_t* applyBtn = nullptr;
};

StagedBarParts createStagedChangesBar(lv_obj_t* parent,
                                      VoidCallback onRevert,
                                      VoidCallback onApply,
                                      void* ctx,
                                      lv_group_t* group = nullptr);

class VerticalVolumePill {
 public:
  lv_obj_t* create(lv_obj_t* parent,
                   int32_t initialPct,
                   IntCallback onChange = nullptr,
                   void* ctx = nullptr,
                   lv_group_t* group = nullptr);

  void setValue(int32_t pct, bool notify = false);
  int32_t value() const { return value_; }
  lv_obj_t* root() const { return root_; }

 private:
  void syncVisuals();
  void applyFromTouchY(int32_t localY);
  static void onEvent(lv_event_t* e);

  lv_obj_t* root_ = nullptr;
  lv_obj_t* pctLabel_ = nullptr;
  lv_obj_t* fillBox_ = nullptr;
  int32_t value_ = 60;
  IntCallback onChange_ = nullptr;
  void* ctx_ = nullptr;
};

enum class ToastTone : uint8_t {
  Info = 0,
  Success,
  Warn,
  Alert,
};

class ToastBanner {
 public:
  void create(lv_obj_t* parent);
  void show(const char* text, ToastTone tone = ToastTone::Info, uint32_t durationMs = 2500);
  void hide();
  void tick();
  bool isVisible() const { return active_; }

 private:
  lv_obj_t* root_ = nullptr;
  lv_obj_t* dot_ = nullptr;
  lv_obj_t* label_ = nullptr;
  uint32_t hideAtMs_ = 0;
  bool active_ = false;
};

}  // namespace lily::ui
