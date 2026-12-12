# Task List: `lua-apps` (Module 8)

Commit discipline: **Implement → Test → Verify → Commit on `main` → Next task.**

---

## Task 1: Vendor Lua 5.4.7 (`lib/lua_vm`) + Portable Lua App Core & Sandbox TDD (`lib/core` + `test_lua_apps`)

**Description:** Vendor official MIT-licensed Lua 5.4.7 C sources into `lib/lua_vm/` (shared by `tdeck_plus` and `native`), implement portable `lib/core/include/lily/core/lua_app_types.hpp` (manifest schema & parser, permission flags, jailed path resolver, memory budget tracker, RGB565 2D canvas rasterizer + 5×7 font), and prove sandbox safety (blocked globals, OOM cap, instruction watchdog, error reporting) via `test/test_lua_apps/test_lua_apps.cpp`.

**Acceptance criteria:**
- [x] Official Lua 5.4.7 compiles cleanly in both `env:native` and `env:tdeck_plus` (`lib/lua_vm`)
- [x] `parseLuaManifestJson` validates required fields, slugs, safe relative `entry`, `api == 1`, icon enum, and permission bitmask
- [x] `resolveAppReadPath` & `resolveAppDataPath` reject `..`, leading `/`, `\`, and overlong paths
- [x] `CanvasRgb565` draws clipped pixels/lines/rects/round-rects/circles/5×7 text safely
- [x] Real Lua 5.4.7 VM native tests confirm blocked globals, `256 KB` memory-cap recovery, infinite-loop watchdog abort, and syntax/runtime error diagnostics

**Verification:**
- [x] Tests pass: `pio test -e native` (81/81 green under `-Wall -Wextra -Werror`)

**Dependencies:** None

---

## Task 2: Sandboxed Lua Runtime, `lily.*` API Bindings & `LuaAppManager` (`lib/lua_apps`)

**Description:** Implement `LuaAppManager` (SD `/apps/<slug>/manifest.json` + LittleFS fallback discovery, PSRAM catalog, install/uninstall), `LuaRuntime` (PSRAM `256 KB` allocator, instruction + time watchdog, sandboxed stdlib, rolling 16-line console, protected lifecycle dispatch), and full permission-gated `lily.*` C-to-Lua bindings (`ui`, `gfx`, `sys`, `audio`, `gps`, `radio`, `mesh`, jailed `fs`).

**Acceptance criteria:**
- [x] `LuaAppManager` discovers up to 24 sorted apps in PSRAM with scoped `bsp::SpiGuard`
- [x] `LuaRuntime` allocates VM + canvas strictly in PSRAM and frees 100% on teardown (zero leaks)
- [x] All `lily.ui` widget creation/update/callback routing works via generation-guarded handle table
- [x] All `lily.gfx` primitives render into `320 × 220` PSRAM RGB565 buffer via `CanvasRgb565`
- [x] Permission-gated `lily.audio`, `lily.gps`, `lily.radio`, `lily.mesh`, `lily.fs` obey `listen_only`, rate limits, and `/apps/<slug>/data/` write jail

**Verification:**
- [x] Tests pass: `pio test -e native` (81/81 passed)
- [x] Build succeeds: `pio run -e tdeck_plus` (0 warnings in LilyOS code)

**Dependencies:** Task 1

---

## Task 3: Live `Apps` Library, App Inspector, `LuaAppRunnerScreen` (+ Crash Dialog) & Shell Wiring

**Description:** Replace placeholder SD apps section via `LuaAppsScreen` (`ScreenId::Apps` override with live SD apps, `Rescan [R]`, `Install Starter Apps`, App Inspector, `View Code`, two-tap `Uninstall`), build `LuaAppRunnerScreen` (`ScreenId::LuaAppRunner` hosting Native UI / 2D Canvas + OS-reserved exit + Apple+M3 Crash Dialog), hook installed Lua apps into Universal Search, and wire everything into `src/main.cpp` (`LilyOS 0.8.0`).

**Acceptance criteria:**
- [x] `Apps` screen shows live SD apps with icons, versions, inspector, read-only code viewer, and uninstall
- [x] `LuaAppRunnerScreen` runs both Native UI and 2D Canvas apps cleanly, intercepts OS exit (`Esc`/Back in UI; Long-press Trackball / Double-Esc in Canvas), and renders Crash Dialog (`Retry [R]` / `Close [Esc]`) on any Lua error/watchdog/OOM
- [x] Universal Search dynamically includes discovered SD apps and launches them directly
- [x] `src/main.cpp` forwards live radio RX / mesh messages cleanly and adds serial smoke command for live verification

**Verification:**
- [x] Tests pass: `pio test -e native` (81/81 passed)
- [x] Build succeeds: `pio run -e tdeck_plus` (0 warnings in Module 8 code; Flash 38.2%, RAM 20.3%)

**Dependencies:** Task 2

---

## Task 4: 4 Starter SD Apps, Developer Guide (`docs/LUA-APP-API.md`) & Full Hardware Verification

**Description:** Author the 4 starter apps (`signal_meter`, `calculator`, `morse_keyer`, `snake`) in `examples/lua_apps/`, embed them in `starter_apps_bundle.cpp` for one-tap SD installation, validate all 4 scripts in `test_lua_apps`, write `docs/LUA-APP-API.md`, flash to T-Deck Plus (`/dev/ttyACM0`), and verify all 4 apps + deliberate infinite-loop Crash Dialog recovery + zero leaks + `LoopStackMinFree >= 7.5 KB` live on hardware.

**Acceptance criteria:**
- [x] `examples/lua_apps/{signal_meter,calculator,morse_keyer,snake}` + embedded installer bundle parse & pass Lua 5.4.7 smoke tests in `pio test -e native`
- [x] `docs/LUA-APP-API.md` documents manifest schema, lifecycle, every `lily.*` module, limits, and `tools/push_sd.py` deployment
- [x] Hardware verified on T-Deck Plus (`/dev/ttyACM0`): all 4 starter apps launch/run/exit cleanly, `snake` persists high score in `/apps/snake/data/`, infinite-loop app triggers Crash Dialog within budget, `LoopStackMinFree = 8468 B` (`>= 7.5 KB`), zero memory leaks (`PSRAM=8117 KB`, `internal=87 KB`)
- [x] `CAPABILITY-MAP.md` updated (`SPEC-lua-apps.md` marked done — verified on hardware)

**Verification:**
- [x] Tests pass: `pio test -e native` (82/82 passed)
- [x] Flash & verify: `pio run -e tdeck_plus -t upload --upload-port /dev/ttyACM0`
- [x] Hardware sweep on `/dev/ttyACM0` confirming all 4 apps + Crash Dialog + heap/stack telemetry

**Dependencies:** Task 3

---

## Checkpoint: `lua-apps` Complete & LilyOS v0.8.0 Verified on Hardware
- [x] All native unit + Lua VM sandbox tests pass (`pio test -e native`, 82/82, `-Wall -Wextra -Werror`)
- [x] Target firmware builds cleanly with 0 project warnings (`pio run -e tdeck_plus`)
- [x] All 4 starter apps, Crash Dialog, Universal Search, and zero-leak cleanup verified on T-Deck Plus
- [x] All tasks committed atomically to `main`
