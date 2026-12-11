# Spec: `mesh-protocols` — Real Meshtastic & MeshCore Engines, Channels, Nodes & Messages UI

Module ID: `mesh-protocols` (see [CAPABILITY-MAP.md](CAPABILITY-MAP.md))  
Depends on: `radio-core`, `ui-kit` *(optional GPS position hook wired in Module 5 `gps-service`)*

---

## Objective
Give LilyOS fully functional, real over-the-air **Meshtastic** and **MeshCore** messaging on top of `radio-core`, paired with the pixel-accurate Apple + Material 3 **Messages** (`02_messages.html`), **Conversation** (`03_conversation.html`), **Join / Manage Channel**, and **Nodes / Contacts** UI.

When the user switches their radio profile between **Meshtastic** (e.g., SoCal Mesh `LongTurbo 908.750 MHz`) and **MeshCore** (e.g., West Coast `MC US West 927.875 MHz` or `MC US/CA 910.525 MHz`), LilyOS automatically routes incoming and outgoing LoRa frames through the matching protocol engine—decrypting real community traffic, discovering nearby nodes/repeaters, letting the user join `#public`, `#hashtag`, or custom PSK channels, and sending/receiving both group channel messages and 1-on-1 Direct Messages.

### User Stories / Acceptance Outcomes
- **Join & Discover Channels:**
  - On **Meshtastic**, the active preset's default public channel (`AQ==`, e.g., `LongTurbo` hash `0x76` or `LongFast` hash `0x08`) is joined out of the box; I can add custom named channels with Base64 / hex PSK (16 B or 32 B) or default shorthand (`AQ==`), and immediately send and receive real Meshtastic `TEXT_MESSAGE_APP` packets.
  - On **MeshCore**, `#public` (`8b3387e9c5cdea6ac9e5edbaa115cd72`, hash `0x11`) is joined out of the box; I can tap **`+ Join Channel`**, type any hashtag name like `#socal`, `#test`, or `#emergency` (deriving `SHA-256("#name")[0..15]` automatically) OR enter a custom 32-hex / Base64 PSK, and immediately send and receive real MeshCore `GRP_TXT` packets.
  - **Observed Channel Hints:** Whenever LilyOS hears real RF packets whose 1-byte `channel_hash` doesn't match an already-joined channel, it records the heard hash (`0xXX · N pkts`) and checks a built-in dictionary of common community hashtag/preset names (e.g. `#socal`, `#test`, `#emergency`, `#general`, `#weather`, `#losangeles`, `#orangecounty`, `#sandiego`) so **Join Channel** surfaces one-tap **`Detected #socal (N pkts)`** / quick-join chips alongside free-form entry.
  - My joined channels and recent message history persist cleanly across reboots (LittleFS `/mesh/` + NVS node identity/keypair).
- **Real Over-the-Air Node Discovery & Direct Messages:**
  - On **Meshtastic**, incoming `NODEINFO_APP` and `POSITION_APP` packets automatically populate my nearby **Nodes / Direct** list with real short/long names, `!nodeid`, public key, RSSI, SNR, hop count, and last-heard time. I can broadcast my own `NodeInfo` (`Announce`) and send/receive both channel-key DMs and **Meshtastic 2.5+ PKI DMs** (X25519 + SHA-256 + AES-256-CCM, 8 B tag + 4 B extraNonce, `channel == 0`) with `ROUTING_APP` ACK checkmarks.
  - On **MeshCore**, incoming `ADVERT` packets verify and register nearby nodes/repeaters (32 B Ed25519 pubkey, name, type, optional lat/lon, RSSI/SNR). I can broadcast my signed **`Send Advert`** announcement and send/receive X25519-encrypted 1-on-1 `TXT_MSG` Direct Messages (with `ACK` delivery status).
- **Apple + Material 3 Messages & Conversation UI:**
  - **Messages (`02_messages.html`):** `[Direct | Channels]` segmented toggle in header, live unread badges (also synced to Home tile & Status Bar pill), last-message previews with delivered checkmarks / signal hints, floating **`Compose / Join [C]`** FAB, and one-tap **Announce / Advert** action.
  - **Conversation (`03_conversation.html`):** Back + avatar/hash badge + live peer/channel header (`Direct · 1 hop · SNR 7.5 dB` or `#public · MeshCore`), scrolling incoming/outgoing bubbles with per-message RSSI/SNR/airtime metadata, bottom keyboard composer pill with live character counter (`0/160`), and instant **`Enter (↵)`** send.
