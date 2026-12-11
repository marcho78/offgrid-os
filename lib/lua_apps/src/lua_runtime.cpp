#include "lily/lua/lua_runtime.hpp"

#include <Arduino.h>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <esp_heap_caps.h>

namespace lily::lua {

namespace {

// Private registry key (lightuserdata) pointing to LuaRuntime*
const char kRuntimeRegistryKey = 0;

int luaPrintOverride(lua_State* L) {
  LuaRuntime* rt = LuaRuntime::fromState(L);
  const int n = lua_gettop(L);
  char buf[LuaRuntime::kLogLineLen]{};
  size_t pos = 0;
  for (int i = 1; i <= n; ++i) {
    size_t slen = 0;
    const char* s = luaL_tolstring(L, i, &slen);
    if (i > 1 && pos + 1 < sizeof(buf)) {
      buf[pos++] = ' ';
    }
    if (s != nullptr && pos + 1 < sizeof(buf)) {
      const size_t avail = sizeof(buf) - 1 - pos;
      const size_t copy = slen < avail ? slen : avail;
      std::memcpy(buf + pos, s, copy);
      pos += copy;
    }
    lua_pop(L, 1);
  }
  buf[pos] = '\0';
  if (rt != nullptr) {
    rt->appendLog(buf);
  }
  return 0;
}

int luaSafeOsClock(lua_State* L) {
  lua_pushnumber(L, static_cast<lua_Number>(millis()) / 1000.0);
  return 1;
}

int luaSafeOsTime(lua_State* L) {
  const time_t now = std::time(nullptr);
  lua_pushinteger(L, static_cast<lua_Integer>(now));
  return 1;
}

int luaSafeOsDiffTime(lua_State* L) {
  const lua_Number t2 = luaL_checknumber(L, 1);
  const lua_Number t1 = luaL_optnumber(L, 2, 0.0);
  lua_pushnumber(L, t2 - t1);
  return 1;
}

}  // namespace

LuaRuntime::~LuaRuntime() { closeVmAndCanvas(); }

void LuaRuntime::init(const LuaServices& services) {
  svc_ = services;
  for (size_t i = 0; i <= kMaxWidgets; ++i) {
    widgetRefs_[i] = LUA_NOREF;
  }
}

void* LuaRuntime::psramRealloc(void* ptr, size_t newSize) {
  return heap_caps_realloc(ptr, newSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}

void LuaRuntime::psramFree(void* ptr) {
  if (ptr != nullptr) {
    heap_caps_free(ptr);
  }
}

LuaRuntime* LuaRuntime::fromState(lua_State* L) {
  if (L == nullptr) return nullptr;
  lua_rawgetp(L, LUA_REGISTRYINDEX, &kRuntimeRegistryKey);
  auto* rt = static_cast<LuaRuntime*>(lua_touserdata(L, -1));
  lua_pop(L, 1);
  return rt;
}

void LuaRuntime::watchdogHook(lua_State* L, lua_Debug* ar) {
  (void)ar;
  LuaRuntime* rt = fromState(L);
  if (rt == nullptr) {
    luaL_error(L, "watchdog: internal runtime missing");
    return;
  }
  --rt->callSlicesRemaining_;
  const uint32_t now = millis();
  const bool timedOut = static_cast<int32_t>(now - rt->callDeadlineMs_) >= 0;
  if (rt->callSlicesRemaining_ <= 0 || timedOut) {
    luaL_error(L, "watchdog: script exceeded execution budget");
  }
}

void LuaRuntime::openSafeStdlib() {
  luaL_requiref(L_, "_G", luaopen_base, 1);
  lua_pop(L_, 1);

  // Strip unsafe loader & GC-stop capabilities from base
  static constexpr const char* kBlockedGlobals[] = {"dofile", "loadfile"};
  for (const char* name : kBlockedGlobals) {
    lua_pushnil(L_);
    lua_setglobal(L_, name);
  }

  // Override print() to capture into rolling console + USB serial
  lua_pushcfunction(L_, luaPrintOverride);
  lua_setglobal(L_, "print");

  // Open strictly safe standard libraries
  luaL_requiref(L_, LUA_STRLIBNAME, luaopen_string, 1);
  lua_pop(L_, 1);
  luaL_requiref(L_, LUA_TABLIBNAME, luaopen_table, 1);
  lua_pop(L_, 1);
  luaL_requiref(L_, LUA_MATHLIBNAME, luaopen_math, 1);
  lua_pop(L_, 1);
  luaL_requiref(L_, LUA_UTF8LIBNAME, luaopen_utf8, 1);
  lua_pop(L_, 1);
  luaL_requiref(L_, LUA_COLIBNAME, luaopen_coroutine, 1);
  lua_pop(L_, 1);

  // Minimal safe os table (clock/time/difftime only — no execute/remove/exit/getenv)
  lua_newtable(L_);
  lua_pushcfunction(L_, luaSafeOsClock);
  lua_setfield(L_, -2, "clock");
  lua_pushcfunction(L_, luaSafeOsTime);
  lua_setfield(L_, -2, "time");
  lua_pushcfunction(L_, luaSafeOsDiffTime);
  lua_setfield(L_, -2, "difftime");
  lua_setglobal(L_, "os");
}

void LuaRuntime::closeVmAndCanvas() {
  if (L_ != nullptr) {
    for (size_t i = 0; i <= kMaxWidgets; ++i) {
      if (widgetRefs_[i] != LUA_NOREF) {
        luaL_unref(L_, LUA_REGISTRYINDEX, widgetRefs_[i]);
        widgetRefs_[i] = LUA_NOREF;
      }
    }
    lua_sethook(L_, nullptr, 0, 0);
    lua_close(L_);
    L_ = nullptr;
  }
  canvas_.detach();
  canvasActive_ = false;
  if (canvasBuf_ != nullptr) {
    heap_caps_free(canvasBuf_);
    canvasBuf_ = nullptr;
  }
}

void LuaRuntime::recordFault(const char* msg) {
  faulted_ = true;
  snprintf(faultMsg_, sizeof(faultMsg_), "%s", (msg != nullptr && msg[0] != '\0') ? msg : "Unknown Lua error");
  Serial.printf("[LUA:%s] FAULT: %s\n", activeApp_.slug, faultMsg_);
  closeVmAndCanvas();
}

bool LuaRuntime::runProtected(int nargs, int nresults, uint32_t timeoutMs, int maxSlices) {
  if (L_ == nullptr || faulted_) return false;
  callSlicesRemaining_ = maxSlices > 0 ? maxSlices : 1;
  callDeadlineMs_ = millis() + timeoutMs;
  lua_sethook(L_, watchdogHook, LUA_MASKCOUNT, core::lua::kLuaWatchdogInstructionSlice);

  const bool prevInCb = inCallback_;
  inCallback_ = true;
  const int status = lua_pcall(L_, nargs, nresults, 0);
  inCallback_ = prevInCb;

  if (L_ != nullptr) {
    lua_sethook(L_, nullptr, 0, 0);
  }
  if (status != LUA_OK) {
    const char* err = (L_ != nullptr) ? lua_tostring(L_, -1) : "Lua execution error";
    char errCopy[192];
    if (status == LUA_ERRMEM) {
      snprintf(errCopy, sizeof(errCopy), "Out of memory (256 KB Lua cap reached)");
    } else {
      snprintf(errCopy, sizeof(errCopy), "%s", err != nullptr ? err : "Runtime error");
    }
    recordFault(errCopy);
    return false;
  }
  return true;
}

bool LuaRuntime::callGlobalFn(const char* fnName, int nargs, uint32_t timeoutMs, int maxSlices) {
  if (L_ == nullptr || faulted_) return false;
  // Function is already pushed below nargs by caller, OR look it up when nargs == 0
  if (nargs == 0) {
    lua_getglobal(L_, fnName);
    if (!lua_isfunction(L_, -1)) {
      lua_pop(L_, 1);
      return true;  // Optional callback not defined
    }
  }
  return runProtected(nargs, 0, timeoutMs, maxSlices);
}

bool LuaRuntime::startApp(const core::lua::LuaAppManifest& app, ILuaUiHost* host) {
  stopApp();

  activeApp_ = app;
  host_ = host;
  faulted_ = false;
  faultMsg_[0] = '\0';
  logHead_ = 0;
  logCount_ = 0;
  exitRequested_ = false;
  canvasActive_ = false;
  tickIntervalMs_ = 200;
  appStartMs_ = millis();
  lastTickMs_ = appStartMs_;
  lastRadioTxMs_ = 0;
  lastMeshTxMs_ = 0;

  if (svc_.manager == nullptr) {
    recordFault("App manager unavailable");
    return false;
  }

  // Read entry script into temporary PSRAM buffer
  auto* scriptBuf =
      static_cast<char*>(heap_caps_malloc(kMaxScriptBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (scriptBuf == nullptr) {
    recordFault("Failed to allocate PSRAM script buffer");
    return false;
  }
  size_t scriptLen = 0;
  const bool readOk = svc_.manager->readAppFile(app, app.entry, scriptBuf, kMaxScriptBytes, scriptLen);
  if (!readOk || scriptLen == 0) {
    heap_caps_free(scriptBuf);
    recordFault("Could not read app entry script");
    return false;
  }

  // Initialize isolated PSRAM-capped Lua 5.4 VM
  budget_.reset(core::lua::kLuaDefaultMemLimitBytes);
  budget_.reallocFn = psramRealloc;
  budget_.freeFn = psramFree;

  L_ = lua_newstate(core::lua::LuaAllocBudget::luaAllocThunk, &budget_);
  if (L_ == nullptr) {
    heap_caps_free(scriptBuf);
    recordFault("Failed to create Lua 5.4 VM");
    return false;
  }

  // Stash runtime pointer in private registry
  lua_pushlightuserdata(L_, this);
  lua_rawsetp(L_, LUA_REGISTRYINDEX, &kRuntimeRegistryKey);

  openSafeStdlib();
  registerBindings();

  // Compile entry chunk
  char chunkName[48];
  snprintf(chunkName, sizeof(chunkName), "@%s", app.entry);
  const int loadStatus = luaL_loadbuffer(L_, scriptBuf, scriptLen, chunkName);
  heap_caps_free(scriptBuf);

  if (loadStatus != LUA_OK) {
    const char* err = lua_tostring(L_, -1);
    char errCopy[192];
    snprintf(errCopy, sizeof(errCopy), "Syntax error: %s", err != nullptr ? err : "invalid Lua");
    recordFault(errCopy);
    return false;
  }

  // Execute top-level script body
  if (!runProtected(0, 0, core::lua::kLuaInitTimeoutMs, 4)) {
    return false;
  }

  // Invoke optional on_init()
  if (!callGlobalFn("on_init", 0, core::lua::kLuaInitTimeoutMs, 4)) {
    return false;
  }

  // If app opened 2D canvas during on_init, render initial frame immediately
  if (isRunning() && canvasActive_) {
    callGlobalFn("on_draw", 0, core::lua::kLuaFrameTimeoutMs, 2);
  }
  return isRunning();
}

void LuaRuntime::stopApp() {
  if (L_ != nullptr && !faulted_) {
    callGlobalFn("on_exit", 0, 100, 1);
  }
  closeVmAndCanvas();
  host_ = nullptr;
  exitRequested_ = false;
}

void LuaRuntime::tick(uint32_t nowMs) {
  if (!isRunning()) return;
  const uint32_t dt = nowMs - lastTickMs_;
  if (dt < tickIntervalMs_) return;
  lastTickMs_ = nowMs;

  lua_getglobal(L_, "on_tick");
  if (lua_isfunction(L_, -1)) {
    lua_pushinteger(L_, static_cast<lua_Integer>(dt));
    if (!runProtected(1, 0, core::lua::kLuaFrameTimeoutMs, 2)) {
      return;
    }
  } else {
    lua_pop(L_, 1);
  }

  if (isRunning() && canvasActive_) {
    callGlobalFn("on_draw", 0, core::lua::kLuaFrameTimeoutMs, 2);
  }
}

void LuaRuntime::dispatchKey(uint8_t ascii) {
  if (!isRunning()) return;
  lua_getglobal(L_, "on_key");
  if (!lua_isfunction(L_, -1)) {
    lua_pop(L_, 1);
    return;
  }

  char single[2] = {static_cast<char>(ascii), '\0'};
  const char* keyName = single;
  if (ascii == '\r' || ascii == '\n') {
    keyName = "enter";
  } else if (ascii == '\b' || ascii == 0x7F) {
    keyName = "backspace";
  } else if (ascii == '\t') {
    keyName = "tab";
  } else if (ascii == 0x1B) {
    keyName = "esc";
  } else if (ascii < 0x20 || ascii > 0x7E) {
    keyName = "";
  }

  lua_pushstring(L_, keyName);
  lua_pushinteger(L_, static_cast<lua_Integer>(ascii));
  runProtected(2, 0, core::lua::kLuaFrameTimeoutMs, 2);
}

void LuaRuntime::dispatchTrackball(core::TrackballAction action, uint8_t steps) {
  if (!isRunning()) return;
  lua_getglobal(L_, "on_trackball");
  if (!lua_isfunction(L_, -1)) {
    lua_pop(L_, 1);
    return;
  }

  const char* dir = "none";
  switch (action) {
    case core::TrackballAction::Up:
      dir = "up";
      break;
    case core::TrackballAction::Down:
      dir = "down";
      break;
    case core::TrackballAction::Left:
      dir = "left";
      break;
    case core::TrackballAction::Right:
      dir = "right";
      break;
    case core::TrackballAction::Click:
      dir = "click";
      break;
    case core::TrackballAction::Hold:
      dir = "hold";
      break;
    default:
      lua_pop(L_, 1);
      return;
  }
  lua_pushstring(L_, dir);
  lua_pushinteger(L_, static_cast<lua_Integer>(steps));
  runProtected(2, 0, core::lua::kLuaFrameTimeoutMs, 2);
}

void LuaRuntime::dispatchTouch(int32_t x, int32_t y, const char* kind) {
  if (!isRunning()) return;
  lua_getglobal(L_, "on_touch");
  if (!lua_isfunction(L_, -1)) {
    lua_pop(L_, 1);
    return;
  }
  lua_pushinteger(L_, x);
  lua_pushinteger(L_, y);
  lua_pushstring(L_, kind != nullptr ? kind : "down");
  runProtected(3, 0, core::lua::kLuaFrameTimeoutMs, 2);
}

void LuaRuntime::dispatchRadioRx(const radio::RadioPacket& pkt) {
  if (!isRunning() || !activeApp_.hasPerm(core::lua::kPermRadio)) return;
  lua_getglobal(L_, "on_radio_rx");
  if (!lua_isfunction(L_, -1)) {
    lua_pop(L_, 1);
    return;
  }
  lua_newtable(L_);
  lua_pushnumber(L_, pkt.rssiDbm);
  lua_setfield(L_, -2, "rssi");
  lua_pushnumber(L_, pkt.snrDb);
  lua_setfield(L_, -2, "snr");
  lua_pushinteger(L_, pkt.len);
  lua_setfield(L_, -2, "len");
  lua_pushboolean(L_, pkt.crcError ? 1 : 0);
  lua_setfield(L_, -2, "crc_error");
  lua_pushlstring(L_, reinterpret_cast<const char*>(pkt.data), pkt.len);
  lua_setfield(L_, -2, "data");
  runProtected(1, 0, core::lua::kLuaFrameTimeoutMs, 1);
}

void LuaRuntime::dispatchMeshMsg(const core::MeshMessage& msg) {
  if (!isRunning() || !activeApp_.hasPerm(core::lua::kPermMesh)) return;
  lua_getglobal(L_, "on_mesh_msg");
  if (!lua_isfunction(L_, -1)) {
    lua_pop(L_, 1);
    return;
  }
  lua_newtable(L_);
  lua_pushstring(L_, msg.senderName);
  lua_setfield(L_, -2, "sender");
  lua_pushstring(L_, msg.text);
  lua_setfield(L_, -2, "text");
  lua_pushinteger(L_, msg.channelId);
  lua_setfield(L_, -2, "channel");
  lua_pushnumber(L_, msg.rssiDbm);
  lua_setfield(L_, -2, "rssi");
  lua_pushnumber(L_, msg.snrDb);
  lua_setfield(L_, -2, "snr");
  lua_pushboolean(L_, msg.isChannel ? 1 : 0);
  lua_setfield(L_, -2, "is_channel");
  runProtected(1, 0, core::lua::kLuaFrameTimeoutMs, 1);
}

void LuaRuntime::dispatchWidgetClick(int32_t widgetId) {
  if (!isRunning() || widgetId <= 0 || static_cast<size_t>(widgetId) > kMaxWidgets) return;
  const int ref = widgetRefs_[widgetId];
  if (ref == LUA_NOREF) return;
  lua_rawgeti(L_, LUA_REGISTRYINDEX, ref);
  if (lua_isfunction(L_, -1)) {
    lua_pushinteger(L_, widgetId);
    runProtected(1, 0, core::lua::kLuaFrameTimeoutMs, 2);
  } else {
    lua_pop(L_, 1);
  }
}

void LuaRuntime::dispatchWidgetBool(int32_t widgetId, bool value) {
  if (!isRunning() || widgetId <= 0 || static_cast<size_t>(widgetId) > kMaxWidgets) return;
  const int ref = widgetRefs_[widgetId];
  if (ref == LUA_NOREF) return;
  lua_rawgeti(L_, LUA_REGISTRYINDEX, ref);
  if (lua_isfunction(L_, -1)) {
    lua_pushboolean(L_, value ? 1 : 0);
    lua_pushinteger(L_, widgetId);
    runProtected(2, 0, core::lua::kLuaFrameTimeoutMs, 2);
  } else {
    lua_pop(L_, 1);
  }
}

void LuaRuntime::dispatchWidgetInt(int32_t widgetId, int32_t value) {
  if (!isRunning() || widgetId <= 0 || static_cast<size_t>(widgetId) > kMaxWidgets) return;
  const int ref = widgetRefs_[widgetId];
  if (ref == LUA_NOREF) return;
  lua_rawgeti(L_, LUA_REGISTRYINDEX, ref);
  if (lua_isfunction(L_, -1)) {
    lua_pushinteger(L_, value);
    lua_pushinteger(L_, widgetId);
    runProtected(2, 0, core::lua::kLuaFrameTimeoutMs, 2);
  } else {
    lua_pop(L_, 1);
  }
}

void LuaRuntime::dispatchWidgetText(int32_t widgetId, const char* text) {
  if (!isRunning() || widgetId <= 0 || static_cast<size_t>(widgetId) > kMaxWidgets) return;
  const int ref = widgetRefs_[widgetId];
  if (ref == LUA_NOREF) return;
  lua_rawgeti(L_, LUA_REGISTRYINDEX, ref);
  if (lua_isfunction(L_, -1)) {
    lua_pushstring(L_, text != nullptr ? text : "");
    lua_pushinteger(L_, widgetId);
    runProtected(2, 0, core::lua::kLuaFrameTimeoutMs, 2);
  } else {
    lua_pop(L_, 1);
  }
}

const char* LuaRuntime::logLineAt(size_t chronoIdx) const {
  if (chronoIdx >= logCount_) return "";
  const size_t oldest = (logHead_ + kLogCapacity - logCount_) % kLogCapacity;
  return logLines_[(oldest + chronoIdx) % kLogCapacity];
}

void LuaRuntime::appendLog(const char* line) {
  if (line == nullptr) return;
  snprintf(logLines_[logHead_], kLogLineLen, "%s", line);
  logHead_ = (logHead_ + 1) % kLogCapacity;
  if (logCount_ < kLogCapacity) {
    ++logCount_;
  }
  Serial.printf("[LUA:%s] %s\n", activeApp_.slug, line);
}

bool LuaRuntime::openCanvas() {
  if (canvasActive_ && canvasBuf_ != nullptr) return true;
  const size_t pixels = static_cast<size_t>(core::lua::kLuaCanvasWidth) *
                        static_cast<size_t>(core::lua::kLuaCanvasHeight);
  canvasBuf_ = static_cast<uint16_t*>(
      heap_caps_calloc(pixels, sizeof(uint16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (canvasBuf_ == nullptr) return false;
  canvas_.attach(canvasBuf_, core::lua::kLuaCanvasWidth, core::lua::kLuaCanvasHeight);
  if (host_ != nullptr && !host_->luaGfxOpen(canvasBuf_, core::lua::kLuaCanvasWidth,
                                             core::lua::kLuaCanvasHeight)) {
    canvas_.detach();
    heap_caps_free(canvasBuf_);
    canvasBuf_ = nullptr;
    return false;
  }
  canvasActive_ = true;
  if (tickIntervalMs_ > 50U) {
    tickIntervalMs_ = 50U;  // Default smooth 20 FPS for canvas apps
  }
  return true;
}

void LuaRuntime::presentCanvas() {
  if (canvasActive_ && host_ != nullptr) {
    host_->luaGfxPresent();
  }
}

void LuaRuntime::setTickIntervalMs(uint32_t ms) {
  if (ms < 33U) ms = 33U;
  if (ms > 5000U) ms = 5000U;
  tickIntervalMs_ = ms;
}

void LuaRuntime::requestExit() {
  exitRequested_ = true;
  if (host_ != nullptr) {
    host_->luaRequestExit();
  }
}

void LuaRuntime::clearWidgetCallbacks() {
  if (L_ == nullptr) return;
  for (size_t i = 0; i <= kMaxWidgets; ++i) {
    if (widgetRefs_[i] != LUA_NOREF) {
      luaL_unref(L_, LUA_REGISTRYINDEX, widgetRefs_[i]);
      widgetRefs_[i] = LUA_NOREF;
    }
  }
}

void LuaRuntime::registerWidgetCallback(int32_t widgetId, int luaFuncIdx) {
  if (L_ == nullptr || widgetId <= 0 || static_cast<size_t>(widgetId) > kMaxWidgets) return;
  if (!lua_isfunction(L_, luaFuncIdx)) return;
  if (widgetRefs_[widgetId] != LUA_NOREF) {
    luaL_unref(L_, LUA_REGISTRYINDEX, widgetRefs_[widgetId]);
  }
  lua_pushvalue(L_, luaFuncIdx);
  widgetRefs_[widgetId] = luaL_ref(L_, LUA_REGISTRYINDEX);
}

bool LuaRuntime::checkPermission(uint8_t permBit, lua_State* L, const char* permName) const {
  if (activeApp_.hasPerm(permBit)) return true;
  lua_pushnil(L);
  lua_pushfstring(L, "permission denied: %s", permName);
  return false;
}

bool LuaRuntime::allowRadioTxNow(uint32_t nowMs) {
  if (lastRadioTxMs_ != 0 && (nowMs - lastRadioTxMs_) < 2000U) {
    return false;
  }
  lastRadioTxMs_ = nowMs;
  return true;
}

bool LuaRuntime::allowMeshTxNow(uint32_t nowMs) {
  if (lastMeshTxMs_ != 0 && (nowMs - lastMeshTxMs_) < 2000U) {
    return false;
  }
  lastMeshTxMs_ = nowMs;
  return true;
}

}  // namespace lily::lua
