#pragma once

#include <cstdint>
#include <lvgl.h>

namespace lily::ui {

// Slick Google-style animated boot screen hosted on lv_layer_top().
// Displays the custom Off Grid OS emblem, "Off Grid OS", "by Devsec AI",
// a smooth animated pill progress bar, and "@devsec_ai" footer, then
// cross-fades smoothly into the Home launcher and frees all LVGL objects.
class BootSplash {
 public:
  void start(uint32_t nowMs, uint32_t holdDurationMs = 2400U);
  void tick(uint32_t nowMs);
  void dismissEarly(uint32_t nowMs);
  bool isActive() const { return active_; }

 private:
  void beginFadeOut();
  void finishAndDestroy();

  static void animSetOpa(void* obj, int32_t v);
  static void animSetY(void* obj, int32_t v);
  static void animSetX(void* obj, int32_t v);
  static void onFadeOutDone(lv_anim_t* a);

  lv_obj_t* root_ = nullptr;
  lv_obj_t* barIndicator_ = nullptr;
  uint32_t startMs_ = 0;
  uint32_t holdDurationMs_ = 2400U;
  uint32_t colorPhase_ = 0;
  uint32_t lastColorStepMs_ = 0;
  bool active_ = false;
  bool fadingOut_ = false;
};

}  // namespace lily::ui
