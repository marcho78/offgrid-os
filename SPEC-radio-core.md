# Spec: `radio-core` — SX1262 LoRa HAL, Regional Bands, Link Budget & Radio UI

Module ID: `radio-core` (see [CAPABILITY-MAP.md](CAPABILITY-MAP.md))  
Depends on: `bsp`, `ui-kit`

---

## Objective
Turn the T-Deck Plus's onboard **Semtech SX1262** transceiver into a rock-solid, zero-contention, multi-protocol LoRa engine that powers **Meshtastic**, **MeshCore**, and **Raw LoRa** across **all regional ISM frequency bands and modem presets**—paired with the pixel-accurate **Radio Live RX/TX** screen, **Radio Config** screen with live link-budget diffing & staged `Revert / Apply`, and a live **Raw LoRa Packet Console**.

Every downstream radio consumer (`mesh-protocols` in Module 6 and sandboxed SD-card Lua apps in Module 8) transmits and receives through `radio-core`'s clean `RadioService` API without ever touching SPI registers directly.

### User Stories / Acceptance Outcomes
- As a LoRa user anywhere in the world, I can select any **Meshtastic region & modem preset**, any **MeshCore regional preset**, or **Raw LoRa custom parameters** (150–960 MHz SX1262 hardware range, BW `62.5 / 125 / 250 / 500 kHz`, SF `5–12`, CR `4/5–4/8`, TX power `-9..+22 dBm`, preamble, sync word `0x2B / 0x12 / 0x34`, CRC, invert IQ, boosted RX gain), and my settings persist cleanly across reboots.
- As a user tuning parameters in **Radio Config**, I immediately see live **Bitrate**, **Airtime (32 B)**, **Sensitivity**, and **Link Budget** calculations with cyan/amber before-vs-after deltas, and my active link stays uninterrupted until I press **Apply** (or undo everything with **Revert**).
- As a user monitoring RF activity on **Radio Live**, I see real-time **RSSI**, **SNR**, a scrolling **RSSI sparkline**, live packet counters (`RX / CRC err / TX`), a live **Status Bar pill** (`RX · −98 dBm` / `TX · 206 ms`), and can press **`Send test [T]`** to transmit a real over-the-air LoRa test frame.
- As a user enabling **Listen only** (or disabling **LoRa radio**) from **Quick Controls**, the hardware HAL strictly blocks all transmissions (or puts the SX1262 into sleep) immediately.
- As an experimenter testing raw LoRa links, I can open the **Raw LoRa Console** directly from Radio Live to view incoming packets (RSSI, SNR, timestamp, hex + ASCII) and type/send custom raw LoRa payloads over the air.

---

## Assumptions
1. **Hardware Configuration (Verified on T-Deck Plus `/dev/ttyACM0`):**
   - SX1262 pins: `CS=9`, `RST=17`, `BUSY=13`, `DIO1=45` on shared SPI2 (`SCK=40, MOSI=41, MISO=38`).
   - External **1.8 V TCXO** driven via DIO3 (`tcxoVoltage = 1.8f`), DC-DC regulator enabled (`useRegulatorLDO = false`), **DIO2 RF antenna switch** enabled (`setDio2AsRfSwitch(true)`), OCP current limit `140 mA`.
