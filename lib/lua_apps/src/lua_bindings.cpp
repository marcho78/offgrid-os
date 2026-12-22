#include "lily/lua/lua_runtime.hpp"

#include <Arduino.h>
#include <LittleFS.h>
#include <SD.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <esp_heap_caps.h>
#include "lily/core/radio_regions.hpp"

namespace lily::lua {

namespace {

// Helper to ensure parent directories exist inside /apps/<slug>/data/...
void ensureParentDirsSd(const char* fullPath) {
  char buf[160];
  snprintf(buf, sizeof(buf), "%s", fullPath);
  for (char* p = buf + 1; *p != '\0'; ++p) {
    if (*p == '/') {
      *p = '\0';
      if (!SD.exists(buf)) {
        SD.mkdir(buf);
      }
      *p = '/';
    }
  }
}

void ensureParentDirsLfs(const char* fullPath) {
  char buf[160];
  snprintf(buf, sizeof(buf), "%s", fullPath);
  for (char* p = buf + 1; *p != '\0'; ++p) {
    if (*p == '/') {
      *p = '\0';
      if (!LittleFS.exists(buf)) {
        LittleFS.mkdir(buf);
      }
      *p = '/';
    }
  }
}

const char* baseName(const char* path) {
  if (path == nullptr) return "";
  const char* slash = std::strrchr(path, '/');
  return (slash != nullptr) ? (slash + 1) : path;
}

// ============================================================
// lily.ui.*
// ============================================================

int l_ui_set_title(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  const char* title = luaL_checkstring(L, 1);
  if (rt != nullptr && rt->uiHost() != nullptr) {
    rt->uiHost()->luaUiSetTitle(title);
  }
  return 0;
}

int l_ui_clear(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  if (rt != nullptr) {
    rt->clearWidgetCallbacks();
    if (rt->uiHost() != nullptr) {
      rt->uiHost()->luaUiClear();
    }
  }
  return 0;
}

int l_ui_section(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  const char* title = luaL_checkstring(L, 1);
  int32_t id = 0;
  if (rt != nullptr && rt->uiHost() != nullptr) {
    id = rt->uiHost()->luaUiAddSection(title);
  }
  lua_pushinteger(L, id);
  return 1;
}

int l_ui_card(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  int32_t id = 0;
  if (rt != nullptr && rt->uiHost() != nullptr) {
    id = rt->uiHost()->luaUiBeginCard();
  }
  lua_pushinteger(L, id);
  return 1;
}

int l_ui_end_card(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  if (rt != nullptr && rt->uiHost() != nullptr) {
    rt->uiHost()->luaUiEndCard();
  }
  return 0;
}

int l_ui_label(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  const char* text = luaL_checkstring(L, 1);
  const char* style = "body";
  uint32_t colorHex = 0;
  bool hasColor = false;

  if (lua_istable(L, 2)) {
    lua_getfield(L, 2, "style");
    if (lua_isstring(L, -1)) style = lua_tostring(L, -1);
    lua_pop(L, 1);

    lua_getfield(L, 2, "color");
    if (lua_isnumber(L, -1)) {
      colorHex = static_cast<uint32_t>(lua_tointeger(L, -1)) & 0xFFFFFFU;
      hasColor = true;
    }
    lua_pop(L, 1);
  }

  int32_t id = 0;
  if (rt != nullptr && rt->uiHost() != nullptr) {
    id = rt->uiHost()->luaUiAddLabel(text, style, colorHex, hasColor);
  }
  lua_pushinteger(L, id);
  return 1;
}

int l_ui_row(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  const char* title = luaL_checkstring(L, 1);
  const char* subtitle = nullptr;
  const char* value = nullptr;
  core::lua::LuaAppIcon icon = core::lua::LuaAppIcon::Apps;
  bool hasIcon = false;
  bool clickable = false;

  int cbStackIdx = 0;
  if (lua_istable(L, 2)) {
    lua_getfield(L, 2, "subtitle");
    if (lua_isstring(L, -1)) subtitle = lua_tostring(L, -1);
    lua_pop(L, 1);

    lua_getfield(L, 2, "value");
    if (lua_isstring(L, -1)) value = lua_tostring(L, -1);
    lua_pop(L, 1);

    lua_getfield(L, 2, "icon");
    if (lua_isstring(L, -1)) {
      icon = core::lua::parseIconToken(lua_tostring(L, -1));
      hasIcon = true;
    }
    lua_pop(L, 1);

    lua_getfield(L, 2, "on_click");
    if (lua_isfunction(L, -1)) {
      clickable = true;
      cbStackIdx = lua_gettop(L);
    } else {
      lua_pop(L, 1);
    }
  } else if (lua_isfunction(L, 2)) {
    clickable = true;
    cbStackIdx = 2;
  }

  int32_t id = 0;
  if (rt != nullptr && rt->uiHost() != nullptr) {
    id = rt->uiHost()->luaUiAddRow(title, subtitle, value, icon, hasIcon, clickable);
    if (id > 0 && cbStackIdx > 0) {
      rt->registerWidgetCallback(id, cbStackIdx);
    }
  }
  if (cbStackIdx > 2) {
    lua_pop(L, 1);
  }
  lua_pushinteger(L, id);
  return 1;
}

int l_ui_button(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  const char* label = luaL_checkstring(L, 1);
  const char* style = "primary";
  int cbStackIdx = 0;

  if (lua_istable(L, 2)) {
    lua_getfield(L, 2, "style");
    if (lua_isstring(L, -1)) style = lua_tostring(L, -1);
    lua_pop(L, 1);

    lua_getfield(L, 2, "on_click");
    if (lua_isfunction(L, -1)) {
      cbStackIdx = lua_gettop(L);
    } else {
      lua_pop(L, 1);
    }
  } else if (lua_isfunction(L, 2)) {
    cbStackIdx = 2;
  }

  int32_t id = 0;
  if (rt != nullptr && rt->uiHost() != nullptr) {
    id = rt->uiHost()->luaUiAddButton(label, style);
    if (id > 0 && cbStackIdx > 0) {
      rt->registerWidgetCallback(id, cbStackIdx);
    }
  }
  if (cbStackIdx > 2) {
    lua_pop(L, 1);
  }
  lua_pushinteger(L, id);
  return 1;
}

int l_ui_toggle(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  const char* title = luaL_checkstring(L, 1);
  const bool initial = lua_toboolean(L, 2) != 0;

  int32_t id = 0;
  if (rt != nullptr && rt->uiHost() != nullptr) {
    id = rt->uiHost()->luaUiAddToggle(title, initial);
    if (id > 0 && lua_isfunction(L, 3)) {
      rt->registerWidgetCallback(id, 3);
    }
  }
  lua_pushinteger(L, id);
  return 1;
}

int l_ui_slider(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  const char* title = luaL_checkstring(L, 1);
  const int32_t minVal = static_cast<int32_t>(luaL_checkinteger(L, 2));
  const int32_t maxVal = static_cast<int32_t>(luaL_checkinteger(L, 3));
  const int32_t initVal = static_cast<int32_t>(luaL_checkinteger(L, 4));

  int32_t id = 0;
  if (rt != nullptr && rt->uiHost() != nullptr) {
    id = rt->uiHost()->luaUiAddSlider(title, minVal, maxVal, initVal);
    if (id > 0 && lua_isfunction(L, 5)) {
      rt->registerWidgetCallback(id, 5);
    }
  }
  lua_pushinteger(L, id);
  return 1;
}

int l_ui_input(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  const char* placeholder = luaL_optstring(L, 1, "");
  const char* initial = luaL_optstring(L, 2, "");

  int32_t id = 0;
  if (rt != nullptr && rt->uiHost() != nullptr) {
    id = rt->uiHost()->luaUiAddInput(placeholder, initial);
    if (id > 0 && lua_isfunction(L, 3)) {
      rt->registerWidgetCallback(id, 3);
    }
  }
  lua_pushinteger(L, id);
  return 1;
}

int l_ui_progress(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  const int32_t pct = static_cast<int32_t>(luaL_checkinteger(L, 1));
  const bool hasColor = lua_isnumber(L, 2) != 0;
  const uint32_t colorHex = hasColor ? (static_cast<uint32_t>(lua_tointeger(L, 2)) & 0xFFFFFFU) : 0;

  int32_t id = 0;
  if (rt != nullptr && rt->uiHost() != nullptr) {
    id = rt->uiHost()->luaUiAddProgress(pct, colorHex, hasColor);
  }
  lua_pushinteger(L, id);
  return 1;
}

int l_ui_set_text(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  const int32_t id = static_cast<int32_t>(luaL_checkinteger(L, 1));
  const char* text = luaL_checkstring(L, 2);
  if (rt != nullptr && rt->uiHost() != nullptr) {
    rt->uiHost()->luaUiSetText(id, text);
  }
  return 0;
}

int l_ui_set_value(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  const int32_t id = static_cast<int32_t>(luaL_checkinteger(L, 1));
  const int32_t val = static_cast<int32_t>(luaL_checkinteger(L, 2));
  if (rt != nullptr && rt->uiHost() != nullptr) {
    rt->uiHost()->luaUiSetValue(id, val);
  }
  return 0;
}

int l_ui_get_text(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  const int32_t id = static_cast<int32_t>(luaL_checkinteger(L, 1));
  char buf[192]{};
  if (rt != nullptr && rt->uiHost() != nullptr && rt->uiHost()->luaUiGetText(id, buf, sizeof(buf))) {
    lua_pushstring(L, buf);
    return 1;
  }
  lua_pushnil(L);
  return 1;
}

int l_ui_toast(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  const char* msg = luaL_checkstring(L, 1);
  const char* tone = luaL_optstring(L, 2, "info");
  if (rt != nullptr && rt->uiHost() != nullptr) {
    rt->uiHost()->luaUiToast(msg, tone);
  }
  return 0;
}

// ============================================================
// lily.gfx.*
// ============================================================

int l_gfx_open(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  lua_pushboolean(L, (rt != nullptr && rt->openCanvas()) ? 1 : 0);
  return 1;
}

int l_gfx_width(lua_State* L) {
  lua_pushinteger(L, core::lua::kLuaCanvasWidth);
  return 1;
}

int l_gfx_height(lua_State* L) {
  lua_pushinteger(L, core::lua::kLuaCanvasHeight);
  return 1;
}

int l_gfx_rgb(lua_State* L) {
  const int r = std::max(0, std::min(255, static_cast<int>(luaL_checkinteger(L, 1))));
  const int g = std::max(0, std::min(255, static_cast<int>(luaL_checkinteger(L, 2))));
  const int b = std::max(0, std::min(255, static_cast<int>(luaL_checkinteger(L, 3))));
  const uint32_t hex = (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) |
                       static_cast<uint32_t>(b);
  lua_pushinteger(L, static_cast<lua_Integer>(hex));
  return 1;
}

int l_gfx_clear(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  const uint32_t col = static_cast<uint32_t>(luaL_optinteger(L, 1, 0));
  if (rt != nullptr) rt->canvas().clear(col);
  return 0;
}

int l_gfx_pixel(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  const int32_t x = static_cast<int32_t>(luaL_checkinteger(L, 1));
  const int32_t y = static_cast<int32_t>(luaL_checkinteger(L, 2));
  const uint32_t col = static_cast<uint32_t>(luaL_checkinteger(L, 3));
  if (rt != nullptr) rt->canvas().pixel(x, y, col);
  return 0;
}

int l_gfx_line(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  const int32_t x0 = static_cast<int32_t>(luaL_checkinteger(L, 1));
  const int32_t y0 = static_cast<int32_t>(luaL_checkinteger(L, 2));
  const int32_t x1 = static_cast<int32_t>(luaL_checkinteger(L, 3));
  const int32_t y1 = static_cast<int32_t>(luaL_checkinteger(L, 4));
  const uint32_t col = static_cast<uint32_t>(luaL_checkinteger(L, 5));
  if (rt != nullptr) rt->canvas().line(x0, y0, x1, y1, col);
  return 0;
}

int l_gfx_rect(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  const int32_t x = static_cast<int32_t>(luaL_checkinteger(L, 1));
  const int32_t y = static_cast<int32_t>(luaL_checkinteger(L, 2));
  const int32_t w = static_cast<int32_t>(luaL_checkinteger(L, 3));
  const int32_t h = static_cast<int32_t>(luaL_checkinteger(L, 4));
  const uint32_t col = static_cast<uint32_t>(luaL_checkinteger(L, 5));
  const bool filled = lua_toboolean(L, 6) != 0;
  if (rt != nullptr) rt->canvas().rect(x, y, w, h, col, filled);
  return 0;
}

int l_gfx_round_rect(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  const int32_t x = static_cast<int32_t>(luaL_checkinteger(L, 1));
  const int32_t y = static_cast<int32_t>(luaL_checkinteger(L, 2));
  const int32_t w = static_cast<int32_t>(luaL_checkinteger(L, 3));
  const int32_t h = static_cast<int32_t>(luaL_checkinteger(L, 4));
  const int32_t r = static_cast<int32_t>(luaL_checkinteger(L, 5));
  const uint32_t col = static_cast<uint32_t>(luaL_checkinteger(L, 6));
  const bool filled = lua_toboolean(L, 7) != 0;
  if (rt != nullptr) rt->canvas().roundRect(x, y, w, h, r, col, filled);
  return 0;
}

int l_gfx_circle(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  const int32_t cx = static_cast<int32_t>(luaL_checkinteger(L, 1));
  const int32_t cy = static_cast<int32_t>(luaL_checkinteger(L, 2));
  const int32_t r = static_cast<int32_t>(luaL_checkinteger(L, 3));
  const uint32_t col = static_cast<uint32_t>(luaL_checkinteger(L, 4));
  const bool filled = lua_toboolean(L, 5) != 0;
  if (rt != nullptr) rt->canvas().circle(cx, cy, r, col, filled);
  return 0;
}

int l_gfx_text(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  const int32_t x = static_cast<int32_t>(luaL_checkinteger(L, 1));
  const int32_t y = static_cast<int32_t>(luaL_checkinteger(L, 2));
  const char* str = luaL_checkstring(L, 3);
  const uint32_t col = static_cast<uint32_t>(luaL_checkinteger(L, 4));
  const int32_t scale = static_cast<int32_t>(luaL_optinteger(L, 5, 1));
  if (rt != nullptr) rt->canvas().text(x, y, str, col, scale);
  return 0;
}

int l_gfx_present(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  if (rt != nullptr) rt->presentCanvas();
  return 0;
}

// ============================================================
// lily.sys.*
// ============================================================

int l_sys_millis(lua_State* L) {
  lua_pushinteger(L, static_cast<lua_Integer>(millis()));
  return 1;
}

int l_sys_uptime_s(lua_State* L) {
  lua_pushinteger(L, static_cast<lua_Integer>(millis() / 1000U));
  return 1;
}

int l_sys_set_tick_ms(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  const uint32_t ms = static_cast<uint32_t>(std::max<lua_Integer>(1, luaL_checkinteger(L, 1)));
  if (rt != nullptr) rt->setTickIntervalMs(ms);
  return 0;
}

int l_sys_exit(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  if (rt != nullptr) rt->requestExit();
  return 0;
}

int l_sys_log(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  const char* msg = luaL_checkstring(L, 1);
  if (rt != nullptr) rt->appendLog(msg);
  return 0;
}

int l_sys_battery(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  lua_newtable(L);
  if (rt != nullptr && rt->services().bsp != nullptr) {
    const auto bat = rt->services().bsp->power().readBattery();
    lua_pushinteger(L, bat.percent);
    lua_setfield(L, -2, "pct");
    lua_pushinteger(L, bat.millivolts);
    lua_setfield(L, -2, "mv");
    lua_pushboolean(L, bat.chargingGuess ? 1 : 0);
    lua_setfield(L, -2, "charging");
  }
  return 1;
}

int l_sys_clock(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  lua_newtable(L);
  const char* str = "--:--";
  bool valid = false;
  if (rt != nullptr && rt->services().shell != nullptr) {
    str = rt->services().shell->state().clockStr;
    valid = (str[0] != '\0' && std::strcmp(str, "--:--") != 0);
  }
  lua_pushstring(L, str);
  lua_setfield(L, -2, "str");
  lua_pushboolean(L, valid ? 1 : 0);
  lua_setfield(L, -2, "valid");
  return 1;
}

int l_sys_node(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  lua_newtable(L);
  if (rt != nullptr && rt->services().bsp != nullptr) {
    lua_pushstring(L, rt->services().bsp->settings().nodeName);
    lua_setfield(L, -2, "name");
  }
  if (rt != nullptr && rt->services().mesh != nullptr) {
    char shortName[5] = "";
    rt->services().mesh->formatShortName(shortName);
    lua_pushstring(L, shortName);
    lua_setfield(L, -2, "short_name");
    char idHex[12];
    snprintf(idHex, sizeof(idHex), "!%08lx",
             static_cast<unsigned long>(rt->services().mesh->identity().meshtasticNodeId));
    lua_pushstring(L, idHex);
    lua_setfield(L, -2, "id");
  }
  return 1;
}

int l_sys_mem(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  lua_newtable(L);
  if (rt != nullptr) {
    lua_pushinteger(L, static_cast<lua_Integer>(rt->luaUsedBytes() / 1024U));
    lua_setfield(L, -2, "lua_kb");
    lua_pushinteger(L, static_cast<lua_Integer>(rt->luaLimitBytes() / 1024U));
    lua_setfield(L, -2, "lua_max_kb");
  }
  lua_pushinteger(L, static_cast<lua_Integer>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024U));
  lua_setfield(L, -2, "psram_free_kb");
  return 1;
}

// ============================================================
// lily.audio.*
// ============================================================

int l_audio_beep(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  if (rt == nullptr || !rt->checkPermission(core::lua::kPermAudio, L, "audio")) return 2;
  const uint16_t freq =
      static_cast<uint16_t>(std::max<lua_Integer>(100, std::min<lua_Integer>(6000, luaL_checkinteger(L, 1))));
  const uint16_t ms =
      static_cast<uint16_t>(std::max<lua_Integer>(10, std::min<lua_Integer>(2000, luaL_checkinteger(L, 2))));
  if (rt->services().audio != nullptr) {
    rt->services().audio->playBeep(freq, ms);
    lua_pushboolean(L, 1);
    return 1;
  }
  lua_pushboolean(L, 0);
  return 1;
}

int l_audio_tone(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  if (rt == nullptr || !rt->checkPermission(core::lua::kPermAudio, L, "audio")) return 2;
  const char* name = luaL_checkstring(L, 1);
  auto* aud = rt->services().audio;
  if (aud == nullptr) {
    lua_pushboolean(L, 0);
    return 1;
  }
  if (std::strcmp(name, "tap") == 0) {
    aud->playSystemSound(core::audio::SystemSound::KeyClick);
  } else if (std::strcmp(name, "ok") == 0) {
    aud->playSystemSound(core::audio::SystemSound::GpsLock);
  } else if (std::strcmp(name, "alert") == 0) {
    aud->playMessageAlert(false, false);
  } else if (std::strcmp(name, "error") == 0) {
    aud->playBeep(260, 140);
  } else {
    aud->playSystemSound(core::audio::SystemSound::TxBlip);
  }
  lua_pushboolean(L, 1);
  return 1;
}

int l_audio_play_wav(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  if (rt == nullptr || !rt->checkPermission(core::lua::kPermAudio, L, "audio")) return 2;
  const char* rel = luaL_checkstring(L, 1);
  char fullPath[144];
  if (!core::lua::resolveAppWavPath(rt->activeApp().slug, rel, fullPath, sizeof(fullPath))) {
    lua_pushnil(L);
    lua_pushstring(L, "invalid wav path");
    return 2;
  }
  if (rt->services().audio == nullptr) {
    lua_pushnil(L);
    lua_pushstring(L, "audio unavailable");
    return 2;
  }
  const auto err = rt->services().audio->playWavFile(fullPath);
  if (err != core::Error::Ok) {
    lua_pushnil(L);
    lua_pushstring(L, core::errorToString(err));
    return 2;
  }
  lua_pushboolean(L, 1);
  return 1;
}

int l_audio_stop(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  if (rt == nullptr || !rt->checkPermission(core::lua::kPermAudio, L, "audio")) return 2;
  if (rt->services().audio != nullptr) {
    rt->services().audio->stopPlayback();
  }
  lua_pushboolean(L, 1);
  return 1;
}

int l_audio_is_silent(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  const bool silent = (rt != nullptr && rt->services().audio != nullptr)
                          ? rt->services().audio->isSilent()
                          : true;
  lua_pushboolean(L, silent ? 1 : 0);
  return 1;
}

// ============================================================
// lily.gps.*
// ============================================================

int l_gps_fix(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  if (rt == nullptr || !rt->checkPermission(core::lua::kPermGps, L, "gps")) return 2;
  lua_newtable(L);
  if (rt->services().gps != nullptr) {
    const auto& s = rt->services().gps->snapshot();
    lua_pushboolean(L, s.hasFix ? 1 : 0);
    lua_setfield(L, -2, "valid");
    lua_pushnumber(L, static_cast<double>(s.latE7) / 1e7);
    lua_setfield(L, -2, "lat");
    lua_pushnumber(L, static_cast<double>(s.lonE7) / 1e7);
    lua_setfield(L, -2, "lon");
    lua_pushnumber(L, static_cast<double>(s.altitudeM));
    lua_setfield(L, -2, "alt_m");
    lua_pushnumber(L, static_cast<double>(s.speedMps) * 3.6);
    lua_setfield(L, -2, "speed_kmh");
    lua_pushnumber(L, static_cast<double>(s.courseDeg));
    lua_setfield(L, -2, "heading_deg");
    lua_pushinteger(L, s.satsUsed);
    lua_setfield(L, -2, "sats");
    lua_pushnumber(L, static_cast<double>(s.hdop));
    lua_setfield(L, -2, "hdop");
  } else {
    lua_pushboolean(L, 0);
    lua_setfield(L, -2, "valid");
  }
  return 1;
}

int l_gps_distance_m(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  if (rt == nullptr || !rt->checkPermission(core::lua::kPermGps, L, "gps")) return 2;
  const double lat1 = luaL_checknumber(L, 1);
  const double lon1 = luaL_checknumber(L, 2);
  const double lat2 = luaL_checknumber(L, 3);
  const double lon2 = luaL_checknumber(L, 4);
  lua_pushnumber(L, core::lua::haversineDistanceM(lat1, lon1, lat2, lon2));
  return 1;
}

int l_gps_bearing_deg(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  if (rt == nullptr || !rt->checkPermission(core::lua::kPermGps, L, "gps")) return 2;
  const double lat1 = luaL_checknumber(L, 1);
  const double lon1 = luaL_checknumber(L, 2);
  const double lat2 = luaL_checknumber(L, 3);
  const double lon2 = luaL_checknumber(L, 4);
  lua_pushnumber(L, core::lua::initialBearingDeg(lat1, lon1, lat2, lon2));
  return 1;
}

// ============================================================
// lily.radio.*
// ============================================================

int l_radio_info(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  if (rt == nullptr || !rt->checkPermission(core::lua::kPermRadio, L, "radio")) return 2;
  lua_newtable(L);
  if (rt->services().radio != nullptr) {
    const auto& cfg = rt->services().radio->config();
    const auto& m = rt->services().radio->metrics();
    lua_pushboolean(L, m.enabled ? 1 : 0);
    lua_setfield(L, -2, "enabled");
    lua_pushboolean(L, m.listenOnly ? 1 : 0);
    lua_setfield(L, -2, "listen_only");
    lua_pushnumber(L, static_cast<double>(cfg.freqKhz) / 1000.0);
    lua_setfield(L, -2, "freq_mhz");
    lua_pushnumber(L, static_cast<double>(cfg.bwHz) / 1000.0);
    lua_setfield(L, -2, "bw_khz");
    lua_pushinteger(L, cfg.sf);
    lua_setfield(L, -2, "sf");
    lua_pushinteger(L, cfg.crDenom);
    lua_setfield(L, -2, "cr");
    lua_pushinteger(L, cfg.txPowerDbm);
    lua_setfield(L, -2, "tx_dbm");
    lua_pushnumber(L, m.lastRssiDbm);
    lua_setfield(L, -2, "rssi_dbm");
    lua_pushnumber(L, m.lastSnrDb);
    lua_setfield(L, -2, "snr_db");
    lua_pushnumber(L, m.instantRssiDbm);
    lua_setfield(L, -2, "instant_rssi_dbm");
    lua_pushinteger(L, static_cast<lua_Integer>(m.rxCount));
    lua_setfield(L, -2, "rx_count");
    lua_pushinteger(L, static_cast<lua_Integer>(m.txCount));
    lua_setfield(L, -2, "tx_count");
  }
  return 1;
}

int l_radio_last_rx(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  if (rt == nullptr || !rt->checkPermission(core::lua::kPermRadio, L, "radio")) return 2;
  lua_newtable(L);
  auto* rad = rt->services().radio;
  if (rad != nullptr) {
    const size_t n = rad->packetLogCount();
    for (size_t i = n; i > 0; --i) {
      const auto* pkt = rad->packetLogAt(i - 1);
      if (pkt != nullptr && !pkt->isTx) {
        lua_pushboolean(L, 1);
        lua_setfield(L, -2, "valid");
        lua_pushnumber(L, pkt->rssiDbm);
        lua_setfield(L, -2, "rssi");
        lua_pushnumber(L, pkt->snrDb);
        lua_setfield(L, -2, "snr");
        lua_pushinteger(L, pkt->len);
        lua_setfield(L, -2, "len");
        lua_pushinteger(L, static_cast<lua_Integer>(millis() - pkt->timestampMs));
        lua_setfield(L, -2, "age_ms");
        char hex[65]{};
        const size_t show = pkt->len < 32 ? pkt->len : 32;
        for (size_t k = 0; k < show; ++k) {
          snprintf(hex + k * 2, 3, "%02X", pkt->data[k]);
        }
        lua_pushstring(L, hex);
        lua_setfield(L, -2, "hex");
        return 1;
      }
    }
  }
  lua_pushboolean(L, 0);
  lua_setfield(L, -2, "valid");
  return 1;
}

int l_radio_send_raw(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  if (rt == nullptr || !rt->checkPermission(core::lua::kPermRadio, L, "radio")) return 2;
  size_t len = 0;
  const char* data = luaL_checklstring(L, 1, &len);
  if (len == 0 || len > 200U) {
    lua_pushnil(L);
    lua_pushstring(L, "payload must be 1..200 bytes");
    return 2;
  }
  auto* rad = rt->services().radio;
  if (rad == nullptr || !rad->metrics().enabled) {
    lua_pushnil(L);
    lua_pushstring(L, "radio disabled");
    return 2;
  }
  if (rad->metrics().listenOnly) {
    lua_pushnil(L);
    lua_pushstring(L, "listen-only mode active");
    return 2;
  }
  if (!rt->allowRadioTxNow(millis())) {
    lua_pushnil(L);
    lua_pushstring(L, "rate limited (2s cooldown)");
    return 2;
  }
  const auto err = rad->transmit(reinterpret_cast<const uint8_t*>(data), len);
  if (err != core::Error::Ok) {
    lua_pushnil(L);
    lua_pushstring(L, core::errorToString(err));
    return 2;
  }
  lua_pushboolean(L, 1);
  return 1;
}

// ============================================================
// lily.mesh.*
// ============================================================

int l_mesh_info(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  if (rt == nullptr || !rt->checkPermission(core::lua::kPermMesh, L, "mesh")) return 2;
  lua_newtable(L);
  if (rt->services().mesh != nullptr) {
    const auto* m = rt->services().mesh;
    lua_pushstring(L, m->activeProtocol() == core::MeshProtocol::MeshCore ? "meshcore" : "meshtastic");
    lua_setfield(L, -2, "protocol");
    lua_pushinteger(L, static_cast<lua_Integer>(m->peerCount()));
    lua_setfield(L, -2, "node_count");
    lua_pushinteger(L, static_cast<lua_Integer>(m->channelCount()));
    lua_setfield(L, -2, "channel_count");
    lua_pushinteger(L, static_cast<lua_Integer>(m->totalUnreadCount()));
    lua_setfield(L, -2, "unread");
  }
  return 1;
}

int l_mesh_nodes(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  if (rt == nullptr || !rt->checkPermission(core::lua::kPermMesh, L, "mesh")) return 2;
  lua_newtable(L);
  if (rt->services().mesh == nullptr) return 1;
  const auto* m = rt->services().mesh;
  const size_t n = m->peerCount() < 16 ? m->peerCount() : 16;
  const time_t nowT = std::time(nullptr);
  const uint32_t wallNow = (nowT >= 1700000000L) ? static_cast<uint32_t>(nowT) : 0U;
  const uint32_t upNow = millis() / 1000U;
  for (size_t i = 0; i < n; ++i) {
    const auto* p = m->peerAt(i);
    if (p == nullptr) continue;
    const uint32_t refNow = (p->lastHeardSec >= 1700000000U && wallNow > 0U) ? wallNow : upNow;
    lua_newtable(L);
    char idHex[12];
    snprintf(idHex, sizeof(idHex), "!%08lx", static_cast<unsigned long>(p->nodeId));
    lua_pushstring(L, idHex);
    lua_setfield(L, -2, "id");
    lua_pushstring(L, p->longName[0] != '\0' ? p->longName : p->shortName);
    lua_setfield(L, -2, "name");
    lua_pushstring(L, p->shortName);
    lua_setfield(L, -2, "short_name");
    lua_pushnumber(L, p->lastRssiDbm);
    lua_setfield(L, -2, "rssi");
    lua_pushnumber(L, p->lastSnrDb);
    lua_setfield(L, -2, "snr");
    lua_pushinteger(L, static_cast<lua_Integer>(refNow >= p->lastHeardSec ? (refNow - p->lastHeardSec) : 0));
    lua_setfield(L, -2, "age_s");
    lua_pushboolean(L, p->hasPosition ? 1 : 0);
    lua_setfield(L, -2, "has_pos");
    lua_pushnumber(L, static_cast<double>(p->latE7) / 1e7);
    lua_setfield(L, -2, "lat");
    lua_pushnumber(L, static_cast<double>(p->lonE7) / 1e7);
    lua_setfield(L, -2, "lon");
    lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
  }
  return 1;
}

int l_mesh_channels(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  if (rt == nullptr || !rt->checkPermission(core::lua::kPermMesh, L, "mesh")) return 2;
  lua_newtable(L);
  if (rt->services().mesh == nullptr) return 1;
  const auto* m = rt->services().mesh;
  for (size_t i = 0; i < m->channelCount(); ++i) {
    const auto* ch = m->channelAt(i);
    if (ch == nullptr) continue;
    lua_newtable(L);
    lua_pushinteger(L, static_cast<lua_Integer>(i));
    lua_setfield(L, -2, "index");
    lua_pushinteger(L, static_cast<lua_Integer>(ch->id));
    lua_setfield(L, -2, "id");
    lua_pushstring(L, ch->name);
    lua_setfield(L, -2, "name");
    lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
  }
  return 1;
}

int l_mesh_send_text(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  if (rt == nullptr || !rt->checkPermission(core::lua::kPermMesh, L, "mesh")) return 2;
  const uint8_t chId = static_cast<uint8_t>(luaL_checkinteger(L, 1));
  size_t len = 0;
  const char* text = luaL_checklstring(L, 2, &len);
  if (len == 0 || len > 160U) {
    lua_pushnil(L);
    lua_pushstring(L, "message must be 1..160 chars");
    return 2;
  }
  if (rt->services().radio != nullptr && rt->services().radio->metrics().listenOnly) {
    lua_pushnil(L);
    lua_pushstring(L, "listen-only mode active");
    return 2;
  }
  if (!rt->allowMeshTxNow(millis())) {
    lua_pushnil(L);
    lua_pushstring(L, "rate limited (2s cooldown)");
    return 2;
  }
  if (rt->services().mesh == nullptr) {
    lua_pushnil(L);
    lua_pushstring(L, "mesh unavailable");
    return 2;
  }
  const auto err = rt->services().mesh->sendChannelMessage(chId, text);
  if (err != core::Error::Ok) {
    lua_pushnil(L);
    lua_pushstring(L, core::errorToString(err));
    return 2;
  }
  lua_pushboolean(L, 1);
  return 1;
}

// ============================================================
// lily.fs.* (Strictly Jailed to /apps/<slug>/data/)
// ============================================================

int l_fs_read(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  if (rt == nullptr || !rt->checkPermission(core::lua::kPermFs, L, "fs")) return 2;
  const char* rel = luaL_checkstring(L, 1);
  char dataPath[144];
  char readPath[144];
  if (!core::lua::resolveAppDataPath(rt->activeApp().slug, rel, dataPath, sizeof(dataPath)) ||
      !core::lua::resolveAppReadPath(rt->activeApp().slug, rel, readPath, sizeof(readPath))) {
    lua_pushnil(L);
    lua_pushstring(L, "invalid path");
    return 2;
  }

  auto* bsp = rt->services().bsp;
  if (bsp == nullptr) {
    lua_pushnil(L);
    lua_pushstring(L, "storage unavailable");
    return 2;
  }

  constexpr size_t kMaxRead = 32U * 1024U;
  auto* tmp = static_cast<char*>(heap_caps_malloc(kMaxRead + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (tmp == nullptr) {
    lua_pushnil(L);
    lua_pushstring(L, "out of memory");
    return 2;
  }

  size_t got = 0;
  bool found = false;
  if (rt->activeApp().fromLittleFs) {
    const char* target = LittleFS.exists(dataPath) ? dataPath : readPath;
    File f = LittleFS.open(target, FILE_READ);
    if (f && !f.isDirectory()) {
      got = f.read(reinterpret_cast<uint8_t*>(tmp), kMaxRead);
      f.close();
      found = true;
    } else if (f) {
      f.close();
    }
  } else if (bsp->storage().sdMounted()) {
    bsp::SpiGuard guard(bsp->spi(), 350);
    if (guard.acquired()) {
      const char* target = SD.exists(dataPath) ? dataPath : readPath;
      File f = SD.open(target, FILE_READ);
      if (f && !f.isDirectory()) {
        got = f.read(reinterpret_cast<uint8_t*>(tmp), kMaxRead);
        f.close();
        found = true;
      } else if (f) {
        f.close();
      }
    }
  }

  if (!found) {
    heap_caps_free(tmp);
    lua_pushnil(L);
    lua_pushstring(L, "not found");
    return 2;
  }
  lua_pushlstring(L, tmp, got);
  heap_caps_free(tmp);
  return 1;
}

int fsWriteInternal(lua_State* L, bool append) {
  auto* rt = LuaRuntime::fromState(L);
  if (rt == nullptr || !rt->checkPermission(core::lua::kPermFs, L, "fs")) return 2;
  const char* rel = luaL_checkstring(L, 1);
  size_t len = 0;
  const char* data = luaL_checklstring(L, 2, &len);
  if (len > core::lua::kLuaMaxFileWriteBytes) {
    lua_pushnil(L);
    lua_pushstring(L, "write exceeds 64 KB limit");
    return 2;
  }
  char dataPath[144];
  if (!core::lua::resolveAppDataPath(rt->activeApp().slug, rel, dataPath, sizeof(dataPath))) {
    lua_pushnil(L);
    lua_pushstring(L, "invalid path");
    return 2;
  }

  auto* bsp = rt->services().bsp;
  if (bsp == nullptr) {
    lua_pushnil(L);
    lua_pushstring(L, "storage unavailable");
    return 2;
  }

  bool ok = false;
  const char* mode = append ? FILE_APPEND : FILE_WRITE;
  if (rt->activeApp().fromLittleFs) {
    ensureParentDirsLfs(dataPath);
    File f = LittleFS.open(dataPath, mode);
    if (f) {
      ok = (f.write(reinterpret_cast<const uint8_t*>(data), len) == len);
      f.close();
    }
  } else if (bsp->storage().sdMounted()) {
    bsp::SpiGuard guard(bsp->spi(), 400);
    if (guard.acquired()) {
      ensureParentDirsSd(dataPath);
      File f = SD.open(dataPath, mode);
      if (f) {
        ok = (f.write(reinterpret_cast<const uint8_t*>(data), len) == len);
        f.close();
      }
    }
  }

  if (!ok) {
    lua_pushnil(L);
    lua_pushstring(L, "write failed");
    return 2;
  }
  lua_pushboolean(L, 1);
  return 1;
}

int l_fs_write(lua_State* L) { return fsWriteInternal(L, false); }
int l_fs_append(lua_State* L) { return fsWriteInternal(L, true); }

int l_fs_exists(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  if (rt == nullptr || !rt->checkPermission(core::lua::kPermFs, L, "fs")) return 2;
  const char* rel = luaL_checkstring(L, 1);
  char dataPath[144];
  char readPath[144];
  if (!core::lua::resolveAppDataPath(rt->activeApp().slug, rel, dataPath, sizeof(dataPath)) ||
      !core::lua::resolveAppReadPath(rt->activeApp().slug, rel, readPath, sizeof(readPath))) {
    lua_pushboolean(L, 0);
    return 1;
  }
  auto* bsp = rt->services().bsp;
  bool ex = false;
  if (bsp != nullptr) {
    if (rt->activeApp().fromLittleFs) {
      ex = LittleFS.exists(dataPath) || LittleFS.exists(readPath);
    } else if (bsp->storage().sdMounted()) {
      bsp::SpiGuard guard(bsp->spi(), 250);
      if (guard.acquired()) {
        ex = SD.exists(dataPath) || SD.exists(readPath);
      }
    }
  }
  lua_pushboolean(L, ex ? 1 : 0);
  return 1;
}

int l_fs_list(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  if (rt == nullptr || !rt->checkPermission(core::lua::kPermFs, L, "fs")) return 2;
  const char* relDir = luaL_optstring(L, 1, "");
  char dirPath[144];
  if (!core::lua::resolveAppDataDir(rt->activeApp().slug, relDir, dirPath, sizeof(dirPath))) {
    lua_pushnil(L);
    lua_pushstring(L, "invalid dir");
    return 2;
  }
  lua_newtable(L);
  auto* bsp = rt->services().bsp;
  if (bsp == nullptr) return 1;

  char names[32][40]{};
  size_t count = 0;
  if (rt->activeApp().fromLittleFs) {
    File dir = LittleFS.open(dirPath);
    if (dir && dir.isDirectory()) {
      File e = dir.openNextFile();
      while (e && count < 32) {
        const char* b = baseName(e.name());
        if (b[0] != '\0') snprintf(names[count++], 40, "%s", b);
        e.close();
        e = dir.openNextFile();
      }
    }
    if (dir) dir.close();
  } else if (bsp->storage().sdMounted()) {
    bsp::SpiGuard guard(bsp->spi(), 350);
    if (guard.acquired()) {
      File dir = SD.open(dirPath);
      if (dir && dir.isDirectory()) {
        File e = dir.openNextFile();
        while (e && count < 32) {
          const char* b = baseName(e.name());
          if (b[0] != '\0') snprintf(names[count++], 40, "%s", b);
          e.close();
          e = dir.openNextFile();
        }
      }
      if (dir) dir.close();
    }
  }

  for (size_t i = 0; i < count; ++i) {
    lua_pushstring(L, names[i]);
    lua_rawseti(L, -2, static_cast<lua_Integer>(i + 1));
  }
  return 1;
}

int l_fs_remove(lua_State* L) {
  auto* rt = LuaRuntime::fromState(L);
  if (rt == nullptr || !rt->checkPermission(core::lua::kPermFs, L, "fs")) return 2;
  const char* rel = luaL_checkstring(L, 1);
  char dataPath[144];
  if (!core::lua::resolveAppDataPath(rt->activeApp().slug, rel, dataPath, sizeof(dataPath))) {
    lua_pushboolean(L, 0);
    return 1;
  }
  auto* bsp = rt->services().bsp;
  bool ok = false;
  if (bsp != nullptr) {
    if (rt->activeApp().fromLittleFs) {
      ok = LittleFS.remove(dataPath);
    } else if (bsp->storage().sdMounted()) {
      bsp::SpiGuard guard(bsp->spi(), 300);
      if (guard.acquired()) {
        ok = SD.remove(dataPath);
      }
    }
  }
  lua_pushboolean(L, ok ? 1 : 0);
  return 1;
}

void pushSubtable(lua_State* L, const char* name, const luaL_Reg* funcs) {
  lua_newtable(L);
  luaL_setfuncs(L, funcs, 0);
  lua_setfield(L, -2, name);
}

}  // namespace

void LuaRuntime::registerBindings() {
  static constexpr luaL_Reg kUiFuncs[] = {
      {"set_title", l_ui_set_title},
      {"clear", l_ui_clear},
      {"section", l_ui_section},
      {"card", l_ui_card},
      {"end_card", l_ui_end_card},
      {"label", l_ui_label},
      {"row", l_ui_row},
      {"button", l_ui_button},
      {"toggle", l_ui_toggle},
      {"slider", l_ui_slider},
      {"input", l_ui_input},
      {"progress", l_ui_progress},
      {"set_text", l_ui_set_text},
      {"set_value", l_ui_set_value},
      {"get_text", l_ui_get_text},
      {"toast", l_ui_toast},
      {nullptr, nullptr},
  };

  static constexpr luaL_Reg kGfxFuncs[] = {
      {"open", l_gfx_open},
      {"width", l_gfx_width},
      {"height", l_gfx_height},
      {"rgb", l_gfx_rgb},
      {"clear", l_gfx_clear},
      {"pixel", l_gfx_pixel},
      {"line", l_gfx_line},
      {"rect", l_gfx_rect},
      {"round_rect", l_gfx_round_rect},
      {"circle", l_gfx_circle},
      {"text", l_gfx_text},
      {"present", l_gfx_present},
      {nullptr, nullptr},
  };

  static constexpr luaL_Reg kSysFuncs[] = {
      {"millis", l_sys_millis},
      {"uptime_s", l_sys_uptime_s},
      {"set_tick_ms", l_sys_set_tick_ms},
      {"exit", l_sys_exit},
      {"log", l_sys_log},
      {"battery", l_sys_battery},
      {"clock", l_sys_clock},
      {"node", l_sys_node},
      {"mem", l_sys_mem},
      {nullptr, nullptr},
  };

  static constexpr luaL_Reg kAudioFuncs[] = {
      {"beep", l_audio_beep},
      {"tone", l_audio_tone},
      {"play_wav", l_audio_play_wav},
      {"stop", l_audio_stop},
      {"is_silent", l_audio_is_silent},
      {nullptr, nullptr},
  };

  static constexpr luaL_Reg kGpsFuncs[] = {
      {"fix", l_gps_fix},
      {"distance_m", l_gps_distance_m},
      {"bearing_deg", l_gps_bearing_deg},
      {nullptr, nullptr},
  };

  static constexpr luaL_Reg kRadioFuncs[] = {
      {"info", l_radio_info},
      {"last_rx", l_radio_last_rx},
      {"send_raw", l_radio_send_raw},
      {nullptr, nullptr},
  };

  static constexpr luaL_Reg kMeshFuncs[] = {
      {"info", l_mesh_info},
      {"nodes", l_mesh_nodes},
      {"channels", l_mesh_channels},
      {"send_text", l_mesh_send_text},
      {nullptr, nullptr},
  };

  static constexpr luaL_Reg kFsFuncs[] = {
      {"read", l_fs_read},
      {"write", l_fs_write},
      {"append", l_fs_append},
      {"exists", l_fs_exists},
      {"list", l_fs_list},
      {"remove", l_fs_remove},
      {nullptr, nullptr},
  };

  lua_newtable(L_);
  pushSubtable(L_, "ui", kUiFuncs);
  pushSubtable(L_, "gfx", kGfxFuncs);
  pushSubtable(L_, "sys", kSysFuncs);
  pushSubtable(L_, "audio", kAudioFuncs);
  pushSubtable(L_, "gps", kGpsFuncs);
  pushSubtable(L_, "radio", kRadioFuncs);
  pushSubtable(L_, "mesh", kMeshFuncs);
  pushSubtable(L_, "fs", kFsFuncs);
  lua_setglobal(L_, "lily");
}

}  // namespace lily::lua
