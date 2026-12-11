# Implementation Plan: `gps-service` (Module 5)

## Architecture Summary
- **`lib/core/include/lily/core/gps_types.hpp`**: Portable `GnssConstellation`, `GpsFixMode`, `GpsPowerMode`, `CoordFormat`, `GpsConfig`, `SatelliteInfo`, `GpsSnapshot`, `sanitizeGpsConfig()`, `defaultGpsConfig()`, coordinate formatters (`Decimal` / `DDM` / `DMS`), privacy fuzzing (~1.1 km grid), Metric/Imperial formatters, and polar sky-plot projection.
- **`lib/core/include/lily/core/nmea_parser.hpp`**: Pure C++17 zero-allocation NMEA-0183 parser (`RMC`, `GGA`, `GSA`, `GSV`) supporting multi-constellation talker IDs (`$GP`, `$GA`, `$GL`, `$GB`/`$BD`, `$GN`), XOR checksum validation, UTC epoch calculation, `GSA` active-PRN cross-referencing into `SatelliteInfo::usedInFix`, and **u-blox M10 UBX** frame builder (`UBX-CFG-VALSET` for constellations & measurement period, `UBX-RXM-PMREQ` for software sleep/wake).
- **`lib/gps_service`**:
  - `GpsService`: Continuous non-blocking `Serial1` (`GPIO 44 RX / GPIO 43 TX`) reader using BSP-detected baud (`38400` MIA-M10Q / `9600` L76K), NVS `"gps_v1"` config persistence, UBX hardware command sender, periodic mesh position broadcaster, and `PositionProviderFn` bridge into `MeshService`.
  - `gps_screens.cpp`: Pixel-accurate `GpsScreen` (`06_gps.html` with PSRAM-backed 144×144 4-constellation polar Sky Plot + 6-row readout card + `Send position [P]`) and `GpsSettingsScreen` (`07_gps_settings.html` with receiver, constellations, power mode, rate, location sharing, coordinate format, units, clock sync, and timezone).
- **Mesh & Shell Integration**:
  - Add `MeshService::sendPosition()` (encodes Meshtastic `POSITION_APP` protobuf packet OR MeshCore signed `ADVERT` with GPS coordinates, respecting `listenOnly`).
  - Add `ShellHooks::onGpsEnabledChanged` so Quick Controls' **GPS** pill toggles `GpsService::setEnabled(on)` live.
  - Wire `GpsService` in `src/main.cpp` (heap-allocated so `loopTask` stack headroom remains ≥ 7.5 KB), syncing Status Bar clock (`HH:MM`), fix icon, and satellite count live.

## Task Breakdown
1. **Task 1 (TDD):** Portable `gps_types.hpp` + `nmea_parser.hpp` (NMEA-0183 + UBX + formatters + polar math) + `test_nmea_parser` Unity tests.
2. **Task 2:** `lib/gps_service` (`GpsService` runtime, NVS store, UBX commands) + `MeshService::sendPosition()` + `ShellHooks::onGpsEnabledChanged`.
3. **Task 3:** `GpsScreen` (PSRAM Sky Plot + live readouts + `Send position [P]`) & `GpsSettingsScreen`, wire in `src/main.cpp`, flash & verify live MIA-M10Q on T-Deck Plus.
