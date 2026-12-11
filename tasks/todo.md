# Task List: `bsp` (Module 1)

Commit discipline: **Implement → Test → Verify → Commit on `main` → Next task.**

---

## Task 1: PlatformIO scaffold, 16 MB partition table & smoke test

**Description:** Create `platformio.ini` (with `tdeck_plus` ESP32-S3 OPI-PSRAM target using `pioarduino` and `native` host Unity test environment), the custom 16 MB dual-OTA + LittleFS partition table (`partitions/lilyos_16mb.csv`), a minimal boot stub (`src/main.cpp`), and a smoke test (`test/test_smoke/test_smoke.cpp`) to verify both host testing and target compilation end-to-end.

**Acceptance criteria:**
- [ ] `platformio.ini` configures `tdeck_plus` (`esp32s3`, 16 MB QIO flash, 8 MB OPI PSRAM, USB-CDC on boot, `LovyanGFX`) and `native` (C++17 Unity host runner)
- [ ] `partitions/lilyos_16mb.csv` defines `nvs` (32 KB), `otadata` (8 KB), `app0` (6 MB), `app1` (6 MB), `littlefs` (~3.8 MB), and `coredump` (64 KB) summing cleanly within 16 MB
- [ ] Both `pio test -e native` and `pio run -e tdeck_plus` succeed with zero errors

**Verification:**
- [ ] Tests pass: `pio test -e native`
- [ ] Build succeeds: `pio run -e tdeck_plus`

**Dependencies:** None

**Files likely touched:**
- `platformio.ini`
- `partitions/lilyos_16mb.csv`
- `src/main.cpp`
- `test/test_smoke/test_smoke.cpp`

**Estimated scope:** Small (4 files)

---

## Task 2: `lib/core` Result, EventBus & SettingsModel (TDD)

**Description:** Using red-green-refactor TDD, implement the portable core contracts in `lib/core`: uniform `Error`/`Result<T>`, fixed-capacity `EventBus` with pub/sub and typed `OsEvent` payloads, and `SettingsModel` with schema versioning, defaults, and range validation/clamping.

**Acceptance criteria:**
- [ ] `Result<T>` and `Error` cover all documented failure modes with zero dynamic allocation
- [ ] `EventBus` delivers published events to subscribed listeners, supports safe unsubscription, and handles full-queue overflow deterministically
- [ ] `SettingsModel` provides valid LilyOS defaults and clamps out-of-range brightness, timeouts, trackball speed, and node name lengths

**Verification:**
- [ ] Tests pass: `pio test -e native -f test_event_bus` and `pio test -e native -f test_settings_model`
- [ ] Full native suite & target build succeed: `pio test -e native && pio run -e tdeck_plus`

**Dependencies:** Task 1

**Files likely touched:**
- `lib/core/include/lily/core/result.hpp`
- `lib/core/include/lily/core/event_bus.hpp`
- `lib/core/include/lily/core/settings_model.hpp`
- `test/test_event_bus/test_event_bus.cpp`
- `test/test_settings_model/test_settings_model.cpp`

**Estimated scope:** Medium (5 files)

---

## Task 3: `lib/core` BatteryCurve & InputProcessors (TDD)

**Description:** Using red-green-refactor TDD, implement the pure host-testable Li-Po battery discharge lookup/median filter (`battery_curve.hpp`) and input state machines (`input_processors.hpp`: trackball speed 1–5 scaling, velocity acceleration, click vs. `500 ms` hold detection; keyboard auto-capitalization, double-space-to-period, and backlight idle auto-timeout).

**Acceptance criteria:**
- [ ] `BatteryCurve` converts millivolts to 0–100% smoothly via monotonic Li-Po LUT, clamps extremes, and rejects single-sample ADC spikes via median filter
- [ ] `TrackballProcessor` converts directional pulses into scaled steps with optional acceleration and cleanly distinguishes short click vs. hold (`>= holdMs`)
- [ ] `TextInputProcessor` handles sentence-start auto-capitalization, double-space-to-period, and keyboard backlight inactivity timeout transitions