2. **SPI Bus Safety:** `RadioLib` (`jgromes/RadioLib@^7.1.2`) runs through a custom **`LilyRadioHal`** adapter that acquires `bsp::SpiBus` mutex (`SpiGuard`) around every SPI transaction and pulls `CS=9` cleanly—preventing any bus collision with LovyanGFX ST7789 display flushes or MicroSD FAT32 I/O.
3. **Non-Blocking Interrupt-Driven RX/TX:** `DIO1` fires a minimal IRAM ISR flag; `RadioService::tick(nowMs)` drains received frames, handles TX completion & timeout recovery, updates the RSSI sparkline history, and publishes typed events (`RadioRxEvent`, `RadioTxEvent`, `RadioStateEvent`) on `bsp.events()` without ever blocking LVGL rendering.
4. **No Hardcoded Single Region:** All Meshtastic regions (`US`, `EU_868`, `EU_433`, `ANZ`, `NZ_865`, `JP`, `KR`, `TW`, `CN`, `IN`, `RU`, `TH`, `UA_433`, `UA_868`, `MY_433`, `MY_919`, `SG_923`, `PH_433`, `PH_868`, `PH_915`, `Wideband`), all 9 Meshtastic modem presets (`LongFast`, `LongModerate`, `LongSlow`, `VeryLongSlow`, `MediumFast`, `MediumSlow`, `ShortFast`, `ShortSlow`, `ShortTurbo`), MeshCore regional presets (`US/CA Narrow`, `EU/UK Narrow`, `EU/UK Long Range`, `AU/NZ`, `NZ Narrow`), and Raw LoRa quick presets (`Long range`, `Balanced`, `Fast`, `Custom`) are included in portable `lib/core` tables.
5. **Single-Device Verification:** On one T-Deck Plus without a second transmitter nearby, we verify live SX1262 initialization, register readback, live RSSI noise-floor sampling, real over-the-air TX completion via DIO1 IRQ (with measured TX airtime), Listen-Only TX blocking, NVS config persistence, and zero SPI contention while rendering LVGL. If a second LoRa node is present, live RX packets appear immediately in Radio Live & Console.

---

## Tech Stack
- **LoRa Driver:** `jgromes/RadioLib@^7.1.2` (target `tdeck_plus` only; ignored in `native`)
- **Portable Math & Tables (`lib/core`):** Pure C++17 headers (`radio_types.hpp`, `radio_regions.hpp`, `link_budget.hpp`) — 100% host-testable via `pio test -e native` (Unity)
- **Persistence:** Dedicated NVS blob (`"radio_v1"` in `"lilyos"` namespace) so radio config evolves independently of `SettingsModel`

---

## Public Interface Contracts

### 1. Portable Radio Models & Math (`lib/core/include/lily/core/`)
- **`radio_types.hpp`:**
  - `enum class RadioProfile : uint8_t { Meshtastic, MeshCore, RawLoRa };`
  - `enum class RegionId : uint8_t` (21 regions: `US`, `EU_868`, `EU_433`, `ANZ`, `NZ_865`, `JP`, `KR`, `TW`, `CN`, `IN`, `RU`, `TH`, `UA_433`, `UA_868`, `MY_433`, `MY_919`, `SG_923`, `PH_433`, `PH_868`, `PH_915`, `Wideband`)
  - `enum class ModemPresetId : uint8_t` (9 Meshtastic presets + 5 MeshCore presets + 3 Raw quick presets + `Custom`)
  - `struct RadioConfig`: `schemaVersion`, `profile`, `region`, `preset`, `freqKhz`, `bwHz` (`62500 / 125000 / 250000 / 500000`), `sf` (`5..12`), `crDenom` (`5..8`), `txPowerDbm` (`-9..22`), `preambleLen`, `syncWord` (`0x2B` / `0x12` / `0x34`), `crcEnabled`, `invertIq`, `boostedRxGain`, `powerSaveRx`, `channelSlot`, plus `sanitizeRadioConfig()` and `countRadioConfigDiffs(staged, applied)`.
- **`radio_regions.hpp`:**
  - `struct RegionInfo` (`id`, `code`, `label`, `freqStartKhz`, `freqEndKhz`, `maxPowerDbm`, `dutyCyclePct`, `defaultSlot`).
  - `computeMeshtasticSlotFreqKhz(RegionId, bwHz, uint16_t slot)` (exact channel-slot spacing formula + slot-0 default hash for `"LongFast"`).
  - `applyPresetToConfig(RadioConfig&, ModemPresetId)` (sets exact SF/BW/CR/syncWord/preamble and regional frequency for MeshCore / Meshtastic presets).
