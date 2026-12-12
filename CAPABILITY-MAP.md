# Capability Map: LilyOS

Approved module decomposition and dependency build order for **LilyOS** (LILYGO T-Deck Plus).

| Module id | Responsibility | Depends on |
| :--- | :--- | :--- |
| `bsp` | PlatformIO + native unit-test harness, `GPIO 10` power rail, SPI/I²C bus mutex & CS arbitration, ST7789 display + PWM backlight, GT911 touch, ESP32-C3 keyboard + backlight, trackball + click/hold, MicroSD FAT32, LittleFS, battery ADC, NVS settings store, OS event bus | — |
| `ui-kit` | LVGL 9 Apple+Material 3 design system: Inter & JetBrains Mono bitmap fonts (`tnum`), color tokens, inset grouped lists, M3 switches, expressive horizontal/vertical sliders, segmented pills, chips, FAB + keycaps, trackball focus ring, persistent 20 px status bar + live pill, Quick Controls pull-down, Home launcher, universal search, `?` shortcut sheet | `bsp` |
| `radio-core` | SX1262 LoRa HAL, all regional bands & modem presets, live link-budget calculator, Radio Live RX/TX screen (RSSI sparkline + test TX), Radio Config screen (staged changes Revert/Apply), Raw LoRa packet console | `bsp`, `ui-kit` |
| `mesh-protocols` | Real over-the-air Meshtastic & MeshCore engines (crypto, framing, `#public`/`#hashtag`/PSK channels, DMs, adverts, node discovery, optional GPS position hook) + Messages, Join Channel, Nodes & Conversation screens | `radio-core`, `ui-kit` |
| `gps-service` | Auto-detected MIA-M10Q / L76K GNSS driver (NMEA + UBX/PAIR), UTC clock sync, 4-constellation polar Sky Plot, GPS & GPS Settings screens (wires live coordinates into `mesh-protocols`) | `bsp`, `ui-kit` |
| `audio-input` | MAX98357A speaker tones/alerts & SD WAV/MP3 playback, on-demand ES7210 mic voice memos, Sound screen (vertical volume pill, tones, quiet hours), Keyboard & Trackball screen (live key tester, backlight timeout, typing/trackball tuning) | `bsp`, `ui-kit` |
| `connectivity` | Wi-Fi scan/connect + NTP sync + on-device Wi-Fi Offline Map Downloader (choose region/zoom/style straight to MicroSD `/maps/`), BLE 5 scanner + BLE HID wireless keyboard, MicroSD Files & Notes, full Settings suite (Node identity, Display, Battery, Storage, About) | `bsp`, `ui-kit`, `radio-core`, `gps-service`, `audio-input` |
| `lua-apps` | Sandboxed Lua 5.4 app runtime loading `/apps/<name>/manifest.json` + `main.lua` from MicroSD, high-level LilyOS UI & safe hardware APIs, crash dialog, App Manager + starter example SD apps | `ui-kit`, `radio-core`, `gps-service`, `audio-input`, `connectivity` |

## Build Order (Acyclic DAG)
`bsp` → `ui-kit` → `radio-core` → `mesh-protocols` → `gps-service` → `audio-input` → `connectivity` → `lua-apps`

## Module Spec Index
- `SPEC-bsp.md` *(done — verified on hardware)*
- `SPEC-ui-kit.md` *(done — verified on hardware)*
- `SPEC-radio-core.md` *(done — verified on hardware)*
- `SPEC-mesh-protocols.md` *(done — verified on hardware)*
- `SPEC-gps-service.md` *(done — verified on hardware)*
- `SPEC-audio-input.md` *(done — verified on hardware)*
- `SPEC-connectivity.md` *(done — verified on hardware)*
- `SPEC-lua-apps.md` *(done — verified on hardware)*
