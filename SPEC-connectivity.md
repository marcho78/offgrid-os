# Specification: `connectivity` (Module 7)

## 1. Purpose & Scope
Complete LilyOS's wireless connectivity, offline data workflows, and system settings suite on the LILYGO T-Deck Plus:
- **Wi-Fi (2.4 GHz STA) + NTP Clock Sync:** On-demand Wi-Fi scanner, remembered networks in NVS, non-blocking connect/disconnect, and automatic NTP UTC time sync (keeping the status bar clock accurate indoors without GPS).
- **On-Device Offline Map Downloader:** Choose any city/region on Earth (via GPS location, curated presets, live OpenStreetMap Nominatim search, or `lat,lon`), coverage radius, zoom depth, and map style (`Dark Street`, `Street`, `Topo`, `Satellite`) and download tiles directly over Wi-Fi onto MicroSD `/maps/<style>/z/x/y.jpg` with live progress, plus a live style switcher in `GpsMapScreen` (keeping existing `/maps/dark/` tiles 100% compatible).
- **Bluetooth 5 (BLE Scanner + BLE HID Wireless Keyboard):** On-demand BLE 5 device scanner AND a real BLE HID keyboard mode that turns the T-Deck Plus physical QWERTY keyboard + trackball into a wireless keyboard for any phone, tablet, or computer.
- **MicroSD `Files` & `Notes` Apps:** Full MicroSD directory browser (view text/code files, play `.wav` audio, delete files) and an offline `/notes/*.txt` scratchpad editor.
- **Remaining Settings Screens:** Editable **`Node Identity`** (live mesh name + keys + broadcast advert), **`Battery`** (live LiPo telemetry & power toggles), **`Storage`** (SD + LittleFS breakdown & shortcuts), and live **`About`** (`LilyOS 0.7.0`).

---

## 2. Requirements

### 2.1 Portable Core Logic (`lib/core`, Native Unit-Tested)
- **`lily/core/connectivity_types.hpp`:**
  - `WifiSavedNetwork` / `WifiConfig` (up to 4 remembered SSID/PSK profiles, auto-connect flag, NVS schema version & sanitizer).
  - `MapStyleId` (`Dark | Street | Topo | Sat`), `MapDownloadPlan` (center `lat/lon`, radius km, `minZoom..maxZoom`, style), deterministic tile-list enumerator & size estimator (`estimateMapDownload(plan)` returning exact tile count and estimated KB so the user sees storage cost before downloading).
  - `MapRegionPreset` catalog (`Current GPS`, `SoCal / LA`, `SF Bay`, `New York`, `Seattle`, `Chicago`, `Denver`, `Miami`, `London`, `Tokyo`), plus pure C++ `parseNominatimLatLon(json)` and `parseLatLonInput(str)` parsers.
  - Pure C++ **RGB565 Dark-Mode Tile Filter** (`applyDarkStreetFilterRgb565(uint16_t* pixels, size_t count)`) — converts light Esri Street JPEGs into crisp dark-mode street tiles on the fly in < 1 ms per tile without needing a PC!
  - Pure C++ **ASCII → USB HID Keycode Translator** (`asciiToHidReport(uint8_t ascii, uint8_t& mod, uint8_t& keycode)`) covering printable ASCII, Shift symbols, Enter, Backspace, Tab, Esc, and Trackball arrow keys.
  - Safe path & filename helpers for `Files` & `Notes` (`sanitizeNoteFilename`, `isTextViewableExt`, `joinSafePath`, rejecting `..` traversal).

### 2.2 Live Connectivity Runtime (`lib/connectivity`)
- **`WifiService`:**
  - Off by default at boot (zero RAM/radio overhead until enabled).
  - Wired to `ShellHooks::onWifiEnabledChanged` (Quick Controls Wi-Fi pill + `Settings → Wi-Fi`).
  - Async scan (`WiFi.scanNetworks(true)`) polled on `tick()`, sorted by RSSI, up to 16 APs.
  - Connects cleanly via saved or newly entered password, persists up to 4 networks in NVS `"wifi_v1"`.
  - Runs SNTP (`configTime(0, 0, "pool.ntp.org", "time.nist.gov")`) on connect and exposes live UTC time fallback to `main.cpp` whenever GPS has no time lock.
- **`MapDownloadService`:**
  - Runs on a dedicated Core 0 FreeRTOS worker task (8 KB stack, PSRAM tile buffer) so LVGL & LoRa stay completely responsive.
  - Optional Nominatim city geocoder (`nominatim.openstreetmap.org/search?format=json&limit=1&q=...`) over HTTPS when user searches a city name.
  - Streams free no-API-key Esri tiles (`World_Street_Map`, `World_Topo_Map`, `World_Imagery`) with HTTP keep-alive; skips already-downloaded tiles; acquires `bsp::SpiGuard` ONLY during each short SD file write (`mkdir` + `write` + `close`).
  - Exposes thread-safe atomic progress (`doneTiles`, `totalTiles`, `bytesDownloaded`, `failedTiles`, `kbps`, `active`, `cancel()`).
  - Extends `GpsMapScreen` (`gps_service`) with a compact style pill (`Dark | Street | Topo | Sat`) and a **`Get`** button opening `MapDownloader` directly.
