# Changelog

All notable changes to **Off Grid OS** are documented in this file.
Both **LILYGO T-Deck Plus** (`tdeck_plus`) and **Heltec WiFi LoRa 32 V3** (`heltec_v3`) share one unified release version. Changes specific to a single board are tagged `[T-Deck Plus]` or `[Heltec V3]`.

---

## [0.18.2] - 2026-12-29

### Added
- **Beta Update Channel & Pre-Release Pipeline `[All]`:** Added a **Stable / Beta** channel toggle in Web Console **Settings → Firmware Update** backed by CORS-enabled `flasher/latest.json` and `flasher/beta.json` with SemVer pre-release ordering. Tagging `vX.Y.Z-rc.N` publishes a GitHub Pre-Release without affecting Stable users.
- **Two-Way Meshtastic ★ Favorite Sync `[All]`:** Pinned peers now sync to the official Meshtastic app as `is_favorite = true` (field `10`), and starring/unstarring nodes inside the Meshtastic app (`set_favorite_node` / `remove_favorite_node`) persists directly to Off-Grid OS.

### Fixed
- **Ranked Meshtastic Companion Node Sync `[All]`:** `WantConfig` now ranks peers (**Pinned → Unread → Active DM → Named/PKI → Unnamed**, newest first) instead of truncating unsorted array indices, raises T-Deck Plus BLE sync capacity from `40` to `100` peers (`160` over TCP; Heltec V3 compact-RAM stays at `24` ranked peers), and emits explicit `hops_away = 0` for direct nodes.
- **Forwarded PKI Direct Messages in Meshtastic Mobile App `[All]`:** Incoming encrypted DMs forwarded over BLE/TCP now carry `pki_encrypted = true` (field `17`), sender `public_key` (field `16`), and non-zero `packetId` so encrypted replies appear reliably in modern Meshtastic mobile apps.
- **T-Deck Direct Tab Responsiveness & Freeze Prevention `[T-Deck Plus]`:** Paginated **Messages → Direct** to 24 rows with a `Show more nodes` loader, switched to shared `LV_LAYOUT_FLEX` row styles, and throttled background RF refreshes to eliminate freezes on busy 160-peer regional meshes.
- **Strict UTF-8 Sanitization `[All]`:** Drops malformed/truncated trailing UTF-8 emoji bytes in both Web Console JSON and Meshtastic Protobuf outputs.

---

## [0.18.1] - 2026-12-29

### Added
- **Pinned Favorite Nodes `[All]`:** Pin any peer on T-Deck (**Messages → Direct `[F]`** or DM header **Pin** button), Web Console, or `/chat` (`POST /api/v1/mesh/pin`). Pinned nodes stay locked at the top of Direct lists and are immune to peer table eviction.
- **Automatic Web Console Update Notifications & 1-Click Browser OTA `[All]`:** When your browser has internet access, the local Web Console checks `https://offgrid.devsecai.sh/flasher/latest.json` (while keeping the ESP32 radio 100% off-grid with zero TLS RAM overhead) and shows an **Update Available** pill + 1-click SHA-256 verified OTA installer for the exact board. Fails silently when off-grid and includes a browser toggle.
- **Automatic Site & Flasher Versioning:** `scripts/build_site.sh` and `offgrid.devsecai.sh` automatically stamp the latest firmware release version, generate CORS-enabled `flasher/latest.json` with SHA-256 checksums, and keep Web Flasher manifests in sync.

### Fixed
- **Smart Peer Table Eviction `[All]`:** Undecrypted SoCalMesh `"Node XXXX"` stubs are now evicted first and can never evict pinned, chatted, or named/PKI nodes out of the peer table.
- **Scroll-Safe T-Deck Direct Node List `[T-Deck Plus]`:** `MessagesScreen::rebuild()` now preserves scroll position and focused peer across live RF updates, throttles refreshes while actively scrolling, and ranks **Pinned → Unread → DM Conversations → Named/PKI → Unnamed**.