- **Safety & Listen-Only Compliance:**
  - All transmissions go strictly through `RadioService::transmit()`, so **Listen only** blocks all chats, adverts, and NodeInfo broadcasts cleanly with an informative toast.

---

## Assumptions
1. **Verified Official Wire Formats (Source-Driven):**
   - **Meshtastic** *(official `meshtastic/firmware` `PacketHeader` + `mesh.proto`)*:
     - 16-byte cleartext header: `to(4B LE) | from(4B LE) | id(4B LE) | flags(1B: hop_limit:3, want_ack:1, via_mqtt:1, hop_start:3) | channel_hash(1B) | next_hop(1B) | relay_node(1B)`.
     - Channel hash: `xorHash(channelName) ^ xorHash(expandedPsk)` (for default primary channel name `""`, uses active modem preset channel name, e.g., `"LongTurbo"` → `0x76`, `"LongFast"` → `0x08`).
     - Encryption: **AES-128-CTR** (16 B PSK) or **AES-256-CTR** (32 B PSK) with 16-byte nonce `[id:4B LE | 0:4B | from:4B LE | 0:4B]`.
     - Zero-bloat hand-written Protobuf codec for `Data` (`portnum`, `payload`, `want_response`, `request_id`, `reply_id`), `User` (`id`, `long_name`, `short_name`, `hw_model`, `role`, `public_key`), `Position` (`latitude_i`, `longitude_i`, `altitude`, `time`), and `Routing` (`error_reason`).
   - **MeshCore** *(official `meshcore-dev/MeshCore` `packet_format.md` & `Utils.cpp`)*:
     - Frame: `[header:1B (route:2 | payload_type:4 | ver:2)] [transport_codes:4B if route==0||3] [path_len:1B] [path:path_len B] [payload]`.
     - `GRP_TXT` (`payload_type=0x05`): `[channel_hash:1B = SHA256(secret)[0]] [MAC:2B = HMAC-SHA256(secret_32B, ciphertext)[0..1]] [AES-128-ECB ciphertext]` over zero-padded `[timestamp:4B LE] [txt_type_attempt:1B (0x00)] [UTF-8 "NodeName: message"]`.
     - `#public` key: `8b3387e9c5cdea6ac9e5edbaa115cd72` (Base64 `izOH6cXN6mrJ5e26oRXNcg==`, hash `0x11`).
     - `#hashtag` key derivation: `SHA-256("#lowercase_name")[0..15]`.
     - `ADVERT` (`payload_type=0x04`): `[pub_key:32B] [timestamp:4B LE] [Ed25519_sig:64B] [flags:1B] [optional lat/lon 4B+4B] [optional name]`.
     - `TXT_MSG` (`payload_type=0x02`): `[dest_hash:1B] [src_hash:1B] [MAC:2B] [AES-128-ECB ciphertext]` keyed by X25519 ECDH shared secret; `ACK` (`payload_type=0x03`): 4-byte checksum ack.
2. **Client-Only Role (No Unsolicited Flooding/Relaying in v1):**
   - LilyOS acts as a **companion/client endpoint** (sends & receives messages, answers direct ACKs when addressed to us, sends manual Advert / NodeInfo on user action or configurable interval) rather than an always-on repeater—protecting battery life and avoiding adding RF congestion to busy networks like SoCal Mesh.
3. **Node Identity & Cryptographic Keys:**
   - On first boot, LilyOS generates and persists in NVS (`"mesh_id_v1"`):
     - A deterministic/random 32-bit Meshtastic `nodeId` (derived from ESP32-S3 MAC lower 4 bytes, e.g., `!cfed20..`),
     - A persistent 32-byte Curve25519 / Ed25519 keypair (using hardware TRNG `esp_fill_random`) for MeshCore `ADVERT` signing and X25519 DM encryption.
   - Node display name reads from `bsp.settings().nodeName` (editable in Settings → Node Identity).
4. **Optional GPS Provider Hook:**
   - `MeshService` accepts an optional `PositionProviderFn` callback (`bool (*)(int32_t& latE7, int32_t& lonE7, int32_t& altM, uint32_t& epochSec, void* ctx)`). In Module 4, it gracefully reports no fix yet (and uses uptime/fallback timestamps); Module 5 (`gps-service`) wires real MIA-M10Q coordinates and UTC epoch time straight into this hook with zero refactoring.
