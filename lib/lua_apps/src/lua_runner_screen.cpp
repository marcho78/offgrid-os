#include "lily/lua/lua_screens.hpp"

#include <Arduino.h>
#include <cstdio>
#include <cstring>
#include "lily/ui/components.hpp"
#include "lily/ui/icons.hpp"
#include "lily/ui/theme.hpp"

namespace lily::lua {

namespace {

void clearChrome(lv_obj_t* obj) {
  lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(obj, 0, 0);
  lv_obj_set_style_pad_all(obj, 0, 0);
  lv_obj_set_style_radius(obj, 0, 0);
  lv_obj_set_scrollable(obj, false);
}

class LuaAppRunnerScreen final : public ui::IScreen, public ILuaUiHost {
 public:
  LuaAppRunnerScreen(LuaAppManager& appMgr, LuaRuntime& runtime)
      : appMgr_(appMgr), runtime_(runtime) {}

  core::ScreenId id() const override { return core::ScreenId::LuaAppRunner; }
  const char* title() const override { return titleBuf_; }

  void onCreate(lv_obj_t* root, lv_group_t* group, ui::ScreenManager& mgr) override {
    root_ = root;
    group_ = group;
    mgr_ = &mgr;
    lv_obj_set_flex_flow(root_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(root_, 0, 0);

    launchActiveApp();
  }

  void onDestroy() override {
    runtime_.stopApp();
    pendingCount_ = 0;
    widgetCount_ = 0;
    sliderCount_ = 0;
    root_ = nullptr;
    group_ = nullptr;
  }

  void onTick(uint32_t nowMs, ui::ScreenManager& mgr) override {
    (void)mgr;
    if (crashVisible_) return;

    // Drain any queued LVGL widget events OUTSIDE LVGL's own click handler stack!
    drainPendingEvents();

    if (runtime_.exitRequested()) {
      mgr_->pop();
      return;
    }
    if (runtime_.hasFault()) {
      showCrashDialog();
      return;
    }

    if (runtime_.isRunning()) {
      runtime_.tick(nowMs);
      if (runtime_.exitRequested()) {
        mgr_->pop();
        return;
      }
      if (runtime_.hasFault()) {
        showCrashDialog();
        return;
      }
    }
  }

  bool onCaptureRawKey(uint8_t ascii, ui::ScreenManager& mgr) override {
    if (crashVisible_) {
      if (ascii == 'r' || ascii == 'R') {
        launchActiveApp();
        return true;
      }
      if (ascii == 0x1B) {
        mgr.pop();
        return true;
      }
      return false;
    }

    if (runtime_.isCanvasMode()) {
      // OS-reserved exit: double-Esc within 600ms ALWAYS exits fullscreen canvas!
      if (ascii == 0x1B) {
        const uint32_t now = millis();
        if (lastEscMs_ != 0 && (now - lastEscMs_) <= 600U) {
          lastEscMs_ = 0;
          mgr.pop();
          return true;
        }
        lastEscMs_ = now;
        mgr.showToast("Esc again or hold ball to exit", ui::ToastTone::Info, 1400);
        runtime_.dispatchKey(ascii);
        if (runtime_.hasFault()) showCrashDialog();
        return true;
      }
      runtime_.dispatchKey(ascii);
      if (runtime_.exitRequested()) {
        mgr.pop();
      } else if (runtime_.hasFault()) {
        showCrashDialog();
      }
      return true;
    }

    // Native UI mode: let LVGL handle typing when a textarea is focused
    lv_obj_t* focused = (group_ != nullptr) ? lv_group_get_focused(group_) : nullptr;
    const bool isTextarea = (focused != nullptr && lv_obj_check_type(focused, &lv_textarea_class));
    if (isTextarea) {
      if (ascii == '\r' || ascii == '\n') {
        // Trigger submit event for focused input widget
        const int32_t wid = findWidgetIdForObj(focused);
        if (wid > 0) {
          const char* txt = lv_textarea_get_text(focused);
          enqueueTextEvent(wid, txt != nullptr ? txt : "");
        }
        return true;
      }
      return false;  // Let LVGL textarea receive printable characters & backspace
    }

    if (ascii == 0x1B) {
      mgr.pop();
      return true;
    }

    // Forward printable / special keys to optional on_key() in Native UI mode
    runtime_.dispatchKey(ascii);
    if (runtime_.exitRequested()) {
      mgr.pop();
    } else if (runtime_.hasFault()) {
      showCrashDialog();
    }
    return false;
  }

  bool onTrackball(core::TrackballAction action, uint8_t steps, ui::ScreenManager& mgr) override {
    if (crashVisible_) return false;

    if (runtime_.isCanvasMode()) {
      // OS-reserved escape hatch: Long-press Trackball ALWAYS exits fullscreen canvas!
      if (action == core::TrackballAction::Hold) {
        mgr.pop();
        return true;
      }
      runtime_.dispatchTrackball(action, steps);
      if (runtime_.exitRequested()) {
        mgr.pop();
      } else if (runtime_.hasFault()) {
        showCrashDialog();
      }
      return true;  // Consume trackball in canvas mode
    }

    // Native UI mode: observe trackball optionally while keeping LVGL focus nav working
    return false;
  }

  // ==================== ILuaUiHost ====================

  void luaUiSetTitle(const char* title) override {
    if (title == nullptr) return;
    snprintf(titleBuf_, sizeof(titleBuf_), "%s", title);
    if (headerTitleLbl_ != nullptr) {
      lv_label_set_text(headerTitleLbl_, titleBuf_);
    }
  }

  void luaUiClear() override {
    if (uiBody_ == nullptr || group_ == nullptr) return;
    // Preserve header Back button focus entry while clearing all dynamic app widgets
    lv_group_remove_all_objs(group_);
    if (headerBackBtn_ != nullptr) {
      lv_group_add_obj(group_, headerBackBtn_);
    }
    lv_obj_clean(uiBody_);
    currentCard_ = nullptr;
    cardHasRow_ = false;
    widgetCount_ = 0;
    sliderCount_ = 0;
    pendingCount_ = 0;
  }

  int32_t luaUiAddSection(const char* title) override {
    if (uiBody_ == nullptr) return 0;
    currentCard_ = nullptr;
    cardHasRow_ = false;
    lv_obj_t* lbl = ui::createSectionHeader(uiBody_, title != nullptr ? title : "");
    return registerWidget(WidgetKind::Label, lbl, nullptr);
  }

  int32_t luaUiBeginCard() override {
    if (uiBody_ == nullptr) return 0;
    currentCard_ = ui::createGroupedList(uiBody_);
    cardHasRow_ = false;
    return registerWidget(WidgetKind::Container, currentCard_, nullptr);
  }

  void luaUiEndCard() override {
    currentCard_ = nullptr;
    cardHasRow_ = false;
  }

  int32_t luaUiAddLabel(const char* text,
                        const char* style,
                        uint32_t colorHex,
                        bool hasColor) override {
    if (uiBody_ == nullptr) return 0;
    lv_obj_t* parent = (currentCard_ != nullptr) ? currentCard_ : uiBody_;
    lv_obj_t* lbl = lv_label_create(parent);
    lv_label_set_text(lbl, text != nullptr ? text : "");
    lv_label_set_long_mode(lbl, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(lbl, currentCard_ != nullptr ? 280 : 300);

    const lv_font_t* font = ui::Theme::fontBody12();
    uint32_t col = ui::colors::kTextPrimary;
    if (style != nullptr) {
      if (std::strcmp(style, "hero") == 0) {
        font = ui::Theme::fontReadout30();
      } else if (std::strcmp(style, "mono") == 0) {
        font = ui::Theme::fontMono12();
      } else if (std::strcmp(style, "muted") == 0) {
        font = ui::Theme::fontSecondary11();
        col = ui::colors::kTextSecondary;
      } else if (std::strcmp(style, "title") == 0) {
        font = ui::Theme::fontTitle15();
      }
    }
    if (hasColor) col = colorHex;
    lv_obj_set_style_text_font(lbl, font, 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(col), 0);
    if (currentCard_ != nullptr) {
      lv_obj_set_style_pad_left(lbl, 10, 0);
      lv_obj_set_style_pad_right(lbl, 10, 0);
      lv_obj_set_style_pad_top(lbl, 6, 0);
      lv_obj_set_style_pad_bottom(lbl, 6, 0);
    }
    return registerWidget(WidgetKind::Label, lbl, lbl);
  }

  int32_t luaUiAddRow(const char* title,
                      const char* subtitle,
                      const char* value,
                      core::lua::LuaAppIcon icon,
                      bool hasIcon,
                      bool clickable) override {
    if (uiBody_ == nullptr) return 0;
    if (currentCard_ == nullptr) {
      currentCard_ = ui::createGroupedList(uiBody_);
      cardHasRow_ = false;
    }
    ui::ListRowSpec spec{};
    spec.title = title != nullptr ? title : "";
    spec.subtitle = subtitle;
    spec.value = value;
    spec.icon = hasIcon ? LuaAppManager::iconForApp(icon) : nullptr;
    spec.hue = LuaAppManager::hueForApp(icon);
    if (clickable) {
      spec.rightKind =
          (value != nullptr) ? ui::RowRightKind::ValueChevron : ui::RowRightKind::Chevron;
    } else {
      spec.rightKind =
          (value != nullptr) ? ui::RowRightKind::ValueOnly : ui::RowRightKind::None;
    }
    spec.showTopDivider = cardHasRow_;
    auto parts = ui::addListRow(currentCard_, spec, clickable ? group_ : nullptr);
    cardHasRow_ = true;

    const int32_t id =
        registerWidget(WidgetKind::Row, parts.row,
                       parts.valueLabel != nullptr ? parts.valueLabel : parts.titleLabel);
    if (clickable && id > 0 && parts.row != nullptr) {
      lv_obj_set_user_data(parts.row, reinterpret_cast<void*>(static_cast<intptr_t>(id)));
      lv_obj_add_event_cb(parts.row, onWidgetClicked, LV_EVENT_CLICKED, this);
    }
    return id;
  }

  int32_t luaUiAddButton(const char* label, const char* style) override {
    if (uiBody_ == nullptr) return 0;
    uint32_t bg = ui::colors::kPrimary;
    uint32_t fg = ui::colors::kOnPrimary;
    if (style != nullptr) {
      if (std::strcmp(style, "tonal") == 0) {
        bg = ui::colors::kTile;
        fg = ui::colors::kTextPrimary;
      } else if (std::strcmp(style, "danger") == 0) {
        bg = ui::colors::kAlert;
        fg = 0xFFFFFFU;
      }
    }
    lv_obj_t* parent = (currentCard_ != nullptr) ? currentCard_ : uiBody_;
    lv_obj_t* btn = ui::createActionPill(parent, nullptr, label != nullptr ? label : "OK", nullptr,
                                         bg, fg, nullptr, nullptr, group_);
    if (currentCard_ != nullptr) {
      lv_obj_set_style_margin_left(btn, 10, 0);
      lv_obj_set_style_margin_top(btn, 6, 0);
      lv_obj_set_style_margin_bottom(btn, 6, 0);
    }
    const int32_t id = registerWidget(WidgetKind::Button, btn, lv_obj_get_child(btn, 0));
    if (id > 0 && btn != nullptr) {
      lv_obj_set_user_data(btn, reinterpret_cast<void*>(static_cast<intptr_t>(id)));
      lv_obj_add_event_cb(btn, onWidgetClicked, LV_EVENT_CLICKED, this);
    }
    return id;
  }

  int32_t luaUiAddToggle(const char* title, bool initial) override {
    if (uiBody_ == nullptr) return 0;
    if (currentCard_ == nullptr) {
      currentCard_ = ui::createGroupedList(uiBody_);
      cardHasRow_ = false;
    }
    const int32_t nextId = static_cast<int32_t>(widgetCount_ + 1);
    if (nextId > static_cast<int32_t>(LuaRuntime::kMaxWidgets)) return 0;

    ui::ListRowSpec spec{};
    spec.title = title != nullptr ? title : "";
    spec.rightKind = ui::RowRightKind::Switch;
    spec.switchState = initial;
    spec.showTopDivider = cardHasRow_;
    spec.onToggle = onSwitchToggled;
    spec.ctx = &toggleCtxs_[nextId];

    toggleCtxs_[nextId].self = this;
    toggleCtxs_[nextId].widgetId = nextId;

    auto parts = ui::addListRow(currentCard_, spec, group_);
    cardHasRow_ = true;
    return registerWidget(WidgetKind::Toggle, parts.row, parts.titleLabel, parts.toggle);
  }

  int32_t luaUiAddSlider(const char* title,
                         int32_t minVal,
                         int32_t maxVal,
                         int32_t initialVal) override {
    if (uiBody_ == nullptr || sliderCount_ >= kMaxSliders) return 0;
    if (maxVal <= minVal) maxVal = minVal + 1;
    const int32_t nextId = static_cast<int32_t>(widgetCount_ + 1);
    if (nextId > static_cast<int32_t>(LuaRuntime::kMaxWidgets)) return 0;

    const size_t sIdx = sliderCount_++;
    sliderCtxs_[sIdx].self = this;
    sliderCtxs_[sIdx].widgetId = nextId;

    lv_obj_t* parent = (currentCard_ != nullptr) ? currentCard_ : uiBody_;
    lv_obj_t* sObj = sliders_[sIdx].create(parent, minVal, maxVal, initialVal, ui::colors::kPrimary,
                                           true, nullptr, title != nullptr ? title : "Value",
                                           onSliderChanged, &sliderCtxs_[sIdx], group_);
    if (currentCard_ != nullptr && sObj != nullptr) {
      lv_obj_set_width(sObj, 280);
      lv_obj_set_style_margin_left(sObj, 10, 0);
      lv_obj_set_style_margin_top(sObj, 4, 0);
      lv_obj_set_style_margin_bottom(sObj, 4, 0);
    }
    return registerWidget(WidgetKind::Slider, sObj, nullptr, nullptr, static_cast<int8_t>(sIdx));
  }

  int32_t luaUiAddInput(const char* placeholder, const char* initial) override {
    if (uiBody_ == nullptr) return 0;
    lv_obj_t* parent = (currentCard_ != nullptr) ? currentCard_ : uiBody_;
    lv_obj_t* ta = lv_textarea_create(parent);
    lv_textarea_set_one_line(ta, true);
    lv_textarea_set_placeholder_text(ta, placeholder != nullptr ? placeholder : "");
    if (initial != nullptr && initial[0] != '\0') {
      lv_textarea_set_text(ta, initial);
    }
    lv_obj_set_size(ta, currentCard_ != nullptr ? 280 : 300, 32);
    lv_obj_set_style_radius(ta, 10, 0);
    lv_obj_set_style_bg_color(ta, lv_color_hex(ui::colors::kTile), 0);
    lv_obj_set_style_bg_opa(ta, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(ta, 1, 0);
    lv_obj_set_style_border_color(ta, lv_color_hex(ui::colors::kDivider), 0);
    lv_obj_set_style_border_color(ta, lv_color_hex(ui::colors::kPrimary), LV_STATE_FOCUS_KEY);
    lv_obj_set_style_text_font(ta, ui::Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(ta, lv_color_hex(ui::colors::kTextPrimary), 0);
    lv_obj_set_style_text_color(ta, lv_color_hex(ui::colors::kTextMuted),
                                LV_PART_TEXTAREA_PLACEHOLDER);
    lv_obj_set_style_pad_left(ta, 8, 0);
    lv_obj_set_style_pad_right(ta, 8, 0);
    lv_obj_set_style_pad_top(ta, 6, 0);
    lv_obj_set_style_pad_bottom(ta, 4, 0);
    if (currentCard_ != nullptr) {
      lv_obj_set_style_margin_left(ta, 10, 0);
      lv_obj_set_style_margin_top(ta, 6, 0);
      lv_obj_set_style_margin_bottom(ta, 6, 0);
    }
    if (group_ != nullptr) {
      lv_group_add_obj(group_, ta);
    }
    return registerWidget(WidgetKind::Input, ta, ta);
  }

  int32_t luaUiAddProgress(int32_t pct, uint32_t colorHex, bool hasColor) override {
    if (uiBody_ == nullptr) return 0;
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    lv_obj_t* parent = (currentCard_ != nullptr) ? currentCard_ : uiBody_;
    lv_obj_t* bar = lv_bar_create(parent);
    lv_bar_set_range(bar, 0, 100);
    lv_bar_set_value(bar, pct, LV_ANIM_OFF);
    lv_obj_set_size(bar, currentCard_ != nullptr ? 280 : 300, 10);
    lv_obj_set_style_radius(bar, 5, 0);
    lv_obj_set_style_bg_color(bar, lv_color_hex(ui::colors::kTile), 0);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(bar, 5, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(bar, lv_color_hex(hasColor ? colorHex : ui::colors::kPrimary),
                              LV_PART_INDICATOR);
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
    if (currentCard_ != nullptr) {
      lv_obj_set_style_margin_left(bar, 10, 0);
      lv_obj_set_style_margin_top(bar, 4, 0);
      lv_obj_set_style_margin_bottom(bar, 8, 0);
    }
    return registerWidget(WidgetKind::Progress, bar, nullptr);
  }

  void luaUiSetText(int32_t id, const char* text) override {
    if (id <= 0 || static_cast<size_t>(id) > widgetCount_ || text == nullptr) return;
    const auto& w = widgets_[id];
    if (w.kind == WidgetKind::Input && w.obj != nullptr) {
      lv_textarea_set_text(w.obj, text);
    } else if (w.textObj != nullptr) {
      lv_label_set_text(w.textObj, text);
    }
  }

  void luaUiSetValue(int32_t id, int32_t val) override {
    if (id <= 0 || static_cast<size_t>(id) > widgetCount_) return;
    const auto& w = widgets_[id];
    if (w.kind == WidgetKind::Progress && w.obj != nullptr) {
      const int32_t clamped = val < 0 ? 0 : (val > 100 ? 100 : val);
      lv_bar_set_value(w.obj, clamped, LV_ANIM_OFF);
    } else if (w.kind == WidgetKind::Toggle && w.toggle != nullptr) {
      w.toggle->setChecked(val != 0, false);
    } else if (w.kind == WidgetKind::Slider && w.sliderIdx >= 0 &&
               static_cast<size_t>(w.sliderIdx) < sliderCount_) {
      sliders_[w.sliderIdx].setValue(val, false);
    }
  }

  bool luaUiGetText(int32_t id, char* out, size_t outSize) override {
    if (id <= 0 || static_cast<size_t>(id) > widgetCount_ || out == nullptr || outSize == 0) {
      return false;
    }
    const auto& w = widgets_[id];
    if (w.kind == WidgetKind::Input && w.obj != nullptr) {
      const char* t = lv_textarea_get_text(w.obj);
      snprintf(out, outSize, "%s", t != nullptr ? t : "");
      return true;
    }
    if (w.textObj != nullptr) {
      const char* t = lv_label_get_text(w.textObj);
      snprintf(out, outSize, "%s", t != nullptr ? t : "");
      return true;
    }
    return false;
  }

  void luaUiToast(const char* msg, const char* tone) override {
    if (mgr_ == nullptr || msg == nullptr) return;
    ui::ToastTone t = ui::ToastTone::Info;
    if (tone != nullptr) {
      if (std::strcmp(tone, "ok") == 0 || std::strcmp(tone, "success") == 0)
        t = ui::ToastTone::Success;
      else if (std::strcmp(tone, "warn") == 0)
        t = ui::ToastTone::Warn;
      else if (std::strcmp(tone, "error") == 0 || std::strcmp(tone, "alert") == 0)
        t = ui::ToastTone::Alert;
    }
    mgr_->showToast(msg, t);
  }

  bool luaGfxOpen(uint16_t* psramBuf, int16_t w, int16_t h) override {
    if (root_ == nullptr || psramBuf == nullptr) return false;
    if (group_ != nullptr) {
      lv_group_remove_all_objs(group_);
    }
    lv_obj_clean(root_);
    headerBackBtn_ = nullptr;
    headerTitleLbl_ = nullptr;
    uiBody_ = nullptr;
    currentCard_ = nullptr;
    widgetCount_ = 0;
    sliderCount_ = 0;

    canvasObj_ = lv_canvas_create(root_);
    lv_canvas_set_buffer(canvasObj_, psramBuf, w, h, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_size(canvasObj_, w, h);
    lv_obj_set_clickable(canvasObj_, true);
    lv_obj_add_event_cb(canvasObj_, onCanvasTouch, LV_EVENT_PRESSED, this);
    lv_obj_add_event_cb(canvasObj_, onCanvasTouch, LV_EVENT_PRESSING, this);
    lv_obj_add_event_cb(canvasObj_, onCanvasTouch, LV_EVENT_RELEASED, this);
    return true;
  }

  void luaGfxPresent() override {
    if (canvasObj_ != nullptr) {
      lv_obj_invalidate(canvasObj_);
    }
  }

  void luaRequestExit() override {
    // Handled cleanly on next onTick()
  }

 private:
  static constexpr size_t kMaxSliders = 8;
  static constexpr size_t kPendingCap = 8;

  enum class WidgetKind : uint8_t {
    None = 0,
    Container,
    Label,
    Row,
    Button,
    Toggle,
    Slider,
    Input,
    Progress,
  };

  struct WidgetSlot {
    WidgetKind kind = WidgetKind::None;
    lv_obj_t* obj = nullptr;
    lv_obj_t* textObj = nullptr;
    ui::M3Switch* toggle = nullptr;
    int8_t sliderIdx = -1;
  };

  struct CallbackCtx {
    LuaAppRunnerScreen* self = nullptr;
    int32_t widgetId = 0;
  };

  enum class PendingKind : uint8_t {
    Click = 0,
    Bool,
    Int,
    Text,
  };

  struct PendingEvent {
    PendingKind kind = PendingKind::Click;
    int32_t widgetId = 0;
    int32_t intVal = 0;
    char text[128] = "";
  };

  int32_t registerWidget(WidgetKind kind,
                         lv_obj_t* obj,
                         lv_obj_t* textObj,
                         ui::M3Switch* toggle = nullptr,
                         int8_t sliderIdx = -1) {
    if (widgetCount_ >= LuaRuntime::kMaxWidgets) return 0;
    const int32_t id = static_cast<int32_t>(++widgetCount_);
    widgets_[id] = WidgetSlot{kind, obj, textObj, toggle, sliderIdx};
    return id;
  }

  int32_t findWidgetIdForObj(lv_obj_t* obj) const {
    for (size_t i = 1; i <= widgetCount_; ++i) {
      if (widgets_[i].obj == obj) return static_cast<int32_t>(i);
    }
    return 0;
  }

  void enqueueClick(int32_t wid) {
    if (pendingCount_ >= kPendingCap) return;
    PendingEvent& ev = pending_[pendingCount_++];
    ev.kind = PendingKind::Click;
    ev.widgetId = wid;
  }

  void enqueueBool(int32_t wid, bool val) {
    if (pendingCount_ >= kPendingCap) return;
    PendingEvent& ev = pending_[pendingCount_++];
    ev.kind = PendingKind::Bool;
    ev.widgetId = wid;
    ev.intVal = val ? 1 : 0;
  }

  void enqueueInt(int32_t wid, int32_t val) {
    if (pendingCount_ >= kPendingCap) return;
    PendingEvent& ev = pending_[pendingCount_++];
    ev.kind = PendingKind::Int;
    ev.widgetId = wid;
    ev.intVal = val;
  }

  void enqueueTextEvent(int32_t wid, const char* txt) {
    if (pendingCount_ >= kPendingCap) return;
    PendingEvent& ev = pending_[pendingCount_++];
    ev.kind = PendingKind::Text;
    ev.widgetId = wid;
    snprintf(ev.text, sizeof(ev.text), "%s", txt != nullptr ? txt : "");
  }

  void drainPendingEvents() {
    while (pendingCount_ > 0 && runtime_.isRunning() && !runtime_.exitRequested()) {
      PendingEvent ev = pending_[0];
      for (size_t i = 1; i < pendingCount_; ++i) {
        pending_[i - 1] = pending_[i];
      }
      --pendingCount_;

      switch (ev.kind) {
        case PendingKind::Click:
          runtime_.dispatchWidgetClick(ev.widgetId);
          break;
        case PendingKind::Bool:
          runtime_.dispatchWidgetBool(ev.widgetId, ev.intVal != 0);
          break;
        case PendingKind::Int:
          runtime_.dispatchWidgetInt(ev.widgetId, ev.intVal);
          break;
        case PendingKind::Text:
          runtime_.dispatchWidgetText(ev.widgetId, ev.text);
          break;
      }
    }
  }

  void buildNativeUiScaffold(const char* appName) {
    if (group_ != nullptr) {
      lv_group_remove_all_objs(group_);
    }
    lv_obj_clean(root_);
    canvasObj_ = nullptr;
    currentCard_ = nullptr;
    cardHasRow_ = false;
    widgetCount_ = 0;
    sliderCount_ = 0;
    pendingCount_ = 0;

    snprintf(titleBuf_, sizeof(titleBuf_), "%s", appName != nullptr ? appName : "Lua App");
    auto hdr = ui::createAppHeader(
        root_, titleBuf_, false, [](void* c) { static_cast<ui::ScreenManager*>(c)->pop(); }, mgr_,
        group_);
    headerBackBtn_ = hdr.backBtn;
    headerTitleLbl_ = hdr.titleLabel;

    uiBody_ = lv_obj_create(root_);
    clearChrome(uiBody_);
    lv_obj_set_width(uiBody_, LV_PCT(100));
    lv_obj_set_flex_grow(uiBody_, 1);
    lv_obj_set_scrollable(uiBody_, true);
    lv_obj_set_scroll_dir(uiBody_, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(uiBody_, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(uiBody_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(uiBody_, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_left(uiBody_, 10, 0);
    lv_obj_set_style_pad_right(uiBody_, 10, 0);
    lv_obj_set_style_pad_top(uiBody_, 4, 0);
    lv_obj_set_style_pad_bottom(uiBody_, 14, 0);
    lv_obj_set_style_pad_row(uiBody_, 6, 0);
  }

  void launchActiveApp() {
    crashVisible_ = false;
    lastEscMs_ = 0;
    const auto* app = appMgr_.findBySlug(appMgr_.pendingLaunchSlug());
    if (app == nullptr) {
      buildNativeUiScaffold("App Error");
      snprintf(titleBuf_, sizeof(titleBuf_), "App Error");
      showMissingAppError();
      return;
    }

    buildNativeUiScaffold(app->name);
    if (!runtime_.startApp(*app, this)) {
      showCrashDialog();
      return;
    }
    if (!runtime_.isCanvasMode() && group_ != nullptr && lv_group_get_obj_count(group_) > 1) {
      lv_group_focus_obj(lv_group_get_obj_by_index(group_, 1));
    }
  }

  void showMissingAppError() {
    crashVisible_ = true;
    lv_obj_t* card = ui::createGroupedList(uiBody_);
    lv_obj_set_style_pad_all(card, 10, 0);
    lv_obj_t* lbl = lv_label_create(card);
    lv_label_set_text(lbl, "Selected app could not be found on SD card.");
    lv_label_set_long_mode(lbl, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(lbl, 280);
    lv_obj_set_style_text_font(lbl, ui::Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(lbl, lv_color_hex(ui::colors::kAlert), 0);
  }

  void showCrashDialog() {
    crashVisible_ = true;
    pendingCount_ = 0;
    if (group_ != nullptr) {
      lv_group_remove_all_objs(group_);
    }
    lv_obj_clean(root_);
    canvasObj_ = nullptr;
    uiBody_ = nullptr;
    currentCard_ = nullptr;
    widgetCount_ = 0;
    sliderCount_ = 0;

    char hdrTxt[48];
    snprintf(hdrTxt, sizeof(hdrTxt), "%s Stopped",
             runtime_.activeApp().name[0] != '\0' ? runtime_.activeApp().name : "App");
    ui::createAppHeader(
        root_, hdrTxt, false, [](void* c) { static_cast<ui::ScreenManager*>(c)->pop(); }, mgr_,
        group_);

    lv_obj_t* body = lv_obj_create(root_);
    clearChrome(body);
    lv_obj_set_width(body, LV_PCT(100));
    lv_obj_set_flex_grow(body, 1);
    lv_obj_set_scrollable(body, true);
    lv_obj_set_scroll_dir(body, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(body, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(body, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_left(body, 10, 0);
    lv_obj_set_style_pad_right(body, 10, 0);
    lv_obj_set_style_pad_top(body, 6, 0);
    lv_obj_set_style_pad_bottom(body, 12, 0);
    lv_obj_set_style_pad_row(body, 8, 0);

    // Error card
    lv_obj_t* errCard = ui::createGroupedList(body);
    lv_obj_set_style_pad_all(errCard, 10, 0);
    lv_obj_set_style_border_color(errCard, lv_color_hex(ui::colors::kAlert), 0);
    lv_obj_set_style_border_width(errCard, 1, 0);
    lv_obj_set_style_pad_row(errCard, 4, 0);

    lv_obj_t* errHdr = lv_label_create(errCard);
    lv_label_set_text(errHdr, "Lua Sandbox Caught an Error");
    lv_obj_set_style_text_font(errHdr, ui::Theme::fontBody12(), 0);
    lv_obj_set_style_text_color(errHdr, lv_color_hex(ui::colors::kAlert), 0);

    lv_obj_t* errMsg = lv_label_create(errCard);
    lv_label_set_text(errMsg, runtime_.faultMessage());
    lv_label_set_long_mode(errMsg, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(errMsg, 280);
    lv_obj_set_style_text_font(errMsg, ui::Theme::fontMono12(), 0);
    lv_obj_set_style_text_color(errMsg, lv_color_hex(ui::colors::kTextPrimary), 0);

    // Optional recent print() output (last 4 lines)
    const size_t logs = runtime_.logCount();
    if (logs > 0) {
      char logBuf[360] = "";
      size_t pos = 0;
      const size_t start = logs > 4 ? (logs - 4) : 0;
      for (size_t i = start; i < logs && pos + 2 < sizeof(logBuf); ++i) {
        const int n = snprintf(logBuf + pos, sizeof(logBuf) - pos, "%s%s", i > start ? "\n" : "",
                               runtime_.logLineAt(i));
        if (n <= 0 || static_cast<size_t>(n) >= sizeof(logBuf) - pos) break;
        pos += static_cast<size_t>(n);
      }
      lv_obj_t* logLbl = lv_label_create(errCard);
      lv_label_set_text(logLbl, logBuf);
      lv_label_set_long_mode(logLbl, LV_LABEL_LONG_WRAP);
      lv_obj_set_width(logLbl, 280);
      lv_obj_set_style_text_font(logLbl, ui::Theme::fontLabel10(), 0);
      lv_obj_set_style_text_color(logLbl, lv_color_hex(ui::colors::kTextSecondary), 0);
    }

    // Retry / Close button row
    lv_obj_t* btnRow = lv_obj_create(body);
    clearChrome(btnRow);
    lv_obj_set_size(btnRow, 300, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(btnRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(btnRow, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(btnRow, 10, 0);

    ui::createActionPill(
        btnRow, nullptr, "Retry", "R", ui::colors::kPrimary, ui::colors::kOnPrimary,
        [](void* c) { static_cast<LuaAppRunnerScreen*>(c)->launchActiveApp(); }, this, group_);

    ui::createActionPill(
        btnRow, nullptr, "Close", "Esc", ui::colors::kTile, ui::colors::kTextPrimary,
        [](void* c) { static_cast<LuaAppRunnerScreen*>(c)->mgr_->pop(); }, this, group_);

    if (group_ != nullptr && lv_group_get_obj_count(group_) > 1) {
      lv_group_focus_obj(lv_group_get_obj_by_index(group_, 1));
    }
  }

  static void onWidgetClicked(lv_event_t* e) {
    auto* self = static_cast<LuaAppRunnerScreen*>(lv_event_get_user_data(e));
    auto* obj = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
    if (self == nullptr || obj == nullptr) return;
    const int32_t id = static_cast<int32_t>(reinterpret_cast<intptr_t>(lv_obj_get_user_data(obj)));
    if (id > 0) self->enqueueClick(id);
  }

  static void onSwitchToggled(bool val, void* ctx) {
    auto* c = static_cast<CallbackCtx*>(ctx);
    if (c != nullptr && c->self != nullptr) {
      c->self->enqueueBool(c->widgetId, val);
    }
  }

  static void onSliderChanged(int32_t val, void* ctx) {
    auto* c = static_cast<CallbackCtx*>(ctx);
    if (c != nullptr && c->self != nullptr) {
      c->self->enqueueInt(c->widgetId, val);
    }
  }

  static void onCanvasTouch(lv_event_t* e) {
    auto* self = static_cast<LuaAppRunnerScreen*>(lv_event_get_user_data(e));
    if (self == nullptr || !self->runtime_.isCanvasMode()) return;
    lv_indev_t* indev = lv_indev_active();
    if (indev == nullptr) return;
    lv_point_t pt{};
    lv_indev_get_point(indev, &pt);
    // Subtract 20px top status bar to yield 0..219 canvas Y
    const int32_t cx = pt.x;
    const int32_t cy = pt.y - 20;
    const char* kind = "down";
    const lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSING) kind = "move";
    else if (code == LV_EVENT_RELEASED) kind = "up";

    self->runtime_.dispatchTouch(cx, cy, kind);
    if (self->runtime_.hasFault()) {
      self->showCrashDialog();
    }
  }

  LuaAppManager& appMgr_;
  LuaRuntime& runtime_;

  lv_obj_t* root_ = nullptr;
  lv_group_t* group_ = nullptr;
  ui::ScreenManager* mgr_ = nullptr;
  lv_obj_t* headerBackBtn_ = nullptr;
  lv_obj_t* headerTitleLbl_ = nullptr;
  lv_obj_t* uiBody_ = nullptr;
  lv_obj_t* currentCard_ = nullptr;
  lv_obj_t* canvasObj_ = nullptr;
  bool cardHasRow_ = false;
  bool crashVisible_ = false;
  uint32_t lastEscMs_ = 0;
  char titleBuf_[40] = "Lua App";

  WidgetSlot widgets_[LuaRuntime::kMaxWidgets + 1]{};
  size_t widgetCount_ = 0;
  CallbackCtx toggleCtxs_[LuaRuntime::kMaxWidgets + 1]{};

  ui::ExpressiveSlider sliders_[kMaxSliders]{};
  CallbackCtx sliderCtxs_[kMaxSliders]{};
  size_t sliderCount_ = 0;

  PendingEvent pending_[kPendingCap]{};
  size_t pendingCount_ = 0;
};

}  // namespace

ui::IScreen* createLuaAppRunnerScreen(LuaAppManager& appMgr, LuaRuntime& runtime) {
  return new LuaAppRunnerScreen(appMgr, runtime);
}

}  // namespace lily::lua
