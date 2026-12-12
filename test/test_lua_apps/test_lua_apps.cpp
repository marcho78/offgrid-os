#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <lua.hpp>
#include <unity.h>
#include "lily/core/lua_app_types.hpp"

using namespace lily::core::lua;

namespace {

void openSandboxLibs(lua_State* L) {
  luaL_requiref(L, "_G", luaopen_base, 1);
  lua_pop(L, 1);
  // Strip file/loader globals from base
  static constexpr const char* kStripBase[] = {"dofile", "loadfile"};
  for (const char* name : kStripBase) {
    lua_pushnil(L);
    lua_setglobal(L, name);
  }
  luaL_requiref(L, LUA_STRLIBNAME, luaopen_string, 1);
  lua_pop(L, 1);
  luaL_requiref(L, LUA_TABLIBNAME, luaopen_table, 1);
  lua_pop(L, 1);
  luaL_requiref(L, LUA_MATHLIBNAME, luaopen_math, 1);
  lua_pop(L, 1);
  luaL_requiref(L, LUA_UTF8LIBNAME, luaopen_utf8, 1);
  lua_pop(L, 1);
  luaL_requiref(L, LUA_COLIBNAME, luaopen_coroutine, 1);
  lua_pop(L, 1);
}

void watchdogHook(lua_State* L, lua_Debug* ar) {
  (void)ar;
  luaL_error(L, "watchdog: script exceeded execution budget");
}

std::string readTextFile(const char* path) {
  std::ifstream f(path);
  if (!f.is_open()) return "";
  std::ostringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

int stubReturnZero(lua_State* L) {
  lua_pushinteger(L, 1);
  return 1;
}

int stubReturnTrue(lua_State* L) {
  lua_pushboolean(L, 1);
  return 1;
}

int stubReturnEmptyStr(lua_State* L) {
  lua_pushstring(L, "915");
  return 1;
}

int stubReturnTable(lua_State* L) {
  lua_newtable(L);
  lua_pushboolean(L, 1);
  lua_setfield(L, -2, "enabled");
  lua_pushboolean(L, 1);
  lua_setfield(L, -2, "valid");
  lua_pushnumber(L, 915.0);
  lua_setfield(L, -2, "freq_mhz");
  lua_pushnumber(L, -85.0);
  lua_setfield(L, -2, "instant_rssi_dbm");
  lua_pushnumber(L, -82.0);
  lua_setfield(L, -2, "rssi");
  lua_pushnumber(L, 7.5);
  lua_setfield(L, -2, "snr");
  lua_pushinteger(L, 11);
  lua_setfield(L, -2, "sf");
  lua_pushnumber(L, 250.0);
  lua_setfield(L, -2, "bw_khz");
  lua_pushnumber(L, 34.05);
  lua_setfield(L, -2, "lat");
  lua_pushnumber(L, -118.24);
  lua_setfield(L, -2, "lon");
  lua_pushinteger(L, 9);
  lua_setfield(L, -2, "sats");
  return 1;
}

int stubReturnNil(lua_State* L) {
  lua_pushnil(L);
  return 1;
}

int stubNoop(lua_State*) { return 0; }

void installMockLilyApi(lua_State* L) {
  lua_newtable(L);

  // ui
  lua_newtable(L);
  static constexpr const char* kUiIds[] = {"section", "card",    "label",  "row",
                                           "button",  "toggle",  "slider", "input",
                                           "progress"};
  for (const char* k : kUiIds) {
    lua_pushcfunction(L, stubReturnZero);
    lua_setfield(L, -2, k);
  }
  static constexpr const char* kUiNoops[] = {"set_title", "clear", "end_card",
                                             "set_text",  "set_value", "toast"};
  for (const char* k : kUiNoops) {
    lua_pushcfunction(L, stubNoop);
    lua_setfield(L, -2, k);
  }
  lua_pushcfunction(L, stubReturnEmptyStr);
  lua_setfield(L, -2, "get_text");
  lua_setfield(L, -2, "ui");

  // gfx
  lua_newtable(L);
  static constexpr const char* kGfxNoops[] = {"clear", "pixel",  "line",   "rect",
                                              "round_rect", "circle", "text", "present"};
  for (const char* k : kGfxNoops) {
    lua_pushcfunction(L, stubNoop);
    lua_setfield(L, -2, k);
  }
  lua_pushcfunction(L, stubReturnTrue);
  lua_setfield(L, -2, "open");
  lua_pushcfunction(L, stubReturnZero);
  lua_setfield(L, -2, "width");
  lua_pushcfunction(L, stubReturnZero);
  lua_setfield(L, -2, "height");
  lua_setfield(L, -2, "gfx");

  // sys
  lua_newtable(L);
  lua_pushcfunction(L, stubReturnZero);
  lua_setfield(L, -2, "millis");
  lua_pushcfunction(L, stubNoop);
  lua_setfield(L, -2, "set_tick_ms");
  lua_pushcfunction(L, stubNoop);
  lua_setfield(L, -2, "exit");
  lua_pushcfunction(L, stubNoop);
  lua_setfield(L, -2, "log");
  lua_setfield(L, -2, "sys");

  // audio
  lua_newtable(L);
  lua_pushcfunction(L, stubReturnTrue);
  lua_setfield(L, -2, "beep");
  lua_pushcfunction(L, stubReturnTrue);
  lua_setfield(L, -2, "tone");
  lua_pushcfunction(L, stubReturnTrue);
  lua_setfield(L, -2, "stop");
  lua_pushcfunction(L, stubReturnNil);
  lua_setfield(L, -2, "is_silent");
  lua_setfield(L, -2, "audio");

  // gps
  lua_newtable(L);
  lua_pushcfunction(L, stubReturnTable);
  lua_setfield(L, -2, "fix");
  lua_pushcfunction(L, stubReturnZero);
  lua_setfield(L, -2, "distance_m");
  lua_pushcfunction(L, stubReturnZero);
  lua_setfield(L, -2, "bearing_deg");
  lua_setfield(L, -2, "gps");

  // radio
  lua_newtable(L);
  lua_pushcfunction(L, stubReturnTable);
  lua_setfield(L, -2, "info");
  lua_pushcfunction(L, stubReturnTable);
  lua_setfield(L, -2, "last_rx");
  lua_setfield(L, -2, "radio");

  // fs
  lua_newtable(L);
  lua_pushcfunction(L, stubReturnNil);
  lua_setfield(L, -2, "read");
  lua_pushcfunction(L, stubReturnTrue);
  lua_setfield(L, -2, "write");
  lua_setfield(L, -2, "fs");

  lua_setglobal(L, "lily");
}

}  // namespace

void test_manifest_json_valid_and_permissions() {
  const char* json = R"({
    "id": "signal_meter",
    "name": "Signal Meter",
    "version": "1.2.0",
    "author": "LilyOS",
    "description": "Live LoRa \"RSSI\" & SNR meter",
    "category": "radio",
    "icon": "radio",
    "entry": "main.lua",
    "api": 1,
    "permissions": ["radio", "gps", "audio", "fs"],
    "extra_ignored": {"nested": [1, true, null, "ok"]}
  })";

  LuaAppManifest m{};
  TEST_ASSERT_TRUE(parseLuaManifestJson(json, "signal_meter", m));
  TEST_ASSERT_TRUE(m.valid);
  TEST_ASSERT_EQUAL_STRING("signal_meter", m.slug);
  TEST_ASSERT_EQUAL_STRING("signal_meter", m.id);
  TEST_ASSERT_EQUAL_STRING("Signal Meter", m.name);
  TEST_ASSERT_EQUAL_STRING("1.2.0", m.version);
  TEST_ASSERT_EQUAL_STRING("LilyOS", m.author);
  TEST_ASSERT_EQUAL_STRING("Live LoRa \"RSSI\" & SNR meter", m.description);
  TEST_ASSERT_EQUAL_STRING("main.lua", m.entry);
  TEST_ASSERT_EQUAL_UINT8(1, m.apiVersion);
  TEST_ASSERT_EQUAL(static_cast<int>(LuaAppIcon::Radio), static_cast<int>(m.icon));
  TEST_ASSERT_TRUE(m.hasPerm(kPermRadio));
  TEST_ASSERT_TRUE(m.hasPerm(kPermGps));
  TEST_ASSERT_TRUE(m.hasPerm(kPermAudio));
  TEST_ASSERT_TRUE(m.hasPerm(kPermFs));
  TEST_ASSERT_FALSE(m.hasPerm(kPermMesh));

  char summary[64] = "";
  formatPermissionsSummary(m.permissions, summary, sizeof(summary));
  TEST_ASSERT_EQUAL_STRING("Radio, GPS, Audio, Storage", summary);

  formatPermissionsSummary(kPermNone, summary, sizeof(summary));
  TEST_ASSERT_EQUAL_STRING("None (Sandbox)", summary);
}

