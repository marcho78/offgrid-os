# Technical Plan: `radio-core` (Module 3)

Spec: [SPEC-radio-core.md](../SPEC-radio-core.md)  
Depends on: `bsp`, `ui-kit`

---

## Architecture Overview

```text
  [Radio Live]   [Radio Config]   [Raw Console]   [Quick Controls]
       \               |                /                 /
        +--------------+---------------+-----------------+
                       |
                       v
              [RadioService]  (lib/radio_core)
               - NVS "radio_v1" load/save
               - Non-blocking DIO1 ISR + tick()
               - 60-pt RSSI sparkline + 24-pkt log
               - Listen-only hardware TX guard
               - RxCallback hook for Module 6 & 8
                       |
                       v
              [LilyRadioHal]  (RadioLibHal subclass)
               - Acquires bsp::SpiBus mutex on every SPI burst
               - Drives SX1262 CS=9, DIO1=45, RST=17, BUSY=13
               - 1.8V TCXO (DIO3), DIO2 RF switch, 140mA OCP
                       |
                       v
          [lib/core Portable Radio Math & Tables]
           - radio_types.hpp (RadioConfig, sanitize, diff)
           - radio_regions.hpp (21 regions, Meshtastic + MeshCore + Raw presets)
           - link_budget.hpp (Semtech SX1262 airtime/bitrate/sensitivity/LDRO)
```

---

## Key Technical Decisions

1. **Zero-Contention SPI Arbitration (`LilyRadioHal`):**
   - Subclass `ArduinoHal` in `lib/radio_core/include/lily/radio/radio_hal.hpp`, overriding `spiBeginTransaction()` and `spiEndTransaction()` to lock/unlock `bsp::SpiBus` (using `bsp::SpiBus::lock()` / `unlock()`). Because LovyanGFX and MicroSD use the exact same FreeRTOS mutex on SPI2, SX1262 register reads/writes can never interleave with ST7789 pixel DMA flushes or SD card block transfers.
2. **Non-Blocking Interrupt-Driven RX/TX:**
   - `DIO1` (GPIO 45) attaches an `IRAM_ATTR` ISR that sets `volatile bool dio1Fired_ = true;` and nothing else.
   - `RadioService::tick(nowMs)` checks `dio1Fired_`:
     - If `transmitting_`: calls `radio_->finishTransmit()`, records actual TX airtime (`nowMs - txStartMs_`), increments `txCount`, clears `transmitting_`, and restarts continuous RX (`startReceive()`). Includes a safety watchdog timeout (`max(estimatedAirtimeMs * 3, 5000 ms)`) so a stuck TX never wedges the radio.
     - If receiving: reads payload via `radio_->readData(...)`, reads `getRSSI()` and `getSNR()`, handles `RADIOLIB_ERR_CRC_MISMATCH` cleanly (increments `crcErrCount`), appends to the 24-entry `RadioPacket` ring buffer for Raw Console, updates StatusBar live RX pill, invokes registered `RxCallback`, and re-arms `startReceive()`.
   - When idle in continuous RX, samples instant channel RSSI (`getRSSI(false)`) every `1000 ms` into a 60-sample circular buffer feeding the Radio Live sparkline.
3. **Complete Regional & Protocol Tables in `lib/core`:**
   - All 21 regions (`US`, `EU_868`, `EU_433`, `ANZ`, `NZ_865`, `JP`, `KR`, `TW`, `CN`, `IN`, `RU`, `TH`, `UA_433`, `UA_868`, `MY_433`, `MY_919`, `SG_923`, `PH_433`, `PH_868`, `PH_915`, `Wideband`).
   - Exact Meshtastic slot math: `numSlots = floor((freqEnd - freqStart) / bwKhz)` and `freq = freqStart + bw/2 + (slot - 1) * bw`, with exact DJB2 channel-name hash for default slot 0 (e.g. `"LongFast"` on `US` → slot 20 → `906.875 MHz`, `EU_868` → slot 1 → `869.525 MHz`).
   - Exact MeshCore presets (`US/CA Narrow 910.525 SF7/62.5/4-5`, `EU/UK Narrow 869.618 SF8/62.5/4-8`, `EU/UK Long Range 869.525 SF11/250/4-5`, `AU/NZ 915.800 SF8/62.5/4-5`, `NZ Narrow 917.375 SF8/62.5/4-5`, sync `0x12`, preamble 16).
   - Raw LoRa quick presets (`Long range`, `Balanced`, `Fast`, `Custom`) matching `05_radio_config.html`.
4. **Live Link-Budget Math (`link_budget.hpp`):**
   - Exact Semtech SX1262 datasheet formulas matching `05_radio_config.html` (`T_sym = 2^SF / BW`, `LDRO = T_sym > 16 ms`, bitrate, 32-byte airtime, thermal noise + 6 dB NF + SF SNR limit sensitivity, link budget = `TX_dBm - sensitivity`).
5. **Quick Controls Live Hardware Hooks:**
   - Add a lightweight `RadioActionHandler` callback on `ScreenManager` (or `ShellHooks`) so toggling `LoRa radio` or `Listen only` in Quick Controls calls `RadioService::setEnabled()` and `RadioService::setListenOnly()` immediately without creating a circular dependency between `ui_kit` and `radio_core`!

---

## Sequencing & Verification Plan
- **Task 1:** `lib/core` radio types, regions, presets, link budget + Unity host tests (`pio test -e native`).
- **Task 2:** `RadioLib` dependency + `LilyRadioHal` + `RadioService` + NVS persistence (`pio run -e tdeck_plus`).
- **Task 3:** **Radio Live** (`04_radio_live.html` + 60-pt sparkline + live RX/TX status pill) & **Raw LoRa Console** (`pio run -e tdeck_plus`).
- **Task 4:** **Radio Config** (`05_radio_config.html` + live 2×2 link-budget diff grid + staged `Revert / Apply`) (`pio run -e tdeck_plus`).
- **Task 5:** Wire `RadioService` & Quick Controls hooks in `src/main.cpp`, flash `/dev/ttyACM0`, capture serial telemetry, and verify live SX1262 operation on hardware.