5. **Portable Pure C++17 Crypto & Codecs:**
   - Compact, zero-dependency, audited portable C++17 implementations of **AES-128/256 (ECB + CTR)**, **SHA-256**, **HMAC-SHA256**, **Base64/Hex**, and **Ed25519/X25519** (compact Curve25519 / Ed25519) live in `lib/core` so **100% of packet framing, encryption, decryption, channel hashing, and protobuf codecs are unit-tested on host (`pio test -e native`)** against official Meshtastic and MeshCore test vectors!

---

## Tech Stack
- **Crypto & Protocol Codecs (`lib/core`):** Pure C++17 (AES-128/256, SHA-256, HMAC-SHA256, Ed25519/X25519, Meshtastic Protobuf + packet codec, MeshCore packet codec, Channel/Message store models) — zero external dependencies, 100% host-testable in Unity (`pio test -e native`)
- **Runtime Service (`lib/mesh_protocols`):** `MeshService` bound to `RadioService::setRxCallback(...)`, LittleFS persistence (`/mesh/channels.bin`, `/mesh/messages.bin`), NVS keypair (`"mesh_id_v1"`), duplicate-packet ring cache
- **UI (`lib/mesh_protocols`):** LVGL 9.6 screens replacing `ui-kit` stubs for `ScreenId::Messages`, `ScreenId::Conversation`, plus new `ScreenId::JoinChannel` & `ScreenId::NodeIdentity` (editing node name & viewing keys/node ID!)

---

## Public Interface Contracts

### 1. Pure Crypto & Protocol Codecs (`lib/core/include/lily/core/`)
- **`crypto_primitives.hpp`:**
  - `sha256(data, len, out32)`, `hmacSha256(key, keyLen, data, len, out32)`
  - `aes128EcbEncrypt(key16, in, out, len)` / `aes128EcbDecrypt(...)`
  - `aesCtrCrypt(key, keyLen /*16 or 32*/, nonce16, in, out, len)`
  - `ed25519KeypairFromSeed(seed32, pub32, priv64)`, `ed25519Sign(...)`, `ed25519Verify(...)`, `x25519SharedSecret(myPriv32, peerPub32, shared32)`
  - `hexDecode` / `hexEncode` / `base64Decode` / `base64Encode`
- **`mesh_types.hpp`:**
  - `enum class MeshProtocol : uint8_t { Meshtastic = 0, MeshCore = 1 };`
  - `struct MeshChannel { uint8_t id; MeshProtocol protocol; char name[24]; uint8_t psk[32]; uint8_t pskLen; uint8_t hashByte; bool isDefault; bool isHashtag; uint16_t unread; };`
  - `struct MeshPeer { MeshProtocol protocol; uint32_t nodeId; uint8_t pubKey[32]; bool hasPubKey; char shortName[8]; char longName[28]; float lastRssi; float lastSnr; uint8_t lastHops; uint32_t lastHeardSec; bool hasPos; int32_t latE7; int32_t lonE7; int32_t altM; uint16_t unread; };`
  - `struct MeshMessage { uint32_t seqId; MeshProtocol protocol; bool isChannel; uint8_t channelId; uint32_t peerNodeId; uint8_t peerHash; bool outgoing; bool delivered; bool failed; uint32_t packetId; uint32_t timestampSec; float rssiDbm; float snrDb; uint8_t hops; uint16_t airtimeMs; char senderName[20]; char text[180]; };`
- **`meshtastic_codec.hpp`:**
  - `meshtasticExpandPsk(rawPsk, rawLen, outKey, outKeyLen)`
  - `meshtasticChannelHash(channelName, expandedKey, keyLen)`
  - `meshtasticEncodeTextPacket(...)` / `meshtasticEncodeNodeInfo(...)` / `meshtasticEncodeAck(...)`
  - `meshtasticDecodePacket(raw, rawLen, channels, channelCount, outDecoded)` (handles `TEXT_MESSAGE_APP`, `NODEINFO_APP`, `POSITION_APP`, `ROUTING_APP`)
- **`meshcore_codec.hpp`:**
  - `meshcorePublicKey(out16)` (`8b3387e9c5cdea6ac9e5edbaa115cd72`), `meshcoreChannelHash(key16)` (`0x11` for `#public`)
  - `meshcoreDeriveHashtagKey(hashtagName, out16)` (`SHA-256("#lowercase")[0..15]`)
  - `meshcoreEncodeGroupText(...)` / `meshcoreEncodeDirectText(...)` / `meshcoreEncodeAdvert(...)` / `meshcoreEncodeAck(...)`
  - `meshcoreDecodePacket(raw, rawLen, myPub32, myPriv32, channels, peers, outDecoded)`

