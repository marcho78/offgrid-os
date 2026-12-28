# ADR-001: Unified Multi-Board Codebase with Capability Gating

## Status
Accepted

## Date
2026-12-21

## Context
Off Grid OS originated on the **LILYGO T-Deck Plus** (`ESP32-S3FN16R8`, 16 MB Flash, 8 MB OPI PSRAM, 320×240 IPS touch display, QWERTY keyboard, trackball, GPS, audio, MicroSD). Expanding to the **$20 Heltec WiFi LoRa 32 V3** (`ESP32-S3FN8`, 8 MB Flash, 0 MB PSRAM, 128×64 SSD1306 OLED, single `PRG` button) required deciding how to organize code, versioning, memory budgets, and the Web Console UI.

Key constraints:
- ~90% of the firmware is identical across both boards (SX1262 LoRa HAL, Meshtastic & MeshCore wire codecs, Repeater engine, Wi-Fi/BLE companion bridges, MQTT, AI Agent, Web Console & `/chat` PWA, Themes, OTA).
- Heltec V3 has **0 MB PSRAM** (~320 KB total internal SRAM, with ~60–140 KB free DRAM during live Wi-Fi + LoRa + TLS operation) and half the flash capacity (8 MB vs 16 MB).
- Users running mixed fleets (e.g., T-Deck Plus handheld + Heltec V3 repeaters/gateways) need predictable protocol and API compatibility across devices.

## Decision
Maintain a **single unified PlatformIO repository and unified semantic version** (`lib/core/include/lily/core/version.hpp`) supporting both `[env:tdeck_plus]` and `[env:heltec_v3]`, using:

1. **Board-specific entry points & partition tables:**
   - `src/main.cpp` + `partitions/lilyos_16mb.csv` for T-Deck Plus (dual 6 MB OTA slots).
   - `src/main_heltec.cpp` + `partitions/lilyos_8mb.csv` for Heltec V3 (dual 3.375 MB OTA slots).
2. **Compile-time capability flags:**
   - `LILYOS_TARGET_TDECK_PLUS` vs. `LILYOS_TARGET_HELTEC_V3`, `LILYOS_HEADLESS`, and `LILYOS_COMPACT_RAM`.
   - `heltec_v3` excludes `lvgl`, `LovyanGFX`, `ui_kit`, `gps_service`, `audio_input`, `lua_vm`, and `lua_apps` via `lib_ignore`.
   - Compact RAM bounds scale static ring buffers safely (`kMaxChannels`: 48 → 24, `kMaxPeers`: 160 → 40, `kMaxMessages`: 96 → 32, Agent HTTP buffers: 12 KB → 3–4 KB).
3. **Runtime capability advertisement in `/api/v1/status`:**
   - The single embedded Web Console (`web_console/index.html`) reads `device.capabilities` (`touchUi`, `mirror`, `audio`, `gps`, `sdCard`, `keyboard`, `lua`) and dynamically hides unsupported UI tabs while promoting Radio & Network into a clean 5-slot mobile bar on headless boards.
4. **Clean Wi-Fi / BLE mutual exclusion on Heltec V3:**
   - Switching between Wi-Fi and BLE on Heltec V3 persists preference in NVS and performs a clean reboot so neither radio stack fragments the limited internal DRAM.

## Alternatives Considered

### Separate Git Repositories per Board
- Pros: Independent release cadence and smaller individual repos.
- Cons: Every LoRa bugfix, protocol update, Web Console improvement, and unit test would have to be cherry-picked across repos; version mismatch confusion for users with both boards.
- Rejected: Maintenance overhead outweighs benefits when 90% of the code is shared.

### Runtime Dynamic Heap Allocation Everywhere
- Pros: One binary configuration without `LILYOS_COMPACT_RAM`.
- Cons: Risk of OOM crashes or heap fragmentation on zero-PSRAM Heltec V3 during TLS handshakes or chunked HTTP streaming.
- Rejected: Deterministic static/PSRAM-preferring budgets keep long-running repeaters stable for weeks.

## Consequences
- Every release tag (`vX.Y.Z`) builds and publishes matching `factory.bin` and `ota.bin` binaries for both boards from CI automatically.
- Contributors must verify both `pio run -e tdeck_plus` and `pio run -e heltec_v3` (enforced by `.github/workflows/ci.yml`).
- Boards do not need to be re-flashed for releases that only touch another board's UI; they simply jump to the latest unified version on their next update.
