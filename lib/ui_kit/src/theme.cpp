#include "lily/ui/theme.hpp"

namespace lily::ui {

namespace {

bool gInit = false;
lv_style_t gScreen;
lv_style_t gGroupCard;
lv_style_t gTile;
lv_style_t gTileFocus;
lv_style_t gRowFocus;
lv_style_t gPressed;
lv_style_t gKeycap;
lv_style_t gPrimaryBtn;
lv_style_t gContainerBtn;

}  // namespace

void Theme::init() {
  if (gInit) {
    return;
  }

  lv_style_init(&gScreen);
  lv_style_set_bg_color(&gScreen, lv_color_hex(colors::kGround));
  lv_style_set_bg_opa(&gScreen, LV_OPA_COVER);
  lv_style_set_text_color(&gScreen, lv_color_hex(colors::kTextPrimary));
  lv_style_set_text_font(&gScreen, fontBody13());
  lv_style_set_pad_all(&gScreen, 0);
  lv_style_set_border_width(&gScreen, 0);
  lv_style_set_radius(&gScreen, 0);

  lv_style_init(&gGroupCard);
  lv_style_set_bg_color(&gGroupCard, lv_color_hex(colors::kGroup));
  lv_style_set_bg_opa(&gGroupCard, LV_OPA_COVER);
  lv_style_set_radius(&gGroupCard, 12);
  lv_style_set_border_width(&gGroupCard, 0);
  lv_style_set_pad_all(&gGroupCard, 0);

  lv_style_init(&gTile);
  lv_style_set_bg_color(&gTile, lv_color_hex(colors::kTile));
  lv_style_set_bg_opa(&gTile, LV_OPA_COVER);
  lv_style_set_radius(&gTile, 16);
  lv_style_set_border_width(&gTile, 0);
  lv_style_set_pad_top(&gTile, 8);
  lv_style_set_pad_bottom(&gTile, 8);
  lv_style_set_pad_left(&gTile, 9);
  lv_style_set_pad_right(&gTile, 9);

  lv_style_init(&gTileFocus);
  lv_style_set_bg_color(&gTileFocus, lv_color_hex(colors::kFocusBg));
  lv_style_set_bg_opa(&gTileFocus, LV_OPA_COVER);
  lv_style_set_border_color(&gTileFocus, lv_color_hex(colors::kPrimary));
  lv_style_set_border_width(&gTileFocus, 2);
  lv_style_set_border_opa(&gTileFocus, LV_OPA_COVER);
  lv_style_set_outline_width(&gTileFocus, 0);

  lv_style_init(&gRowFocus);
  lv_style_set_bg_color(&gRowFocus, lv_color_hex(colors::kFocusBg));
  lv_style_set_bg_opa(&gRowFocus, LV_OPA_COVER);
  lv_style_set_radius(&gRowFocus, 10);
  lv_style_set_border_color(&gRowFocus, lv_color_hex(colors::kPrimary));
  lv_style_set_border_width(&gRowFocus, 2);
  lv_style_set_border_opa(&gRowFocus, LV_OPA_COVER);
  lv_style_set_outline_width(&gRowFocus, 0);

  lv_style_init(&gPressed);
  lv_style_set_bg_color(&gPressed, lv_color_hex(colors::kContainer));
  lv_style_set_bg_opa(&gPressed, LV_OPA_COVER);
  lv_style_set_text_color(&gPressed, lv_color_hex(colors::kOnContainer));

  lv_style_init(&gKeycap);
  lv_style_set_bg_color(&gKeycap, lv_color_hex(colors::kControlOff));
  lv_style_set_bg_opa(&gKeycap, LV_OPA_COVER);
  lv_style_set_radius(&gKeycap, 4);
  lv_style_set_border_color(&gKeycap, lv_color_hex(colors::kControlBorder));
  lv_style_set_border_width(&gKeycap, 1);
  lv_style_set_text_color(&gKeycap, lv_color_hex(colors::kTextPrimary));
  lv_style_set_text_font(&gKeycap, fontKeycap9());
  lv_style_set_pad_left(&gKeycap, 3);
  lv_style_set_pad_right(&gKeycap, 3);
  lv_style_set_pad_top(&gKeycap, 1);
  lv_style_set_pad_bottom(&gKeycap, 1);

  lv_style_init(&gPrimaryBtn);
  lv_style_set_bg_color(&gPrimaryBtn, lv_color_hex(colors::kPrimary));
  lv_style_set_bg_opa(&gPrimaryBtn, LV_OPA_COVER);
  lv_style_set_text_color(&gPrimaryBtn, lv_color_hex(colors::kOnPrimary));
  lv_style_set_text_font(&gPrimaryBtn, fontBody12());
  lv_style_set_radius(&gPrimaryBtn, LV_RADIUS_CIRCLE);
  lv_style_set_border_width(&gPrimaryBtn, 0);

  lv_style_init(&gContainerBtn);
  lv_style_set_bg_color(&gContainerBtn, lv_color_hex(colors::kContainer));
  lv_style_set_bg_opa(&gContainerBtn, LV_OPA_COVER);
  lv_style_set_text_color(&gContainerBtn, lv_color_hex(colors::kOnContainer));
  lv_style_set_text_font(&gContainerBtn, fontBody12());
  lv_style_set_radius(&gContainerBtn, LV_RADIUS_CIRCLE);
  lv_style_set_border_width(&gContainerBtn, 0);

  gInit = true;
}

bool Theme::initialized() { return gInit; }
const lv_style_t* Theme::screenStyle() { return &gScreen; }
const lv_style_t* Theme::groupCardStyle() { return &gGroupCard; }
const lv_style_t* Theme::tileStyle() { return &gTile; }
const lv_style_t* Theme::tileFocusStyle() { return &gTileFocus; }
const lv_style_t* Theme::rowFocusStyle() { return &gRowFocus; }
const lv_style_t* Theme::pressedStyle() { return &gPressed; }
const lv_style_t* Theme::keycapStyle() { return &gKeycap; }
const lv_style_t* Theme::primaryBtnStyle() { return &gPrimaryBtn; }
const lv_style_t* Theme::containerBtnStyle() { return &gContainerBtn; }

}  // namespace lily::ui
