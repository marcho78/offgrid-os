# Task List: `gps-service` (Module 5)

Commit discipline: **Implement → Test → Verify → Commit on `main` → Next task.**

---

## Task 1: Portable GNSS Types, NMEA-0183 Parser, Formatters & UBX Codec (TDD)

**Description:** Using red-green-refactor TDD, implement pure C++17 `gps_types.hpp` and `nmea_parser.hpp` in `lib/core` covering NMEA checksum verification, multi-constellation `RMC`/`GGA`/`GSA`/`GSV` parsing (`GPS`, `Galileo`, `GLONASS`, `BeiDou`), `usedInFix` cross-referencing, UTC epoch conversion, `Decimal`/`DDM`/`DMS` formatting, ~1 km privacy fuzzing, Metric/Imperial conversion, polar sky-plot math, and UBX-CFG-VALSET / UBX-RXM-PMREQ packet builders.

**Acceptance criteria:**
- [x] `test_nmea_parser` verifies real MIA-M10Q `GNRMC`, `GNGGA`, `GNGSA`, `GPGSV`/`GAGSV`/`GLGSV`/`GBGSV` parsing, bad-checksum rejection, `usedInFix` tagging, UTC epoch math, coordinate formats, privacy fuzzing, polar projection, and UBX Fletcher-8 checksums
- [x] `pio test -e native` passes all existing 56 + new test cases with zero warnings (`-Wall -Wextra -Werror`)

**Verification:**
- [x] Tests pass: `pio test -e native` (60/60 passed)

**Files likely touched:**
- `lib/core/include/lily/core/gps_types.hpp`
- `lib/core/include/lily/core/nmea_parser.hpp`
- `test/test_nmea_parser/test_nmea_parser.cpp`

---

## Task 2: `GpsService` Runtime, UBX Hardware Control & `MeshService::sendPosition()`

**Description:** Create `lib/gps_service` (`library.json`, `gps_service.hpp`, `gps_service.cpp`) managing non-blocking `Serial1` NMEA streaming (`38400` MIA-M10Q / `9600` L76K), NVS `"gps_v1"` config persistence, UBX constellation/rate/power commands, periodic position sharing, and local/UTC clock formatting; add `MeshService::sendPosition()` (Meshtastic `POSITION_APP` + MeshCore `ADVERT` with coordinates) and `ShellHooks::onGpsEnabledChanged`.

**Acceptance criteria:**
- [x] `GpsService` parses live `Serial1` NMEA without blocking, persists `GpsConfig` in NVS, and exposes `PositionProviderFn` for `MeshService`
- [x] `MeshService::sendPosition()` transmits real Meshtastic `POSITION_APP` or MeshCore `ADVERT` coordinates and enforces `listenOnly`
- [x] `pio test -e native` and `pio run -e tdeck_plus` pass cleanly with zero warnings

**Verification:**
- [x] Tests pass: `pio test -e native` (61/61 passed)
- [x] Build succeeds: `pio run -e tdeck_plus` (0 warnings in project code)

**Files likely touched:**
- `platformio.ini`
- `lib/gps_service/library.json`
- `lib/gps_service/include/lily/gps/gps_service.hpp`
- `lib/gps_service/src/gps_service.cpp`
- `lib/core/include/lily/core/meshtastic_codec.hpp`
- `lib/mesh_protocols/include/lily/mesh/mesh_service.hpp`
- `lib/mesh_protocols/src/mesh_service.cpp`
- `lib/ui_kit/include/lily/ui/screen.hpp`
- `lib/ui_kit/src/overlays.cpp`

---

## Task 3: `GPS` Polar Sky Plot Screen, `GPS Settings` Screen & Live Hardware Verification

**Description:** Implement pixel-accurate `GpsScreen` (`06_gps.html` with PSRAM-backed 144×144 4-constellation polar Sky Plot, 6-row live telemetry card, and `Send position [P]`) and `GpsSettingsScreen` (`07_gps_settings.html`); wire `GpsService`, live clock sync, Quick Controls GPS hook, and `MeshService` position provider in `src/main.cpp`; flash and verify live MIA-M10Q reception on T-Deck Plus.

**Acceptance criteria:**
- [x] `GPS` screen renders 4-constellation polar Sky Plot (circle/square/triangle/diamond, filled = used, hollow = tracked), live readouts, fix pill, and working `Send position [P]`
- [x] `GPS Settings` persists Receiver, Constellations, Power mode, Update rate, Location sharing, Precise location, Coordinates, Units, Clock sync, and Timezone across reboot
- [x] Status Bar & Quick Controls reflect live GPS state, clock, and toggle smoothly; zero crashes and ≥ 7.5 KB stack headroom verified on `/dev/ttyACM0`

**Verification:**
- [x] Tests pass: `pio test -e native` (61/61 passed)
- [x] Flash & run: `pio run -e tdeck_plus -t upload --upload-port /dev/ttyACM0`
- [x] Manual check: Live MIA-M10Q telemetry (`3D fix`, `12/17` satellites, UTC ticking, `8776 B` stack headroom) verified on T-Deck Plus

**Files likely touched:**
- `lib/gps_service/include/lily/gps/gps_screens.hpp`
- `lib/gps_service/src/gps_screens.cpp`
- `src/main.cpp`
- `CAPABILITY-MAP.md`
- `tasks/todo.md`

---

## Checkpoint: `gps-service` Complete & Verified on Hardware
- [x] All native unit tests pass (`pio test -e native`)
- [x] Target firmware builds cleanly with zero warnings (`pio run -e tdeck_plus`)
- [x] Live MIA-M10Q GNSS stream, Sky Plot, GPS Settings, clock sync, and `Send position [P]` verified on T-Deck Plus
- [x] All tasks committed atomically to `main`; ready to spec `audio-input`
