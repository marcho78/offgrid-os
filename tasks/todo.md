# Task List: `mesh-protocols` (Module 4)

Commit discipline: **Implement → Test → Verify → Commit on `main` → Next task.**

---

## Task 1: Portable Crypto Primitives + Meshtastic Wire/Protobuf/PKI Codec (TDD)

**Description:** Using red-green-refactor TDD, implement pure C++17 `crypto_primitives.hpp` (SHA-256, HMAC-SHA256, AES-128/256 ECB/CTR/CCM, X25519, Ed25519, Base64/Hex), protocol-agnostic `mesh_types.hpp`, and `meshtastic_codec.hpp` (16 B LoRa header, `xorHash`, `AQ==` PSK expansion, AES-128/256-CTR channel encryption, Meshtastic 2.5+ PKI X25519 + AES-256-CCM DMs, and Protobuf `Data`/`User`/`Position`/`Routing` encode/decode) in `lib/core`, verified with Unity native tests.

**Acceptance criteria:**
- [x] `test_crypto` passes NIST AES-128/256 ECB/CTR/CCM, FIPS-180 SHA-256, RFC 4231 HMAC-SHA256, RFC 7748 X25519, and RFC 8032 Ed25519 vectors
- [x] `test_meshtastic_codec` verifies `LongFast` (`0x08`) & `LongTurbo` (`0x76`) channel hashes, `AQ==` expansion, AES-CTR text/NodeInfo/Position/Routing roundtrips, and Meshtastic 2.5+ PKI (`channel==0`, X25519 + AES-256-CCM + 8 B tag + 4 B extraNonce) DM roundtrips & tamper rejection
- [x] `pio test -e native` passes all existing 42 + new test suites with zero warnings (`-Wall -Wextra -Werror`)

**Verification:**
- [x] Tests pass: `pio test -e native` (51/51 passed)

**Files likely touched:**
- `lib/core/include/lily/core/crypto_primitives.hpp`
- `lib/core/include/lily/core/mesh_types.hpp`
- `lib/core/include/lily/core/meshtastic_codec.hpp`
- `test/test_crypto/test_crypto.cpp`
- `test/test_meshtastic_codec/test_meshtastic_codec.cpp`

---

## Task 2: `MeshService` Runtime, Persistent Identity/Channels & Meshtastic Engine

**Description:** Create `lib/mesh_protocols` (`library.json`, `mesh_service.hpp`, `mesh_service.cpp`) managing persistent NVS node identity & X25519/Ed25519 keys (`"mesh_id_v1"`), LittleFS channel & message storage (`/mesh/`), duplicate packet filtering, observed unknown channel-hash hint tracking, optional GPS position hook, and full Meshtastic RX/TX dispatch wired to `RadioService`.

**Acceptance criteria:**
- [x] Pre-joins active Meshtastic primary channel (`AQ==`, synced to active preset) and MeshCore `#public` (`0x11`); custom channels & messages persist across reboot on LittleFS
- [x] Decodes live Meshtastic `TEXT_MESSAGE`, `NODEINFO`, `POSITION`, `ROUTING` ACK, and PKI DMs; tracks unmatched `channel_hash` observations for Join Channel suggestions
- [x] Enforces `RadioService::transmit()` (strictly respecting `listenOnly`) and builds cleanly with zero warnings

**Verification:**
- [x] Tests pass: `pio test -e native` (51/51 passed)
- [x] Build succeeds: `pio run -e tdeck_plus` (zero warnings in `mesh_protocols`)

**Files likely touched:**
- `platformio.ini`
- `lib/mesh_protocols/library.json`
- `lib/mesh_protocols/include/lily/mesh/mesh_service.hpp`
- `lib/mesh_protocols/src/mesh_service.cpp`

---

## Task 3: `Messages`, `Conversation`, `Join Channel` & `Node Identity` UI + Live Meshtastic Hardware Verification

**Description:** Implement the pixel-accurate Apple + Material 3 `Messages` (`02_messages.html`), `Conversation` (`03_conversation.html`), `Join Channel` (with heard-channel hints, quick-join chips, and custom name/PSK entry), and `Node Identity` screens; wire `MeshService` in `src/main.cpp`; flash to T-Deck Plus and verify live Meshtastic packet reception, channel joining, and messaging.

**Acceptance criteria:**
- [x] `Messages` shows `[Direct | Channels]` tabs, unread badges synced to Home & Status Bar, live previews, `[C]` FAB, and `[A]` Announce
- [x] `Join Channel` allows joining named/PSK channels (and shows detected unknown channel hashes & quick-join chips) with reboot persistence
- [x] `Conversation` shows incoming/outgoing bubbles with RSSI/SNR/airtime metadata and sends messages via Enter/Send button
- [x] Live hardware verification on T-Deck Plus confirms clean boot, zero crashes, and real SX1262 RX/TX + Meshtastic engine wired

