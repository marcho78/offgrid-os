#pragma once

#include <cstddef>
#include <cstdint>
#include <lua.hpp>
#include "lily/audio/audio_service.hpp"
#include "lily/bsp/bsp.hpp"
#include "lily/core/lua_app_types.hpp"
#include "lily/gps/gps_service.hpp"
#include "lily/lua/lua_app_manager.hpp"
#include "lily/mesh/mesh_service.hpp"
#include "lily/radio/radio_service.hpp"
#include "lily/ui/screen.hpp"

namespace lily::lua {

class ILuaUiHost {
 public:
  virtual ~ILuaUiHost() = default;

  virtual void luaUiSetTitle(const char* title) = 0;
  virtual void luaUiClear() = 0;
  virtual int32_t luaUiAddSection(const char* title) = 0;
  virtual int32_t luaUiBeginCard() = 0;
  virtual void luaUiEndCard() = 0;
  virtual int32_t luaUiAddLabel(const char* text,
                                const char* style,
                                uint32_t colorHex,
                                bool hasColor) = 0;
  virtual int32_t luaUiAddRow(const char* title,
                              const char* subtitle,
                              const char* value,
                              core::lua::LuaAppIcon icon,
                              bool hasIcon,
                              bool clickable) = 0;
  virtual int32_t luaUiAddButton(const char* label, const char* style) = 0;
  virtual int32_t luaUiAddToggle(const char* title, bool initial) = 0;
  virtual int32_t luaUiAddSlider(const char* title,
                                 int32_t minVal,
                                 int32_t maxVal,
                                 int32_t initialVal) = 0;
  virtual int32_t luaUiAddInput(const char* placeholder, const char* initial) = 0;
  virtual int32_t luaUiAddProgress(int32_t pct, uint32_t colorHex, bool hasColor) = 0;
  virtual void luaUiSetText(int32_t id, const char* text) = 0;
  virtual void luaUiSetValue(int32_t id, int32_t val) = 0;
  virtual bool luaUiGetText(int32_t id, char* out, size_t outSize) = 0;
  virtual void luaUiToast(const char* msg, const char* tone) = 0;

  virtual bool luaGfxOpen(uint16_t* psramBuf, int16_t w, int16_t h) = 0;
  virtual void luaGfxPresent() = 0;
  virtual void luaRequestExit() = 0;
};

struct LuaServices {
  bsp::Bsp* bsp = nullptr;
  ui::ScreenManager* shell = nullptr;
  radio::RadioService* radio = nullptr;
  mesh::MeshService* mesh = nullptr;
  gps::GpsService* gps = nullptr;
  audio::AudioService* audio = nullptr;
  LuaAppManager* manager = nullptr;
};

class LuaRuntime {
 public:
  static constexpr size_t kMaxWidgets = 64;
  static constexpr size_t kLogCapacity = 16;
  static constexpr size_t kLogLineLen = 84;
  static constexpr size_t kMaxScriptBytes = 48U * 1024U;

  LuaRuntime() = default;
  ~LuaRuntime();

  void init(const LuaServices& services);

  // Loads and starts an app from SD/LittleFS, invoking its on_init().
  // Returns false if compilation/runtime faulted (see hasFault() / faultMessage()).
  bool startApp(const core::lua::LuaAppManifest& app, ILuaUiHost* host);

  // Cleanly invokes on_exit() (if healthy), unrefs callbacks, closes Lua VM, frees PSRAM canvas.
  void stopApp();

  // Cooperative lifecycle dispatchers (watchdog-protected).
  void tick(uint32_t nowMs);
  void dispatchKey(uint8_t ascii);
  void dispatchTrackball(core::TrackballAction action, uint8_t steps);
  void dispatchTouch(int32_t x, int32_t y, const char* kind);
  void dispatchRadioRx(const radio::RadioPacket& pkt);
  void dispatchMeshMsg(const core::MeshMessage& msg);

  // Native UI widget callback dispatchers (called by LuaAppRunnerScreen).
  void dispatchWidgetClick(int32_t widgetId);
  void dispatchWidgetBool(int32_t widgetId, bool value);
  void dispatchWidgetInt(int32_t widgetId, int32_t value);
  void dispatchWidgetText(int32_t widgetId, const char* text);

  // State queries
  bool isRunning() const { return L_ != nullptr && !faulted_; }
  bool isCanvasMode() const { return canvasActive_; }
  bool hasFault() const { return faulted_; }
  bool exitRequested() const { return exitRequested_; }
  const char* faultMessage() const { return faultMsg_; }
  const core::lua::LuaAppManifest& activeApp() const { return activeApp_; }

  size_t luaUsedBytes() const { return budget_.usedBytes; }
  size_t luaPeakBytes() const { return budget_.peakBytes; }
  size_t luaLimitBytes() const { return budget_.limitBytes; }
  uint32_t tickIntervalMs() const { return tickIntervalMs_; }

  size_t logCount() const { return logCount_; }
  const char* logLineAt(size_t chronoIdx) const;
  void appendLog(const char* line);

  // Internal helpers called by lua_bindings.cpp
  static LuaRuntime* fromState(lua_State* L);
  ILuaUiHost* uiHost() const { return host_; }
  const LuaServices& services() const { return svc_; }
  core::lua::CanvasRgb565& canvas() { return canvas_; }
  bool openCanvas();
  void presentCanvas();
  void setTickIntervalMs(uint32_t ms);
  void requestExit();
  void clearWidgetCallbacks();
  void registerWidgetCallback(int32_t widgetId, int luaFuncIdx);
  bool checkPermission(uint8_t permBit, lua_State* L, const char* permName) const;
  bool allowRadioTxNow(uint32_t nowMs);
  bool allowMeshTxNow(uint32_t nowMs);

 private:
  void registerBindings();
  void openSafeStdlib();
  void closeVmAndCanvas();
  void recordFault(const char* msg);
  bool runProtected(int nargs, int nresults, uint32_t timeoutMs, int maxSlices);
  bool callGlobalFn(const char* fnName, int nargs, uint32_t timeoutMs, int maxSlices = 1);

  static void* psramRealloc(void* ptr, size_t newSize);
  static void psramFree(void* ptr);
  static void watchdogHook(lua_State* L, lua_Debug* ar);

  LuaServices svc_{};
  ILuaUiHost* host_ = nullptr;
  core::lua::LuaAppManifest activeApp_{};

  lua_State* L_ = nullptr;
  core::lua::LuaAllocBudget budget_{};
  uint16_t* canvasBuf_ = nullptr;
  core::lua::CanvasRgb565 canvas_{};
  bool canvasActive_ = false;

  // Watchdog state
  uint32_t callDeadlineMs_ = 0;
  int callSlicesRemaining_ = 1;

  // Timing & rate limiting
  uint32_t appStartMs_ = 0;
  uint32_t lastTickMs_ = 0;
  uint32_t tickIntervalMs_ = 200;
  uint32_t lastRadioTxMs_ = 0;
  uint32_t lastMeshTxMs_ = 0;
  bool exitRequested_ = false;
  bool inCallback_ = false;

  // Widget callback table (indexed by widgetId 1..kMaxWidgets)
  int widgetRefs_[kMaxWidgets + 1]{};

  // Fault & rolling console log (survives VM teardown for Crash Dialog)
  bool faulted_ = false;
  char faultMsg_[192] = "";
  char logLines_[kLogCapacity][kLogLineLen]{};
  size_t logHead_ = 0;
  size_t logCount_ = 0;
};

}  // namespace lily::lua
