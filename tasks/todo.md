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

## Task 2: Live Wi-Fi (+ NTP) & Bluetooth 5 (BLE Scanner + BLE HID Keyboard) — Hardware Verify FIRST

**Description:** Implement `WifiService` & `BleService` in `lib/connectivity`, wire `ShellHooks` & Quick Controls pills, build `WifiScreen` & `BluetoothScreen`, wire into `src/main.cpp`, and verify real Wi-Fi & Bluetooth live on T-Deck Plus before moving to Task 3.

**Acceptance criteria:**
- [ ] Wi-Fi & BLE stay OFF at boot (zero RAM overhead until enabled)
- [ ] Wi-Fi scans nearby 2.4 GHz networks asynchronously, connects with password/saved NVS creds, shows IP/RSSI, and syncs NTP UTC time into status bar clock when GPS has no time lock
- [ ] Bluetooth 5 runs non-blocking BLE scan AND real BLE HID Wireless Keyboard (`0x1812`) forwarding physical T-Deck keystrokes + trackball arrows to paired host, cleanly tearing down when turned OFF
- [ ] `pio test -e native` and `pio run -e tdeck_plus` pass with zero project warnings
- [ ] Hardware verified on T-Deck Plus (`/dev/ttyACM0`): Wi-Fi connect/NTP + BLE scan/HID keyboard + `LoopStackMinFree >= 7.5 KB`

**Verification:**
- [ ] Tests pass: `pio test -e native`
- [ ] Flash & verify: `pio run -e tdeck_plus -t upload --upload-port /dev/ttyACM0`
- [ ] Manual check: Wi-Fi & Bluetooth verified live on T-Deck Plus

---

## Task 3: On-Device Wi-Fi Offline Map Region Downloader & Live Style Switcher

**Description:** Implement Core 0 `MapDownloadService` (Esri JPEG tiles + Nominatim city search + scoped `SpiGuard` SD writes), `MapDownloaderScreen`, and live style switcher (`Dark | Street | Topo | Sat`) + RGB565 dark-street filter in `GpsMapScreen` / `MapTileCache`.

**Acceptance criteria:**
- [ ] Downloads any chosen region (GPS / preset / city search / `lat,lon`) directly over Wi-Fi to MicroSD `/maps/<style>/z/x/y.jpg` without freezing LVGL or LoRa
- [ ] Existing `/maps/dark/` tiles remain 100% compatible; live style switching works on `GpsMapScreen`
- [ ] Progress bar, tile count, KB/s, Cancel, and Clear Style work cleanly

**Verification:**
- [ ] Tests pass: `pio test -e native`
- [ ] Flash & verify: `pio run -e tdeck_plus -t upload --upload-port /dev/ttyACM0`

---

## Task 4: MicroSD `Files`, `Notes` & Remaining Settings (`Node Identity`, `Battery`, `Storage`, `About`)

**Description:** Build full MicroSD `Files` browser (text viewer + `.wav` audio playback + delete), offline `Notes` editor (`/notes/*.txt` + LittleFS fallback), editable `Node Identity`, live `Battery`, `Storage`, and updated `About` & `Settings` overview.

**Acceptance criteria:**
- [ ] `Files` browses SD folders, plays `.wav` via `AudioService`, views text/code files, and deletes safely
- [ ] `Notes` creates, edits, saves, reopens, and deletes `.txt` notes on SD (LittleFS fallback)
- [ ] `Node Identity` edits node name live in `SettingsModel` + `MeshService`, displays `!nodeId` & Ed25519 key, and broadcasts advert
- [ ] `Battery`, `Storage`, `About`, and `SettingsOverviewScreen` display live data with `LoopStackMinFree >= 7.5 KB`

**Verification:**
- [ ] Tests pass: `pio test -e native`
- [ ] Flash & verify: `pio run -e tdeck_plus -t upload --upload-port /dev/ttyACM0`
- [ ] Manual check: All connectivity, map downloader, files, notes, and settings verified on T-Deck Plus

---

## Checkpoint: `connectivity` Complete & Verified on Hardware
- [ ] All native unit tests pass (`pio test -e native`)
- [ ] Target firmware builds cleanly with zero warnings (`pio run -e tdeck_plus`)
- [ ] Wi-Fi, NTP, BLE 5 + HID keyboard, Offline Map Downloader, Files, Notes, and full Settings verified on T-Deck Plus
- [ ] All tasks committed atomically to `main`; ready to spec `lua-apps`
