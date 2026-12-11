# Spec: `lua-apps` (Module 8 — SD Card Custom Apps Runtime)

## Objective
Complete LilyOS as an extensible handheld OS for the **LILYGO T-Deck Plus** by adding a safe, sandboxed **Lua 5.4** application platform that discovers, manages, and runs user-written apps directly from the MicroSD card (`/apps/<slug>/`) without reflashing firmware.

Users should be able to:
1. Drop any folder containing `manifest.json` + `main.lua` onto `/apps/<slug>/` (via MicroSD reader or `tools/push_sd.py` over USB-CDC) and see it immediately inside **Apps** and **Universal Search**.
2. Launch apps with zero risk to OS stability: every app runs in an isolated PSRAM-capped VM with an infinite-loop watchdog and clean crash recovery back to LilyOS.
3. Write either **Apple + Material 3 native UI apps** (`lily.ui`) or **smooth 2D pixel/arcade/instrument apps** (`lily.gfx`) with permission-gated access to LoRa radio, Meshtastic/MeshCore mesh, GPS, speaker audio, keyboard/trackball/touch input, and jailed per-app storage.
4. Enjoy **4 useful starter apps** out of the box (one-tap install onto MicroSD from the Apps screen, or pushable via USB), backed by a clear developer guide (`docs/LUA-APP-API.md`).

---

## Assumptions
1. **Lua 5.4.7 standard 64-bit numbers (`LUA_32BITS=0`):** Using `int64_t` integers and IEEE-754 `double` floats ensures full precision for GPS coordinates (`lat`/`lon`), 32-bit unsigned LoRa node IDs, and millisecond timestamps without 32-bit overflow.
2. **Vendored upstream Lua 5.4.7 C sources in `lib/lua_vm/`:** Official MIT-licensed Lua 5.4.7 core files (excluding standalone `lua.c`/`luac.c`) compiled directly in both `env:tdeck_plus` and `env:native`, guaranteeing identical behavior between host unit tests and ESP32-S3 hardware.
3. **Single foreground Lua app at a time:** Only one Lua app runs in the foreground (`ScreenId::LuaAppRunner`). Its entire VM (`<= 256 KB` PSRAM) and optional 2D canvas framebuffer (`140.8 KB` PSRAM) are allocated on launch and 100% freed on exit — **zero boot RAM overhead**.
4. **Cooperative event-driven execution on the UI loop:** Lua callbacks (`on_init`, `on_tick`, `on_draw`, `on_key`, `on_trackball`, `on_touch`, `on_radio_rx`, `on_mesh_msg`, `on_exit`) run cooperatively on `loopTask` under an instruction-count watchdog (`50,000` VM instructions per callback slice), making `lily.ui` LVGL calls 100% thread-safe with zero cross-core races.
5. **MicroSD primary, LittleFS fallback:** Apps load from MicroSD `/apps/<slug>/` when mounted, with optional LittleFS `/apps/<slug>/` fallback if no SD card is inserted.

---

## Tech Stack
- **Embedded Scripting Engine:** Lua 5.4.7 (pure ANSI C, MIT license, vendored in `lib/lua_vm/`).
- **Firmware Platform:** C++17 (`gnu++17`), Arduino-ESP32 4.0.0 (`pioarduino`), LVGL 9.6.0, LovyanGFX 1.3.1, RadioLib 7.8.1 on ESP32-S3FN16R8 (16 MB Flash, 8 MB OPI PSRAM).
- **Native Test Harness:** PlatformIO `env:native` (Unity, `-Wall -Wextra -Werror`) testing both `lib/core` portable parsers/sandboxing AND real Lua 5.4.7 script execution via `lib/lua_vm`.

---

## Commands
```bash
# Native unit & Lua VM sandbox tests (strict warnings-as-errors on LilyOS code)
pio test -e native

# Firmware build for LILYGO T-Deck Plus
pio run -e tdeck_plus

# Flash firmware to T-Deck Plus
pio run -e tdeck_plus -t upload

# Push a Lua app folder (or all starter apps) directly to T-Deck Plus MicroSD over USB
python3 tools/push_sd.py --port /dev/ttyACM0 examples/lua_apps /apps
```

