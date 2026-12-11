# Task List: `radio-core` (Module 3)

Commit discipline: **Implement → Test → Verify → Commit on `main` → Next task.**

---

## Task 1: Portable Radio Models, 21 Regions, Presets & Link-Budget Math (TDD)

**Description:** Using red-green-refactor TDD, implement pure C++17 `radio_types.hpp`, `radio_regions.hpp` (all 21 regions, Meshtastic slot hash & 9 presets, MeshCore 5 regional presets, Raw LoRa quick presets), and `link_budget.hpp` (Semtech SX1262 airtime, bitrate, sensitivity, link budget, auto-LDRO) in `lib/core`, covered by Unity native tests.

**Acceptance criteria:**
- [x] `computeLinkBudget()` matches Semtech SX1262 / `05_radio_config.html` formulas for SF5–SF12 and BW 62.5/125/250/500 kHz including auto-LDRO
- [x] All 21 regions, Meshtastic slot-to-MHz calculation (`US` LongFast = `906.875 MHz`, `EU_868` = `869.525 MHz`), MeshCore presets (`910.525`, `869.618`, `915.800`), sync words (`0x2B` vs `0x12`), config sanitization, and staged diff counter verified by unit tests
- [x] `pio test -e native` passes all existing 31 + new test suites with zero warnings

**Verification:**
- [x] Tests pass: `pio test -e native`

**Files likely touched:**
- `lib/core/include/lily/core/radio_types.hpp`
- `lib/core/include/lily/core/radio_regions.hpp`
- `lib/core/include/lily/core/link_budget.hpp`
- `test/test_link_budget/test_link_budget.cpp`
- `test/test_radio_regions/test_radio_regions.cpp`

---

## Task 2: `RadioLib` + `SpiGuard`-Locked `LilyRadioHal` & `RadioService`

**Description:** Add `jgromes/RadioLib@^7.1.2` to `[env:tdeck_plus]`, add `ScreenId::RadioConsole` + `ShellState` RF fields & Quick Controls hardware hook callback, and implement `lib/radio_core` (`LilyRadioHal`, `RadioService` with 1.8 V TCXO, DIO2 RF switch, 140 mA OCP, NVS `"radio_v1"`, DIO1 non-blocking RX/TX, 60-sample RSSI sparkline buffer, 24-packet log, `listenOnly` guard, `setEnabled` sleep/wake).

**Acceptance criteria:**
- [x] Every SX1262 SPI transfer locks `bsp::SpiBus` mutex cleanly via `LilyRadioHal`
- [x] `RadioService` never blocks LVGL on TX, enforces `listenOnly` in hardware HAL, and persists `RadioConfig` to NVS `"radio_v1"`
- [x] `pio test -e native` and `pio run -e tdeck_plus` both succeed with zero warnings

**Verification:**
- [x] Tests pass: `pio test -e native`
- [x] Build succeeds: `pio run -e tdeck_plus`

**Files likely touched:**
- `platformio.ini`
- `lib/core/include/lily/core/screen_stack.hpp`
- `lib/ui_kit/include/lily/ui/screen.hpp` & `src/overlays.cpp`
- `lib/radio_core/library.json`
- `lib/radio_core/include/lily/radio/radio_hal.hpp` & `src/radio_hal.cpp`
- `lib/radio_core/include/lily/radio/radio_service.hpp` & `src/radio_service.cpp`

---

## Task 3: Radio Live RX/TX Screen & Raw LoRa Console

**Description:** Implement the pixel-accurate **Radio Live** screen (`04_radio_live.html` — `Live | Config` segmented header, 30 px light frequency readout, SF/BW/CR chips, amber TX power bar, live RSSI/SNR bars, 60-point LVGL sparkline + dashed noise floor, live RX/CRC/TX counters, live StatusBar RX/TX pill, `Send test [T]` real TX) and **Raw LoRa Console (`[L]`)** (scrolling RX/TX log with RSSI/SNR + ASCII/hex + live composer to transmit raw LoRa text).