- **`link_budget.hpp`:**
  - `struct LinkBudgetEstimate { float bitrateBps; float airtimeMs; float sensitivityDbm; float linkBudgetDb; bool ldroRequired; };`
  - `computeLinkBudget(uint32_t bwHz, uint8_t sf, uint8_t crDenom, int8_t txPowerDbm, uint16_t preambleLen, size_t payloadBytes = 32, bool crcEnabled = true)` (exact Semtech SX1262 datasheet equations matching `05_radio_config.html`).

### 2. SX1262 Hardware Service (`lib/radio_core/include/lily/radio/`)
- **`radio_hal.hpp`:** `LilyRadioHal` bridging `RadioLib` to `bsp::SpiBus` with automatic `SpiGuard` locking per transaction.
- **`radio_service.hpp`:**
  - `struct RadioPacket { uint8_t data[255]; uint8_t len; float rssiDbm; float snrDb; uint32_t rxMs; bool crcError; };`
  - `struct RadioMetrics { uint32_t rxCount; uint32_t crcErrCount; uint32_t txCount; float lastRssiDbm; float lastSnrDb; float instantRssiDbm; uint32_t lastTxMs; bool transmitting; bool listening; bool sleeping; };`
  - `RadioService`:
    - `core::Error init(bsp::Bsp& bsp)` (loads `"radio_v1"` from NVS, initializes SX1262 with 1.8 V TCXO + DIO2 RF switch + 140 mA OCP, applies config, enters continuous RX).
    - `core::Error applyConfig(const core::RadioConfig& cfg, bool saveToNvs = true)` (validates, clamps to region power limit, reconfigures SX1262 atomically, restarts RX).
    - `core::Error setEnabled(bool on)` & `void setListenOnly(bool listenOnly)`.
    - `core::Error transmit(const uint8_t* data, size_t len)` (non-blocking TX via `startTransmit`; returns `Error::PermissionDenied` if `listenOnly`, `Error::Busy` if already TXing, `Error::InvalidArg` if `len == 0 || len > 255`).
    - `core::Error sendTestPing(const char* nodeName)` (sends compact `[LILY][PING] <nodeName> #<seq>` Raw LoRa test packet).
    - `void tick(uint32_t nowMs)` (processes DIO1 IRQ completions, samples instant RSSI into 60-point sparkline ring buffer every 1 s, updates `metrics()` & recent packet ring buffer for Console).
    - `using RxCallback = void (*)(const RadioPacket& pkt, void* ctx);` (`setRxCallback(...)` for Module 6 `mesh-protocols` & Module 8 `lua-apps`!).
- **`radio_screens.hpp`:**
  - `registerRadioScreens(ui::ScreenManager& mgr, RadioService& radio)` replacing the `ui-kit` preview stubs for `ScreenId::Radio`, `ScreenId::RadioConfig`, plus adding a `Raw LoRa Console` sub-view reachable from Radio Live (`[L]` key or button).

---

## Commands
```bash
# Run host-side unit tests (including radio_regions + link_budget + radio_config tests)
pio test -e native

# Build LilyOS firmware for T-Deck Plus with RadioLib + radio-core
pio run -e tdeck_plus

# Flash to connected T-Deck Plus
pio run -e tdeck_plus -t upload --upload-port /dev/ttyACM0
```

---

## Project Structure
```text
lilyos/
├── lib/
│   ├── core/include/lily/core/
│   │   ├── radio_types.hpp           # RadioConfig, regions, presets, diff/sanitize
│   │   ├── radio_regions.hpp         # Complete Meshtastic + MeshCore + Raw regional tables
│   │   └── link_budget.hpp           # Semtech SX1262 airtime, bitrate, sensitivity, LDRO
│   └── radio_core/
│       ├── library.json
│       ├── include/lily/radio/
│       │   ├── radio_hal.hpp         # SpiGuard-protected RadioLibHal
│       │   ├── radio_service.hpp     # SX1262 lifecycle, RX/TX queue, RSSI sparkline, NVS
│       │   └── radio_screens.hpp     # Radio Live, Radio Config, Raw LoRa Console screens
│       └── src/
│           ├── radio_hal.cpp
│           ├── radio_service.cpp
│           └── radio_screens.cpp
└── test/
    ├── test_link_budget/             # Native Unity tests matching Semtech & concept math
    └── test_radio_regions/           # Native Unity tests for Meshtastic/MeshCore/Raw regions & presets
```