---

## Project Structure
```text
lib/core/include/lily/core/
  lua_app_types.hpp           -- Portable manifest schema, strict JSON parser, permission bitmask,
                                 jailed path resolver, PSRAM allocator budget tracker, RGB565 gfx helpers
lib/lua_vm/
  library.json                -- Vendored Lua 5.4.7 C library (MIT), shared by tdeck_plus & native
  src/                        -- Official Lua 5.4.7 core .c/.h sources (minus lua.c / luac.c)
lib/lua_apps/
  library.json                -- Depends on core, bsp, ui_kit, radio_core, mesh_protocols,
                                 gps_service, audio_input, connectivity, lua_vm
  include/lily/lua/
    lua_app_manager.hpp       -- Scans /apps/, caches manifest catalog, installs/uninstalls apps
    lua_runtime.hpp           -- Isolated Lua 5.4 VM, PSRAM allocator, watchdog hook, pcall wrapper
    lua_canvas.hpp            -- 320x220 PSRAM RGB565 2D drawing surface & built-in bitmap font
    lua_screens.hpp           -- Registration hook for enhanced AppsLibraryScreen & LuaAppRunnerScreen
  src/
    lua_app_manager.cpp       -- SD/LittleFS app discovery, starter app installer, uninstall
    lua_runtime.cpp           -- VM lifecycle, sandbox filtering, callback dispatch, crash capture
    lua_bindings.cpp          -- lily.ui, lily.gfx, lily.sys, lily.audio, lily.gps, lily.radio,
                                 lily.mesh, lily.fs C-to-Lua bindings
    lua_canvas.cpp            -- Fast clipped line/rect/round_rect/circle/text RGB565 primitives
    lua_apps_screen.cpp       -- Live AppsLibraryScreen (Built-in Utilities + SD Apps + Inspector)
    lua_runner_screen.cpp     -- LuaAppRunnerScreen (Native UI host, Canvas host, Crash Dialog)
    starter_apps_bundle.cpp   -- Embedded copy of the 4 starter apps for one-tap SD install
examples/lua_apps/
  signal_meter/               -- manifest.json + main.lua (LoRa RSSI/SNR + GPS distance + Geiger tone)
  calculator/                 -- manifest.json + main.lua (Calc + RF dBm/mW & antenna lambda/4 converter)
  morse_keyer/                -- manifest.json + main.lua (Text-to-Morse + live keyer + SOS/CQ)
  snake/                      -- manifest.json + main.lua (2D Canvas Snake + trackball/WASD + high score)
docs/
  LUA-APP-API.md              -- Complete developer guide & copy-paste API reference
test/
  test_lua_apps/
    test_lua_apps.cpp         -- Native unit + real Lua 5.4 VM sandbox/watchdog/budget/starter tests
```

---

## Functional Requirements

