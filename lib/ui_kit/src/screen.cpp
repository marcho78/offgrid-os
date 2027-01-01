#include "lily/ui/screen.hpp"

#include <cstdio>
#include "lily/ui/overlays.hpp"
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

class FallbackScreen final : public IScreen {
 public:
  explicit FallbackScreen(core::ScreenId id) : id_(id) {}
  core::ScreenId id() const override { return id_; }
  const char* title() const override { return "Coming Soon"; }

  void onCreate(lv_obj_t* root, lv_group_t* group, ScreenManager& mgr) override {
    lv_obj_set_flex_flow(root, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(root, 8, 0);
    createAppHeader(root, "Module Pending", false, onBack, &mgr, group);

    lv_obj_t* pad = lv_obj_create(root);
    clearChrome(pad);
    lv_obj_set_width(pad, layout::kScreenW);
    lv_obj_set_height(pad, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_left(pad, layout::kMargin, 0);
    lv_obj_set_style_pad_right(pad, layout::kMargin, 0);

    lv_obj_t* card = createGroupedList(pad);
    ListRowSpec row{};
    row.title = "Screen not registered yet";
    row.subtitle = "Press Delete or Back to return";
    row.rightKind = RowRightKind::None;
    row.showTopDivider = false;
    addListRow(card, row, group);
  }

 private:
  static void onBack(void* ctx) { static_cast<ScreenManager*>(ctx)->pop(); }
  core::ScreenId id_;
};

}  // namespace

ScreenManager::~ScreenManager() {
  unmountActiveScreen();
  delete quickControls_;
  delete searchOverlay_;
  delete shortcutOverlay_;
}

core::Error ScreenManager::init(bsp::Bsp& bsp, LvglBridge& bridge) {
  if (initialized_) {
    return core::Error::Ok;
  }
  bsp_ = &bsp;
  bridge_ = &bridge;

  Theme::loadFromNvs();
  Theme::reloadWallpaper(bsp);

  screenRoot_ = lv_screen_active();
  lv_obj_add_style(screenRoot_, Theme::screenStyle(), 0);
  lv_obj_set_scrollable(screenRoot_, false);
  lv_obj_set_style_pad_all(screenRoot_, 0, 0);

  // Full-bleed 320x240 wallpaper & configurable dim layer behind StatusBar + content
  wallpaperImg_ = lv_image_create(screenRoot_);
  lv_obj_set_size(wallpaperImg_, layout::kScreenW, layout::kScreenH);
  lv_obj_set_pos(wallpaperImg_, 0, 0);
  lv_obj_set_clickable(wallpaperImg_, false);

  wallpaperDim_ = lv_obj_create(screenRoot_);
  clearChrome(wallpaperDim_);
  lv_obj_set_size(wallpaperDim_, layout::kScreenW, layout::kScreenH);
  lv_obj_set_pos(wallpaperDim_, 0, 0);
  lv_obj_set_clickable(wallpaperDim_, false);

  syncWallpaperLayer();

  statusBar_.create(screenRoot_, onStatusBarTap, this);

  contentRoot_ = lv_obj_create(screenRoot_);
  clearChrome(contentRoot_);
  lv_obj_set_size(contentRoot_, layout::kScreenW, layout::kScreenH - layout::kStatusBarH);
  lv_obj_set_pos(contentRoot_, 0, layout::kStatusBarH);

  lv_obj_t* topLayer = lv_layer_top();
  quickControls_ = new QuickControlsOverlay();
  quickControls_->create(topLayer, *this);

  searchOverlay_ = new UniversalSearchOverlay();
  searchOverlay_->create(topLayer, *this);

  shortcutOverlay_ = new ShortcutSheetOverlay();
  shortcutOverlay_->create(topLayer, *this);

  toast_.create(topLayer);

  bridge_->setInterceptor(this);
  initialized_ = true;

  refreshStatusBar();
  stack_.goHome();
  mountScreen(core::ScreenId::Home, 0, false);
  return core::Error::Ok;
}

void ScreenManager::registerScreen(core::ScreenId id, ScreenFactoryFn factory) {
  if (factory == nullptr) {
    return;
  }
  for (size_t i = 0; i < factoryCount_; ++i) {
    if (factories_[i].id == id) {
      factories_[i].fn = factory;
      return;
    }
  }
  if (factoryCount_ < kMaxFactories) {
    factories_[factoryCount_++] = FactoryEntry{id, factory};
  }
}

ScreenFactoryFn ScreenManager::findFactory(core::ScreenId id) const {
  for (size_t i = 0; i < factoryCount_; ++i) {
    if (factories_[i].id == id) {
      return factories_[i].fn;
    }
  }
  return nullptr;
}

core::Error ScreenManager::push(core::ScreenId next) {
  if (!initialized_) {
    return core::Error::NotInitialized;
  }
  if (pendingNav_ == PendingNavKind::None && stack_.current() == next) {
    return core::Error::Ok;
  }
  // Defer unmount/mount until ScreenManager::tick() so LVGL never deletes
  // objects, focus groups, or activeScreen_ mid-event callback.
  pendingNav_ = PendingNavKind::Push;
  pendingTarget_ = next;
  return core::Error::Ok;
}

core::Error ScreenManager::pop() {
  if (!initialized_) {
    return core::Error::NotInitialized;
  }
  if (pendingNav_ == PendingNavKind::None && stack_.isHome()) {
    return core::Error::NotFound;
  }
  pendingNav_ = PendingNavKind::Pop;
  return core::Error::Ok;
}

void ScreenManager::goHome() {
  if (!initialized_) {
    return;
  }
  pendingNav_ = PendingNavKind::GoHome;
}

void ScreenManager::applyPendingNav() {
  if (pendingNav_ == PendingNavKind::None) {
    return;
  }
  const PendingNavKind kind = pendingNav_;
  const core::ScreenId target = pendingTarget_;
  pendingNav_ = PendingNavKind::None;

  if (kind == PendingNavKind::Push) {
    if (stack_.current() == target) {
      return;
    }
    stack_.setCurrentFocusIndex(captureCurrentFocusIndex());
    if (stack_.push(target) == core::Error::Ok) {
      mountScreen(target, 0, false);
    }
  } else if (kind == PendingNavKind::Pop) {
    const auto res = stack_.pop();
    if (res.ok()) {
      mountScreen(res.value, stack_.currentFocusIndex(), true);
    }
  } else if (kind == PendingNavKind::GoHome) {
    closeAllOverlays();
    if (!stack_.isHome()) {
      stack_.goHome();
      mountScreen(core::ScreenId::Home, stack_.currentFocusIndex(), true);
    }
  }
}

void ScreenManager::unmountActiveScreen() {
  if (bridge_ != nullptr) {
    bridge_->setActiveGroup(nullptr);
  }
  if (activeScreen_ != nullptr) {
    activeScreen_->onHide(*this);
    activeScreen_->onDestroy();
  }
  if (activeView_ != nullptr) {
    lv_obj_delete(activeView_);
    activeView_ = nullptr;
  }
  if (activeGroup_ != nullptr) {
    lv_group_delete(activeGroup_);
    activeGroup_ = nullptr;
  }
  delete activeScreen_;
  activeScreen_ = nullptr;
}

void ScreenManager::mountScreen(core::ScreenId id, uint16_t restoreFocusIndex, bool restoring) {
  unmountActiveScreen();
  if (bridge_ != nullptr) {
    bridge_->resetInputState();
  }

  activeView_ = lv_obj_create(contentRoot_);
  clearChrome(activeView_);
  lv_obj_set_size(activeView_, layout::kScreenW, layout::kScreenH - layout::kStatusBarH);
  lv_obj_set_pos(activeView_, 0, 0);

  activeGroup_ = lv_group_create();
  lv_group_set_wrap(activeGroup_, false);

  ScreenFactoryFn factory = findFactory(id);
  activeScreen_ = (factory != nullptr) ? factory() : new FallbackScreen(id);
  activeScreen_->onCreate(activeView_, activeGroup_, *this);

  uint16_t targetFocus = restoreFocusIndex;
  if (!restoring && id != core::ScreenId::Home && lv_group_get_obj_count(activeGroup_) > 1) {
    // Land directly on the first content widget (index 0 is header Back button)
    targetFocus = 1;
  }
  applyFocusIndex(activeGroup_, targetFocus);
  if (!isQuickControlsOpen() && !isUniversalSearchOpen() && !isShortcutsOpen()) {
    bridge_->setActiveGroup(activeGroup_);
  }
  activeScreen_->onShow(*this);
}

uint16_t ScreenManager::captureCurrentFocusIndex() const {
  if (activeGroup_ == nullptr) {
    return 0;
  }
  lv_obj_t* focused = lv_group_get_focused(activeGroup_);
  if (focused == nullptr) {
    return 0;
  }
  const uint32_t count = lv_group_get_obj_count(activeGroup_);
  for (uint32_t i = 0; i < count; ++i) {
    if (lv_group_get_obj_by_index(activeGroup_, i) == focused) {
      return static_cast<uint16_t>(i);
    }
  }
  return 0;
}

void ScreenManager::applyFocusIndex(lv_group_t* group, uint16_t index) const {
  if (group == nullptr) {
    return;
  }
  const uint32_t count = lv_group_get_obj_count(group);
  if (count == 0) {
    return;
  }
  const uint32_t target = (index < count) ? index : 0;
  lv_obj_t* obj = lv_group_get_obj_by_index(group, target);
  if (obj != nullptr) {
    lv_group_focus_obj(obj);
  }
}

bool ScreenManager::isAtTopOfFocusGroup() const {
  if (activeGroup_ == nullptr) {
    return false;
  }
  const uint32_t count = lv_group_get_obj_count(activeGroup_);
  if (count == 0) {
    return true;
  }
  lv_obj_t* focused = lv_group_get_focused(activeGroup_);
  return focused == lv_group_get_obj_by_index(activeGroup_, 0);
}

void ScreenManager::restoreScreenGroup() {
  if (bridge_ != nullptr && activeGroup_ != nullptr) {
    bridge_->setActiveGroup(activeGroup_);
  }
}

void ScreenManager::openQuickControls() {
  if (quickControls_ == nullptr) {
    return;
  }
  closeUniversalSearch();
  closeShortcuts();
  quickControlsOpenedAtMs_ = lv_tick_get();
  quickControls_->open();
  bridge_->setActiveGroup(quickControls_->focusGroup());
}

void ScreenManager::closeQuickControls() {
  if (quickControls_ == nullptr || !quickControls_->isOpen()) {
    return;
  }
  quickControls_->close();
  restoreScreenGroup();
  if (activeScreen_ != nullptr) {
    activeScreen_->onShow(*this);
  }
}

bool ScreenManager::isQuickControlsOpen() const {
  return quickControls_ != nullptr && quickControls_->isOpen();
}

void ScreenManager::openUniversalSearch(char initialChar) {
  if (searchOverlay_ == nullptr) {
    return;
  }
  closeQuickControls();
  closeShortcuts();
  searchOverlay_->open(initialChar);
  bridge_->setActiveGroup(searchOverlay_->focusGroup());
}

void ScreenManager::closeUniversalSearch() {
  if (searchOverlay_ == nullptr || !searchOverlay_->isOpen()) {
    return;
  }
  searchOverlay_->close();
  restoreScreenGroup();
}

bool ScreenManager::isUniversalSearchOpen() const {
  return searchOverlay_ != nullptr && searchOverlay_->isOpen();
}

void ScreenManager::openShortcuts() {
  if (shortcutOverlay_ == nullptr) {
    return;
  }
  closeQuickControls();
  closeUniversalSearch();
  shortcutOverlay_->open();
  bridge_->setActiveGroup(shortcutOverlay_->focusGroup());
}

void ScreenManager::closeShortcuts() {
  if (shortcutOverlay_ == nullptr || !shortcutOverlay_->isOpen()) {
    return;
  }
  shortcutOverlay_->close();
  restoreScreenGroup();
}

bool ScreenManager::isShortcutsOpen() const {
  return shortcutOverlay_ != nullptr && shortcutOverlay_->isOpen();
}

void ScreenManager::closeAllOverlays() {
  closeQuickControls();
  closeUniversalSearch();
  closeShortcuts();
}

void ScreenManager::sleepDisplay() {
  if (bridge_ != nullptr) {
    bridge_->sleepDisplay();
  }
}

void ScreenManager::wakeDisplay() {
  if (bridge_ != nullptr) {
    bridge_->wakeDisplay();
  }
}

bool ScreenManager::isDisplaySleeping() const {
  return bridge_ != nullptr && bridge_->isDisplaySleeping();
}

void ScreenManager::showToast(const char* text, ToastTone tone, uint32_t durationMs) {
  toast_.show(text, tone, durationMs);
}

void ScreenManager::setTransientLivePill(LivePillMode mode, const char* text, uint32_t durationMs) {
  transientPillMode_ = mode;
  snprintf(transientPillText_, sizeof(transientPillText_), "%s", text != nullptr ? text : "");
  transientPillExpireMs_ = lv_tick_get() + durationMs;
  refreshStatusBar();
}

void ScreenManager::clearTransientLivePill() {
  if (transientPillMode_ != LivePillMode::Hidden) {
    transientPillMode_ = LivePillMode::Hidden;
    transientPillText_[0] = '\0';
    refreshStatusBar();
  }
}

void ScreenManager::refreshStatusBar() {
  statusBar_.setTime(state_.clockStr);
  statusBar_.setBattery(state_.batteryPct, state_.batteryCharging);
  statusBar_.setSignalBars(state_.loraOn ? state_.signalBars : 0);
  statusBar_.setGpsState(state_.gpsOn, state_.gpsFix);
  statusBar_.setSilent(state_.silent);
  statusBar_.setAgentActive(state_.agentModeOn);

  if (transientPillMode_ != LivePillMode::Hidden && transientPillText_[0] != '\0') {
    statusBar_.setLivePill(transientPillMode_, transientPillText_);
  } else if (state_.listenOnly && state_.loraOn) {
    statusBar_.setLivePill(LivePillMode::Tx, "RX ONLY");
  } else if (state_.unreadMessages > 0) {
    char buf[24];
    snprintf(buf, sizeof(buf), "%u unread", state_.unreadMessages);
    statusBar_.setLivePill(LivePillMode::Message, buf);
  } else if (state_.agentModeOn) {
    statusBar_.setLivePill(LivePillMode::Rx, "AGENT ON");
  } else {
    statusBar_.setLivePill(LivePillMode::Hidden, "");
  }

  if (isQuickControlsOpen()) {
    quickControls_->syncFromState();
  }
}

void ScreenManager::persistSettings() {
  if (bsp_ != nullptr) {
    bsp_->settingsStore().save(bsp_->settings());
  }
}

void ScreenManager::syncWallpaperLayer() {
  if (wallpaperImg_ == nullptr || wallpaperDim_ == nullptr) return;
  const auto& cfg = Theme::config();
  const bool show = cfg.wallpaperEnabled && Theme::hasWallpaperLoaded();
  if (show) {
    lv_image_set_src(wallpaperImg_, Theme::wallpaperDsc());
    lv_obj_set_hidden(wallpaperImg_, false);
    const lv_opa_t dimOpa =
        static_cast<lv_opa_t>((static_cast<uint32_t>(cfg.wallpaperDimPct) * 255U) / 100U);
    lv_obj_set_style_bg_color(wallpaperDim_, lv_color_hex(colors::kGround), 0);
    lv_obj_set_style_bg_opa(wallpaperDim_, dimOpa, 0);
    lv_obj_set_hidden(wallpaperDim_, dimOpa == 0);
  } else {
    lv_obj_set_hidden(wallpaperImg_, true);
    lv_obj_set_hidden(wallpaperDim_, true);
  }
}

void ScreenManager::applyThemeReload() {
  if (!pendingThemeReload_ || !initialized_ || bsp_ == nullptr) return;
  pendingThemeReload_ = false;

  Theme::loadFromNvs();
  Theme::reloadWallpaper(*bsp_);
  syncWallpaperLayer();
  statusBar_.applyTheme(Theme::hasWallpaperLoaded());
  lv_obj_report_style_change(nullptr);
  refreshStatusBar();

  // Remount active screen cleanly so all inline colors update immediately
  const core::ScreenId cur = stack_.current();
  const uint16_t focusIdx = captureCurrentFocusIndex();
  mountScreen(cur, focusIdx, true);
}

void ScreenManager::tick(uint32_t nowMs) {
  if (!initialized_) {
    return;
  }
  applyThemeReload();
  applyPendingNav();
  toast_.tick();
  if (transientPillMode_ != LivePillMode::Hidden &&
      static_cast<int32_t>(lv_tick_get() - transientPillExpireMs_) >= 0) {
    clearTransientLivePill();
  }
  if (activeScreen_ != nullptr) {
    activeScreen_->onTick(nowMs, *this);
  }
  applyPendingNav();
}

void ScreenManager::onStatusBarTap(void* ctx) {
  auto* self = static_cast<ScreenManager*>(ctx);
  if (self == nullptr) {
    return;
  }
  if (self->isQuickControlsOpen()) {
    if ((lv_tick_get() - self->quickControlsOpenedAtMs_) < 300U) {
      return;
    }
    self->closeQuickControls();
  } else {
    self->openQuickControls();
  }
}

void ScreenManager::onStatusBarPullDown() {
  if (!isQuickControlsOpen()) {
    openQuickControls();
  }
}

bool ScreenManager::onRawKey(uint8_t ascii, bool focusedIsTextArea) {
  if (hooks_.onKeyPressed != nullptr) {
    hooks_.onKeyPressed(ascii, hooks_.audioCtx);
  }
  if (activeScreen_ != nullptr) {
    activeScreen_->onRawKeyObserved(ascii);
  }
  if (pendingNav_ != PendingNavKind::None) {
    return true;
  }
  if (isShortcutsOpen()) {
    return shortcutOverlay_->handleKey(ascii);
  }
  if (isUniversalSearchOpen()) {
    return searchOverlay_->handleKey(ascii);
  }
  if (isQuickControlsOpen()) {
    return quickControls_->handleKey(ascii);
  }
  if (activeScreen_ != nullptr && activeScreen_->onCaptureRawKey(ascii, *this)) {
    return true;
  }

  if (!focusedIsTextArea) {
    if (ascii == '?') {
      openShortcuts();
      return true;
    }
    if (ascii == '\b' || ascii == 0x7F || ascii == 0x1B) {
      if (!stack_.isHome()) {
        pop();
      }
      return true;
    }
    if (activeScreen_ != nullptr && activeScreen_->onShortcutKey(static_cast<char>(ascii), *this)) {
      return true;
    }
    if (stack_.isHome() &&
        ((ascii >= 'a' && ascii <= 'z') || (ascii >= 'A' && ascii <= 'Z') ||
         (ascii >= '0' && ascii <= '9'))) {
      openUniversalSearch(static_cast<char>(ascii));
      return true;
    }
  } else if (ascii == 0x1B) {
    if (!stack_.isHome()) {
      pop();
      return true;
    }
  }
  return false;
}

bool ScreenManager::onTrackballAction(core::TrackballAction action, uint8_t steps) {
  if (pendingNav_ != PendingNavKind::None) {
    return true;
  }
  if (isShortcutsOpen()) {
    return shortcutOverlay_->handleTrackball(action, steps);
  }
  if (isUniversalSearchOpen()) {
    return searchOverlay_->handleTrackball(action, steps);
  }
  if (isQuickControlsOpen()) {
    return quickControls_->handleTrackball(action, steps);
  }

  if (action == core::TrackballAction::Hold) {
    if (!stack_.isHome()) {
      goHome();
    } else {
      openQuickControls();
    }
    return true;
  }

  if (activeScreen_ != nullptr && activeScreen_->onTrackball(action, steps, *this)) {
    return true;
  }

  // On non-Home screens, rolling Up while already focused on the top element pulls Quick Controls
  if (action == core::TrackballAction::Up && isAtTopOfFocusGroup()) {
    lv_obj_t* focused = activeGroup_ ? lv_group_get_focused(activeGroup_) : nullptr;
    const bool isVertSlider =
        (focused != nullptr && lv_obj_get_user_flag(focused, kUserFlagVerticalSlider));
    if (!isVertSlider) {
      openQuickControls();
      return true;
    }
  }

  return false;
}

}  // namespace lily::ui
