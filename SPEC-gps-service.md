# Specification: `gps-service` (Module 5)

## 1. Purpose & Scope
Provide a real, continuous **GNSS Service** for the LILYGO T-Deck Plus (**u-blox MIA-M10Q** at `38400` baud with automatic **Quectel L76K** `9600` baud fallback on `Serial1` `RX=GPIO 44 / TX=GPIO 43`), complete with a zero-dependency NMEA-0183 parser (`RMC`, `GGA`, `GSA`, `GSV`), UTC & local clock sync, a pixel-accurate **4-Constellation Polar Sky Plot** (`06_gps.html`), **GPS Settings** (`07_gps_settings.html`), and live position sharing directly wired into **`mesh-protocols`** (Meshtastic `POSITION_APP` + MeshCore `ADVERT` coordinates + `Send position [P]`).

## 2. Requirements

### 2.1 Portable NMEA-0183 Parser & GNSS Data Model (`lib/core`)
- **Pure C++17 (`lily/core/nmea_parser.hpp`):**
  - Checksum verification (`$...*HH` XOR check; malformed or bad-checksum sentences rejected cleanly).
  - Multi-constellation talker ID parsing:
    - `$GP` → **GPS**
    - `$GA` → **Galileo**
    - `$GL` → **GLONASS**
    - `$GB` / `$BD` → **BeiDou**
    - `$GN` → Combined multi-GNSS (`RMC`, `GGA`, `GSA`).
  - Sentence decoding:
    - **`RMC`**: fix valid (`A`/`V`), latitude/longitude (`int32_t latE7/lonE7`), speed (knots → m/s), course, UTC time (`HH:MM:SS`), UTC date (`YYYY-MM-DD`), Unix epoch seconds (`epochSec`).
    - **`GGA`**: fix quality (`0=none, 1=GPS, 2=DGPS`), satellites used, HDOP (`float`), altitude MSL (`float` meters).
    - **`GSA`**: fix dimension (`1=No fix, 2=2D, 3=3D`), PDOP/HDOP/VDOP, and active PRN list (marks which satellites in `GSV` are **used in fix** vs **tracked only**!).
    - **`GSV`**: per-constellation satellite table (up to 32 satellites): `constellation`, `prn`, `elevationDeg` (`0..90`), `azimuthDeg` (`0..359`), `snrDb` (`0..99`), `usedInFix`.
  - Coordinate & distance formatting helpers:
    - Decimal degrees (`37.7793° N`), DMS (`37°46'45" N`), and DDM (`37°46.76' N`).
    - Metric (`m`, `km/h`) and Imperial (`ft`, `mph`) unit conversion.
    - Privacy fuzzing for `Precise location = OFF` (truncates coordinates to ~1.1 km / ~11-bit precision grid matching Meshtastic precision bits).
    - Polar projection `(elevationDeg, azimuthDeg) -> (x, y)` on a 144×144 sky-plot circle (`r = 56 * (90 - elev) / 90`, `N = 0°` top, `E = 90°` right).