---

## [0.18.0] - 2026-12-28

### Added
- **Open-Source Repository & Multi-Board Release Packaging `[All]`:**
  - Dedicated hardware guides for [LILYGO T-Deck Plus](boards/lilygo-tdeck-plus/README.md) and [Heltec WiFi LoRa 32 V3](boards/heltec-v3/README.md).
  - Browser-based **ESP Web Tools** flasher (`flasher/`) and cross-platform CLI flasher (`tools/flash.sh`).
  - Automated GitHub Actions CI (24 native unit test suites + dual-board firmware builds) and tagged Release publishing with prebuilt `.factory.bin`, `.ota.bin`, and `SHA256SUMS.txt`.
  - GPL-3.0 `LICENSE`, `CONTRIBUTING.md`, `SECURITY.md`, and foundational Architecture Decision Records (`docs/decisions/`).
- **Meshtastic Last-Relay Hop ID Capture `[All]`:** Multi-hop Meshtastic messages now record the 1-byte `relayNode` header field and display e.g. `4 hops (via 0x7E)` alongside MeshCore's full repeater route (`2 hops (0xEE → 0x4A)`).

### Fixed
- **Web Console Chat Hops Live Toggle `[All]`:** Fixed clicking **Hops: On/Off** in the main Web Console immediately redrawing the active thread (`renderActiveChat()`).
- **Explicit 0-Hop Direct Label `[All]`:** Incoming 0-hop messages now render `0 hops (Direct)` across Web Console, `/chat`, and T-Deck screen so hop counts are never ambiguous.

---

## [0.17.3] - 2026-12-27

### Added
- **Toggleable "Show Hop Info in Chat" Setting `[All]`:** Persisted in NVS (`chat_hops`, default ON) with quick toggles in Web Console Chat, standalone `/chat`, Web Console Settings, and T-Deck Settings → Display.
- **MeshCore Repeater Path Hashes `[All]`:** Parallel lightweight `MessageRoute` ring buffer captures up to 8 repeater hop IDs per incoming MeshCore packet without modifying `/mesh/messages.bin` binary storage.

---

## [0.17.2] - 2026-12-26

### Changed
- **Hold Trackball = Home Shortcut `[T-Deck Plus]`:** Holding the trackball center click (`500 ms`, configurable in Settings) jumps straight to **Home** from any sub-screen, and opens **Quick Controls** when already on Home.

---

## [0.17.1] - 2026-12-26

### Added
- **On-Device Settings → Appearance Screen `[T-Deck Plus]`:** Full touchscreen/trackball theme selector (6 curated presets, 10 accent swatches, Dark/Light surface toggle, wallpaper & dim/glass sliders, instant live reload) accessible from Settings, Display, and Universal Search.

---

## [0.17.0] - 2026-12-26

### Added
- **Custom Background Themes, Color Pickers & Photo Wallpapers `[All]`:**
  - 6 built-in themes (`Off Grid Cyan`, `Tactical Amber`, `Night Red`, `Phosphor Green`, `Stealth Obsidian`, `Alpine Light`) plus full custom hex color pickers.
  - Web Console **Appearance Studio** with client-side photo compression (Web JPEG + T-Deck 320×240 RGB565 wallpaper upload), dim/blur/glass opacity sliders, and live 2-way sync across T-Deck LVGL UI, Web Console, and `/chat`.

---

## [0.16.0] - 2026-12-26

