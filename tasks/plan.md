# Implementation Plan: `bsp` (Module 1)

## Overview
Stand up the PlatformIO build + host Unity unit-test pipeline, custom 16 MB dual-OTA + LittleFS partition table, portable `lib/core` primitives, and ESP32-S3 `lib/bsp` hardware drivers for the LILYGO T-Deck Plus—culminating in a live on-device **BSP Hardware Bring-Up** verification flashed to `/dev/ttyACM0`.

## Architecture Decisions
- **PlatformIO + `pioarduino` (Arduino-ESP32 Core 3.x / ESP-IDF 5.x):** Gives modern ESP-IDF 5 drivers (I2S std, LEDC, USB-Serial/JTAG, OPI PSRAM) with clean PlatformIO library resolution for `LovyanGFX`, `LVGL 9`, `RadioLib`, and `NimBLE-Arduino`.
- **Two-library separation (`lib/core` vs `lib/bsp`):** Pure C++17 logic (error model, event bus, battery discharge LUT, trackball velocity/hold state machine, keyboard auto-cap/double-space/backlight timer, settings validation) lives in `lib/core` with zero Arduino/ESP headers so it compiles and tests in milliseconds under `pio test -e native`.
- **Single SPI bus + single I²C bus mutexes (`SpiGuard` / `I2cGuard`):** Display (`CS=12`), LoRa (`CS=9`), and MicroSD (`CS=39`) share `SPI2_HOST` (`SCK=40, MOSI=41, MISO=38`); Keyboard (`0x55`), GT911 Touch (`0x5D`/`0x14`), and ES7210 (`0x40`) share `Wire` (`SDA=18, SCL=8`). Every hardware access takes an RAII guard and guarantees competing CS pins are HIGH before bus init.
- **No UART0 debug logs:** All serial output uses ESP32-S3 native USB-CDC (`ARDUINO_USB_CDC_ON_BOOT=1`, `ARDUINO_USB_MODE=1`) so `GPIO 43/44` remains dedicated to the internal GNSS receiver.
- **Fail-fast toolchain verification:** Task 1 verifies both `pio test -e native` and `pio run -e tdeck_plus` before writing drivers so any `pioarduino`/toolchain/PSRAM issue is caught immediately.

## Dependency Graph
```text
Task 1 (PlatformIO scaffold + 16 MB partition table)
   ├── Task 2 (lib/core: Result, EventBus, SettingsModel + Unity tests)
   └── Task 3 (lib/core: BatteryCurve, InputProcessors + Unity tests)
          │
          ▼ [Checkpoint 1: Core Portable Layer]
       Task 4 (lib/bsp: Pins, Power, SpiBus/I2cBus, LovyanGFX Display)
          │
          ├── Task 5 (lib/bsp: GT911 Touch, ESP32-C3 Keyboard, Trackball)
          └── Task 6 (lib/bsp: MicroSD + LittleFS, NVS Settings, SX1262 & GPS probes)
                 │
                 ▼
              Task 7 (On-device BSP Diagnostic Bring-Up + Live Hardware Test)
                 │
                 ▼ [Checkpoint 2: BSP Verified on Hardware]
```

## Task Index
Detailed tasks, acceptance criteria, and verification steps live in [tasks/todo.md](todo.md).

### Phase 1: Toolchain & Portable Core
- Task 1: PlatformIO scaffold, 16 MB partition table & smoke test
- Task 2: `lib/core` Result, EventBus & SettingsModel (TDD)
- Task 3: `lib/core` BatteryCurve & Trackball/Keyboard InputProcessors (TDD)
- **Checkpoint 1:** All native unit tests pass + target firmware builds cleanly

### Phase 2: T-Deck Plus Hardware Drivers
- Task 4: Board pins, power rail (`GPIO 10`), SPI/I²C RAII guards & LovyanGFX ST7789 display
- Task 5: GT911 capacitive touch, ESP32-C3 keyboard + backlight & trackball drivers
- Task 6: MicroSD + LittleFS storage, NVS settings persistence & SX1262/GPS probes

### Phase 3: Hardware Verification
- Task 7: On-device BSP Diagnostic Bring-Up screen flashed & verified on `/dev/ttyACM0`
- **Checkpoint 2:** Hardware bring-up confirmed on real T-Deck Plus, all commits clean on `main`

## Risks and Mitigations
| Risk | Impact | Mitigation |
| :--- | :--- | :--- |
| `pioarduino` package download or PlatformIO home cache needs network/writable dir outside sandbox | Med | Run initial PlatformIO platform/lib fetch cleanly outside sandbox if needed; keep subsequent pure native/code edits sandboxed |
| Shared SPI bus lockup between LovyanGFX, MicroSD, and SX1262 | High | Pull all 3 CS pins (`12, 9, 39`) HIGH at boot before SPI init, set `spi_3wire = false`, enable LovyanGFX bus lock + wrap all SPI operations in `SpiGuard` |
| Trackball directional GPIO polarity (`1, 2, 3, 15`) differs from web docs on this board revision | Med | Expose live raw GPIO pulse counters on the Task 7 Bring-Up screen so we confirm exact Up/Down/Left/Right mapping on physical hardware and lock it in `pins.hpp` |
| GT911 touch I²C address (`0x5D` vs `0x14`) or inverted X/Y axes | Med | Auto-probe both addresses on `I2cBus`, and verify live touch crosshair alignment on Task 7 Bring-Up screen |
| ESP32-C3 keyboard I²C write no-ACK quirk | Med | Ignore write ACK status on `0x55` backlight command and insert a short inter-transaction delay per hardware spec |
| GPS module batch (`MIA-M10Q` @ 38400 vs `L76K` @ 9600) | Low | Auto-probe both baud rates on `GPIO 43/44` for valid `$G` NMEA framing during Task 6/7 |