- **`BleService`:**
  - Off by default at boot; lazy-initialized on demand via `ShellHooks::onBluetoothEnabledChanged` or `Bluetooth` screen, and cleanly de-initialized when turned OFF to reclaim internal RAM.
  - Uses ESP32 Arduino 4.0 built-in **NimBLE** stack (`BLE` + `hid`) for minimal RAM footprint.
  - **Scanner mode:** 5-second non-blocking BLE scan showing up to 16 nearby peripherals (name, address, RSSI dBm).
  - **HID Keyboard mode:** Advertises as `"LilyOS Keyboard"` (BLE HID Service `0x1812`), forwards physical T-Deck keyboard keystrokes + trackball arrows/click directly as HID reports to a paired host when active!
- **`Files` & `Notes` Runtime Helpers:**
  - Scoped `bsp::SpiGuard` directory listing (sorted folders-first, up to 48 entries per folder), safe text preview (up to 8 KB in PSRAM), delete, and `/notes/*.txt` CRUD (MicroSD primary, LittleFS fallback when no SD card).

### 2.3 UI Screens
- **`WifiScreen` (`ScreenId::WifiSettings`):** Enable switch, live connection status card (SSID, IP, RSSI, NTP clock status, `Disconnect`/`Forget`), `Offline Maps` shortcut pill, `Scan [S]` button, and scrollable AP list with inline password modal.
- **`MapDownloaderScreen` (`ScreenId::MapDownloader`):** Region picker (GPS / Presets / City Search input), Radius segmented control (`10 / 25 / 60 km`), Detail segmented control (`Z11 / Z13 / Z14`), Style selector (`Dark / Street / Topo / Sat`), live estimate (`~340 tiles · ~5.1 MB`), **`Download [D]` / `Cancel`** button + real-time progress bar + **`Clear style`** storage cleaner.
- **`BluetoothScreen` (`ScreenId::BluetoothSettings`):** Enable switch, mode segmented control (`Scan | HID Keyboard`), live peripheral list with RSSI when scanning, and live **Wireless Keyboard** pairing/typing panel (showing `"Connected"` / `"Advertising..."`, live key echo, `[Esc]` exit) when in HID mode.
- **`FilesScreen` (`ScreenId::FilesApp`):** Breadcrumb path bar (`/maps/dark`), `..` up row, folder/file rows with icons & sizes, tap `.wav` → play via `AudioService`, tap text/code → scrollable viewer modal, and **`Del`** confirmation.
- **`NotesScreen` (`ScreenId::NotesApp`):** Saved notes list (`/notes/*.txt`) + **`New [N]`** button → full-screen editor with title bar, multi-line `lv_textarea`, **`Save [S]`**, and **`Delete`**.
- **`NodeIdentityScreen` (`ScreenId::NodeIdentity`):** Editable long name & 4-char short name (updates `SettingsModel` + live `MeshService` identity in NVS), Meshtastic `!nodeId` & MeshCore pubkey hex display, and **`Broadcast Advert [B]`** button.
- **`BatteryScreen` (`ScreenId::BatterySettings`):** Large live `%` hero readout, voltage (`mV`), charge state, visual meter bar, estimated runtime, and quick power toggles (`LoRa`, `GPS`, `Wi-Fi`, `Bluetooth`).
- **`StorageScreen` (`ScreenId::StorageSettings`):** Visual capacity bars for MicroSD & LittleFS, folder usage summary (`/maps`, `/memos`, `/notes`, `/apps`), and jump buttons to **`Files`** & **`Offline Maps`**.
- **`AboutScreen` (`ScreenId::AboutSettings`) & `SettingsOverviewScreen`:** Live `LilyOS 0.7.0` version, real-time Wi-Fi/BLE/Node/Storage subtitles, and full hardware diagnostics.

---

## 3. Constraints & Safety
- **Zero boot overhead:** Wi-Fi and BLE remain **OFF** at boot unless user explicitly enables auto-connect; turning them off frees radio/BLE buffers immediately.
- **No LVGL or LoRa blocking:** Wi-Fi scan, HTTPS tile download, Nominatim lookup, and BLE scan never block `loopTask`; tile downloads run on Core 0 and only hold `bsp::SpiGuard` for each brief SD write.
- **Safe coexistence:** Warn cleanly if internal heap drops below 40 KB when running Wi-Fi + BLE simultaneously (or offer one-tap swap).
- **Zero regressions:** Keep `LoopStackMinFree >= 7.5 KB`, preserve existing `/maps/dark/` tiles, keep `GPIO 0` strictly for Trackball Click, and keep all native unit tests passing under `-Wall -Wextra -Werror`.

---

## 4. Verification Plan
- **Native unit tests (`test_connectivity`):** `WifiConfig` NVS sanitization, `estimateMapDownload` tile math & bounds, Nominatim & `lat,lon` parsers, RGB565 dark-street tile filter, ASCII→USB HID keycode mapping (shift/symbols/specials), and safe file/note path sanitization under `-Wall -Wextra -Werror`.
- **Hardware verification on T-Deck Plus (`/dev/ttyACM0`):**
  1. Connect to real Wi-Fi network, verify IP + NTP clock sync, and download a fresh offline map region directly over Wi-Fi onto MicroSD and view it in `GPS → Map`.
  2. Scan live BLE 5 devices and test **BLE HID Wireless Keyboard** typing into a phone/PC.
  3. Browse MicroSD in `Files` (open text file, play a recorded `.wav` memo), create/edit/save/reopen a note in `Notes`.
  4. Edit Node Name in `Node Identity`, check live `Battery`, `Storage`, and `About` screens, and verify `LoopStackMinFree >= 7.5 KB` with zero crashes.