### 2. Runtime Mesh Service & Screens (`lib/mesh_protocols/include/lily/mesh/`)
- **`mesh_service.hpp`:**
  - `init(bsp::Bsp& bsp, radio::RadioService& radio)` (loads/generates identity keys, loads saved channels + default `#public` & Meshtastic primary channel, attaches to `RadioService` RX/TX callbacks)
  - `addHashtagChannel(const char* name)` (MeshCore `#name`), `addCustomChannel(MeshProtocol, const char* name, const uint8_t* psk, size_t pskLen)`, `removeChannel(uint8_t id)`
  - `sendChannelMessage(uint8_t channelId, const char* text)`
  - `sendDirectMessage(uint32_t peerKey, const char* text)`
  - `sendAnnounce()` (broadcasts MeshCore signed `ADVERT` when on MeshCore profile, or Meshtastic `NODEINFO_APP` when on Meshtastic profile)
  - `setPositionProvider(PositionProviderFn fn, void* ctx)` (ready for Module 5 `gps-service`)
  - `totalUnreadCount()`, `markThreadRead(...)`, `channels()`, `peers()`, `messagesForThread(...)`
- **`mesh_screens.hpp`:**
  - `registerMeshScreens(ui::ScreenManager& mgr, MeshService& mesh, radio::RadioService& radio)`:
    - **`MessagesScreen` (`ScreenId::Messages`):** Exact `02_messages.html` layout — `[Direct | Channels]` segmented header, active protocol indicator pill, thread rows with unread badges & RSSI/delivery previews, floating **`[C]`** FAB (opens **Join Channel** on Channels tab, or **Announce / New DM** on Direct tab).
    - **`ConversationScreen` (`ScreenId::Conversation`):** Exact `03_conversation.html` layout — peer/channel header with hop/SNR metadata + channel info button, scrolling bubbles with RSSI/SNR/airtime metadata, bottom keyboard composer pill (`0/160` counter) + bright cyan send arrow (`Enter`).
    - **`JoinChannelScreen` (`ScreenId::JoinChannel`):** Clean Apple+Material form to join a **MeshCore `#hashtag` channel** (just type e.g. `#socal` and tap **Join**!), join a **Meshtastic named channel** (name + `AQ==` default or Base64/hex PSK), or remove custom channels.
    - **`NodeIdentityScreen` (`ScreenId::NodeIdentity`):** Edit your node display name (`Long Name` / `Short Name`), view your Meshtastic `!nodeId` & MeshCore public key prefix, and trigger **`Send Advert / NodeInfo`**.

---

## Commands
```bash
# Run all native unit tests (including crypto, Meshtastic codec, MeshCore codec)
pio test -e native

# Build T-Deck Plus firmware
pio run -e tdeck_plus

# Flash to connected T-Deck Plus
pio run -e tdeck_plus -t upload --upload-port /dev/ttyACM0
```

---

## Project Structure
```text
lilyos/
├── lib/
│   ├── core/include/lily/core/
│   │   ├── crypto_primitives.hpp     # Portable AES-128/256 (ECB/CTR), SHA-256, HMAC, Base64/Hex, Ed25519/X25519
│   │   ├── mesh_types.hpp            # MeshChannel, MeshPeer, MeshMessage, ThreadRef
│   │   ├── meshtastic_codec.hpp      # 16B header, xorHash, AES-CTR, Protobuf Data/User/Position/Routing
│   │   └── meshcore_codec.hpp        # Packet header, GRP_TXT, TXT_MSG, ADVERT, ACK, #hashtag KDF
│   └── mesh_protocols/
│       ├── library.json
│       ├── include/lily/mesh/
│       │   ├── mesh_service.hpp      # Channel/peer/message store, RX/TX dispatch, persistence
│       │   └── mesh_screens.hpp      # Messages, Conversation, JoinChannel, NodeIdentity UI
│       └── src/
│           ├── mesh_service.cpp
│           ├── messages_screen.cpp
│           ├── conversation_screen.cpp
│           └── channel_screens.cpp
└── test/
    ├── test_crypto/                  # NIST AES/SHA256/HMAC + Ed25519/X25519 vectors
    ├── test_meshtastic_codec/        # Channel hash (0x08/0x76), AES-CTR roundtrip, Protobuf vectors
    └── test_meshcore_codec/          # #public (0x11), #test KDF, GRP_TXT encryptThenMAC, ADVERT verify, TXT_MSG DM
```

---

