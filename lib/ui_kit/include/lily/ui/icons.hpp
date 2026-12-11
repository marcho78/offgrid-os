#pragma once

#include <lvgl.h>

#ifdef __cplusplus
extern "C" {
#endif

extern const lv_image_dsc_t lily_icon_messages;
extern const lv_image_dsc_t lily_icon_radio;
extern const lv_image_dsc_t lily_icon_gps;
extern const lv_image_dsc_t lily_icon_sound;
extern const lv_image_dsc_t lily_icon_keyboard;
extern const lv_image_dsc_t lily_icon_settings;
extern const lv_image_dsc_t lily_icon_apps;
extern const lv_image_dsc_t lily_icon_back;
extern const lv_image_dsc_t lily_icon_chevron;
extern const lv_image_dsc_t lily_icon_check;
extern const lv_image_dsc_t lily_icon_search;
extern const lv_image_dsc_t lily_icon_bluetooth;
extern const lv_image_dsc_t lily_icon_wifi;
extern const lv_image_dsc_t lily_icon_silent;
extern const lv_image_dsc_t lily_icon_listen_only;
extern const lv_image_dsc_t lily_icon_sun;
extern const lv_image_dsc_t lily_icon_nav_arrow;
extern const lv_image_dsc_t lily_icon_folder;
extern const lv_image_dsc_t lily_icon_note;
extern const lv_image_dsc_t lily_icon_battery;
extern const lv_image_dsc_t lily_icon_sd;
extern const lv_image_dsc_t lily_icon_info;
extern const lv_image_dsc_t lily_icon_edit;

#ifdef __cplusplus
}
#endif

namespace lily::ui {

inline lv_obj_t* createTintedIcon(lv_obj_t* parent, const lv_image_dsc_t* dsc, uint32_t rgbHex) {
  lv_obj_t* img = lv_image_create(parent);
  lv_image_set_src(img, dsc);
  lv_obj_set_style_image_recolor(img, lv_color_hex(rgbHex), 0);
  lv_obj_set_style_image_recolor_opa(img, LV_OPA_COVER, 0);
  return img;
}

}  // namespace lily::ui