**Acceptance criteria:**
- [x] Radio Live matches `04_radio_live.html` layout and updates RSSI/SNR/sparkline/counters and StatusBar live pill dynamically
- [x] Pressing `Send test [T]` transmits a real LoRa frame (or warns if Listen Only is enabled)
- [x] Raw LoRa Console logs TX/RX frames and transmits custom typed payloads over SX1262
- [x] `pio run -e tdeck_plus` compiles cleanly with zero warnings

**Verification:**
- [x] Build succeeds: `pio run -e tdeck_plus`

**Files likely touched:**
- `lib/radio_core/include/lily/radio/radio_screens.hpp`
- `lib/radio_core/src/radio_live_screen.cpp`

---

## Task 4: Radio Config Screen with Live Link-Budget Diff & Staged Apply

**Description:** Implement the **Radio Config** screen (`05_radio_config.html` — Profile/Preset chips for Meshtastic / MeshCore / Raw LoRa, Region & Frequency/Slot selectors, BW `62.5/125/250/500`, SF `−/+` stepper `5..12`, CR `4/5..4/8`, Auto LDRO, 2×2 Live Link Estimate grid with cyan/amber before-vs-after deltas, TX power slider `-9..+22 dBm`, Preamble/Sync word `0x2B/0x12/0x34`, RX Continuous/Power save, Boosted RX/CRC/Invert IQ switches, and floating `StagedChangesBar` `Revert / Apply`).

**Acceptance criteria:**
- [x] Editing any parameter updates the 2×2 Link Estimate cards immediately and surfaces the floating `Revert / Apply` bar without disturbing the active link
- [x] `Revert` restores applied settings; `Apply` reconfigures the real SX1262, updates Home/StatusBar, and persists `"radio_v1"` to NVS
- [x] `pio run -e tdeck_plus` compiles cleanly with zero warnings

**Verification:**
- [x] Build succeeds: `pio run -e tdeck_plus`

**Files likely touched:**
- `lib/radio_core/src/radio_config_screen.cpp`

---

## Task 5: Wire `RadioService` in `main.cpp`, Flash & Verify Live SX1262 on T-Deck Plus

**Description:** Initialize `RadioService` in `src/main.cpp`, bind Quick Controls `LoRa radio` / `Listen only` callbacks, register the real Radio screens, flash `/dev/ttyACM0`, capture serial boot + TX verification logs, and verify live RF UI, sparkline, test TX, config staging/persistence, and zero SPI contention on the physical T-Deck Plus.

**Acceptance criteria:**
- [x] SX1262 initializes cleanly with `RADIOLIB_ERR_NONE` (1.8 V TCXO + DIO2 RF switch) and enters continuous RX
- [x] `Send test [T]` completes real TX via DIO1 IRQ and returns to RX; Listen Only blocks TX cleanly
- [x] Radio Config changes (including exact-kHz `Freq (MHz)` input, `1k/25k/125k/1M` step, `LongTurbo`, and `MC US West` presets) apply live and survive reboot via NVS; zero SPI glitches with LVGL display
- [x] All tasks verified and committed atomically on `main`

**Verification:**
- [x] Tests pass: `pio test -e native` (42/42 passing)
- [x] Flash & run: `pio run -e tdeck_plus -t upload --upload-port /dev/ttyACM0`
- [x] Manual check: Live hardware & UI verification with user on T-Deck Plus

**Files likely touched:**
- `src/main.cpp`
- `lib/core/include/lily/core/radio_types.hpp` & `radio_regions.hpp`
- `lib/radio_core/src/radio_config_screen.cpp` & `radio_service.cpp`
- `lib/ui_kit/src/screen.cpp`, `lvgl_bridge.cpp`, `components.cpp`, `home_screen.cpp`, `overlays.cpp`

---

## Checkpoint: `radio-core` Complete & Verified on Hardware
- [x] All native unit tests pass (`pio test -e native` — 42/42)
- [x] Target firmware builds cleanly with zero warnings (`pio run -e tdeck_plus`)
- [x] Live SX1262 RX/TX, RSSI sparkline, link-budget diffing, exact-kHz tuning, `LongTurbo` / `MC US West` presets, NVS persistence, and Quick Controls verified on T-Deck Plus
- [x] All tasks committed atomically to `main`; ready to spec next module (`mesh-protocols` or `gps-service`)
