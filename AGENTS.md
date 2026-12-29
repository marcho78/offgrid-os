# Agent Instructions — Off-Grid OS (`offgrid-os`)

> Unified ESP32-S3 firmware, embedded Web Console, and static site (`offgrid.devsecai.sh`) for **LILYGO T-Deck Plus** (`tdeck_plus`) and **Heltec WiFi LoRa 32 V3** (`heltec_v3`).

## Branching & Release Workflow

- **`main` is protected.** Never commit or push directly to `main`.
- **Default working branch:** `develop`. Branch short-lived `feat/<name>` or `fix/<name>` branches from `develop`, test locally and on hardware, merge back into `develop`, and open a PR `develop` → `main` when ready to release.
- **Stable releases (`vX.Y.Z`):** Tag on `main` (`git tag -a vX.Y.Z -m "..." && git push origin vX.Y.Z`). Triggers `.github/workflows/release.yml` → GitHub Release → updates `https://offgrid.devsecai.sh/flasher/latest.json` (default Web Console update channel).
- **Beta pre-releases (`vX.Y.Z-rc.N` / `vX.Y.Z-beta.N`):** Tag on `develop`. Any tag containing `-` automatically publishes as a GitHub **Pre-Release** and updates `https://offgrid.devsecai.sh/flasher/beta.json` without affecting Stable users.
- **Single version source:** Both boards share `lib/core/include/lily/core/version.hpp` (`kOsVersion`). Never fork separate version numbers per board.

## Mandatory Local Verification Before Pushing

1. **If any file in `web_console/` changed:**
   ```bash
   python3 scripts/pack_web_console.py
   ```
   CI fails if `lib/connectivity/src/web_console_assets.c` is out of sync or has JS syntax errors.
2. **If `scripts/build_site.sh` changed:**
   ```bash
   bash -n scripts/build_site.sh
   ```
3. **Run all native host unit tests (24 suites):**
   ```bash
   pio test -e native
   ```
4. **Build BOTH board targets before any PR to `main`:**
   ```bash
   pio run -e tdeck_plus
   pio run -e heltec_v3
   ```

## Hard Engineering Guardrails

- **Zero-PSRAM safety (`heltec_v3`):** `tdeck_plus` has 8 MB OPI PSRAM; `heltec_v3` has **0 MB PSRAM** (`LILYOS_COMPACT_RAM` + `LILYOS_HEADLESS`). Never assume PSRAM exists or add large unguarded static/heap buffers.
- **NVS / LittleFS binary compatibility:** Never change `sizeof(SettingsModel)` or `sizeof(MeshMessage)` without an explicit migration path. Prefer independent NVS keys in namespace `"lilyos"` or versioned sidecar records.
- **Polite RF & privacy defaults:** Repeater Mode, Meshtastic `CLIENT` rebroadcast (default `CLIENT_MUTE`), MQTT uplink/subscribe, and AI Agent Mode must stay **OFF by default** on fresh installs.
- **Radio stays 100% off-grid:** Update checks (`flasher/latest.json` & `flasher/beta.json`) run strictly in the user's browser inside `web_console/index.html`, never on the ESP32.
- **Project separation:** Keep `omarchy-mesh-bridge` strictly separate from this repo; do not couple Omarchy/MODC bridge logic into firmware.
- **No secrets or local lab details in git:** Never commit Wi-Fi passwords, API keys, LAN IPs, or personal device backups.

## Local Lab Notes

If a local, gitignored `GEMINI.md` exists in the repository root, read it for machine-specific test hardware and workspace notes. Never stage or commit `GEMINI.md`.