## Testing Strategy
1. **Native Host Unit Tests (`pio test -e native`):**
   - `test_crypto`: NIST FIPS-197 AES-128/256 ECB & CTR vectors, FIPS-180 SHA-256, RFC 4231 HMAC-SHA256, RFC 8032 Ed25519 sign/verify, RFC 7748 X25519 shared secret.
   - `test_meshtastic_codec`: Verify `LongFast` (`0x08`) & `LongTurbo` (`0x76`) channel hashes, `AQ==` PSK expansion, AES-CTR encrypt/decrypt roundtrip, Protobuf `Data`/`User`/`Position`/`Routing` encode/decode, malformed packet rejection.
   - `test_meshcore_codec`: Verify `#public` hash `0x11`, `#test` KDF `9cd8fcf22a47333b591d96a2b848b73f`, `GRP_TXT` Encrypt-then-MAC (2 B HMAC) roundtrip & tampered-MAC rejection, `ADVERT` Ed25519 signature verification, `TXT_MSG` X25519 DM roundtrip.
2. **On-Device Hardware Verification (`/dev/ttyACM0`):**
   - Tune **Radio → Config** to SoCal Mesh **`LongTurbo` (`908.750 MHz`)** and confirm real over-the-air Meshtastic `NODEINFO` / `TEXT_MESSAGE` / `POSITION` packets decode into **Messages** & **Direct (Nodes)** with readable names and RSSI/SNR!
   - Switch to **MeshCore** (`MC US West 927.875 MHz`), join **`#public`** and a custom **`#hashtag`** channel (e.g., `#test` or `#socal`), verify persistence across reboot, verify **`Send Advert`** and sending a message (and verify **Listen only** blocks TX cleanly).

---

## Boundaries
- **Always:**
  - Route every TX through `RadioService::transmit()` so `listenOnly` and SX1262 SPI mutex locking are strictly enforced.
  - Reject any MeshCore packet with invalid 2-byte HMAC or invalid Ed25519 signature before storing/displaying.
  - Keep `loopTask` stack safe (no large message arrays or crypto contexts on the stack; allocate inside `MeshService` or PSRAM/heap).
  - Run `pio test -e native` and `pio run -e tdeck_plus` before every commit on `main`.
- **Ask first:**
  - Enabling automatic mesh packet relaying/repeating (client-only by default to avoid RF spam).
  - Adding Meshtastic PKI (X25519 DM encryption added in Meshtastic 2.5+) vs channel-key DMs if we want full v2.5+ DM interop beyond channel chat.
- **Never:**
  - Transmit unsolicited periodic beacons while **Listen only** is on.
  - Block LVGL rendering during crypto or LittleFS writes.

---

## Success Criteria
- [ ] `pio test -e native` passes all existing 42 tests + new `test_crypto`, `test_meshtastic_codec`, and `test_meshcore_codec` suites with zero warnings.
- [ ] `pio run -e tdeck_plus` compiles cleanly with zero warnings in LilyOS code.
- [ ] On the physical T-Deck Plus:
  - **Messages** (`02_messages.html`) shows `[Direct | Channels]`, unread badges, live previews, and **`[C]`** Compose / Join Channel.
  - **Join Channel** lets the user join MeshCore `#hashtag` channels (e.g. `#socal`), MeshCore `#public`, and Meshtastic named/PSK channels, persisted across reboot.
  - **Conversation** (`03_conversation.html`) renders incoming/outgoing chat bubbles with RSSI/SNR/airtime metadata and sends messages via Enter/Send button.
  - Real over-the-air **Meshtastic** (`LongTurbo 908.750 MHz`) and/or **MeshCore** (`927.875 MHz`) packets decode cleanly into readable nodes and channel chats with zero crashes or SPI glitches.

---

## Approved Decisions
1. **Default Channels on First Boot:** Pre-join **Meshtastic Primary (`AQ==`, synced to active preset)** + **MeshCore `#public`**, plus live observed channel-hash / community-hashtag detection and quick-join chips in **Join Channel**.
2. **Meshtastic 2.5+ PKI DMs:** Included (`X25519` + `SHA-256` + `AES-256-CCM` with 13 B nonce `[packetId:4B | extraNonce:4B | fromNode:4B | 0:1B]`, 8 B auth tag + 4 B extraNonce, `channel == 0`), alongside standard channel-key encryption and full MeshCore X25519 DMs.
3. **Implementation Rollout:** Build shared crypto & protocol-agnostic models first, deliver **Meshtastic live on hardware first** (Tasks 1–3), then wire the full **MeshCore** engine into the same service & UI (Tasks 4–5).
