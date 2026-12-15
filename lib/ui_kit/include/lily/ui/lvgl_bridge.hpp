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

  // Live Screen Mirror (PSRAM 320x240 RGB565 shadow buffer; 0 B retained when disabled)
  bool setMirrorCaptureEnabled(bool enabled);
  bool isMirrorCaptureEnabled() const { return mirrorEnabled_ && mirrorFb_ != nullptr; }
  const uint16_t* mirrorFramebuffer() const { return mirrorFb_; }
  uint32_t mirrorFrameSeq() const { return mirrorFrameSeq_; }

  // Remote Web Console Mouse / Touch / Keyboard / Trackball input injection
  void injectRemoteTouch(int16_t x, int16_t y, bool pressed, uint32_t nowMs);
  void injectRemoteTap(int16_t x, int16_t y, uint32_t nowMs);
  void injectRemoteKey(uint8_t ascii, uint32_t nowMs);
  void injectRemoteTrackball(core::TrackballAction action, uint8_t steps = 1);
  void injectStatusBarPullDown();

  // Display sleep (LCD + backlight off while CPU, LoRa, Wi-Fi, BLE, MQTT & Agent keep running)
  void sleepDisplay(uint32_t nowMs = 0);
  void wakeDisplay(uint32_t nowMs = 0);
  void noteUserActivity(uint32_t nowMs = 0);
  bool isDisplaySleeping() const { return screenSleeping_; }

  void tick(uint32_t nowMs);

 private:
  static void flushCb(lv_display_t* disp, const lv_area_t* area, uint8_t* pxMap);
  static void pointerReadCb(lv_indev_t* indev, lv_indev_data_t* data);
  static void keypadReadCb(lv_indev_t* indev, lv_indev_data_t* data);

  void dispatchTrackballAction(core::TrackballAction action, uint8_t steps);
  void dispatchRawKey(uint8_t ch, uint32_t nowMs);
  void handleTouchPullGesture(const bsp::TouchPoint& pt, bool prevPressed);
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
  bool suppressTouchUntilRelease_ = false;

  static constexpr size_t kKeyQueueCap = 48;
  uint32_t keyQueue_[kKeyQueueCap]{};
  size_t kqHead_ = 0;
  size_t kqTail_ = 0;
  size_t kqCount_ = 0;
  uint32_t lastKeySent_ = 0;
  bool sendReleaseNext_ = false;
  core::TextInputProcessor textProc_{};
  lv_obj_t* lastTextArea_ = nullptr;

  // Screen Mirror shadow framebuffer (allocated in PSRAM only while enabled)
  uint16_t* mirrorFb_ = nullptr;
  bool mirrorEnabled_ = false;
  uint32_t mirrorFrameSeq_ = 0;

  // Remote mouse/touch state
  bool remoteTouchActive_ = false;
  bool remotePressPolled_ = false;
  bool remotePendingRelease_ = false;
  bsp::TouchPoint remoteTouch_{};
  uint32_t remoteTouchAtMs_ = 0;
  uint32_t remoteTapReleaseAtMs_ = 0;

  // Display auto-sleep state
  core::BacklightTimer displayTimer_{};
  uint16_t lastDisplayTimeoutSec_ = 30;
  uint32_t sleepChangedAtMs_ = 0;
  bool screenSleeping_ = false;

  bool initialized_ = false;
};

}  // namespace lily::ui
