# Task List: `connectivity` (Module 7)

Commit discipline: **Implement → Test → Verify → Commit on `main` → Next task.**
Priority order: **Wi-Fi & Bluetooth first (Tasks 1–2), then Offline Map Downloader (Task 3), then Files/Notes/Settings (Task 4).**

---

## Task 1: Portable Connectivity Core Types, HID Map, Map Plan & Path Helpers (TDD)

**Description:** Create pure C++17 `lib/core/include/lily/core/connectivity_types.hpp` and comprehensive native unit tests `test/test_connectivity/test_connectivity.cpp`.

**Acceptance criteria:**
- [x] `WifiConfig` NVS defaults, upsert (up to 4 saved SSIDs), forget, and sanitization tested
- [x] `asciiToHidReport` maps lowercase, uppercase, shifted symbols, digits, Enter/BS/Tab/Esc, and trackball arrows accurately
- [x] `estimateMapDownload`, `parseNominatimLatLon`, `parseLatLonInput`, and `applyDarkStreetFilterRgb565` verified
- [x] Safe file/note path helpers (`sanitizeNoteFilename`, `joinSafePath`, `isTextViewableExt`) reject traversal (`..`) and handle edge cases
- [x] `pio test -e native` passes all tests cleanly under `-Wall -Wextra -Werror`

**Verification:**
- [x] Tests pass: `pio test -e native` (test_connectivity 4/4 passed)

---

## Task 2: Live Wi-Fi (+ NTP & TCP APIs) & Bluetooth 5 (MeshCore/Meshtastic Companion + Opt-in HID + Scanner) — Hardware Verified

**Description:** Implement `WifiService`, `BleService` (3 profiles: `MeshCore` NUS, `Meshtastic` GATT, opt-in `Keyboard` HID + BLE 5 Scanner), and `CompanionBridge` (BLE + Wi-Fi TCP `:5000` MeshCore & `:4403` Meshtastic) in `lib/connectivity`, wire `ShellHooks` & Quick Controls pills, build `WifiScreen` & `BluetoothScreen`, wire into `src/main.cpp`, and verify real Wi-Fi, Bluetooth, MeshCore (`meshGO!`), and Meshtastic live on T-Deck Plus before moving to Task 3.

**Acceptance criteria:**
- [x] Wi-Fi & BLE cleanly hand off internal DRAM (`>= 96 KB` guard) and reclaim RAM cleanly when turned OFF
- [x] Wi-Fi scans nearby 2.4 GHz networks asynchronously, connects with password/saved NVS creds, auto-reconnects after scan, shows IP/RSSI/TCP API status, and syncs NTP UTC time into status bar clock
- [x] Bluetooth 5 exposes 3 explicit profiles (`MeshCore` NUS `6E400001` default, `Meshtastic` GATT `6BA1B218`, opt-in `Keyboard` HID `0x1812`) plus nearby BLE scanner, live bond count, `Disconnect`, and `Unpair`
- [x] `CompanionBridge` serves both MeshCore (`meshGO!` / MeshCore app) and Meshtastic (official apps / custom clients) over both BLE GATT and Wi-Fi TCP (`:5000` & `:4403`)
- [x] `pio test -e native` (75/75) and `pio run -e tdeck_plus` pass with zero project warnings
- [x] Hardware verified on T-Deck Plus (`/dev/ttyACM0`): Wi-Fi/NTP + TCP `:5000` & `:4403` + live MeshCore BLE app connection (`rx=28 tx=63`) + `LoopStackMinFree = 8136 B`

**Verification:**
- [x] Tests pass: `pio test -e native` (75/75 passed)
- [x] Flash & verify: `pio run -e tdeck_plus -t upload --upload-port /dev/ttyACM0`
- [x] Manual check: Wi-Fi, Bluetooth, MeshCore app BLE, and TCP companion APIs verified live on T-Deck Plus

---

## Task 3: On-Device Wi-Fi Offline Map Region Downloader & Live Style Switcher

**Description:** Implement Core 0 `MapDownloadService` (Esri JPEG tiles + Nominatim city search + scoped `SpiGuard` SD writes), `MapDownloaderScreen`, and live style switcher (`Dark | Street | Topo | Sat`) + RGB565 dark-street filter in `GpsMapScreen` / `MapTileCache`.

**Acceptance criteria:**
- [x] Downloads any chosen region (GPS / preset / city search / `lat,lon`) directly over Wi-Fi to MicroSD `/maps/<style>/z/x/y.jpg` without freezing LVGL or LoRa
- [x] Existing `/maps/dark/` tiles remain 100% compatible; live style switching works on `GpsMapScreen` (with automatic dark-filtered fallback to `/maps/street/` for newly downloaded regions)
- [x] Progress bar, tile count, KB/s, Cancel, Open Map jump, and two-tap Clear Style work cleanly

**Verification:**
- [x] Tests pass: `pio test -e native` (75/75 passed)
- [x] Flash & verify: `pio run -e tdeck_plus -t upload --upload-port /dev/ttyACM0` (live Nominatim `Seattle, WA` + 53/53 Esri Topo tiles `833 KB` + 53/53 cache-skip verified, `LoopStackMinFree=9128 B`, `internal=89 KB`)

---

## Task 4: MicroSD `Files`, `Notes` & Remaining Settings (`Node Identity`, `Battery`, `Storage`, `About`)

**Description:** Build full MicroSD `Files` browser (text viewer + `.wav` audio playback + delete), offline `Notes` editor (`/notes/*.txt` + LittleFS fallback), editable `Node Identity`, live `Battery`, `Storage`, and updated `About` & `Settings` overview.

**Acceptance criteria:**
- [x] `Files` browses SD & LittleFS folders, plays `.wav` via `AudioService`, views text/code files, and deletes safely with two-tap confirmation
- [x] `Notes` creates, edits, saves, reopens, and deletes `.txt` notes on SD (LittleFS fallback)
- [x] `Node Identity` edits node name live in `SettingsModel` + `BleService`, displays `!nodeId` & Ed25519/X25519 keys, and broadcasts advert
- [x] `Battery`, `Storage`, `About`, and `SettingsOverviewScreen` display live data with `LoopStackMinFree = 7908 B` (`>= 7.5 KB`) and zero heap leaks

**Verification:**
- [x] Tests pass: `pio test -e native` (75/75 passed)
- [x] Flash & verify: `pio run -e tdeck_plus -t upload --upload-port /dev/ttyACM0`
- [x] Manual check: All 6 screens swept live on T-Deck Plus (`internal=90 KB`, `PSRAM=8126 KB`, `LoopStackMinFree=7908 B`)

---

## Checkpoint: `connectivity` Complete & Verified on Hardware
- [x] All native unit tests pass (`pio test -e native`, 75/75)
- [x] Target firmware builds cleanly with zero warnings (`pio run -e tdeck_plus`)
- [x] Wi-Fi, NTP, BLE 5 Companion (MeshCore/Meshtastic) + Opt-In HID, TCP `:4403`/`:5000`, Offline Map Downloader, Files, Notes, and full Settings verified on T-Deck Plus
- [x] All tasks committed atomically to `main`; ready to spec `lua-apps`
