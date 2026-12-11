#pragma once

#include <cstdint>
#include <lvgl.h>
#include "lily/bsp/bsp.hpp"
#include "lily/core/input_processors.hpp"
#include "lily/core/result.hpp"

namespace lily::ui {

class IInputInterceptor {
 public:
  virtual ~IInputInterceptor() = default;
  // Return true if consumed globally (so it isn't forwarded to LVGL focused widget).
  virtual bool onRawKey(uint8_t ascii, bool focusedIsTextArea) = 0;
  // Return true if consumed globally (e.g., roll-up-at-top -> Quick Controls, Hold -> sheet).
  virtual bool onTrackballAction(core::TrackballAction action, uint8_t steps) = 0;
  // Triggered when user swipes down starting from the 20px top status bar.
  virtual void onStatusBarPullDown() = 0;
};

class LvglBridge {
 public:
  core::Error init(bsp::Bsp& bsp);
  void setInterceptor(IInputInterceptor* interceptor) { interceptor_ = interceptor; }
  void setActiveGroup(lv_group_t* group);
  lv_group_t* activeGroup() const { return activeGroup_; }
  void resetInputState();

  void tick(uint32_t nowMs);

 private:
  static void flushCb(lv_display_t* disp, const lv_area_t* area, uint8_t* pxMap);
  static void pointerReadCb(lv_indev_t* indev, lv_indev_data_t* data);
  static void keypadReadCb(lv_indev_t* indev, lv_indev_data_t* data);

  void enqueueKey(uint32_t lvKey);
  bool dequeueKey(uint32_t& outKey);
  bool isTextAreaFocused() const;

  bsp::Bsp* bsp_ = nullptr;
  IInputInterceptor* interceptor_ = nullptr;
  lv_display_t* display_ = nullptr;
  lv_indev_t* pointerIndev_ = nullptr;
  lv_indev_t* keypadIndev_ = nullptr;
  lv_group_t* activeGroup_ = nullptr;

  uint16_t* drawBuf1_ = nullptr;
  uint16_t* drawBuf2_ = nullptr;

  uint32_t lastTickMs_ = 0;
  bsp::TouchPoint lastTouch_{};
  bool touchTrackingPull_ = false;
  int16_t touchStartY_ = 0;
  bool pullFired_ = false;

  static constexpr size_t kKeyQueueCap = 16;
  uint32_t keyQueue_[kKeyQueueCap]{};
  size_t kqHead_ = 0;
  size_t kqTail_ = 0;
  size_t kqCount_ = 0;
  uint32_t lastKeySent_ = 0;
  bool sendReleaseNext_ = false;
  core::TextInputProcessor textProc_{};
  lv_obj_t* lastTextArea_ = nullptr;
  bool initialized_ = false;
};

}  // namespace lily::ui