**Verification:**
- [ ] Tests pass: `pio test -e native -f test_battery_curve` and `pio test -e native -f test_input_processors`
- [ ] Full native suite & target build succeed: `pio test -e native && pio run -e tdeck_plus`

**Dependencies:** Task 2

**Files likely touched:**
- `lib/core/include/lily/core/battery_curve.hpp`
- `lib/core/include/lily/core/input_processors.hpp`
- `test/test_battery_curve/test_battery_curve.cpp`
- `test/test_input_processors/test_input_processors.cpp`

**Estimated scope:** Medium (4 files)

---

## Checkpoint 1: Core Portable Layer
- [ ] All native Unity test suites pass with zero warnings
- [ ] `tdeck_plus` firmware compiles cleanly
- [ ] Each completed task committed atomically to `main`

---

## Task 4: Board pins, power rail, SPI/I²C bus guards & LovyanGFX Display

**Description:** Implement T-Deck Plus GPIO definitions (`pins.hpp`), `BoardPower` (`GPIO 10` peripheral power rail + calibrated `GPIO 4` battery ADC), RAII `SpiBus`/`SpiGuard` and `I2cBus`/`I2cGuard` arbitration (pulling CS pins `12, 9, 39` HIGH before init), and the `LovyanGFX` ST7789 320×240 display + perceptual PWM backlight (`GPIO 42`) driver.

**Acceptance criteria:**
- [ ] `SpiBus::init()` enables `GPIO 10` and drives `CS` pins `12, 9, 39` HIGH before starting `SPI2_HOST` (`SCK=40, MOSI=41, MISO=38`)
- [ ] `I2cBus::init()` starts `Wire` (`SDA=18, SCL=8`) with mutex protection and provides an `I2cBus::scan()` helper
- [ ] `Display` initializes ST7789 in landscape `320×240`, sets PWM brightness on `GPIO 42`, and guards pixel flushes with `SpiGuard`

**Verification:**
- [ ] Tests pass: `pio test -e native`
- [ ] Build succeeds: `pio run -e tdeck_plus`

**Dependencies:** Task 3

**Files likely touched:**
- `lib/bsp/include/lily/bsp/pins.hpp`
- `lib/bsp/include/lily/bsp/bus.hpp` & `lib/bsp/src/bus.cpp`
- `lib/bsp/include/lily/bsp/power.hpp` & `lib/bsp/src/power.cpp`
- `lib/bsp/include/lily/bsp/display.hpp` & `lib/bsp/src/display.cpp`

**Estimated scope:** Medium (5–7 small paired hpp/cpp files — split into 4a bus+power and 4b display if diff exceeds ~300 lines)

---

## Task 5: Touch (GT911), Keyboard (ESP32-C3) & Trackball hardware drivers

**Description:** Implement the three physical input drivers over `bsp` bus guards and interrupts: GT911 capacitive touch (`0x5D`/`0x14` auto-detect, `INT=16`, landscape mapping), ESP32-C3 keyboard (`0x55` non-blocking char poll + `0x01` backlight control with safe inter-transaction delay), and interrupt-driven trackball (`GPIO 1, 2, 3, 15` + click `GPIO 0`) wired through `TrackballProcessor`.

**Acceptance criteria:**
- [ ] `Touch` auto-detects GT911 at `0x5D` or `0x14` under `I2cGuard` and outputs landscape `0..319 × 0..239` coordinates
- [ ] `Keyboard` polls characters from `0x55` without stalling I²C and sets keyboard backlight safely despite slave no-ACK write quirk
- [ ] `Trackball` captures ISR pulses on `GPIO 1, 2, 3, 15` and button state on `GPIO 0`, emitting clean navigation/click/hold events

**Verification:**
- [ ] Tests pass: `pio test -e native`
- [ ] Build succeeds: `pio run -e tdeck_plus`

**Dependencies:** Task 4