### Added
- **Meshtastic Channel URL Import / Export `[All]`:** 1-click paste or export of standard `https://meshtastic.org/e/#...` URLs (`?add=true` supported) in the Web Console.
- **One-Click Traceroute & Path Diagnostics UI `[All]`:** Native Meshtastic `Traceroute` (Port 70) and MeshCore Direct `Trace` (`0x09`) triggered directly from any node card with live per-hop SNR & RTT readout.
- **Meshtastic `CLIENT` vs `CLIENT_MUTE` Role Toggle `[All]`:** Persisted separately in NVS (defaults to `CLIENT_MUTE` to keep airtime polite), enabling smart SNR-weighted Meshtastic rebroadcast when turned on.
- **Native Touchscreen Channel Catalog `[T-Deck Plus]`:** 40+ curated WCMesh, SoCal, Tech, and Meshtastic channels right on the T-Deck screen (`X / 48` slot counter).
- **Low-TX-Power Guardrail `[All]`:** Warns in the Web Console whenever TX power is below `17 dBm` on an active TX radio, with a 1-click **Boost to 22 dBm** button.

---

## [0.15.0 – 0.15.8] - 2026-12-22 – 2026-12-25

### Added
- **Dual-Protocol Repeater Mode `[All]`:** Protocol-compliant MeshCore & Meshtastic repeater engine (OFF by default) with dedup cache, full-path loop detection, configurable hop cap, duty-cycle guard, SNR-weighted backoff, and periodic adverts.
- **Searchable Channel Catalog & Raised Slot Caps `[All]`:** 48 channels on T-Deck Plus / 24 on Heltec V3.
- **Hardware-First Field Controls `[Heltec V3]`:** `2x PRG` toggles BLE/Wi-Fi, `3x PRG` switches MeshCore ↔ Meshtastic, `4x PRG` starts Field Hotspot AP (`192.168.4.1`) for offline mobile configuration.
- **Adaptive Mobile Web Console `[Heltec V3]`:** 5-slot mobile navigation bar tailored to headless hardware (`Home · Mesh · Radio · Network · Device`), hiding unsupported T-Deck-only tabs.

### Fixed
- **SX1262 500 kHz Errata 15.1 & RX Reliability `[All]`:** Applied Semtech errata patch, MeshCore `SF <= 8` 32-symbol preamble handling, RX watchdog, and chunked HTTP streaming for `/api/v1/mesh/state`.
- **BLE Companion Stability `[All]`:** Per-profile BLE MAC addresses, coalesced `FromNum` notifications, and enlarged TX queues for iOS/Android Meshtastic & MeshCore apps.
- **Wall-Clock & MeshCore Timestamp Sync `[All]`:** Fixed NTP/GPS/companion epoch handling on headless and handheld boards.

---

## [0.14.0 – 0.14.4] - 2026-12-21 – 2026-12-22

### Added
- **Heltec WiFi LoRa 32 V3 Support `[Heltec V3]`:** Unified multi-board firmware target with 128×64 SSD1306 OLED status pages, 8 MB dual-slot A/B OTA partition table, compact-RAM budgets, Web Console, `/chat`, and full MeshCore companion v14 (`v1.19.0`) bridge.

---

## [0.8.0 – 0.13.2] - 2026-12-10 – 2026-12-20

### Added
- **Core Handheld OS `[T-Deck Plus]`:** LVGL 9 UI Kit (25+ screens, trackball/touch/QWERTY keyboard, Universal Search, Quick Controls, 376-glyph Noto Emoji font, real LCD sleep + Wi-Fi modem sleep, battery fuel gauge).
- **Dual-Protocol Radio & Companion Bridges `[All]`:** Full Meshtastic (`v2.7.26`) and MeshCore (`v1.19.0`) codecs, BLE/TCP companion bridges, and optional Wi-Fi MQTT client (OFF by default).
- **Web Console & Standalone `/chat` PWA `[All]`:** Local mobile-first web app with Live Screen Mirror (`[T-Deck Plus]`), Wi-Fi & MicroSD OTA with automatic health-gated rollback, and JSON backup/restore.
- **Offline Maps, Lua 5.4 Apps, Secure Notes & AI Agent Mode:** Tile-cached GPS maps with Sky Plot (`[T-Deck Plus]`), sandboxed MicroSD Lua apps (`[T-Deck Plus]`), E2EE LoRa Secure Notes, and away AI auto-responder with MicroSD JSONL history & Catch-Up summaries.
