# ADR-002: Pure C++17 Protocol Core, NVS Key Isolation, and Health-Gated A/B OTA

## Status
Accepted

## Date
2026-12-26

## Context
Off Grid OS implements two distinct LoRa mesh protocols (**Meshtastic v2.7.26** and **MeshCore v1.19.0**), a dual-protocol Repeater engine, end-to-end encrypted Secure Notes, BLE/TCP companion bridges, and live over-the-air firmware updates across field devices. Regressions in wire framing, NVS schema upgrades, or broken OTA images can silently break RF interoperability or brick remotely mounted repeaters.

## Decision
1. **Pure Host-Testable `lib/core` Layer:**
   - All wire codecs (`meshtastic_codec.hpp`, `meshcore_codec.hpp`, `mqtt_protocol.hpp`, `meshtastic_url.hpp`, `secure_note_codec.hpp`), cryptography (`crypto_primitives.hpp`, `curve25519.hpp`), repeater routing (`repeater_engine.hpp`), and data models (`settings_model.hpp`, `theme_model.hpp`, `agent_types.hpp`, `channel_catalog.hpp`) live in header-only/pure C++17 under `lib/core/` with zero Arduino or ESP-IDF dependencies.
   - All 24 unit test suites run natively on the host (`pio test -e native` with `-Wall -Wextra -Werror`) in ~15 seconds and gate every CI build and release.
2. **ABI-Safe NVS & LittleFS Persistence:**
   - Existing binary structs persisted to NVS (`SettingsModel` under `cfg_v1`) and LittleFS (`MeshMessage` in `/mesh/messages.bin`) keep fixed sizes (`static_assert(sizeof(SettingsModel) == 44)`) across updates so OTA upgrades never wipe user settings, identities, or chat history.
   - New feature configurations use independent NVS keys in namespace `"lilyos"` (`"mt_role"`, `"theme_v1"`, `"chat_hops"`, `"rep_v1"`) or lightweight parallel RAM sidecars (`MessageRoute`).
3. **Dual-Slot A/B OTA with SHA-256 & Automatic Rollback:**
   - Both 16 MB (`tdeck_plus`) and 8 MB (`heltec_v3`) partition tables reserve symmetric `app0` and `app1` OTA slots.
   - Wi-Fi OTA streams directly into the inactive slot, verifies SHA-256 before setting the boot partition, and marks the new image valid only after post-boot initialization succeeds — otherwise the ESP-IDF bootloader rolls back automatically.
4. **Polite RF & Security Defaults:**
   - Repeater Mode, Meshtastic `CLIENT` rebroadcast (defaults to `CLIENT_MUTE`), MQTT client, and AI Agent Mode default to **OFF** on fresh installs to avoid accidental airtime congestion or unintended internet bridging.

## Alternatives Considered

### Monolithic Arduino Sketch with On-Device-Only Testing
- Pros: Slightly faster initial prototyping.
- Cons: Impossible to unit-test cryptographic handshakes, protobuf edge cases, or repeater loop detection in CI without hardware-in-the-loop rigs.
- Rejected: Host-native unit tests caught multiple codec, bitfield, and signedness bugs before flashing hardware.

### Version-Bumping `SettingsModel` Struct Size on Every Feature
- Pros: Slightly fewer NVS keys.
- Cons: Resets user node names, brightness, and preferences on OTA upgrades unless complex migration code is written for every intermediate version.
- Rejected: Separate NVS keys per feature are simpler, zero-risk, and cleanly support OTA rollback to older firmware versions.

## Consequences
- Protocol and model changes require accompanying Unity unit tests under `test/`.
- Rolling forward or rolling back between releases preserves Wi-Fi credentials, mesh identities, channels, chat history, themes, and user preferences safely.
