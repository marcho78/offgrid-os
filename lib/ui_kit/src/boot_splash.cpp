#include "lily/ui/boot_splash.hpp"

#include "lily/ui/logo.hpp"
#include "lily/ui/theme.hpp"

namespace lily::ui {

namespace {

void clearChrome(lv_obj_t* obj) {
  lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(obj, 0, 0);
  lv_obj_set_style_pad_all(obj, 0, 0);
  lv_obj_set_style_radius(obj, 0, 0);
  lv_obj_set_scrollable(obj, false);
}

}  // namespace

void BootSplash::animSetOpa(void* obj, int32_t v) {
  lv_obj_set_style_opa(static_cast<lv_obj_t*>(obj), static_cast<lv_opa_t>(v), 0);
}

void BootSplash::animSetY(void* obj, int32_t v) {
  lv_obj_set_y(static_cast<lv_obj_t*>(obj), v);
}

void BootSplash::animSetX(void* obj, int32_t v) {
  lv_obj_set_x(static_cast<lv_obj_t*>(obj), v);
}

void BootSplash::onFadeOutDone(lv_anim_t* a) {
  auto* self = static_cast<BootSplash*>(lv_anim_get_user_data(a));
  if (self != nullptr) {
    self->finishAndDestroy();
  }
}

void BootSplash::start(uint32_t nowMs, uint32_t holdDurationMs) {
  if (active_) {
    finishAndDestroy();
  }
  startMs_ = nowMs;
  holdDurationMs_ = holdDurationMs;
  lastColorStepMs_ = nowMs;
  colorPhase_ = 0;
  active_ = true;
  fadingOut_ = false;

  lv_obj_t* top = lv_layer_top();
  root_ = lv_obj_create(top);
  clearChrome(root_);
  lv_obj_set_size(root_, layout::kScreenW, layout::kScreenH);
  lv_obj_set_pos(root_, 0, 0);
  lv_obj_set_style_bg_color(root_, lv_color_hex(colors::kGround), 0);
  lv_obj_set_style_bg_opa(root_, LV_OPA_COVER, 0);
  lv_obj_set_style_opa(root_, LV_OPA_COVER, 0);
  lv_obj_set_clickable(root_, true);
  lv_obj_move_foreground(root_);

  // 1. Custom supersampled Off Grid OS emblem (60x60 ARGB8888)
  lv_obj_t* logoImg = lv_image_create(root_);
  lv_image_set_src(logoImg, &offgrid_logo_60);
  lv_obj_align(logoImg, LV_ALIGN_CENTER, 0, -44);
  lv_obj_set_style_opa(logoImg, LV_OPA_TRANSP, 0);

  lv_anim_t aLogoOpa;
  lv_anim_init(&aLogoOpa);
  lv_anim_set_var(&aLogoOpa, logoImg);
  lv_anim_set_exec_cb(&aLogoOpa, animSetOpa);
  lv_anim_set_values(&aLogoOpa, 0, 255);
  lv_anim_set_duration(&aLogoOpa, 480);
  lv_anim_set_delay(&aLogoOpa, 40);
  lv_anim_set_path_cb(&aLogoOpa, lv_anim_path_ease_out);
  lv_anim_start(&aLogoOpa);

  lv_anim_t aLogoY;
  lv_anim_init(&aLogoY);
  lv_anim_set_var(&aLogoY, logoImg);
  lv_anim_set_exec_cb(&aLogoY, animSetY);
  lv_anim_set_values(&aLogoY, -34, -44);
  lv_anim_set_duration(&aLogoY, 520);
  lv_anim_set_delay(&aLogoY, 40);
  lv_anim_set_path_cb(&aLogoY, lv_anim_path_ease_out);
  lv_anim_start(&aLogoY);

  // 2. "Off Grid OS" wordmark
  lv_obj_t* titleLbl = lv_label_create(root_);
  lv_label_set_text(titleLbl, "Off Grid OS");
  lv_obj_set_style_text_font(titleLbl, Theme::fontLargeTitle22(), 0);
  lv_obj_set_style_text_color(titleLbl, lv_color_hex(colors::kTextPrimary), 0);
  lv_obj_set_style_text_letter_space(titleLbl, 0, 0);
  lv_obj_align(titleLbl, LV_ALIGN_CENTER, 0, 10);
  lv_obj_set_style_opa(titleLbl, LV_OPA_TRANSP, 0);

  lv_anim_t aTitleOpa;
  lv_anim_init(&aTitleOpa);
  lv_anim_set_var(&aTitleOpa, titleLbl);
  lv_anim_set_exec_cb(&aTitleOpa, animSetOpa);
  lv_anim_set_values(&aTitleOpa, 0, 255);
  lv_anim_set_duration(&aTitleOpa, 440);
  lv_anim_set_delay(&aTitleOpa, 240);
  lv_anim_set_path_cb(&aTitleOpa, lv_anim_path_ease_out);
  lv_anim_start(&aTitleOpa);

  lv_anim_t aTitleY;
  lv_anim_init(&aTitleY);
  lv_anim_set_var(&aTitleY, titleLbl);
  lv_anim_set_exec_cb(&aTitleY, animSetY);
  lv_anim_set_values(&aTitleY, 18, 10);
  lv_anim_set_duration(&aTitleY, 460);
  lv_anim_set_delay(&aTitleY, 240);
  lv_anim_set_path_cb(&aTitleY, lv_anim_path_ease_out);
  lv_anim_start(&aTitleY);

  // 3. "by Devsec AI" subtle lockup underneath
  lv_obj_t* byLbl = lv_label_create(root_);
  lv_label_set_text(byLbl, "by Devsec AI");
  lv_obj_set_style_text_font(byLbl, Theme::fontSecondary11(), 0);
  lv_obj_set_style_text_color(byLbl, lv_color_hex(colors::kTextSecondary), 0);
  lv_obj_align(byLbl, LV_ALIGN_CENTER, 0, 31);
  lv_obj_set_style_opa(byLbl, LV_OPA_TRANSP, 0);

  lv_anim_t aByOpa;
  lv_anim_init(&aByOpa);
  lv_anim_set_var(&aByOpa, byLbl);
  lv_anim_set_exec_cb(&aByOpa, animSetOpa);
  lv_anim_set_values(&aByOpa, 0, 255);
  lv_anim_set_duration(&aByOpa, 420);
  lv_anim_set_delay(&aByOpa, 420);
  lv_anim_set_path_cb(&aByOpa, lv_anim_path_ease_out);
  lv_anim_start(&aByOpa);

  // 4. Google-style sleek animated indeterminate pill progress bar (116 x 3 px)
  constexpr int32_t kTrackW = 116;
  constexpr int32_t kIndW = 38;
  lv_obj_t* track = lv_obj_create(root_);
  clearChrome(track);
  lv_obj_set_size(track, kTrackW, 3);
  lv_obj_set_style_radius(track, 2, 0);
  lv_obj_set_style_bg_color(track, lv_color_hex(colors::kTile), 0);
  lv_obj_set_style_bg_opa(track, LV_OPA_COVER, 0);
  lv_obj_set_style_clip_corner(track, true, 0);
  lv_obj_align(track, LV_ALIGN_CENTER, 0, 58);
  lv_obj_set_style_opa(track, LV_OPA_TRANSP, 0);

  lv_anim_t aTrackOpa;
  lv_anim_init(&aTrackOpa);
  lv_anim_set_var(&aTrackOpa, track);
  lv_anim_set_exec_cb(&aTrackOpa, animSetOpa);
  lv_anim_set_values(&aTrackOpa, 0, 255);
  lv_anim_set_duration(&aTrackOpa, 320);
  lv_anim_set_delay(&aTrackOpa, 500);
  lv_anim_start(&aTrackOpa);

  barIndicator_ = lv_obj_create(track);
  clearChrome(barIndicator_);
  lv_obj_set_size(barIndicator_, kIndW, 3);
  lv_obj_set_pos(barIndicator_, -kIndW, 0);
  lv_obj_set_style_radius(barIndicator_, 2, 0);
  lv_obj_set_style_bg_color(barIndicator_, lv_color_hex(colors::kPrimary), 0);
  lv_obj_set_style_bg_opa(barIndicator_, LV_OPA_COVER, 0);

  lv_anim_t aBar;
  lv_anim_init(&aBar);
  lv_anim_set_var(&aBar, barIndicator_);
  lv_anim_set_exec_cb(&aBar, animSetX);
  lv_anim_set_values(&aBar, -kIndW, kTrackW);
  lv_anim_set_duration(&aBar, 920);
  lv_anim_set_delay(&aBar, 520);
  lv_anim_set_repeat_count(&aBar, LV_ANIM_REPEAT_INFINITE);
  lv_anim_set_path_cb(&aBar, lv_anim_path_ease_in_out);
  lv_anim_start(&aBar);

  // 5. Bottom Google-style creator footer: "X  @devsec_ai"
  lv_obj_t* foot = lv_obj_create(root_);
  clearChrome(foot);
  lv_obj_set_size(foot, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(foot, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(foot, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(foot, 5, 0);
  lv_obj_align(foot, LV_ALIGN_BOTTOM_MID, 0, -11);
  lv_obj_set_style_opa(foot, LV_OPA_TRANSP, 0);

  lv_obj_t* xPill = lv_obj_create(foot);
  clearChrome(xPill);
  lv_obj_set_size(xPill, 15, 15);
  lv_obj_set_style_radius(xPill, 4, 0);
  lv_obj_set_style_bg_color(xPill, lv_color_hex(colors::kTile), 0);
  lv_obj_set_style_bg_opa(xPill, LV_OPA_COVER, 0);

  lv_obj_t* xLbl = lv_label_create(xPill);
  lv_label_set_text(xLbl, "X");
  lv_obj_set_style_text_font(xLbl, Theme::fontKeycap9(), 0);
  lv_obj_set_style_text_color(xLbl, lv_color_hex(colors::kTextPrimary), 0);
  lv_obj_center(xLbl);

  lv_obj_t* handleLbl = lv_label_create(foot);
  lv_label_set_text(handleLbl, "@devsec_ai");
  lv_obj_set_style_text_font(handleLbl, Theme::fontLabel10(), 0);
  lv_obj_set_style_text_color(handleLbl, lv_color_hex(colors::kTextMuted), 0);

  lv_anim_t aFootOpa;
  lv_anim_init(&aFootOpa);
  lv_anim_set_var(&aFootOpa, foot);
  lv_anim_set_exec_cb(&aFootOpa, animSetOpa);
  lv_anim_set_values(&aFootOpa, 0, 255);
  lv_anim_set_duration(&aFootOpa, 400);
  lv_anim_set_delay(&aFootOpa, 600);
  lv_anim_start(&aFootOpa);
}

void BootSplash::tick(uint32_t nowMs) {
  if (!active_ || fadingOut_) return;

  // Cycle the Google-inspired bar tint subtly across Cyan -> Mint -> Amber -> Sky
  if (barIndicator_ != nullptr && (nowMs - lastColorStepMs_) >= 620U) {
    lastColorStepMs_ = nowMs;
    static constexpr uint32_t kBarColors[4] = {
        colors::kPrimary,  // Signal Cyan
        colors::kGpsFix,   // Mesh Mint
        colors::kTx,       // Beacon Amber
        0x4C9EFFU,         // Electric Sky
    };
    colorPhase_ = (colorPhase_ + 1U) % 4U;
    lv_obj_set_style_bg_color(barIndicator_, lv_color_hex(kBarColors[colorPhase_]), 0);
  }

  if ((nowMs - startMs_) >= holdDurationMs_) {
    beginFadeOut();
  }
}

void BootSplash::dismissEarly(uint32_t nowMs) {
  if (!active_ || fadingOut_) return;
  if ((nowMs - startMs_) >= 500U) {
    beginFadeOut();
  }
}

void BootSplash::beginFadeOut() {
  if (fadingOut_ || root_ == nullptr) return;
  fadingOut_ = true;

  lv_anim_t aOut;
  lv_anim_init(&aOut);
  lv_anim_set_var(&aOut, root_);
  lv_anim_set_user_data(&aOut, this);
  lv_anim_set_exec_cb(&aOut, animSetOpa);
  lv_anim_set_values(&aOut, 255, 0);
  lv_anim_set_duration(&aOut, 320);
  lv_anim_set_path_cb(&aOut, lv_anim_path_ease_in);
  lv_anim_set_completed_cb(&aOut, onFadeOutDone);
  lv_anim_start(&aOut);
}

void BootSplash::finishAndDestroy() {
  if (root_ != nullptr) {
    lv_anim_delete(barIndicator_, nullptr);
    lv_obj_delete(root_);
    root_ = nullptr;
    barIndicator_ = nullptr;
  }
  active_ = false;
  fadingOut_ = false;
}

}  // namespace lily::ui
