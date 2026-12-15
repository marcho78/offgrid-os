#pragma once

#include <cstdint>
#include <lvgl.h>
#include "lily/core/input_processors.hpp"
#include "lily/core/screen_stack.hpp"
#include "lily/core/search_index.hpp"
#include "lily/ui/components.hpp"

namespace lily::ui {

class ScreenManager;

class QuickControlsOverlay {
 public:
  void create(lv_obj_t* topLayer, ScreenManager& mgr);
  void open();
  void close();
  bool isOpen() const { return open_; }
  void syncFromState();

  bool handleTrackball(core::TrackballAction action, uint8_t steps);
  bool handleKey(uint8_t ascii);
  lv_group_t* focusGroup() const { return group_; }

 private:
  struct PillWidget {
    lv_obj_t* btn = nullptr;
    lv_obj_t* iconCircle = nullptr;
    lv_obj_t* iconImg = nullptr;
    lv_obj_t* titleLbl = nullptr;
    lv_obj_t* subLbl = nullptr;
  };

  void stylePill(size_t idx, bool on, const char* subText);
  void toggleByIndex(size_t idx);
  void focusByIndex(int32_t idx);
  int32_t currentFocusIdx() const;

  static void onBackdropClick(lv_event_t* e);
  static void onSettingsClick(void* ctx);
  static void onNetSwitchClick(void* ctx);
  static void onAgentToggleClick(void* ctx);
  static void onSleepClick(void* ctx);
  static void onCloseClick(void* ctx);
  static void onPillClick(lv_event_t* e);
  static void onBrightnessChange(int32_t val, void* ctx);
  static void onVolumeChange(int32_t val, void* ctx);

  ScreenManager* mgr_ = nullptr;
  lv_obj_t* backdrop_ = nullptr;
  lv_obj_t* sheet_ = nullptr;
  lv_obj_t* timeLbl_ = nullptr;
  lv_obj_t* dateLbl_ = nullptr;
  lv_obj_t* batLbl_ = nullptr;
  lv_obj_t* netBtn_ = nullptr;
  lv_obj_t* netLbl_ = nullptr;
  lv_obj_t* agentBtn_ = nullptr;
  lv_obj_t* agentLbl_ = nullptr;
  lv_obj_t* settingsBtn_ = nullptr;
  lv_obj_t* sleepBtn_ = nullptr;
  lv_obj_t* closeHandleBtn_ = nullptr;
  PillWidget pills_[6]{};
  ExpressiveSlider brightnessSlider_{};
  ExpressiveSlider volumeSlider_{};
  lv_group_t* group_ = nullptr;
  lv_obj_t* focusOrder_[13]{};  // [0..5]=pills, [6]=brightness, [7]=volume, [8]=sleep, [9]=close, [10]=settings, [11]=netSwitch, [12]=agentBtn
  bool open_ = false;
  bool dirtySettings_ = false;
};

class UniversalSearchOverlay {
 public:
  void create(lv_obj_t* topLayer, ScreenManager& mgr);
  void open(char initialChar = '\0');
  void close();
  bool isOpen() const { return open_; }

  bool handleTrackball(core::TrackballAction action, uint8_t steps);
  bool handleKey(uint8_t ascii);
  lv_group_t* focusGroup() const { return group_; }

 private:
  static constexpr size_t kMaxVisibleResults = 5;

  void runSearch();
  void highlightSelection();
  void launchSelected();

  static void onTextChanged(lv_event_t* e);
  static void onResultClick(lv_event_t* e);
  static void onBackdropClick(lv_event_t* e);

  ScreenManager* mgr_ = nullptr;
  lv_obj_t* root_ = nullptr;
  lv_obj_t* textarea_ = nullptr;
  lv_obj_t* listCard_ = nullptr;
  lv_obj_t* emptyLbl_ = nullptr;
  lv_obj_t* resultRows_[kMaxVisibleResults]{};
  core::ScreenId matchedTargets_[kMaxVisibleResults]{};
  char matchedLuaSlugs_[kMaxVisibleResults][33]{};
  size_t matchCount_ = 0;
  size_t selectedIdx_ = 0;
  lv_group_t* group_ = nullptr;
  bool open_ = false;
};

class ShortcutSheetOverlay {
 public:
  void create(lv_obj_t* topLayer, ScreenManager& mgr);
  void open();
  void close();
  bool isOpen() const { return open_; }

  bool handleTrackball(core::TrackballAction action, uint8_t steps);
  bool handleKey(uint8_t ascii);
  lv_group_t* focusGroup() const { return group_; }

 private:
  static void onCloseEvent(lv_event_t* e);

  ScreenManager* mgr_ = nullptr;
  lv_obj_t* root_ = nullptr;
  lv_obj_t* scrollBody_ = nullptr;
  lv_group_t* group_ = nullptr;
  bool open_ = false;
};

}  // namespace lily::ui
