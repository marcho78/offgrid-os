# Spec: `bsp` — T-Deck Plus Board Support Package & Core OS Primitives

Module ID: `bsp` (see [CAPABILITY-MAP.md](CAPABILITY-MAP.md))  
Depends on: — *(foundation layer)*

---

## Objective
Build the rock-solid hardware abstraction, shared-bus arbitration, persistent configuration store, OS event bus, and automated test/build foundation for **LilyOS** on the **LILYGO T-Deck Plus** (`ESP32-S3FN16R8`, 16 MB QIO Flash, 8 MB OPI PSRAM).

Every higher-level module (`ui-kit`, `radio-core`, `gps-service`, `audio-input`, `mesh-protocols`, `connectivity`, `lua-apps`) talks strictly to `bsp` contracts—never directly to raw GPIOs or unlocked SPI/I²C peripherals—so display rendering, LoRa packets, MicroSD I/O, touch, and keyboard input never collide or lock up the device.

### User Stories / Acceptance Outcomes
- As a T-Deck Plus user, powering on via battery or USB-C reliably brings up the display, backlight, keyboard, trackball, touchscreen, and MicroSD card every single boot without manual resets or SPI bus lockups.
- As a firmware developer, I can run fast host-side unit tests (`pio test -e native`) in seconds without hardware, AND flash an on-device **BSP Diagnostic Bring-Up** build (`pio run -e tdeck_plus -t upload`) that visibly renders on the 320×240 LCD and confirms every onboard peripheral (display, touch, keyboard, trackball, SD card, battery voltage, I²C probe, SX1262 chip ID probe, GPS UART probe) live on hardware.

---

## Assumptions
1. **Framework:** PlatformIO with `pioarduino/platform-espressif32` (Arduino-ESP32 Core 3.x on ESP-IDF 5.x) + C++17, giving access to both modern ESP-IDF 5 drivers and the rich Arduino library ecosystem (`LovyanGFX`, `RadioLib`, `NimBLE-Arduino`, `LVGL 9`).
2. **Display driver:** `LovyanGFX` (`LGFX_Device` on `SPI2_HOST`, 40 MHz write, `spi_3wire = false`, DMA-ready) instead of `TFT_eSPI` (avoids brittle macro header patching in `.pio/libdeps` and gives clean C++ bus locking).
3. **Partition layout:** Custom 16 MB partition table (`partitions/lilyos_16mb.csv`) with dual 6 MB OTA app slots (`app0`, `app1`), `nvs` (32 KB), `otadata` (8 KB), internal `littlefs` (~3.8 MB for messages/node DB/settings when no SD card is inserted), and `coredump` (64 KB).
4. **Native USB logging:** All serial logs go over ESP32-S3 native USB CDC (`-DARDUINO_USB_CDC_ON_BOOT=1 -DARDUINO_USB_MODE=1`); `UART0` (`GPIO 43/44`) is left exclusively for the internal GPS module.
5. **No C++ exceptions / no RTTI** in firmware builds; all fallible `bsp` APIs return a consistent `lily::Result<T>` or `lily::Error` enum.

---

## Tech Stack
- **Build & Test Tool:** PlatformIO Core 6.2 (`pio`), `uvx esptool` 5.x for backup/flash utilities
- **Platform:** `pioarduino/platform-espressif32` (pinned stable release tag during implementation)
- **Language:** C++17 (`-std=gnu++17`, `-O2`/`-O3` for target, native `g++` for host tests)
- **Display Library:** `lovyan03/LovyanGFX@^1.2.0`
- **Unit Testing:** PlatformIO `Unity` framework (`-e native` host runner)

---

## Public Interface Contracts (Boundary for Downstream Modules)

All `bsp` headers live under `lib/bsp/include/lily/bsp/` and `lib/core/include/lily/core/`:

### 1. Uniform Error Model (`lily/core/result.hpp`)
- `enum class Error : uint8_t { Ok, InvalidArg, NotInitialized, Timeout, BusBusy, HardwareFault, NotFound, NoMedia, OutOfMemory, Unsupported };`
- `template <typename T> struct Result { T value; Error error; bool ok() const; };`

### 2. Shared Bus Arbitration (`lily/bsp/bus.hpp`)
- `SpiBus::init()` — pulls `GPIO 10` HIGH, pulls all SPI CS pins (`12`, `9`, `39`) HIGH before bus startup, initializes `SPI2_HOST` (`SCK=40, MOSI=41, MISO=38`) and creates a FreeRTOS recursive mutex.
- `SpiGuard` (RAII lock) — acquires SPI mutex with bounded timeout (`ms`), enforces deselection of competing CS lines on release.
- `I2cBus::init()` — initializes `Wire` (`SDA=18, SCL=8`, 400 kHz) with a FreeRTOS mutex + `I2cGuard` RAII lock + `scan()` probe utility.

