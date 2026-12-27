#pragma once

#include <cstddef>
#include <cstdint>
#include <lvgl.h>
#include "lily/bsp/bsp.hpp"
#include "lily/core/input_processors.hpp"
#include "lily/core/screen_stack.hpp"
#include "lily/ui/components.hpp"
#include "lily/ui/lvgl_bridge.hpp"

namespace lily::ui {

class ScreenManager;
class QuickControlsOverlay;
class UniversalSearchOverlay;
class ShortcutSheetOverlay;

struct ShellHooks {
  void (*onLoraEnabledChanged)(bool enabled, void* ctx) = nullptr;
  void (*onListenOnlyChanged)(bool listenOnly, void* ctx) = nullptr;
  void (*onRadioProfileSwitched)(uint8_t profileIdx, void* ctx) = nullptr;
  void* radioCtx = nullptr;
  void (*onGpsEnabledChanged)(bool enabled, void* ctx) = nullptr;
  void* gpsCtx = nullptr;
  void (*onSilentChanged)(bool silent, void* ctx) = nullptr;
  void (*onVolumeChanged)(uint8_t volumePct, void* ctx) = nullptr;
  void (*onKeyPressed)(uint8_t ascii, void* ctx) = nullptr;
  void* audioCtx = nullptr;
  void (*onWifiEnabledChanged)(bool enabled, void* ctx) = nullptr;
  void (*onBluetoothEnabledChanged)(bool enabled, void* ctx) = nullptr;
  void (*onAgentModeChanged)(bool enabled, void* ctx) = nullptr;
  void* connCtx = nullptr;
  size_t (*onQueryLuaApps)(const char* query,
                           char outTitles[][36],
                           char outSlugs[][33],
                           size_t maxOut,
                           void* ctx) = nullptr;
  void (*onLaunchLuaApp)(const char* slug, void* ctx) = nullptr;
  void* luaCtx = nullptr;
};

struct ShellState {
  bool loraOn = true;
  bool listenOnly = false;
  bool gpsOn = true;
  bool bluetoothOn = false;
  bool wifiOn = false;
  bool wifiConnected = false;
  bool bleConnected = false;
  bool bleHidActive = false;
  bool bleHidConnected = false;
  bool silent = false;
  bool agentModeOn = false;
  char wifiSsid[33] = "";
  char bleLabel[20] = "MeshCore";

  uint32_t loraFreqKhz = 915000;
  uint8_t loraSf = 9;
  uint8_t loraProfile = 0;  // 0=Meshtastic, 1=MeshCore, 2=RawLoRa
  uint8_t signalBars = 3;
  uint8_t gpsSats = 0;
  bool gpsFix = false;
  uint8_t unreadMessages = 0;
  uint8_t batteryPct = 100;
  bool batteryCharging = false;
  bool sdMounted = false;
  uint32_t sdFreeMb = 0;
  uint32_t flashMb = 16;
  uint32_t psramMb = 8;
  bool sx1262Ok = false;
  bool gpsDetected = false;
  uint32_t gpsBaud = 0;

  char clockStr[8] = "10:24";
  char dateStr[16] = "Off Grid OS";
};

class IScreen {
 public:
  virtual ~IScreen() = default;
  virtual core::ScreenId id() const = 0;
  virtual const char* title() const = 0;
  virtual void onCreate(lv_obj_t* root, lv_group_t* group, ScreenManager& mgr) = 0;
  virtual void onShow(ScreenManager& mgr) { (void)mgr; }
  virtual void onHide(ScreenManager& mgr) { (void)mgr; }
  virtual void onDestroy() {}
  virtual bool onCaptureRawKey(uint8_t ascii, ScreenManager& mgr) {
    (void)ascii;
    (void)mgr;
    return false;
  }
  virtual bool onShortcutKey(char ch, ScreenManager& mgr) {
    (void)ch;
    (void)mgr;
    return false;
  }
  virtual void onRawKeyObserved(uint8_t ascii) { (void)ascii; }
  virtual bool onTrackball(core::TrackballAction action, uint8_t steps, ScreenManager& mgr) {
    (void)action;
    (void)steps;
    (void)mgr;
    return false;
  }
  virtual void onTick(uint32_t nowMs, ScreenManager& mgr) {
    (void)nowMs;
    (void)mgr;
  }
};

using ScreenFactoryFn = IScreen* (*)();

class ScreenManager : public IInputInterceptor {
 public:
  ScreenManager() = default;
  ~ScreenManager() override;

