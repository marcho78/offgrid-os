# Implementation Plan: `mesh-protocols` (Module 4)

## Overview
Implement real over-the-air **Meshtastic** (channel AES-128/256-CTR + 2.5+ PKI X25519/AES-256-CCM DMs + Protobuf `Data`/`User`/`Position`/`Routing`) and **MeshCore** (`#public`, `#hashtag` KDF, `GRP_TXT`, signed Ed25519 `ADVERT`, X25519 `TXT_MSG` DMs, `ACK`) on top of `radio-core`, paired with the Apple + Material 3 **Messages**, **Conversation**, **Join Channel** (with live heard-channel hints), and **Node Identity** screens.

Per user request, we deliver **Meshtastic end-to-end on hardware first** (Tasks 1–3) on a protocol-agnostic foundation, then wire **MeshCore** cleanly into the same service & UI (Tasks 4–5).

## Architecture Decisions
- **Pure C++17 Zero-Dependency Crypto (`lib/core/include/lily/core/crypto_primitives.hpp`):** Compact, audited implementations of SHA-256, HMAC-SHA256, AES-128/256 (ECB, CTR, CCM), X25519, Ed25519, Base64, and Hex. Runs identically in host `pio test -e native` and on ESP32-S3 with zero external dependency bloat.
- **Hand-Written Lightweight Protobuf (`meshtastic_codec.hpp`):** Direct wire encode/decode for `Data`, `User`, `Position`, and `Routing` without nanopb build-step complexity—bounded, zero-heap, and 100% host-tested.
- **Stack Safety:** Keep all message ring buffers, peer tables, channel lists, and crypto scratch buffers inside heap-allocated `MeshService` (never on `loopTask` stack).
- **Observed Channel Discovery:** Track unmatched incoming 1-byte `channel_hash` values with packet counts & last RSSI, and automatically match against well-known Meshtastic preset names & MeshCore community `#hashtag` names so **Join Channel** surfaces actionable join suggestions.
- **GPS Provider Hook:** `MeshService::setPositionProvider(...)` decouples `mesh-protocols` from `gps-service`; Module 5 (`gps-service`) attaches live MIA-M10Q coordinates with zero refactoring.

## Task List

### Phase 1: Meshtastic Vertical Slice (Live on Hardware First)
- [ ] **Task 1:** Portable Crypto Primitives + Meshtastic Wire/Protobuf/PKI Codec (TDD)
- [ ] **Task 2:** `MeshService` Runtime, NVS Identity/Keypair, LittleFS Persistence & Meshtastic Engine
- [ ] **Task 3:** `Messages`, `Conversation`, `Join Channel` & `Node Identity` Screens + Flash & Live SoCal Mesh Verification

### Checkpoint 1: Meshtastic Verified on Hardware
- [ ] Native tests pass (`test_crypto`, `test_meshtastic_codec`)
- [ ] Real over-the-air Meshtastic packets (`LongTurbo 908.750 MHz`) decode cleanly into Messages & Direct/Nodes on T-Deck Plus

### Phase 2: MeshCore Full Integration
- [ ] **Task 4:** MeshCore Wire Codec (`GRP_TXT`, `#public`, `#hashtag` KDF, Signed `ADVERT`, X25519 `TXT_MSG` DM & `ACK`) (TDD)
- [ ] **Task 5:** Wire MeshCore Engine into `MeshService` + Observed `#hashtag` Hints + End-to-End Hardware Verification

### Checkpoint 2: `mesh-protocols` Complete
- [ ] All native unit tests pass (`pio test -e native`)
- [ ] Zero warnings on `pio run -e tdeck_plus`
- [ ] Both Meshtastic and MeshCore channel joining, messaging, adverts/NodeInfo, and Listen-Only safety verified on T-Deck Plus

## Risks and Mitigations
| Risk | Impact | Mitigation |
|---|---|---|
| Meshtastic 2.5+ PKI nonce or CCM tag mismatch | High | Verify against exact `CryptoEngine::initNonce` (`[id:4 \| extraNonce:4 \| from:4 \| 0:1]`) + NIST AES-CCM + RFC 7748 X25519 vectors in `test_crypto` & `test_meshtastic_codec` |
| MeshCore `GRP_TXT` HMAC or `ADVERT` Ed25519 sig mismatch | High | Verify `#public` hash `0x11`, `#test` KDF `9cd8fcf2...`, Encrypt-then-MAC 2 B tag, and RFC 8032 Ed25519 vectors in `test_meshcore_codec` |
| `loopTask` stack pressure during LVGL message list + crypto | Med | Keep crypto scratch & message buffers off the stack (`MeshService` heap-allocated), maintain 16 KB `loopTask` stack and monitor `LoopStackMinFree` |
| LittleFS write latency stuttering LVGL | Low | Persist channel/message changes only on mutation (debounced), never inside RX ISR or LVGL draw |