### 3. Board Peripherals (`lily/bsp/*.hpp`)
- **`BoardPower`** (`power.hpp`): `enablePeripherals(bool on)` (`GPIO 10`), `batteryStatus()` → `{ millivolts, percent, isChargingGuess }` (calibrated Li-Po discharge LUT on `GPIO 4` ADC with multi-sample median filter).
- **`Display`** (`display.hpp`): `init()`, `setBrightness(uint8_t pct)` (PWM on `GPIO 42`, perceptual gamma curve), `flushRect(x, y, w, h, rgb565_pixels)` (acquires `SpiGuard`, DMA-capable), `fillScreen()`, `width()` (`320`), `height()` (`240`).
- **`Touch`** (`touch.hpp`): GT911 over `I2cGuard` (auto-detects `0x5D` or `0x14`, interrupt-assisted on `GPIO 16`), `poll()` → `TouchPoint { bool pressed; int16_t x; int16_t y; }` rotated to 320×240 landscape coordinates.
- **`Keyboard`** (`keyboard.hpp`): ESP32-C3 slave at `0x55` over `I2cGuard`, `pollChar()` (non-blocking), `setBacklight(uint8_t pct)` (sends `0x01` + duty byte with required inter-transaction delay, ignores missing slave ACK per hardware quirk), pure host-testable `TextInputProcessor` (auto-capitalize sentence start, double-space-to-period, backlight auto-timeout tracker).
- **`Trackball`** (`trackball.hpp`): Interrupt-driven quadrature/pulse counters on `GPIO 1, 2, 3, 15` + center button on `GPIO 0`, pure host-testable `TrackballProcessor` implementing configurable speed (1–5), velocity acceleration curve, click vs. hold (`0.5 s`) detection, and directional navigation events (`Up/Down/Left/Right/Click/Hold`).
- **`Storage`** (`storage.hpp`): MicroSD mount/unmount over `SpiGuard` (`CS=39`), internal LittleFS mount, capacity stats (`totalBytes`, `freeBytes`), and safe RAII file helpers.
- **`SettingsStore`** (`settings.hpp`): Typed NVS-backed persistent settings (`displayBrightness`, `displayTimeoutSec`, `kbBrightness`, `kbTimeoutSec`, `kbAutoCap`, `kbDoubleSpacePeriod`, `trackballSpeed`, `trackballAccel`, `trackballHoldMs`, `nodeName`, etc.) with defaults, schema version, and atomic save.
- **`EventBus`** (`lily/core/event_bus.hpp`): Fixed-capacity, lock-safe publish/subscribe event queue (no heap churn in steady state) carrying typed `OsEvent` variants (`Key`, `Trackball`, `Touch`, `Battery`, `RadioState`, `GpsFix`, `SendPositionRequest`, `Toast`) so modules stay decoupled.

---

## Commands
```bash
# Run host-side unit tests (fast, no hardware required)
pio test -e native

# Build firmware for LILYGO T-Deck Plus
pio run -e tdeck_plus

# Flash firmware to connected T-Deck Plus on /dev/ttyACM0
pio run -e tdeck_plus -t upload --upload-port /dev/ttyACM0

# Open USB-CDC serial monitor (115200 baud)
pio device monitor --port /dev/ttyACM0 --baud 115200
```

---

## Project Structure
```text
lilyos/
├── platformio.ini                 # Env definitions: tdeck_plus + native
├── partitions/
│   └── lilyos_16mb.csv            # 16 MB dual-OTA + LittleFS + coredump table
├── lib/
│   ├── core/                      # Pure portable C++17 (host-testable)
│   │   ├── include/lily/core/     # result.hpp, event_bus.hpp, battery_curve.hpp,
│   │   │                          # input_processors.hpp, settings_model.hpp
│   │   └── src/
│   └── bsp/                       # ESP32-S3 T-Deck Plus hardware drivers
│       ├── include/lily/bsp/      # pins.hpp, bus.hpp, power.hpp, display.hpp,
│       │                          # touch.hpp, keyboard.hpp, trackball.hpp,
│       │                          # storage.hpp, settings_nvs.hpp, bsp.hpp
│       └── src/
├── src/
│   └── main.cpp                   # Module 1: BSP Bring-Up & Hardware Self-Test screen
└── test/
    ├── test_battery_curve/        # Native Unity tests
    ├── test_input_processors/     # Trackball accel/hold + keyboard auto-cap/timeout
    ├── test_event_bus/            # Lock-free / bounded queue & pub-sub tests
    └── test_settings_model/       # Validation, clamping, defaults, schema checks
```

---