### 2.2 Live GNSS Runtime (`lib/gps_service`)
- **`GpsService` (`lily/gps/gps_service.hpp`):**
  - Non-blocking `tick(uint32_t nowMs)` drains `Serial1` (`GPIO 44 RX / GPIO 43 TX`) line-by-line (never logs to `UART0`, never blocks LVGL!).
  - Uses the baud rate detected by BSP (`38400` MIA-M10Q or `9600` L76K); identifies chip label (`MIA-M10Q` vs `L76K`).
  - Supports **UBX-CFG-VALSET** (u-blox M10) / **PAIR** (L76K) commands when changing **Constellations** (GPS, Galileo, GLONASS, BeiDou), **Update Rate** (`1 s` / `2 s` / `5 s`), and **Power Mode** (`Full` / `Balanced` / `Saver`) or toggling GNSS receiver ON/OFF (`UBX-RXM-PMREQ` standby / wake).
  - Persists `GpsConfig` cleanly to NVS (`"gps_v1"`):
    - `enabled` (bool, default `true`)
    - `constellationMask` (4 bits: GPS | Galileo | GLONASS | BeiDou, default all 4 ON)
    - `powerMode` (`Full | Balanced | Saver`, default `Balanced`)
    - `updateRateSec` (`1 | 2 | 5`, default `1`)
    - `broadcastPosition` (bool, default `false` until user enables)
    - `broadcastIntervalMin` (`5 | 15 | 30 | 60`, default `15`)
    - `preciseLocation` (bool, default `false` — shares ~1 km fuzzed area when off)
    - `coordFormat` (`Decimal | DDM | DMS`, default `Decimal`)
    - `imperialUnits` (bool, default `false` — Metric default)
    - `syncClockFromGps` (bool, default `true`)
    - `tzOffsetMinutes` (int16, default `-480` PST / configurable in 30-min steps)
  - Syncs Status Bar & Quick Controls clock (`HH:MM`) and GPS fix/sat count live whenever `syncClockFromGps` is ON and UTC time is valid.
  - Exposes `PositionProviderFn` hook wired directly into `MeshService::setPositionProvider(...)` AND supports on-demand **`Send position [P]`** (transmits Meshtastic `POSITION_APP` on primary channel OR MeshCore `ADVERT` with coordinates, strictly respecting `listenOnly`!).
  - Optional periodic position broadcast timer when `broadcastPosition == true` and a 2D/3D fix is active.

### 2.3 UI Screens (1:1 Match to `06_gps.html` & `07_gps_settings.html`)
- **`GpsScreen` (`ScreenId::Gps`, matches `06_gps.html`):**
  - Header (`34px`): Back + `"GPS"` + live fix pill (`"3D fix · 12/15"` green `#0F3D1F`/`#7FE3A0` when fixed; `"Searching · 0/5"` amber when acquiring; `"GPS Off"` muted when off) + circular Settings gear button (`ScreenId::GpsSettings`).
  - Left column (`144px`):
    - **Live 144×144 Polar Sky Plot** drawn cleanly via LVGL `lv_canvas` (RGB565 buffer allocated in PSRAM to keep internal RAM & stack light!) or lightweight vector markers: 3 concentric elevation rings (`0°/30°/60°`), N/E/S/W crosshairs & cardinal labels (`N` in `#5AD7F0`), and per-constellation shapes (GPS = `#8CC2FF` circle, Galileo = `#B9B2FF` square, GLONASS = `#FFB870` triangle, BeiDou = `#FF9EC0` diamond; **filled** when used in fix, **hollow outline** when tracked only!).
    - Compact 2×2 legend below sky plot (`GPS N`, `Galileo N`, `GLONASS N`, `BeiDou N`).
  - Right column (flex-grow):
    - Grouped card (`#151B1E`, radius `14`) with 6 live rows (`Latitude`, `Longitude`, `Altitude`, `Accuracy` / `±m`, `HDOP`, `UTC` `HH:MM:SS`).
    - Green pill button **`Send position [P]`** (`#0F3D1F` / `#7FE3A0`, shortcut key `P`) that broadcasts current position over active Mesh protocol (`Meshtastic` Position packet or `MeshCore` Advert with lat/lon) with instant toast feedback!
- **`GpsSettingsScreen` (`ScreenId::GpsSettings`, matches `07_gps_settings.html`):**
  - Scrollable grouped list with 3 sections:
    1. **Receiver:** `GNSS receiver` switch (with detected chip subtitle `MIA-M10Q · up to 4 constellations`), 2×2 `Constellations` toggle chips (`GPS`, `Galileo`, `GLONASS`, `BeiDou`), `Power mode` segmented pill (`Full | Balanced | Saver`), `Update rate` tap-to-cycle row (`1 s / 2 s / 5 s`).
    2. **Location sharing:** `Broadcast my position` switch, `Interval` tap-to-cycle (`5 / 15 / 30 / 60 min`), `Precise location` switch (with live explanatory subtitle).
    3. **Display & time:** `Coordinates` tap-to-cycle (`Decimal | DDM | DMS`), `Units` segmented pill (`Metric | Imperial`), `Set clock from GPS` switch, `Time zone` tap-to-cycle (`UTC-8` .. `UTC+12`).
