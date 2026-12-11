# Implementation Plan: `lua-apps` (Module 8)

## Overview
Implement LilyOS's sandboxed **Lua 5.4.7** SD-card application platform (`lib/lua_vm`, `lib/lua_apps`, portable helpers in `lib/core`, 4 starter apps in `examples/lua_apps/`, and developer docs in `docs/LUA-APP-API.md`) so custom apps placed under `/apps/<slug>/manifest.json` + `main.lua` run safely on the LILYGO T-Deck Plus with zero boot overhead, strict PSRAM/watchdog isolation, native Apple+M3 LVGL widgets (`lily.ui`), and a 2D RGB565 PSRAM canvas (`lily.gfx`).

## Architecture Decisions
- **Vendored Lua 5.4.7 (`lib/lua_vm/`):** Official MIT-licensed ANSI C Lua 5.4.7 core compiled identically by `env:tdeck_plus` and `env:native` with standard 64-bit numbers (`int64_t` + `double`) for full GPS/node-ID precision. Third-party C warnings are silenced inside `lib/lua_vm/library.json` while all LilyOS code keeps `-Wall -Wextra -Werror`.
- **PSRAM-only runtime footprint:** `LuaRuntime` custom allocator caps each app at `256 KB` in PSRAM (`MALLOC_CAP_SPIRAM`); `CanvasRgb565` allocates its `320 × 220 × 2 B` (`140.8 KB`) buffer in PSRAM only when `lily.gfx.open()` is called. Zero VM bytes exist when no Lua app is active.
- **Cooperative UI-thread execution + dual watchdog:** Lua runs on `loopTask` inside LVGL callbacks (100% LVGL thread-safe) protected by `LUA_MASKCOUNT` (`50,000` instructions) + wall-clock deadline (`150 ms` frame / `500 ms` init).
- **Acyclic UI integration:** `lib/lua_apps` overrides `ScreenId::Apps` (`LuaAppsScreen`) and registers `ScreenId::LuaAppRunner` via `ScreenManager::registerScreen(...)`, plus feeds dynamic app entries to Universal Search via a lightweight callback hook on `ShellHooks` in `ui_kit`.

## Task List

### Phase 1: Foundation & Sandbox Core
- [ ] Task 1: Vendor Lua 5.4.7 (`lib/lua_vm`) + portable manifest/jail/canvas core (`lib/core/include/lily/core/lua_app_types.hpp`) + native VM sandbox tests (`test_lua_apps`)

### Checkpoint: Foundation
- [ ] `pio test -e native` passes all existing + Lua sandbox/watchdog/OOM/canvas tests under `-Wall -Wextra -Werror`

### Phase 2: Runtime, Bindings & UI Integration
- [ ] Task 2: Sandboxed `LuaRuntime`, full `lily.*` API bindings (`ui`, `gfx`, `sys`, `audio`, `gps`, `radio`, `mesh`, `fs`), and `LuaAppManager` (`lib/lua_apps`)
- [ ] Task 3: Live `LuaAppsScreen` (SD Apps + Inspector + View Code + Uninstall), `LuaAppRunnerScreen` (UI/Canvas host + Crash Dialog), Universal Search hook, and `src/main.cpp` integration

### Checkpoint: Runtime & Shell
- [ ] `pio test -e native` + `pio run -e tdeck_plus` build with 0 warnings in LilyOS code

### Phase 3: Starter Apps, Documentation & Hardware Verification
- [ ] Task 4: 4 starter SD apps (`signal_meter`, `calculator`, `morse_keyer`, `snake`), one-tap installer bundle, `docs/LUA-APP-API.md`, native script validation, and full hardware verification on T-Deck Plus (`/dev/ttyACM0`)

### Checkpoint: Module 8 Complete
- [ ] All 4 starter apps + watchdog Crash Dialog verified live on T-Deck Plus (`LoopStackMinFree >= 7.5 KB`, zero leaks)
- [ ] `CAPABILITY-MAP.md` updated and all tasks committed atomically on `main`

## Risks and Mitigations
| Risk | Impact | Mitigation |
|------|--------|------------|
| Infinite loop or heavy script freezes LVGL / triggers ESP32 WDT | High | `LUA_MASKCOUNT` (`50,000` instructions) + `150 ms` wall-clock check inside hook aborts into Crash Dialog |
| Malicious/buggy script exhausts internal DRAM | High | Custom allocator strictly uses `MALLOC_CAP_SPIRAM` with a hard `256 KB` budget |
| App traps user in fullscreen canvas without Back button | Med | OS intercepts **Long-press Trackball** & **Double-Esc** in C++ before Lua ever sees input |
| LVGL widget callbacks fire after `lily.ui.clear()` or VM teardown | High | Clear widget registry + delete app container cleanly before `lua_close()`; guard callback dispatch with active generation token |
| SD card contention during `lily.fs` calls | Med | Acquire `bsp::SpiGuard` strictly inside single file open/read/write/close operations, never across Lua execution |