## Code Style
- Namespace: `lily::core` (hardware-independent, host-testable) and `lily::bsp` (ESP32-S3 hardware).
- Naming: `PascalCase` types, `camelCase` methods/variables, `kConstantName` compile-time constants, `snake_case` filenames.
- No raw `new`/`delete` in runtime loops; prefer stack allocation, fixed-size ring buffers, or explicit PSRAM helpers.
- Always guard shared bus operations with RAII locks:

```cpp
lily::Result<uint8_t> Keyboard::pollChar() {
  I2cGuard lock(i2c_, pdMS_TO_TICKS(20));
  if (!lock.acquired()) {
    return {0, Error::BusBusy};
  }
  uint8_t ch = 0;
  if (i2c_.readBytes(kKeyboardI2cAddr, &ch, 1) != Error::Ok) {
    return {0, Error::HardwareFault};
  }
  return {ch, Error::Ok};
}
```

---

## Testing Strategy
1. **Host Native Unit Tests (`pio test -e native`, Unity):**
   - `battery_curve`: Li-Po voltage-to-percentage interpolation, clamping (0–100%), median ADC noise filtering.
   - `input_processors`: Trackball directional pulse aggregation, speed scaling (1–5), acceleration ramp, click vs. hold (`500 ms` threshold) edge cases; keyboard auto-capitalization, double-space-to-period, backlight timeout expiration.
   - `event_bus`: Publish/subscribe delivery, queue overflow policy (drop-oldest vs. reject), unsubscribe safety.
   - `settings_model`: Clamping out-of-range values, defaults, version migration check.
2. **On-Device Hardware Verification (`tdeck_plus` Bring-Up Screen on `/dev/ttyACM0`):**
   - Visual verification on the 320×240 ST7789 screen (dark `#0A0E10` canvas + cyan `#5AD7F0` status header + live peripheral checklist):
     - Power rail (`GPIO 10`) active on both USB & battery
     - Display orientation (landscape 320×240 upright above keyboard) + backlight PWM sweep
     - I²C scan reports `0x55` (Keyboard), `0x5D`/`0x14` (GT911 Touch), `0x40` (ES7210)
     - Live touch coordinate crosshair + live key press echo (ASCII + hex) + keyboard backlight toggle
     - Live trackball direction deltas (verifying exact `GPIO 1/2/3/15` → Up/Down/Left/Right mapping on this physical unit!) + click/hold indicator
     - MicroSD mount status & free space (if card inserted) + LittleFS mount status
     - Live battery ADC millivolts & %
     - Non-destructive probe of SX1262 SPI responsiveness & GPS UART baud auto-detection (`38400` vs `9600` NMEA bytes seen)

---

## Boundaries
- **Always:**
  - Pull `GPIO 10` HIGH and all three SPI CS pins HIGH before initializing SPI peripherals.
  - Guard every SPI and I²C access with `SpiGuard` / `I2cGuard`.
  - Run `pio test -e native` and `pio run -e tdeck_plus` before every commit.
  - Keep pure logic in `lib/core` so it compiles and tests natively without Arduino headers.
- **Ask first:**
  - Changing the 16 MB partition layout after initial flash.
  - Adding new third-party dependencies beyond `LovyanGFX`.
  - Modifying ESP32-C3 keyboard coprocessor firmware (never touched without explicit approval).
- **Never:**
  - Print debug logs to `UART0` (`GPIO 43/44`).
  - Leave `ES7210` microphone active during normal idle (initialized on-demand in `audio-input` to protect `GPIO 0`).
  - Overwrite or delete `backups/tdeck-plus-stock-16mb.bin`.

---

## Success Criteria
- [ ] `pio test -e native` passes 100% of unit tests across all 4 test suites with zero warnings.
- [ ] `pio run -e tdeck_plus` builds cleanly with PSRAM enabled (`qio_opi`) and fits comfortably inside the 6 MB `app0` partition.
- [ ] Flashed on the user's T-Deck Plus (`/dev/ttyACM0`), the BSP Bring-Up screen renders cleanly in upright 320×240 landscape, confirms I²C devices (`0x55`, GT911, `0x40`), detects exact trackball Up/Down/Left/Right GPIO polarity, echoes keyboard + touch input smoothly, reads battery voltage, mounts LittleFS (and MicroSD if inserted), and logs GPS baud / SX1262 probe cleanly over USB-CDC without a single crash or bus lockup.
- [ ] Every verified increment is committed cleanly to `main`.

---

## Resolved Decisions
1. **MicroSD card present:** FAT32 MicroSD card is inserted in the T-Deck Plus and will be verified live during BSP bring-up (alongside internal LittleFS).
2. **All LoRa frequency bands supported:** Firmware never hardcodes a single regional SKU band; `radio-core` will expose all regional LoRa / Meshtastic / MeshCore bands and presets selectable in software.