**Files likely touched:**
- `lib/bsp/include/lily/bsp/touch.hpp` & `lib/bsp/src/touch.cpp`
- `lib/bsp/include/lily/bsp/keyboard.hpp` & `lib/bsp/src/keyboard.cpp`
- `lib/bsp/include/lily/bsp/trackball.hpp` & `lib/bsp/src/trackball.cpp`

**Estimated scope:** Medium (6 small paired hpp/cpp files)

---

## Task 6: Storage (MicroSD + LittleFS), NVS SettingsStore & SX1262/GPS probes

**Description:** Implement mutex-guarded MicroSD FAT32 (`CS=39`) and internal LittleFS mounting with capacity reporting, NVS-backed persistence for `SettingsModel`, and non-destructive bring-up probes for the SX1262 LoRa chip (SPI status/register read on `CS=9`) and GPS UART (`GPIO 43/44` auto-detecting `38400` vs `9600` baud NMEA frames), wrapped under a single `Bsp::init()` facade.

**Acceptance criteria:**
- [ ] `Storage` mounts both LittleFS and MicroSD (under `SpiGuard`) cleanly without disrupting display flushes
- [ ] `SettingsNvs` loads/saves `SettingsModel` persistently across reboots and falls back safely to defaults on schema mismatch
- [ ] `Bsp` probes SX1262 SPI responsiveness and GPS UART baud rate (`38400` vs `9600`) without locking either bus

**Verification:**
- [ ] Tests pass: `pio test -e native`
- [ ] Build succeeds: `pio run -e tdeck_plus`

**Dependencies:** Task 5

**Files likely touched:**
- `lib/bsp/include/lily/bsp/storage.hpp` & `lib/bsp/src/storage.cpp`
- `lib/bsp/include/lily/bsp/settings_nvs.hpp` & `lib/bsp/src/settings_nvs.cpp`
- `lib/bsp/include/lily/bsp/bsp.hpp` & `lib/bsp/src/bsp.cpp`

**Estimated scope:** Medium (6 small paired hpp/cpp files)

---

## Task 7: On-device BSP Diagnostic Bring-Up & Live Hardware Verification

**Description:** Implement the LilyOS-styled (`#0A0E10` / `#151B1E` / `#5AD7F0`) 320×240 BSP Bring-Up Self-Test screen in `src/main.cpp`, flash it to the connected T-Deck Plus on `/dev/ttyACM0`, capture USB-CDC boot logs, and verify every peripheral interactively with the user (display orientation & backlight, touch crosshair, keyboard echo + hex + backlight toggle, exact trackball directional GPIO polarity, MicroSD free space, battery mV/%, I²C devices, SX1262 probe, GPS baud auto-detect).

**Acceptance criteria:**
- [ ] Firmware flashes cleanly to `/dev/ttyACM0` and boots upright in 320×240 landscape on both USB and battery
- [ ] USB-CDC serial log confirms PSRAM (8 MB), I²C devices (`0x55`, GT911, `0x40`), MicroSD FAT32 mount + capacity, LittleFS mount, SX1262 SPI probe, and GPS UART detection
- [ ] Interactive touch crosshair, keyboard echo/backlight, and trackball direction/click/hold verified on physical hardware (and any axis/polarity correction committed cleanly)

**Verification:**
- [ ] Tests pass: `pio test -e native`
- [ ] Flash & run: `pio run -e tdeck_plus -t upload --upload-port /dev/ttyACM0`
- [ ] Manual check: Capture serial log + confirm display, touch, keyboard, trackball, MicroSD, and battery on physical T-Deck Plus

**Dependencies:** Task 6

**Files likely touched:**
- `src/main.cpp`
- `lib/bsp/include/lily/bsp/pins.hpp` *(if physical trackball/touch orientation needs adjustment)*

**Estimated scope:** Small (1–2 files)

---

## Checkpoint 2: `bsp` Complete & Hardware Verified
- [ ] All native unit tests pass (`pio test -e native`)
- [ ] Target firmware builds cleanly (`pio run -e tdeck_plus`)
- [ ] Live hardware verification confirmed on T-Deck Plus
- [ ] All tasks committed atomically to `main`; ready to draft `SPEC-ui-kit.md`