  core::Error init(bsp::Bsp& bsp, LvglBridge& bridge);

  void registerScreen(core::ScreenId id, ScreenFactoryFn factory);
  core::Error push(core::ScreenId next);
  core::Error pop();
  void goHome();

  core::ScreenId currentScreenId() const { return stack_.current(); }
  bool isHome() const { return stack_.isHome(); }

  void openQuickControls();
  void closeQuickControls();
  bool isQuickControlsOpen() const;

  void openUniversalSearch(char initialChar = '\0');
  void closeUniversalSearch();
  bool isUniversalSearchOpen() const;

  void openShortcuts();
  void closeShortcuts();
  bool isShortcutsOpen() const;
  void closeAllOverlays();

  void sleepDisplay();
  void wakeDisplay();
  bool isDisplaySleeping() const;

  void showToast(const char* text, ToastTone tone = ToastTone::Info, uint32_t durationMs = 2400);
  void setTransientLivePill(LivePillMode mode, const char* text, uint32_t durationMs = 3500);
  void clearTransientLivePill();
  void refreshStatusBar();
  void persistSettings();
  void requestThemeReload() { pendingThemeReload_ = true; }
  void setHooks(const ShellHooks& hooks) { hooks_ = hooks; }
  const ShellHooks& hooks() const { return hooks_; }

  void tick(uint32_t nowMs);

  bsp::Bsp& bsp() { return *bsp_; }
  ShellState& state() { return state_; }
  const ShellState& state() const { return state_; }
  StatusBar& statusBar() { return statusBar_; }
  LvglBridge& bridge() { return *bridge_; }

  // IInputInterceptor
  bool onRawKey(uint8_t ascii, bool focusedIsTextArea) override;
  bool onTrackballAction(core::TrackballAction action, uint8_t steps) override;
  void onStatusBarPullDown() override;

 private:
  static constexpr size_t kMaxFactories = 32;

  struct FactoryEntry {
    core::ScreenId id = core::ScreenId::Home;
    ScreenFactoryFn fn = nullptr;
  };

  enum class PendingNavKind : uint8_t {
    None = 0,
    Push,
    Pop,
    GoHome,
  };

  void applyPendingNav();
  void applyThemeReload();
  void syncWallpaperLayer();
  void mountScreen(core::ScreenId id, uint16_t restoreFocusIndex, bool restoring);
  void unmountActiveScreen();
  uint16_t captureCurrentFocusIndex() const;
  void applyFocusIndex(lv_group_t* group, uint16_t index) const;
  bool isAtTopOfFocusGroup() const;
  void restoreScreenGroup();
  ScreenFactoryFn findFactory(core::ScreenId id) const;
  static void onStatusBarTap(void* ctx);

  bsp::Bsp* bsp_ = nullptr;
  LvglBridge* bridge_ = nullptr;
  core::ScreenStack<8> stack_{};
  ShellState state_{};

  FactoryEntry factories_[kMaxFactories]{};
  size_t factoryCount_ = 0;

  lv_obj_t* screenRoot_ = nullptr;
  lv_obj_t* wallpaperImg_ = nullptr;
  lv_obj_t* wallpaperDim_ = nullptr;
  lv_obj_t* contentRoot_ = nullptr;
  StatusBar statusBar_{};
  ToastBanner toast_{};

  IScreen* activeScreen_ = nullptr;
  lv_obj_t* activeView_ = nullptr;
  lv_group_t* activeGroup_ = nullptr;

  QuickControlsOverlay* quickControls_ = nullptr;
  UniversalSearchOverlay* searchOverlay_ = nullptr;
  ShortcutSheetOverlay* shortcutOverlay_ = nullptr;

  ShellHooks hooks_{};
  LivePillMode transientPillMode_ = LivePillMode::Hidden;
  char transientPillText_[24] = "";
  uint32_t transientPillExpireMs_ = 0;
  uint32_t quickControlsOpenedAtMs_ = 0;

  PendingNavKind pendingNav_ = PendingNavKind::None;
  core::ScreenId pendingTarget_ = core::ScreenId::Home;
  bool pendingThemeReload_ = false;

  bool initialized_ = false;
};

}  // namespace lily::ui