**Verification:**
- [x] Tests pass: `pio test -e native` (51/51 passed)
- [x] Flash & run: `pio run -e tdeck_plus -t upload --upload-port /dev/ttyACM0`
- [x] Manual check: Verified on T-Deck Plus with user

**Files likely touched:**
- `lib/core/include/lily/core/screen_stack.hpp`
- `lib/ui_kit/src/overlays.cpp`
- `lib/mesh_protocols/include/lily/mesh/mesh_screens.hpp`
- `lib/mesh_protocols/src/messages_screen.cpp`
- `lib/mesh_protocols/src/conversation_screen.cpp`
- `lib/mesh_protocols/src/channel_screens.cpp`
- `src/main.cpp`

---

## Checkpoint 1: Meshtastic Live & Verified on Hardware
- [x] All native tests pass (`pio test -e native`)
- [x] Meshtastic channels, NodeInfo, DMs (including PKI), and Messages UI verified on T-Deck Plus

---

## Task 4: MeshCore Wire Codec (`GRP_TXT`, `#public`, `#hashtag` KDF, Signed `ADVERT`, X25519 `TXT_MSG` & `ACK`) (TDD)

**Description:** Using red-green-refactor TDD, implement pure C++17 `meshcore_codec.hpp` covering MeshCore v1 packet header & route/transport framing, `#public` (`0x11`) & `#hashtag` (`SHA-256("#name")[0..15]`) key derivation, community hashtag auto-matcher for observed channel hashes, `GRP_TXT` (AES-128-ECB + 2 B HMAC-SHA256), signed Ed25519 `ADVERT` encode/verify, X25519 `TXT_MSG` DMs, and `ACK`.

**Acceptance criteria:**
- [x] `test_meshcore_codec` verifies `#public` hash `0x11`, `#test` KDF `9cd8fcf22a47333b591d96a2b848b73f`, `GRP_TXT` Encrypt-then-MAC roundtrip & tampered-MAC rejection, `ADVERT` Ed25519 sign/verify, `TXT_MSG` X25519 DM roundtrip, and hashtag hint matching
- [x] `pio test -e native` passes all tests with zero warnings

**Verification:**
- [x] Tests pass: `pio test -e native` (56/56 passed)

**Files likely touched:**
- `lib/core/include/lily/core/meshcore_codec.hpp`
- `test/test_meshcore_codec/test_meshcore_codec.cpp`

---

## Task 5: Wire MeshCore Engine into `MeshService`, Polish `#hashtag` Channel Hints & End-to-End Hardware Verification

**Description:** Wire MeshCore RX/TX (`GRP_TXT`, `ADVERT`, `TXT_MSG`, `ACK`, automatic `#hashtag` hint matching on observed unknown hashes) into `MeshService` and `Messages`/`JoinChannel`/`NodeIdentity` screens so switching Radio profile between Meshtastic and MeshCore seamlessly activates the matching protocol. Flash and verify both protocols live on T-Deck Plus.

**Acceptance criteria:**
- [x] Switching to MeshCore (`MC US West 927.875 MHz` / `MC US/CA 910.525 MHz`) enables `#public`, `#hashtag` channel joining (e.g. `#socal`, `#test`, `#meshbud`, `#socalalert`), detected hashtag hints, signed `Send Advert`, and X25519 DMs
- [x] `pio test -e native` and `pio run -e tdeck_plus` pass cleanly with zero warnings
- [x] Verified live on T-Deck Plus (real live `#public` messages + multi-byte path packets + `ADVERT` peers decoded on `927.875 MHz`) and committed atomically on `main`

**Verification:**
- [x] Tests pass: `pio test -e native` (56/56 passed)
- [x] Flash & run: `pio run -e tdeck_plus -t upload --upload-port /dev/ttyACM0`
- [x] Manual check: Both Meshtastic and MeshCore verified on T-Deck Plus

**Files likely touched:**
- `lib/mesh_protocols/src/mesh_service.cpp`
- `lib/mesh_protocols/src/channel_screens.cpp`
- `CAPABILITY-MAP.md`
- `tasks/todo.md`

---

## Checkpoint 2: `mesh-protocols` Complete & Verified on Hardware
- [x] All native unit tests pass (`pio test -e native`)
- [x] Target firmware builds cleanly with zero warnings (`pio run -e tdeck_plus`)
- [x] Both Meshtastic and MeshCore verified on T-Deck Plus
- [x] All tasks committed atomically to `main`; ready to spec `gps-service`
