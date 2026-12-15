#include "lily/ui/lvgl_bridge.hpp"

#include <Arduino.h>
#include <cstring>
#include <esp_heap_caps.h>
#include "lily/bsp/pins.hpp"
#include "lily/ui/theme.hpp"

namespace lily::ui {

namespace {
constexpr uint16_t kBufLines = 20;
constexpr size_t kBufPixels = bsp::pins::kDisplayWidth * kBufLines;
constexpr size_t kBufBytes = kBufPixels * sizeof(uint16_t);
}  // namespace

core::Error LvglBridge::init(bsp::Bsp& bsp) {
  if (initialized_) {
    return core::Error::Ok;
  }
  bsp_ = &bsp;

  lv_init();
  Theme::init();

  drawBuf1_ = static_cast<uint16_t*>(heap_caps_malloc(kBufBytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
  drawBuf2_ = static_cast<uint16_t*>(heap_caps_malloc(kBufBytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
  if (drawBuf1_ == nullptr) {
    drawBuf1_ = static_cast<uint16_t*>(heap_caps_malloc(kBufBytes, MALLOC_CAP_SPIRAM));
  }
  if (drawBuf2_ == nullptr) {
    drawBuf2_ = static_cast<uint16_t*>(heap_caps_malloc(kBufBytes, MALLOC_CAP_SPIRAM));
  }
  if (drawBuf1_ == nullptr || drawBuf2_ == nullptr) {
    return core::Error::OutOfMemory;
  }

  display_ = lv_display_create(bsp::pins::kDisplayWidth, bsp::pins::kDisplayHeight);
  lv_display_set_user_data(display_, this);
  lv_display_set_color_format(display_, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(display_, drawBuf1_, drawBuf2_, kBufBytes, LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(display_, flushCb);

  pointerIndev_ = lv_indev_create();
  lv_indev_set_type(pointerIndev_, LV_INDEV_TYPE_POINTER);
  lv_indev_set_user_data(pointerIndev_, this);
  lv_indev_set_read_cb(pointerIndev_, pointerReadCb);

  keypadIndev_ = lv_indev_create();
  lv_indev_set_type(keypadIndev_, LV_INDEV_TYPE_KEYPAD);
  lv_indev_set_user_data(keypadIndev_, this);
  lv_indev_set_read_cb(keypadIndev_, keypadReadCb);

  lastTickMs_ = millis();
  lastDisplayTimeoutSec_ = bsp_->settings().displayTimeoutSec;
  displayTimer_.setTimeoutSec(lastDisplayTimeoutSec_);
  displayTimer_.onActivity(lastTickMs_);
  screenSleeping_ = false;
  sleepChangedAtMs_ = lastTickMs_;
  initialized_ = true;
  return core::Error::Ok;
}

void LvglBridge::setActiveGroup(lv_group_t* group) {
  activeGroup_ = group;
  if (keypadIndev_ != nullptr) {
    lv_indev_set_group(keypadIndev_, group);
  }
}

void LvglBridge::resetInputState() {
  kqHead_ = 0;
  kqTail_ = 0;
  kqCount_ = 0;
  sendReleaseNext_ = false;
  textProc_.resetContext();
  lastTextArea_ = nullptr;
  lv_indev_reset(nullptr, nullptr);
}

void LvglBridge::flushCb(lv_display_t* disp, const lv_area_t* area, uint8_t* pxMap) {
  auto* self = static_cast<LvglBridge*>(lv_display_get_user_data(disp));
  if (self != nullptr && self->bsp_ != nullptr) {
    const int32_t w = area->x2 - area->x1 + 1;
    const int32_t h = area->y2 - area->y1 + 1;
    const uint16_t* src = reinterpret_cast<const uint16_t*>(pxMap);
    if (self->mirrorEnabled_ && self->mirrorFb_ != nullptr && w > 0 && h > 0) {
      constexpr int32_t kW = bsp::pins::kDisplayWidth;
      constexpr int32_t kH = bsp::pins::kDisplayHeight;
      for (int32_t row = 0; row < h; ++row) {
        const int32_t dy = area->y1 + row;
        if (dy < 0 || dy >= kH) continue;
        const int32_t sx0 = area->x1 < 0 ? -area->x1 : 0;
        const int32_t dx0 = area->x1 + sx0;
        if (dx0 >= kW) continue;
        int32_t copyW = w - sx0;
        if (dx0 + copyW > kW) copyW = kW - dx0;
        if (copyW > 0) {
          std::memcpy(self->mirrorFb_ + static_cast<size_t>(dy) * kW + dx0,
                      src + static_cast<size_t>(row) * w + sx0,
                      static_cast<size_t>(copyW) * sizeof(uint16_t));
        }
      }
      if (lv_display_flush_is_last(disp)) {
        ++self->mirrorFrameSeq_;
      }
    }
    self->bsp_->display().flushRect(area->x1, area->y1, w, h, src, /*swapBytes=*/true);
  }
  lv_display_flush_ready(disp);
}

bool LvglBridge::setMirrorCaptureEnabled(bool enabled) {
  if (!initialized_) return false;
  if (enabled == mirrorEnabled_ && (!enabled || mirrorFb_ != nullptr)) {
    return mirrorEnabled_;
  }
  if (enabled) {
    if (mirrorFb_ == nullptr) {
      constexpr size_t kFbBytes =
          static_cast<size_t>(bsp::pins::kDisplayWidth) * bsp::pins::kDisplayHeight * sizeof(uint16_t);
      mirrorFb_ = static_cast<uint16_t*>(
          heap_caps_malloc(kFbBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
      if (mirrorFb_ == nullptr) {
        mirrorEnabled_ = false;
        return false;
      }
      std::memset(mirrorFb_, 0, kFbBytes);
    }
    mirrorEnabled_ = true;
    const uint32_t prevSeq = mirrorFrameSeq_;
    if (lv_screen_active() != nullptr) lv_obj_invalidate(lv_screen_active());
    if (lv_layer_top() != nullptr) lv_obj_invalidate(lv_layer_top());
    // Force an immediate full LVGL render pass right now (ignoring LV_DEF_REFR_PERIOD)
    // so mirrorFb_ is 100% populated before the very first frame is encoded — zero black flashes.
    if (display_ != nullptr) {
      lv_refr_now(display_);
    }
    if (mirrorFrameSeq_ == prevSeq) {
      ++mirrorFrameSeq_;
    }
    return true;
  }

  mirrorEnabled_ = false;
  remoteTouchActive_ = false;
  remotePendingRelease_ = false;
  if (mirrorFb_ != nullptr) {
    heap_caps_free(mirrorFb_);
    mirrorFb_ = nullptr;
  }
  return false;
}

void LvglBridge::injectRemoteTouch(int16_t x, int16_t y, bool pressed, uint32_t nowMs) {
  if (!initialized_) return;
  displayTimer_.onActivity(nowMs);
  if (x < 0) x = 0;
  if (x >= bsp::pins::kDisplayWidth) x = bsp::pins::kDisplayWidth - 1;
  if (y < 0) y = 0;
  if (y >= bsp::pins::kDisplayHeight) y = bsp::pins::kDisplayHeight - 1;

  const bool prevPressed = remoteTouchActive_ && remoteTouch_.pressed;
  remoteTouchAtMs_ = nowMs;
  remoteTapReleaseAtMs_ = 0;

  if (pressed) {
    remoteTouch_.x = x;
    remoteTouch_.y = y;
    remoteTouch_.pressed = true;
    remoteTouchActive_ = true;
    remotePressPolled_ = false;
    remotePendingRelease_ = false;
    handleTouchPullGesture(remoteTouch_, prevPressed);
  } else {
    remoteTouch_.x = x;
    remoteTouch_.y = y;
    if (remoteTouchActive_ && remoteTouch_.pressed && !remotePressPolled_) {
      // Ensure LVGL observes at least one PRESSED read before RELEASED
      remotePendingRelease_ = true;
    } else {
      remoteTouch_.pressed = false;
      // Keep remoteTouchActive_ = true until pointerReadCb delivers RELEASED at (x, y)
      remotePendingRelease_ = false;
      handleTouchPullGesture(remoteTouch_, prevPressed);
    }
  }
}

void LvglBridge::injectRemoteTap(int16_t x, int16_t y, uint32_t nowMs) {
  injectRemoteTouch(x, y, true, nowMs);
  remoteTapReleaseAtMs_ = nowMs + 45U;
}

void LvglBridge::injectRemoteKey(uint8_t ascii, uint32_t nowMs) {
  if (!initialized_ || ascii == 0) return;
  displayTimer_.onActivity(nowMs);
  dispatchRawKey(ascii, nowMs);
}

void LvglBridge::injectRemoteTrackball(core::TrackballAction action, uint8_t steps) {
  if (!initialized_) return;
  displayTimer_.onActivity(millis());
  dispatchTrackballAction(action, steps > 0 ? steps : 1);
}

void LvglBridge::injectStatusBarPullDown() {
  displayTimer_.onActivity(millis());
  if (interceptor_ != nullptr) {
    interceptor_->onStatusBarPullDown();
  }
}

void LvglBridge::noteUserActivity(uint32_t nowMs) {
  displayTimer_.onActivity(nowMs != 0 ? nowMs : millis());
}

void LvglBridge::sleepDisplay(uint32_t nowMs) {
  if (!initialized_ || bsp_ == nullptr || screenSleeping_) {
    return;
  }
  const uint32_t ts = (nowMs != 0) ? nowMs : millis();
  screenSleeping_ = true;
  sleepChangedAtMs_ = ts;
  kqHead_ = 0;
  kqTail_ = 0;
  kqCount_ = 0;
  sendReleaseNext_ = false;
  touchTrackingPull_ = false;
  pullFired_ = false;
  bsp_->keyboard().setForceOff(true, ts);
  bsp_->display().setSleep(true);
  Serial.println("[DISP] Display sleep ON (OS & radios running)");
}

void LvglBridge::wakeDisplay(uint32_t nowMs) {
  const uint32_t ts = (nowMs != 0) ? nowMs : millis();
  displayTimer_.onActivity(ts);
  if (!initialized_ || bsp_ == nullptr || !screenSleeping_) {
    return;
  }
  screenSleeping_ = false;
  sleepChangedAtMs_ = ts;
  bsp_->display().setSleep(false, /*restoreBacklight=*/false);
  if (lv_screen_active() != nullptr) {
    lv_obj_invalidate(lv_screen_active());
  }
  if (lv_layer_top() != nullptr) {
    lv_obj_invalidate(lv_layer_top());
  }
  if (display_ != nullptr) {
    lv_refr_now(display_);
  }
  bsp_->display().setBrightness(bsp_->settings().displayBrightnessPct);
  bsp_->keyboard().setForceOff(false, ts);
  Serial.println("[DISP] Display awake");
}

void LvglBridge::handleTouchPullGesture(const bsp::TouchPoint& pt, bool prevPressed) {
  if (pt.pressed && !prevPressed) {
    // Recessed T-Deck bezel: start tracking slightly below status bar too
    touchTrackingPull_ = (pt.y <= layout::kStatusBarH + 14);
    touchStartY_ = pt.y;
    pullFired_ = false;
  } else if (pt.pressed && touchTrackingPull_ && !pullFired_ && (pt.y - touchStartY_) >= 24) {
    pullFired_ = true;
    suppressTouchUntilRelease_ = true;
    if (pointerIndev_ != nullptr) {
      // Cancel the active press on StatusBar so lifting the finger after swiping down
      // does NOT emit LV_EVENT_CLICKED on StatusBar (which would immediately close Quick Controls).
      lv_indev_reset(pointerIndev_, nullptr);
    }
    if (interceptor_ != nullptr) {
      interceptor_->onStatusBarPullDown();
    }
  } else if (!pt.pressed) {
    touchTrackingPull_ = false;
    pullFired_ = false;
    suppressTouchUntilRelease_ = false;
  }
}

void LvglBridge::pointerReadCb(lv_indev_t* indev, lv_indev_data_t* data) {
  auto* self = static_cast<LvglBridge*>(lv_indev_get_user_data(indev));
  if (self == nullptr) {
    data->state = LV_INDEV_STATE_RELEASED;
    return;
  }
  if (self->suppressTouchUntilRelease_) {
    data->state = LV_INDEV_STATE_RELEASED;
    if (self->remoteTouchActive_) {
      self->remotePressPolled_ = true;
      if (!self->remoteTouch_.pressed) {
        self->remoteTouchActive_ = false;
      }
    }
    return;
  }
  if (self->remoteTouchActive_) {
    data->point.x = self->remoteTouch_.x;
    data->point.y = self->remoteTouch_.y;
    data->state = self->remoteTouch_.pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    if (self->remoteTouch_.pressed) {
      self->remotePressPolled_ = true;
    } else {
      // LVGL has observed RELEASED at the exact remote coordinates; hand back to physical touch.
      self->remoteTouchActive_ = false;
    }
    return;
  }
  data->point.x = self->lastTouch_.x;
  data->point.y = self->lastTouch_.y;
  data->state = self->lastTouch_.pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

void LvglBridge::keypadReadCb(lv_indev_t* indev, lv_indev_data_t* data) {
  auto* self = static_cast<LvglBridge*>(lv_indev_get_user_data(indev));
  if (self == nullptr) {
    data->state = LV_INDEV_STATE_RELEASED;
    return;
  }
  if (self->sendReleaseNext_) {
    data->key = self->lastKeySent_;
    data->state = LV_INDEV_STATE_RELEASED;
    self->sendReleaseNext_ = false;
    return;
  }
  uint32_t nextKey = 0;
  if (self->dequeueKey(nextKey)) {
    self->lastKeySent_ = nextKey;
    self->sendReleaseNext_ = true;
    data->key = nextKey;
    data->state = LV_INDEV_STATE_PRESSED;
  } else {
    data->key = self->lastKeySent_;
    data->state = LV_INDEV_STATE_RELEASED;
  }
}

void LvglBridge::enqueueKey(uint32_t lvKey) {
  if (kqCount_ >= kKeyQueueCap) {
    return;
  }
  keyQueue_[kqTail_] = lvKey;
  kqTail_ = (kqTail_ + 1) % kKeyQueueCap;
  ++kqCount_;
}

bool LvglBridge::dequeueKey(uint32_t& outKey) {
  if (kqCount_ == 0) {
    return false;
  }
  outKey = keyQueue_[kqHead_];
  kqHead_ = (kqHead_ + 1) % kKeyQueueCap;
  --kqCount_;
  return true;
}

bool LvglBridge::isTextAreaFocused() const {
  if (activeGroup_ == nullptr) {
    return false;
  }
  lv_obj_t* focused = lv_group_get_focused(activeGroup_);
  return focused != nullptr && lv_obj_check_type(focused, &lv_textarea_class);
}

void LvglBridge::dispatchTrackballAction(core::TrackballAction action, uint8_t steps) {
  bool consumed = false;
  if (interceptor_ != nullptr) {
    consumed = interceptor_->onTrackballAction(action, steps);
  }
  if (!consumed) {
    const bool editing = (activeGroup_ != nullptr && lv_group_get_editing(activeGroup_));
    lv_obj_t* focused = (activeGroup_ != nullptr) ? lv_group_get_focused(activeGroup_) : nullptr;
    const bool horizSlider = (focused != nullptr && lv_obj_get_user_flag(focused, 0U));
    const bool vertSlider = (focused != nullptr && lv_obj_get_user_flag(focused, 1U));
    switch (action) {
      case core::TrackballAction::Up:
        for (uint8_t i = 0; i < steps; ++i) {
          enqueueKey((editing || vertSlider) ? LV_KEY_UP : LV_KEY_PREV);
        }
        break;
      case core::TrackballAction::Down:
        for (uint8_t i = 0; i < steps; ++i) {
          enqueueKey((editing || vertSlider) ? LV_KEY_DOWN : LV_KEY_NEXT);
        }
        break;
      case core::TrackballAction::Left:
        for (uint8_t i = 0; i < steps; ++i) {
          enqueueKey((editing || horizSlider) ? LV_KEY_LEFT : LV_KEY_PREV);
        }
        break;
      case core::TrackballAction::Right:
        for (uint8_t i = 0; i < steps; ++i) {
          enqueueKey((editing || horizSlider) ? LV_KEY_RIGHT : LV_KEY_NEXT);
        }
        break;
      case core::TrackballAction::Click:
        enqueueKey(LV_KEY_ENTER);
        break;
      case core::TrackballAction::Hold:
        // Handled via interceptor; no default LVGL key
        break;
    }
  }
}

void LvglBridge::dispatchRawKey(uint8_t ch, uint32_t nowMs) {
  const bool inText = isTextAreaFocused();
  bool consumed = false;
  if (interceptor_ != nullptr) {
    consumed = interceptor_->onRawKey(ch, inText);
  }
  if (!consumed) {
    if (ch == '\r' || ch == '\n') {
      textProc_.resetContext();
      enqueueKey(LV_KEY_ENTER);
    } else if (ch == 0x1B) {
      enqueueKey(LV_KEY_ESC);
    } else if (inText && (ch == '\b' || ch == 0x7F || (ch >= 0x20 && ch <= 0x7E))) {
      lv_obj_t* focused =
          (activeGroup_ != nullptr) ? lv_group_get_focused(activeGroup_) : nullptr;
      if (focused != lastTextArea_) {
        textProc_.resetContext();
        lastTextArea_ = focused;
      }
      const bool atStart = (focused != nullptr && lv_textarea_get_cursor_pos(focused) == 0U);
      const auto& s = bsp_->settings();
      textProc_.configure(s.kbAutoCap, s.kbDoubleSpacePeriod);
      const auto act = textProc_.processChar(static_cast<char>(ch), nowMs, atStart);
      for (uint8_t b = 0; b < act.backspaces; ++b) {
        enqueueKey(LV_KEY_BACKSPACE);
      }
      for (uint8_t i = 0; i < act.count; ++i) {
        enqueueKey(static_cast<uint8_t>(act.chars[i]));
      }
    } else if (ch == '\b' || ch == 0x7F) {
      enqueueKey(LV_KEY_BACKSPACE);
    } else if (ch >= 0x20 && ch <= 0x7E) {
      enqueueKey(ch);
    }
  }
}

void LvglBridge::tick(uint32_t nowMs) {
  if (!initialized_ || bsp_ == nullptr) {
    return;
  }

  const uint32_t dt = nowMs - lastTickMs_;
  if (dt > 0) {
    lv_tick_inc(dt);
    lastTickMs_ = nowMs;
  }

  // 0. Sync configured auto-sleep timeout dynamically (reset idle window on change)
  const uint16_t cfgTimeout = bsp_->settings().displayTimeoutSec;
  if (cfgTimeout != lastDisplayTimeoutSec_) {
    lastDisplayTimeoutSec_ = cfgTimeout;
    displayTimer_.setTimeoutSec(cfgTimeout);
    displayTimer_.onActivity(nowMs);
  }

  constexpr int32_t kSleepDebounceMs = 350;
  const auto sleepDebounceElapsed = [&]() -> bool {
    return static_cast<int32_t>(nowMs - sleepChangedAtMs_) >= kSleepDebounceMs;
  };

  // 1. Poll GT911 Touch + manage remote virtual touch timeout/release
  const auto touchRes = bsp_->touch().poll();
  if (touchRes.ok()) {
    const auto pt = touchRes.value;
    const bool newlyPressed = pt.pressed && !lastTouch_.pressed;
    if (pt.pressed) {
      // Physical touch immediately overrides any active remote pointer
      remoteTouchActive_ = false;
      remotePendingRelease_ = false;
      remoteTapReleaseAtMs_ = 0;
    }
    if (screenSleeping_) {
      if (pt.pressed) {
        suppressTouchUntilRelease_ = true;
        if (newlyPressed && sleepDebounceElapsed()) {
          wakeDisplay(nowMs);
        }
      } else {
        suppressTouchUntilRelease_ = false;
      }
      lastTouch_ = pt;
    } else {
      if (pt.pressed) {
        displayTimer_.onActivity(nowMs);
      }
      if (!remoteTouchActive_) {
        handleTouchPullGesture(pt, lastTouch_.pressed);
      }
      lastTouch_ = pt;
    }
  }

  if (remoteTouchActive_ && remoteTouch_.pressed) {
    if (remotePendingRelease_ && remotePressPolled_) {
      remoteTouch_.pressed = false;
      remotePendingRelease_ = false;
      handleTouchPullGesture(remoteTouch_, true);
    } else if (remoteTapReleaseAtMs_ != 0 &&
               static_cast<int32_t>(nowMs - remoteTapReleaseAtMs_) >= 0 && remotePressPolled_) {
      remoteTapReleaseAtMs_ = 0;
      remoteTouch_.pressed = false;
      handleTouchPullGesture(remoteTouch_, true);
    } else if ((nowMs - remoteTouchAtMs_) >= 2500U) {
      // Safety auto-release if browser disconnects mid-drag
      remoteTouch_.pressed = false;
      remotePendingRelease_ = false;
      remoteTapReleaseAtMs_ = 0;
      handleTouchPullGesture(remoteTouch_, true);
    }
  }

  // 2. Poll Trackball (wakes sleeping display and consumes the wake gesture)
  const auto tb = bsp_->trackball().poll(nowMs);
  if (tb.hasEvent) {
    if (screenSleeping_) {
      if (sleepDebounceElapsed()) {
        wakeDisplay(nowMs);
      }
    } else {
      displayTimer_.onActivity(nowMs);
      dispatchTrackballAction(tb.action, tb.steps);
    }
  }

  // 3. Poll ESP32-C3 Keyboard (wakes sleeping display and consumes the wake key)
  const auto kbRes = bsp_->keyboard().pollChar(nowMs);
  if (kbRes.ok() && kbRes.value != 0) {
    if (screenSleeping_) {
      if (sleepDebounceElapsed()) {
        wakeDisplay(nowMs);
      }
    } else {
      displayTimer_.onActivity(nowMs);
      dispatchRawKey(kbRes.value, nowMs);
    }
  }
  bsp_->keyboard().updateBacklightTimer(nowMs);

  // 4. Auto-sleep display after inactivity timeout (paused while Web Console Mirror streams)
  if (!screenSleeping_ && !mirrorEnabled_ && !displayTimer_.isActive(nowMs)) {
    sleepDisplay(nowMs);
  }

  // 5. Pump LVGL rendering & timers
  lv_timer_handler();
}

}  // namespace lily::ui
