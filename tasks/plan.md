# Implementation Plan: `connectivity` (Module 7)

Approved priority order: **Wi-Fi & Bluetooth live on hardware FIRST (Tasks 1–2)**, then **On-Device Offline Map Downloader (Task 3)**, then **Files, Notes & Remaining Settings (Task 4)**.

## Task Breakdown & Verification Gates

1. **Task 1 — Portable Connectivity Core & TDD (`lib/core` + `test_connectivity`)**
   - `lily/core/connectivity_types.hpp`: `WifiConfig` (4 saved networks + sanitizer), `asciiToHidReport` (US QWERTY + shifted symbols + specials + trackball arrows), `MapStyleId` / `MapDownloadPlan` / `estimateMapDownload` / `MapRegionPreset` / `parseNominatimLatLon` / `parseLatLonInput` / `applyDarkStreetFilterRgb565`, and safe `Files`/`Notes` path helpers.
   - `test/test_connectivity/test_connectivity.cpp`: verify all units under `-Wall -Wextra -Werror`.
   - Gate: `pio test -e native` 100% green → commit on `main`.

2. **Task 2 — Live Wi-Fi + NTP + Bluetooth 5 (BLE Scanner & BLE HID Keyboard) + Hardware Verify**
   - Add `ScreenId::MapDownloader` and `ShellHooks` (`onWifiEnabledChanged`, `onBluetoothEnabledChanged`, `onBleHidKey`, `onBleHidTrackball`) + wire Quick Controls Wi-Fi & Bluetooth pills.
   - `lib/connectivity`: `WifiService` (async 2.4 GHz scan, NVS `"wifi_v1"` saved creds, SNTP UTC sync) + `BleService` (on-demand BLE 5 scanner + BLE HID Wireless Keyboard `0x1812` forwarding physical keyboard + trackball to host, clean teardown when disabled) + `WifiScreen` + `BluetoothScreen`.
   - Wire into `src/main.cpp` (NTP clock fallback when GPS has no time lock, live status/Quick Controls hooks, boot telemetry `LilyOS 0.7.0`).
   - Gate: `pio test -e native`, `pio run -e tdeck_plus -t upload`, live Wi-Fi connect/NTP & BLE scan/HID keyboard verified on T-Deck Plus → commit on `main`.

3. **Task 3 — On-Device Wi-Fi Offline Map Region Downloader & Live Style Switcher**
   - `MapDownloadService` (Core 0 task, 8 KB stack, PSRAM buffer, HTTPS Esri `World_Street_Map` / `World_Topo_Map` / `World_Imagery` + OpenStreetMap Nominatim city search, skips existing tiles, scoped `SpiGuard` writes).
   - Extend `MapTileCache` & `GpsMapScreen` (`lib/gps_service`) with live style switching (`Dark | Street | Topo | Sat`), on-device RGB565 dark-street filter for downloaded `street` tiles (preserving existing `/maps/dark/`), and a header `Get` button to `MapDownloaderScreen`.
   - `MapDownloaderScreen` (GPS / presets / city search, radius, zoom, style, live tile & MB estimate, progress bar, cancel, clear style).
   - Gate: `pio test -e native`, `pio run -e tdeck_plus -t upload`, download a real map region over Wi-Fi on T-Deck Plus and view it in `GPS → Map` → commit on `main`.

4. **Task 4 — MicroSD `Files`, `Notes` & Remaining Settings Suite (`Node Identity`, `Battery`, `Storage`, `About`)**
   - `FilesScreen` (MicroSD directory browser, `.wav` playback via `AudioService`, text/code viewer, delete).
   - `NotesScreen` (`/notes/*.txt` list + multi-line editor, MicroSD primary / LittleFS fallback).
   - `NodeIdentityScreen` (editable node name + short name synced to `SettingsModel` & `MeshService`, `!nodeId` & Ed25519 pubkey fingerprint, broadcast advert), `BatteryScreen` (live mV/%/power toggles), `StorageScreen` (SD & LittleFS breakdown + jumps), updated `AboutScreen` & live `SettingsOverviewScreen`.
   - Gate: `pio test -e native`, `pio run -e tdeck_plus -t upload`, hardware verify all screens + `LoopStackMinFree >= 7.5 KB` → commit on `main`.