---

## Testing Strategy
1. **Host Native Unit Tests (`pio test -e native`):**
   - `test_link_budget`: Verify exact `LongFast`, `Balanced (SF9/BW125/CR4/5)`, `SF12/BW125` (`LDRO=true`), `ShortFast`, and MeshCore `62.5 kHz` bitrate, airtime, sensitivity, and link budget numbers against Semtech SX1262 formulas.
   - `test_radio_regions`: Verify all 21 regions, slot-to-MHz calculation (`US` LongFast slot 20 = `906.875 MHz`, `EU_868` = `869.525 MHz`), MeshCore presets (`910.525`, `869.618`, `915.800 MHz`), sync words (`0x2B` vs `0x12`), config sanitization, and staged diff counter.
2. **On-Device Hardware Verification (`/dev/ttyACM0`):**
   - Verify SX1262 initializes with `RADIOLIB_ERR_NONE`, 1.8 V TCXO, DIO2 RF switch, and enters continuous RX with real noise-floor RSSI readings plotting smoothly on the sparkline.
   - Verify pressing **`Send test [T]`** triggers real SX1262 TX (`TX · NNN ms` amber live pill in Status Bar, `TX` counter increments, DIO1 TX-done IRQ fires cleanly, radio returns to continuous RX).
   - Verify **Listen only** in Quick Controls blocks TX cleanly and shows an alert toast; disabling **LoRa radio** puts SX1262 to sleep.
   - Verify **Radio Config** live link-budget diff cards update immediately on SF/BW/CR/Preset changes, `Revert` restores previous values, and `Apply` reconfigures SX1262 + persists across device reboot.
   - Verify **Raw LoRa Console** lets you type and transmit custom text over the air and logs TX/RX frames with zero SPI contention against display flushes.

---

## Boundaries
- **Always:**
  - Guard every SX1262 SPI transfer through `bsp::SpiBus` mutex (`LilyRadioHal`) so display flushes and SD reads never corrupt radio registers.
  - Enforce `listenOnly` inside `RadioService::transmit()` itself (not just in UI buttons) so no background service or Lua script can bypass silent mode.
  - Keep all `lib/core` radio math & tables free of Arduino/RadioLib headers so native unit tests run in <1 second.
- **Ask first:**
  - Allowing TX power above regional legal ceilings without an explicit user confirmation warning.
  - Adding non-LoRa modulation modes (FSK/GFSK) beyond LoRa in v1.
- **Never:**
  - Call `RadioLib` SPI functions inside the `DIO1` hardware ISR (set a volatile flag only and service in `tick()`).
  - Run blocking `radio.transmit()` calls that freeze LVGL rendering for >1 second (always use non-blocking `startTransmit()` + DIO1 completion).

---

## Success Criteria
- [ ] `pio test -e native` passes all existing 31 tests + new `test_link_budget` and `test_radio_regions` suites with zero warnings.
- [ ] `pio run -e tdeck_plus` compiles cleanly with `RadioLib` and zero compiler warnings.
- [ ] On the physical T-Deck Plus:
  - SX1262 boots into continuous RX with live RSSI sparkline and zero SPI contention with LVGL.
  - All Meshtastic regions/presets, MeshCore regional presets, and Raw LoRa custom tuning work and persist across reboot via NVS.
  - **Radio Live** matches `04_radio_live.html`, **Radio Config** matches `05_radio_config.html` with live link-budget diffing + `Revert / Apply`, and **Raw LoRa Console** sends/logs real frames.
  - Quick Controls `LoRa radio` and `Listen only` control the real SX1262 hardware immediately.