void test_manifest_json_rejects_invalid_cases() {
  LuaAppManifest m{};

  // Missing required name
  TEST_ASSERT_FALSE(parseLuaManifestJson(R"({"id":"foo","entry":"main.lua"})", "foo", m));
  // Bad folder slug
  TEST_ASSERT_FALSE(parseLuaManifestJson(R"({"name":"Bad"})", "../escape", m));
  TEST_ASSERT_FALSE(parseLuaManifestJson(R"({"name":"Bad"})", "UpperCase", m));
  // Traversal in entry
  TEST_ASSERT_FALSE(
      parseLuaManifestJson(R"({"name":"Evil","entry":"../other/main.lua"})", "evil", m));
  // Non-lua entry
  TEST_ASSERT_FALSE(parseLuaManifestJson(R"({"name":"Evil","entry":"main.txt"})", "evil", m));
  // Unsupported API version
  TEST_ASSERT_FALSE(parseLuaManifestJson(R"({"name":"Future","api":2})", "future", m));
  // Malformed JSON
  TEST_ASSERT_FALSE(parseLuaManifestJson("{not valid json", "bad", m));
}

void test_jailed_path_resolution() {
  char out[128] = "";

  TEST_ASSERT_TRUE(resolveAppReadPath("snake", "main.lua", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("/apps/snake/main.lua", out);

  TEST_ASSERT_TRUE(resolveAppDataPath("snake", "highscore.txt", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("/apps/snake/data/highscore.txt", out);

  TEST_ASSERT_TRUE(resolveAppDataPath("snake", "sub/save.json", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("/apps/snake/data/sub/save.json", out);

  TEST_ASSERT_TRUE(resolveAppDataDir("snake", "", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("/apps/snake/data", out);

  TEST_ASSERT_TRUE(resolveAppWavPath("morse_keyer", "beep.wav", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("/apps/morse_keyer/beep.wav", out);

  TEST_ASSERT_TRUE(resolveAppWavPath("morse_keyer", "/memos/clip1.wav", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("/memos/clip1.wav", out);

  // Reject path traversal & absolute escape attempts
  TEST_ASSERT_FALSE(resolveAppReadPath("snake", "../other/main.lua", out, sizeof(out)));
  TEST_ASSERT_FALSE(resolveAppReadPath("snake", "/etc/passwd", out, sizeof(out)));
  TEST_ASSERT_FALSE(resolveAppDataPath("snake", "sub/../../notes/a.txt", out, sizeof(out)));
  TEST_ASSERT_FALSE(resolveAppDataPath("snake", "foo\\bar.txt", out, sizeof(out)));
  TEST_ASSERT_FALSE(resolveAppDataPath("snake", "foo//bar.txt", out, sizeof(out)));
  TEST_ASSERT_FALSE(resolveAppWavPath("snake", "/memos/../secret.wav", out, sizeof(out)));
  TEST_ASSERT_FALSE(resolveAppWavPath("snake", "notes.txt", out, sizeof(out)));
}

void test_canvas_rgb565_drawing_and_clipping() {
  constexpr int16_t kW = 64;
  constexpr int16_t kH = 48;
  std::vector<uint16_t> buf(static_cast<size_t>(kW * kH), 0U);
  CanvasRgb565 gfx(buf.data(), kW, kH);

  const uint16_t red565 = rgb888ToRgb565(0xFF0000U);
  const uint16_t green565 = rgb888ToRgb565(0x00FF00U);
  const uint16_t white565 = rgb888ToRgb565(0xFFFFFFU);

  TEST_ASSERT_EQUAL_HEX16(0xF800U, red565);
  TEST_ASSERT_EQUAL_HEX16(0x07E0U, green565);
  TEST_ASSERT_EQUAL_HEX16(0xFFFFU, white565);

  gfx.clear(0x000000U);
  // Out-of-bounds calls must clip silently without crashing
  gfx.pixel(-10, -5, 0xFF0000U);
  gfx.pixel(100, 100, 0xFF0000U);
  gfx.line(-20, -20, 80, 70, 0x00FF00U);
  gfx.rect(-5, 10, 20, 10, 0xFF0000U, true);
  gfx.roundRect(10, 10, 24, 16, 4, 0xFFFFFFU, true);
  gfx.circle(32, 24, 12, 0x00FF00U, false);
  gfx.text(2, 2, "Hi 915!", 0xFFFFFFU, 1);
  gfx.text(50, 42, "Clipped", 0xFFFFFFU, 2);

  // Inside filled rect (0..14, 10..19) should be red or overwritten by roundRect
  TEST_ASSERT_EQUAL_HEX16(red565, buf[12 * kW + 2]);
  // Inside filled roundRect center should be white
  TEST_ASSERT_EQUAL_HEX16(white565, buf[18 * kW + 20]);
}

void test_gps_haversine_and_bearing() {
  // ~1 degree latitude at equator is ~111.195 km, bearing due North (0 deg)
  const double d = haversineDistanceM(0.0, 0.0, 1.0, 0.0);
  TEST_ASSERT_TRUE(d > 111000.0 && d < 111400.0);
  const double bNorth = initialBearingDeg(0.0, 0.0, 1.0, 0.0);
  TEST_ASSERT_TRUE(bNorth < 0.1 || bNorth > 359.9);
  const double bEast = initialBearingDeg(0.0, 0.0, 0.0, 1.0);
  TEST_ASSERT_TRUE(std::fabs(bEast - 90.0) < 0.1);
}

void test_lua_vm_sandbox_budget_and_watchdog() {
  LuaAllocBudget budget{};
  budget.reset(64U * 1024U);  // Tight 64 KB cap for fast OOM test

  lua_State* L = lua_newstate(LuaAllocBudget::luaAllocThunk, &budget);
  TEST_ASSERT_NOT_NULL(L);
  openSandboxLibs(L);
  TEST_ASSERT_TRUE(budget.usedBytes > 0);
  TEST_ASSERT_TRUE(budget.usedBytes < budget.limitBytes);

  // 1. Dangerous globals must be absent
  const char* checkSandbox = R"(
    assert(io == nil, "io must be nil")
    assert(debug == nil, "debug must be nil")
    assert(package == nil, "package must be nil")
    assert(os == nil, "raw os must be nil")
    assert(dofile == nil, "dofile must be nil")
    assert(loadfile == nil, "loadfile must be nil")
    assert(math.floor(34.052235 * 1e6) == 34052235, "64-bit precision")
    return 42
  )";
  TEST_ASSERT_EQUAL_INT(LUA_OK, luaL_loadstring(L, checkSandbox));
  TEST_ASSERT_EQUAL_INT(LUA_OK, lua_pcall(L, 0, 1, 0));
  TEST_ASSERT_EQUAL_INT64(42, lua_tointeger(L, -1));
  lua_pop(L, 1);

  // 2. Infinite loop must trip instruction watchdog and recover cleanly
  lua_sethook(L, watchdogHook, LUA_MASKCOUNT, 5000);
  TEST_ASSERT_EQUAL_INT(LUA_OK, luaL_loadstring(L, "while true do end"));
  const int loopStatus = lua_pcall(L, 0, 0, 0);
  lua_sethook(L, nullptr, 0, 0);
  TEST_ASSERT_EQUAL_INT(LUA_ERRRUN, loopStatus);
  const char* loopErr = lua_tostring(L, -1);
  TEST_ASSERT_NOT_NULL(loopErr);
  TEST_ASSERT_NOT_NULL(strstr(loopErr, "watchdog"));
  lua_pop(L, 1);

  // 3. Memory bomb must hit budget limit cleanly without crashing
  const char* memBomb = R"(
    local t = {}
    for i = 1, 200 do
      t[i] = string.rep("A", 1024)
    end
  )";
  TEST_ASSERT_EQUAL_INT(LUA_OK, luaL_loadstring(L, memBomb));
  const int memStatus = lua_pcall(L, 0, 0, 0);
  TEST_ASSERT_EQUAL_INT(LUA_ERRMEM, memStatus);
  TEST_ASSERT_TRUE(budget.allocFailures > 0);
  TEST_ASSERT_TRUE(budget.usedBytes <= budget.limitBytes);
  lua_pop(L, 1);

  // 4. Closing VM must free 100% of tracked bytes
  lua_close(L);
  TEST_ASSERT_EQUAL_UINT32(0, static_cast<uint32_t>(budget.usedBytes));
}

void test_starter_apps_manifests_and_lua_smoke() {
  static constexpr const char* kSlugs[] = {"signal_meter", "calculator", "morse_keyer", "snake"};

  for (const char* slug : kSlugs) {
    const std::string manPath = std::string("examples/lua_apps/") + slug + "/manifest.json";
    const std::string luaPath = std::string("examples/lua_apps/") + slug + "/main.lua";
    const std::string manJson = readTextFile(manPath.c_str());
    const std::string luaSrc = readTextFile(luaPath.c_str());

    TEST_ASSERT_TRUE_MESSAGE(!manJson.empty(), manPath.c_str());
    TEST_ASSERT_TRUE_MESSAGE(!luaSrc.empty(), luaPath.c_str());

    LuaAppManifest m{};
    TEST_ASSERT_TRUE_MESSAGE(parseLuaManifestJson(manJson.c_str(), slug, m), slug);
    TEST_ASSERT_EQUAL_STRING(slug, m.id);

    LuaAllocBudget budget{};
    budget.reset(kLuaDefaultMemLimitBytes);
    lua_State* L = lua_newstate(LuaAllocBudget::luaAllocThunk, &budget);
    TEST_ASSERT_NOT_NULL(L);
    openSandboxLibs(L);
    installMockLilyApi(L);

    lua_sethook(L, watchdogHook, LUA_MASKCOUNT, kLuaWatchdogInstructionSlice);
    TEST_ASSERT_EQUAL_INT_MESSAGE(LUA_OK, luaL_loadbuffer(L, luaSrc.data(), luaSrc.size(), slug),
                                  lua_tostring(L, -1));
    TEST_ASSERT_EQUAL_INT_MESSAGE(LUA_OK, lua_pcall(L, 0, 0, 0), lua_tostring(L, -1));

    // Call on_init()
    lua_getglobal(L, "on_init");
    TEST_ASSERT_TRUE_MESSAGE(lua_isfunction(L, -1), slug);
    TEST_ASSERT_EQUAL_INT_MESSAGE(LUA_OK, lua_pcall(L, 0, 0, 0), lua_tostring(L, -1));

    // Call optional on_tick(50), on_draw(), on_key(" "), on_trackball("right", 1)
    lua_getglobal(L, "on_tick");
    if (lua_isfunction(L, -1)) {
      lua_pushinteger(L, 50);
      TEST_ASSERT_EQUAL_INT_MESSAGE(LUA_OK, lua_pcall(L, 1, 0, 0), lua_tostring(L, -1));
    } else {
      lua_pop(L, 1);
    }

    lua_getglobal(L, "on_draw");
    if (lua_isfunction(L, -1)) {
      TEST_ASSERT_EQUAL_INT_MESSAGE(LUA_OK, lua_pcall(L, 0, 0, 0), lua_tostring(L, -1));
    } else {
      lua_pop(L, 1);
    }

    lua_getglobal(L, "on_trackball");
    if (lua_isfunction(L, -1)) {
      lua_pushstring(L, "right");
      lua_pushinteger(L, 1);
      TEST_ASSERT_EQUAL_INT_MESSAGE(LUA_OK, lua_pcall(L, 2, 0, 0), lua_tostring(L, -1));
    } else {
      lua_pop(L, 1);
    }

    lua_getglobal(L, "on_key");
    if (lua_isfunction(L, -1)) {
      lua_pushstring(L, " ");
      lua_pushinteger(L, ' ');
      TEST_ASSERT_EQUAL_INT_MESSAGE(LUA_OK, lua_pcall(L, 2, 0, 0), lua_tostring(L, -1));
    } else {
      lua_pop(L, 1);
    }

    // Verify reasonable PSRAM footprint (< 64 KB) and zero leak on close
    TEST_ASSERT_TRUE(budget.peakBytes < 64U * 1024U);
    lua_close(L);
    TEST_ASSERT_EQUAL_UINT32(0, static_cast<uint32_t>(budget.usedBytes));
  }
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_manifest_json_valid_and_permissions);
  RUN_TEST(test_manifest_json_rejects_invalid_cases);
  RUN_TEST(test_jailed_path_resolution);
  RUN_TEST(test_canvas_rgb565_drawing_and_clipping);
  RUN_TEST(test_gps_haversine_and_bearing);
  RUN_TEST(test_lua_vm_sandbox_budget_and_watchdog);
  RUN_TEST(test_starter_apps_manifests_and_lua_smoke);
  return UNITY_END();
}