- **Quick Controls Hook:** Toggling the **GPS** pill in Quick Controls calls `GpsService::setEnabled(on)` directly!

### 2.4 Offline Slippy-Tile Map (`ScreenId::GpsMap`)
- **Non-Destructive Access:** `GpsScreen` (Sky Plot + telemetry + `Send position [P]`) stays 100% intact; adds a compact **`Map`** button in the `GPS` header (shortcut key `M`, also indexed in Universal Search).
- **Web Mercator Math & LRU Cache (`lib/core/include/lily/core/map_math.hpp`):**
  - EPSG:3857 projection (`latLonToWorldPx`, `worldPxToLatLon`, `latLonToTile`), antimeridian wrap, Haversine distance & bearing + 8-point cardinal, Metric/Imperial scale bar calculator, and fixed-capacity `TileCacheLru<N>`.
- **MicroSD Tile Engine (`lib/gps_service/src/map_tile_cache.cpp`):**
  - Auto-discovers map styles in `/maps/<style>/{z}/{x}/{y}.jpg|.png` (plus flat `/maps/{z}/{x}/{y}.jpg|.png`).
  - Holds `bsp::SpiGuard` ONLY during the SD file read into a reusable PSRAM buffer, releasing SPI before LovyanGFX decodes JPEG/PNG directly into `rgb565_nonswapped` PSRAM slots (`12 × 128 KB = 1.5 MB` allocated on open, freed on destroy).
  - Automatic `z-1` / `z-2` parent-tile upscaling fallback + dark topographic graticule when tiles aren't downloaded yet.
- **Interactive Map Screen (`lib/gps_service/src/gps_map_screen.cpp`):**
  - Full-bleed `320×220` PSRAM canvas with touchscreen drag pan, trackball pan, floating `+`/`−` zoom (`Z2–Z16`), `◎` re-center/follow GPS (`C`), style switcher (`S`), heard MeshCore/Meshtastic node pins with role colors + distance/bearing HUD (`N`), 128-point live GPS breadcrumb trail (`T`), and dynamic Metric/Imperial scale bar.
- **Companion Downloader (`tools/download_map.py`):**
  - Downloads CartoDB Dark Matter (`dark`), Voyager (`voyager`), OpenStreetMap (`osm`), OpenTopoMap (`topo`), or Esri Satellite (`sat`) tiles directly to `/maps/<style>/{z}/{x}/{y}` with `--dry-run`, resume support, and polite rate limiting.

## 3. Non-Goals / Constraints
- No blocking UART reads or SPI/I²C contention.
- Never print debug logs to `UART0` (`GPIO 43/44` are exclusively GNSS).
- Keep large Sky Plot canvas buffers in PSRAM (`heap_caps_malloc(..., MALLOC_CAP_SPIRAM)`) and keep `GpsService` heap-allocated so `loopTask` stack stays ≥ 7.5 KB free.
- Respect `RadioService` `listenOnly` strictly for both manual `Send position [P]` and automatic interval broadcasts.

## 4. Verification Plan
- **Native unit tests (`test_nmea_parser`):** Multi-constellation `RMC`/`GGA`/`GSA`/`GSV` parsing (real MIA-M10Q sentences), bad checksum rejection, 3D vs 2D vs No-fix state transitions, `usedInFix` cross-referencing, polar projection bounds, coordinate formatting (`Decimal`/`DDM`/`DMS`), privacy fuzzing, and UBX checksum calculation.
- **Hardware verification on T-Deck Plus (`/dev/ttyACM0`):** Verify live NMEA reception from MIA-M10Q (`38400` baud), live Sky Plot rendering, live UTC clock sync, GPS Settings persistence across reboot, Quick Controls GPS toggle, and `Send position [P]` transmitting real coordinates over Meshtastic / MeshCore.
