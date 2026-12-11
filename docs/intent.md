# LilyOS — Confirmed Statement of Intent

## Outcome
Build **LilyOS**, a clean, intuitive, everyday handheld operating system for the **LILYGO T-Deck Plus** using an Apple-structure + Material 3-color design language (1:1 320×240 pixel grid, Inter + JetBrains Mono typography, dark tonal elevation, cyan accent seed `#5AD7F0`, trackball-first focus + touch always + keyboard shortcuts).

## User
- Primary: T-Deck Plus daily owner wanting a polished, intuitive handheld OS rather than clunky stock firmware or single-purpose tools.
- Secondary: Developers and power users dropping custom apps onto `/apps/` on the MicroSD card without recompiling the OS.

## Why Now
Stock T-Deck Plus firmware has poor UI/UX, and existing community firmwares (Meshtastic MUI, MeshCore builds, Bruce, Tactility) are either single-purpose or early-stage frameworks rather than one cohesive OS leveraging every onboard peripheral.

## Success Criteria
1. **UI/UX fidelity:** Every core screen from the UI concept (Home, Messages, Conversation, Radio Live RX/TX, Radio Config w/ live link estimate & staged apply, GPS w/ 4-constellation Sky Plot, GPS Settings, Sound, Quick Controls, Settings, Keyboard & Trackball, Shortcuts overlay) works smoothly with trackball, QWERTY keyboard, and capacitive touch.
2. **Fully functional LoRa core (all basics):** Real over-the-air support across all regional frequency bands & presets for:
   - **Meshtastic** (channels, DMs, nodes, region/modem presets, GPS position sharing)
   - **MeshCore** (channels, DMs, contacts/nodes, presets)
   - **Raw LoRa** (custom frequency/SF/BW/CR/power/sync-word, live RSSI/SNR sparkline, test TX & packet console)
3. **Full T-Deck Plus hardware support:** ST7789 display + PWM backlight, GT911 touch, ESP32-C3 QWERTY keyboard + backlight, trackball + center click, SX1262 LoRa, MIA-M10Q / L76K GPS (auto-detected), Wi-Fi + NTP sync, Bluetooth 5 LE (scanner + BLE HID mode), MAX98357A speaker + ES7210 mic, MicroSD storage, battery ADC & power management.
4. **OS App Layer (SD-card apps):** Sandboxed **Lua 5.4** runtime discovering `/apps/<name>/manifest.json` + `main.lua` from MicroSD, providing high-level LilyOS UI components (Apple/Material styled, automatic focus/touch/keyboard support) and safe hardware APIs (`lora`, `gps`, `wifi`, `ble`, `audio`, `fs`, `sys`).
5. **Engineering discipline:** Clean git history on `main`, testing and committing every verified increment before proceeding to the next.

## Constraints
- Hardware target: **ESP32-S3FN16R8** (rev v0.2, 240 MHz dual-core LX7, 16 MB QIO Flash, 8 MB OPI PSRAM, 320×240 RGB565 SPI LCD, shared SPI bus across Display/LoRa/SD, shared I²C across Keyboard/Touch/ES7210, GPS on UART0 `GPIO43/44`, peripheral power enable `GPIO10`).
- Native USB-Serial/JTAG used for flashing and serial logging (UART0 dedicated to GPS).
- ESP32-S3 supports Bluetooth 5 LE only (no Bluetooth Classic A2DP audio).

## Explicitly Out of Scope (v1)
- Obscure enterprise Meshtastic modules (MQTT bridge, external I²C sensors, PAX counter, store-and-forward, remote admin)
- Native `.elf` dynamic binary loading (avoided in v1 due to crash/ABI fragility; Lua sandbox is the v1 app model)
- Web browser, email client, retro console emulators, and offensive pentesting toolkits