### 1. App Package & Manifest Contract (`/apps/<slug>/`)
Each custom app lives in its own folder under `/apps/<slug>/`:
```json
{
  "id": "signal_meter",
  "name": "Signal Meter",
  "version": "1.0.0",
  "author": "LilyOS",
  "description": "Live LoRa RSSI/SNR meter & Geiger tone",
  "category": "radio",
  "icon": "radio",
  "entry": "main.lua",
  "api": 1,
  "permissions": ["radio", "gps", "audio"]
}
```
- **Validation rules (native-tested in `lua_app_types.hpp`):**
  - `slug` / `id`: 1–32 chars, strictly `[a-z0-9_-]`.
  - `entry`: relative `.lua` filename, rejects leading `/`, `\`, or `..`.
  - `api`: must be `1` (future-proof versioning).
  - `icon`: maps cleanly to built-in LilyOS icons (`radio`, `messages`, `gps`, `sound`, `apps`, `note`, `folder`, `wifi`, `bluetooth`, `battery`, `keyboard`, `settings`; defaults to `apps`).
  - `permissions`: bitmask of `radio`, `mesh`, `gps`, `audio`, `fs`. Any undeclared API call returns `(nil, "permission denied: <perm>")` instead of crashing.
- **Catalog limit:** Up to `24` discovered SD apps (sorted alphabetically, stored in PSRAM).

### 2. Sandboxed Lua 5.4 VM & Safety Guarantees
- **Custom PSRAM Allocator (`256 KB` hard cap):**
  - On ESP32-S3: allocates from `MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT`.
  - Tracks exact live `usedBytes` & `peakBytes`; returns `nullptr` cleanly when exceeding `256 KB` so Lua raises a catchable `not enough memory` error rather than crashing the OS.
- **Instruction-Count Watchdog:**
  - `lua_sethook(..., LUA_MASKCOUNT, 50000)` installed before every Lua callback invocation (resets per callback, plus a wall-clock guard of `150 ms` per frame / `500 ms` on `on_init`).
  - If exceeded, raises `"watchdog: script exceeded execution budget"` and transitions straight to the Crash Dialog.
- **Strict Sandbox Environment:**
  - **Allowed stdlib:** safe `base` (`assert`, `error`, `ipairs`, `next`, `pairs`, `pcall`, `xpcall`, `select`, `tonumber`, `tostring`, `type`, `setmetatable`, `getmetatable`, `rawget`, `rawset`, `rawequal`, `rawlen`, `print`), `string`, `table`, `math`, `utf8`, `coroutine`, safe `os` (`clock`, `time`, `date`, `difftime` only).
  - **Blocked / Removed:** `io`, `package`, `require` (except optional sandboxed relative `dofile` within `/apps/<slug>/`), `loadfile`, `debug`, `os.execute`, `os.remove`, `os.rename`, `os.getenv`, `os.exit`, `collectgarbage("stop")`.
  - `print(...)` routes to `[LUA:<slug>] ...` over USB serial (and keeps a rolling 16-line console buffer viewable from the Crash/Info dialog).
- **OS-Reserved Escape Hatch:**
  - **Native UI mode:** Persistent LilyOS top status bar (20 px) + Back button (`[Esc]` or tap `<`).
  - **2D Canvas mode:** Persistent LilyOS top status bar (20 px) + **Long-press Trackball** or **Double-Esc** (within 600 ms) always exits the app, handled in C++ *before* forwarding input to Lua.

### 3. App Lifecycle Callbacks
Scripts define any subset of global lifecycle functions:
```lua
function on_init() end                      -- Setup UI or initial game state
function on_tick(dt_ms) end                 -- Periodic update (default 50ms in canvas, 200ms in UI)
function on_draw() end                      -- Canvas draw pass (after on_tick when lily.gfx is open)
function on_key(key, code) end              -- Keyboard char or "enter"/"backspace"/"tab"/"esc"
function on_trackball(dir, steps) end       -- "up"/"down"/"left"/"right"/"click"/"hold"
function on_touch(x, y, kind) end           -- "down"/"move"/"up" in viewport (0..319, 0..219)
function on_radio_rx(pkt) end               -- Optional live LoRa RX hook (requires "radio")
function on_mesh_msg(msg) end               -- Optional live mesh message hook (requires "mesh")
function on_exit() end                      -- Optional clean shutdown hook before VM teardown
```
Apps may adjust tick cadence via `lily.sys.set_tick_ms(ms)` (clamped to `33..5000 ms`, i.e., max 30 Hz).

### 4. High-Level LilyOS Lua API (`lily.*`)
- **`lily.ui` (Apple + Material 3 Native LVGL 9 Widgets — no permission required):**
  - `set_title(title)`, `clear()`
  - `section(text)` → widget id
  - `card()` → container id (subsequent rows attach into current card until `end_card()` or next `section()`)
  - `label(text, opts)` (`opts`: `{style="body"|"mono"|"hero"|"muted", color=0xRRGGBB}`) → id
  - `row(title, opts)` (`opts`: `{subtitle, value, icon, on_click}`) → id
  - `button(label, opts)` (`opts`: `{style="primary"|"tonal"|"danger", on_click}`) → id
  - `toggle(title, value, on_change)` → id
  - `slider(title, min, max, value, on_change)` → id
  - `input(placeholder, initial, on_submit)` → id
  - `progress(pct, color)` → id
  - `set_text(id, str)`, `set_value(id, val)`, `get_text(id)`
  - `toast(msg, tone)` (`"info"|"ok"|"warn"|"error"`)
- **`lily.gfx` (2D PSRAM RGB565 Canvas — `320 × 220`, no permission required):**
  - `open()` (switches viewport to 2D canvas), `width()` (`320`), `height()` (`220`), `rgb(r, g, b)`
  - `clear(color)`, `pixel(x, y, color)`, `line(x1, y1, x2, y2, color)`
  - `rect(x, y, w, h, color, filled)`, `round_rect(x, y, w, h, r, color, filled)`
  - `circle(cx, cy, r, color, filled)`, `text(x, y, str, color, scale)`
  - `present()` (invalidates LVGL canvas cleanly)
- **`lily.sys` (Safe System Telemetry — no permission required):**
  - `millis()`, `uptime_s()`, `set_tick_ms(ms)`, `exit()`, `log(msg)`
  - `battery()` → `{pct, mv, charging}`
  - `clock()` → `{str, valid}`
  - `node()` → `{name, short_name, id}`
  - `mem()` → `{lua_kb, lua_max_kb, psram_free_kb}`
- **`lily.audio` (Requires `"audio"` permission):**
  - `beep(freq_hz, duration_ms)` (clamped `100..6000 Hz`, `10..2000 ms`, respects Silent mode)
  - `tone(name)` (`"tap"|"ok"|"alert"|"error"`)
  - `play_wav(rel_path)` (restricted to app's own folder or `/memos/`)
  - `is_silent()` → boolean
- **`lily.gps` (Requires `"gps"` permission):**
  - `fix()` → `{valid, lat, lon, alt_m, speed_kmh, heading_deg, sats, hdop}`
  - `distance_m(lat1, lon1, lat2, lon2)` → meters
  - `bearing_deg(lat1, lon1, lat2, lon2)` → `0..360` degrees
- **`lily.radio` (Requires `"radio"` permission):**
  - `info()` → `{enabled, listen_only, freq_mhz, bw_khz, sf, cr, tx_dbm, rssi_dbm, snr_db, rx_count, tx_count}`
  - `last_rx()` → `{valid, rssi, snr, len, age_ms, hex}`
  - `send_raw(payload)` (max 200 B, rate-limited to 1 packet / 2 s, blocked if `listen_only` or radio off)
- **`lily.mesh` (Requires `"mesh"` permission):**
  - `info()` → `{protocol, node_count, channel_count, unread}`
  - `nodes()` → array of up to 16 `{id, name, rssi, snr, age_s, has_pos, lat, lon}`
  - `channels()` → array of `{index, name}`
  - `send_text(channel_idx, text)` (max 160 chars, rate-limited to 1 msg / 2 s, blocked if `listen_only`)
- **`lily.fs` (Requires `"fs"` permission — strictly jailed):**
  - Reads allowed only under `/apps/<slug>/`; writes/append/remove allowed **only** under `/apps/<slug>/data/` (max single file write `64 KB`).
  - `read(rel_path)`, `write(rel_path, data)`, `append(rel_path, data)`, `exists(rel_path)`, `list(rel_dir)`, `remove(rel_path)`.

### 5. Apps Library, App Inspector & Crash Dialog UX
- **Enhanced `AppsLibraryScreen` (`ScreenId::Apps`):**
  - Keeps the existing **BUILT-IN UTILITIES** section (`Files`, `Notes`, `Wi-Fi`, `Bluetooth`, `Offline Maps`) untouched.
  - Upgrades **SD CARD APPS (`/apps`)** with:
    - Live list of discovered apps (tinted icon, Name, description, version pill).
    - Header **`Rescan [R]`** button.
    - **`Install Starter Apps`** row (shown when any of the 4 starter apps are missing, installs them to MicroSD `/apps/` with one tap!).
    - App Inspector (`[I]` shortcut or chevron details option): displays Author, Version, Path, Permission chips (`Radio`, `GPS`, `Audio`, `Storage`), **`Launch`**, **`View Code`** (read-only scrollable viewer of `main.lua`), and two-tap **`Uninstall`**.
- **Universal Search:** Discovered SD Lua apps are indexed dynamically via a lightweight `ShellHooks` provider so typing `"snake"` or `"morse"` from Home launches the app directly.
- **Crash / Error Dialog (`LuaAppRunnerScreen`):**
  - If a script throws a syntax error, runtime error, OOM, or watchdog timeout, LilyOS tears down the VM immediately and renders a clean Apple+M3 error card with app name, exact Lua error (`main.lua:42: ...`), last console log lines, **`Retry [R]`**, and **`Close [Esc]`**.

### 6. Four Starter SD-Card Apps (`examples/lua_apps/`)
1. **`signal_meter` — Signal Meter:** Live LoRa RSSI/SNR numeric hero readout + visual quality bar, packet counter, optional GPS distance from a "Set Anchor" point, and toggleable Geiger-style audio beep pitch mapped to RSSI.
2. **`calculator` — Field Calc:** Physical QWERTY expression/arithmetic evaluator + quick RF & field converters (`dBm ↔ mW`, `MHz → λ/4 antenna cm/in`, `km ↔ mi`, `°C ↔ °F`).
3. **`morse_keyer` — Morse Keyer:** Type any message to transmit as crisp speaker Morse code with adjustable WPM slider (`10–30 WPM`), interactive live telegraph key (`Space` / Trackball click), and quick `CQ` / `SOS` buttons.
4. **`snake` — Snake:** 20 FPS 2D Canvas (`lily.gfx`) arcade game controlled via Trackball or `W/A/S/D` keys, crisp eat/crash tones (`lily.audio`), and persistent high score stored in `/apps/snake/data/highscore.txt` (`lily.fs`).

---

## Code Style
Consistent with LilyOS C++17 across Modules 1–7 (`lily::core::lua` for portable types, `lily::lua` for runtime/UI):
```cpp
// Example: portable jailed path resolution (lib/core/include/lily/core/lua_app_types.hpp)
inline bool resolveAppDataPath(const char* slug,
                               const char* relPath,
                               char* out,
                               size_t outSize) {
  if (!isValidAppSlug(slug) || !isSafeRelativePath(relPath) || out == nullptr || outSize < 16) {
    return false;
  }
  const int n = snprintf(out, outSize, "/apps/%s/data/%s", slug, relPath);
  return n > 0 && static_cast<size_t>(n) < outSize;
}
```
- Portable parsing, path jailing, permission checks, and RGB565 raster math live header-only in `lib/core/include/lily/core/lua_app_types.hpp` (tested under `-Wall -Wextra -Werror`).
- No dynamic internal-DRAM allocations in hot loops; VM state, Lua heap (`<= 256 KB`), canvas framebuffer (`140.8 KB`), and app catalog live in PSRAM.
- Scoped `bsp::SpiGuard` for every SD card operation; never hold `SpiGuard` while executing Lua bytecode!

---

## Testing Strategy
1. **Native Unit & Real Lua 5.4 VM Tests (`test/test_lua_apps/test_lua_apps.cpp` via `pio test -e native`):**
   - Manifest JSON parser (valid manifests, missing fields, malformed JSON, invalid slugs, `..` entry traversal rejection, permission bitmask parsing).
   - Jailed path resolver (valid relative paths, rejection of `..`, leading `/`, backslashes, overlong paths).
   - Allocator budget enforcer (tracking allocations/reallocs/frees, rejecting allocations past 256 KB cap cleanly).
   - Real Lua 5.4.7 VM sandbox tests:
     - Verifies blocked globals (`io`, `os.execute`, `debug`, `package`, `loadfile`) are `nil`.
     - Verifies infinite loop (`while true do end`) trips the instruction watchdog and recovers cleanly via `pcall`.
     - Verifies memory bomb (`local t={}; while true do t[#t+1]=string.rep("x",4096) end`) hits the 256 KB cap and recovers cleanly without leaking.
     - Verifies syntax errors and runtime errors return structured diagnostics.
     - Syntax-checks and runs initialization smoke checks on all 4 starter apps in `examples/lua_apps/`!
   - 2D RGB565 canvas clipping tests (out-of-bounds pixels/lines/rects/circles/text never write outside buffer).
2. **Hardware Verification on LILYGO T-Deck Plus (`/dev/ttyACM0`):**
   - Push/install all 4 starter apps onto MicroSD `/apps/`.
   - Launch and verify **Apps** discovery, **Universal Search**, **Signal Meter** (live SX1262 RSSI + GPS), **Field Calc**, **Morse Keyer** (speaker audio), and **Snake** (2D canvas + `lily.fs` high score persistence).
   - Deploy a deliberate bad app (`while true do end` and a syntax-error script) and verify LilyOS displays the Crash Dialog and returns safely to Apps with **zero heap/PSRAM leaks** and **`LoopStackMinFree >= 7.5 KB`**.

---

## Boundaries
- **Always:**
  - Keep `pio test -e native` passing 100% under `-Wall -Wextra -Werror` (suppress third-party warnings only inside `lib/lua_vm/library.json`).
  - Keep `LoopStackMinFree >= 7.5 KB`, `internal DRAM` healthy (VM & canvas in PSRAM), and `0` bytes VM footprint when no Lua app is running.
  - Enforce `listen_only` and rate limits on `lily.radio.send_raw` / `lily.mesh.send_text`.
  - Release `bsp::SpiGuard` before resuming Lua or LVGL.
  - Commit verified tasks atomically on `main`.
- **Ask first:**
  - Adding Wi-Fi HTTP/TCP socket bindings (`lily.net`) to Lua apps (currently omitted to keep Module 8 focused and safe; can be added later if wanted).
  - Adding background/daemon Lua scripts (currently single foreground app only).
- **Never:**
  - Touch or delete `/home/marcho/projects/lilyos/backups/tdeck-plus-stock-16mb.bin`.
  - Allow a Lua script to read/write outside its `/apps/<slug>/` jail (except read-only `/memos/` WAV playback via `lily.audio.play_wav`).
  - Expose raw GPIO/SPI/I²C/NVS writes or `GPIO 10` power rail control to Lua.
  - Break existing `/maps/dark/` or `/maps/topo/` SD tiles, Wi-Fi/BLE companion bridges, or `GPIO 0` trackball click.

---

## Success Criteria
- [ ] `pio test -e native` passes all existing 75 tests + full `test_lua_apps` suite under `-Wall -Wextra -Werror`.
- [ ] `pio run -e tdeck_plus` compiles with 0 warnings in LilyOS code and fits well within 6 MB flash (`< 45%`).
- [ ] On T-Deck Plus hardware (`/dev/ttyACM0`):
  - [ ] All 4 starter apps (`signal_meter`, `calculator`, `morse_keyer`, `snake`) discover from `/apps/` on MicroSD, launch cleanly, respond to keyboard/trackball/touch, and exit cleanly back to Apps.
  - [ ] Infinite-loop test app trips the watchdog within `< 200 ms`, shows the Crash Dialog, and returns cleanly with zero memory leaks (`internal` and `PSRAM` free bytes restored within ±2 KB).
  - [ ] `LoopStackMinFree >= 7.5 KB` across app launch/run/exit cycles.
- [ ] `docs/LUA-APP-API.md` documents the complete manifest schema, `lily.*` API, and USB deployment workflow.

---

## Open Questions
1. **Starter apps lineup:** Are **Signal Meter**, **Field Calc**, **Morse Keyer**, and **Snake** the right 4 built-in starter apps to showcase Native UI, Audio, Radio/GPS, and 2D Canvas, or would you swap any of them?
2. **Optional Wi-Fi/HTTP in Lua (`lily.net`):** Do you want Module 8 to stay offline-focused (`ui`, `gfx`, `sys`, `audio`, `gps`, `radio`, `mesh`, `fs`) for now, or also include a simple permission-gated `lily.net.http_get(url)`?
