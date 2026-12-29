# Contributing to Off Grid OS

Thanks for your interest in improving **Off Grid OS**! Both **LILYGO T-Deck Plus** (`tdeck_plus`) and **Heltec WiFi LoRa 32 V3** (`heltec_v3`) live in this single unified repository, sharing ~90% of the firmware.

## Development Environment

### Prerequisites
- [PlatformIO Core](https://platformio.org/install/cli) (`pio`)
- Python 3.10+ (for packing `web_console` assets)
- Node.js 18+ (optional, for quick JS syntax validation of `web_console/*.html`)

### Quick Local Verification Loop
```bash
# 1. If you edited web_console/index.html or web_console/chat.html, repack embedded C assets:
python3 scripts/pack_web_console.py

# 2. Run all 24 native host unit test suites (fast, ~15s, no hardware needed):
pio test -e native

# 3. Compile BOTH board targets to guarantee zero regressions on compact-RAM headless builds:
pio run -e tdeck_plus
pio run -e heltec_v3
```

## Architectural Rules & Guardrails

1. **Zero-PSRAM Safety (`heltec_v3`):**
   - `tdeck_plus` has 8 MB OPI PSRAM, while `heltec_v3` has **0 MB PSRAM** (`LILYOS_COMPACT_RAM` + `LILYOS_HEADLESS`).
   - Keep large static buffers behind `#if defined(LILYOS_COMPACT_RAM)` caps, avoid heap fragmentation in `loop()`, and never assume PSRAM is available.
2. **NVS & LittleFS Backwards Compatibility:**
   - Never change `sizeof(SettingsModel)` or `sizeof(MeshMessage)` without an explicit migration path — otherwise OTA upgrades will wipe existing user settings or chat history.
   - Prefer adding independent NVS keys in namespace `"lilyos"` (e.g. `"mt_role"`, `"theme_v1"`, `"chat_hops"`) or lightweight parallel sidecars.
3. **Polite RF & Privacy Defaults:**
   - Repeater Mode, Meshtastic `CLIENT` rebroadcast (default `CLIENT_MUTE`), MQTT uplink/subscribe, and AI Agent Mode **must remain OFF by default** on fresh installs.
   - Never hardcode personal Wi-Fi SSIDs, MAC addresses, API keys, or local filesystem paths in source or docs.
4. **Pure Core Logic = Unit Tested:**
   - Place protocol codecs, parsers, state machines, and data models in `lib/core/` (pure C++17, zero Arduino/ESP-IDF dependencies) and cover new logic with Unity tests under `test/`.
5. **Single Version Number:**
   - Both boards share `lib/core/include/lily/core/version.hpp`. Do not fork separate version numbers per board.

## Branching & Release Channels

- **`main`** — Protected production branch. Always deployable; PRs require green CI (`Native Unit Tests & Web Console Checks` + both board firmware builds).
- **`develop`** — Integration branch for upcoming changes. Open short-lived `feat/*` and `fix/*` branches from `develop`, test on real hardware, then open a PR from `develop` → `main` when ready to release.
- **Stable releases (`vX.Y.Z`)** — Tagged on `main`. Publishes a GitHub Release and updates `https://offgrid.devsecai.sh/flasher/latest.json` (default Web Console channel).
- **Beta pre-releases (`vX.Y.Z-rc.N` / `vX.Y.Z-beta.N`)** — Tagged on `develop` (or a release candidate commit). Publishes a GitHub Pre-Release and updates `https://offgrid.devsecai.sh/flasher/beta.json` without affecting Stable users. Switch **Settings → Firmware Update → Update Channel** to **Beta** on test radios to receive 1-click beta OTA notifications.

## Pull Request Checklist
- [ ] `python3 scripts/pack_web_console.py` run if any file in `web_console/` changed
- [ ] `pio test -e native` passes with zero warnings (`-Wall -Wextra -Werror`)
- [ ] Both `pio run -e tdeck_plus` and `pio run -e heltec_v3` succeed cleanly
- [ ] Tested on real hardware when touching RF, BLE, Wi-Fi, OTA, display, or power code
- [ ] Updated relevant board guide (`boards/`) or `CHANGELOG.md` for user-facing changes

## License
By contributing to Off Grid OS, you agree that your contributions will be licensed under the **GNU General Public License v3.0** (`LICENSE`).
