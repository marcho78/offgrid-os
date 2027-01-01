#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace lily::core {

enum class MeshProtocol : uint8_t {
  Meshtastic = 0,
  MeshCore = 1,
  Reticulum = 2,  // Appended after MeshCore to preserve existing NVS/LittleFS enum values
};

struct MeshChannel {
  uint8_t id = 0;
  MeshProtocol protocol = MeshProtocol::Meshtastic;
  char name[24] = "";       // e.g., "LongTurbo", "#public", "#socal"
  uint8_t psk[32]{};        // Raw key bytes (16B or 32B)
  uint8_t pskLen = 16;      // 0 (none), 16 (AES-128), or 32 (AES-256)
  uint8_t hashByte = 0;     // 1-byte wire channel_hash
  bool isDefault = false;   // Built-in default channel (cannot be deleted)
  bool isHashtag = false;   // MeshCore #hashtag derived channel
  uint16_t unread = 0;
  uint32_t lastActivitySec = 0;
  char lastPreview[48] = "";
};

struct MeshPeer {
  MeshProtocol protocol = MeshProtocol::Meshtastic;
  bool pinned = false;      // Fits in existing padding before nodeId (ABI-safe!)
  uint32_t nodeId = 0;      // Meshtastic 32-bit nodeNum; MeshCore lower 4B of pubKey
  uint8_t pubKey[32]{};     // Meshtastic X25519 pubKey or MeshCore Ed25519 pubKey
  bool hasPubKey = false;
  uint8_t pubHash = 0;      // pubKey[0] (MeshCore 1-byte src/dest hash)
  uint8_t nodeRole = 0;     // MeshCore: 1=Chat, 2=Repeater, 3=RoomServer, 4=Sensor
  char shortName[8] = "";
  char longName[28] = "";
  float lastRssiDbm = -120.0f;
  float lastSnrDb = 0.0f;
  uint8_t lastHops = 0;
  uint32_t lastHeardSec = 0;
  bool hasPosition = false;
  int32_t latE7 = 0;        // degrees * 1e7
  int32_t lonE7 = 0;        // degrees * 1e7
  int32_t altMeters = 0;
  uint16_t unread = 0;
  char lastPreview[48] = "";
};

inline bool isAnonymousPeerStub(const MeshPeer& p) {
  return !p.pinned && !p.hasPubKey && p.unread == 0 && p.lastPreview[0] == '\0' &&
         (p.longName[0] == '\0' || std::strncmp(p.longName, "Node ", 5) == 0);
}

// Shared display & companion-sync priority rank (lower = higher priority):
//   0 = Pinned favorite
//   1 = Unread direct messages
//   2 = Active DM history
//   3 = Named or PKI-verified node
//   4 = Anonymous undecrypted "Node XXXX" stub
inline uint8_t meshPeerDisplayRank(const MeshPeer& p) {
  if (p.pinned) return 0U;
  if (p.unread > 0U) return 1U;
  if (p.lastPreview[0] != '\0') return 2U;
  if (!isAnonymousPeerStub(p)) return 3U;
  return 4U;
}

// Copy UTF-8 text into dst (up to dstCap - 1 bytes), never splitting a multi-byte code point
// and dropping malformed/truncated trailing UTF-8 bytes so protobuf & JSON outputs stay valid.
inline size_t sanitizeUtf8Copy(const char* src, char* dst, size_t dstCap) {
  if (dst == nullptr || dstCap == 0U) return 0U;
  if (src == nullptr) {
    dst[0] = '\0';
    return 0U;
  }
  const size_t srcLen = std::strlen(src);
  size_t i = 0U;
  size_t w = 0U;
  while (i < srcLen && w + 1U < dstCap) {
    const uint8_t b0 = static_cast<uint8_t>(src[i]);
    if (b0 < 0x80U) {
      dst[w++] = static_cast<char>(b0);
      ++i;
      continue;
    }
    size_t seqLen = 0U;
    if (b0 >= 0xC2U && b0 <= 0xDFU) {
      seqLen = 2U;
    } else if (b0 >= 0xE0U && b0 <= 0xEFU) {
      seqLen = 3U;
    } else if (b0 >= 0xF0U && b0 <= 0xF4U) {
      seqLen = 4U;
    } else {
      ++i;
      continue;
    }
    if (i + seqLen > srcLen) {
      break;
    }
    bool valid = true;
    for (size_t k = 1U; k < seqLen; ++k) {
      const uint8_t bk = static_cast<uint8_t>(src[i + k]);
      if ((bk & 0xC0U) != 0x80U) {
        valid = false;
        break;
      }
    }
    if (valid && seqLen == 3U) {
      const uint8_t b1 = static_cast<uint8_t>(src[i + 1U]);
      if ((b0 == 0xE0U && b1 < 0xA0U) || (b0 == 0xEDU && b1 >= 0xA0U)) valid = false;
    } else if (valid && seqLen == 4U) {
      const uint8_t b1 = static_cast<uint8_t>(src[i + 1U]);
      if ((b0 == 0xF0U && b1 < 0x90U) || (b0 == 0xF4U && b1 >= 0x90U)) valid = false;
    }
    if (!valid) {
      ++i;
      continue;
    }
    if (w + seqLen >= dstCap) {
      break;
    }
    for (size_t k = 0U; k < seqLen; ++k) {
      dst[w++] = src[i + k];
    }
    i += seqLen;
  }
  dst[w] = '\0';
  return w;
}

struct MeshMessage {
  uint32_t seqId = 0;
  MeshProtocol protocol = MeshProtocol::Meshtastic;
  bool isChannel = true;
  uint8_t channelId = 0;
  bool viaMqtt = false;     // Fits in existing 1-byte padding before peerNodeId (ABI-safe!)
  uint32_t peerNodeId = 0;
  uint32_t packetId = 0;
  uint32_t timestampSec = 0;
  float rssiDbm = -120.0f;
  float snrDb = 0.0f;
  uint16_t airtimeMs = 0;
  uint8_t hops = 0;
  bool outgoing = false;
  bool delivered = false;
  bool failed = false;
  bool pkiEncrypted = false;
  bool isPosition = false;
  int32_t latE7 = 0;
  int32_t lonE7 = 0;
  int32_t altMeters = 0;
  char senderName[20] = "";
  char text[180] = "";
};

struct HeardChannelHint {
  MeshProtocol protocol = MeshProtocol::Meshtastic;
  uint8_t hashByte = 0;
  uint16_t packetCount = 0;
  float lastRssiDbm = -120.0f;
  uint32_t lastSeenSec = 0;
  char suggestedName[24] = "";  // Populated if hash matches a known preset or #hashtag
};

struct PositionSample {
  bool valid = false;
  int32_t latE7 = 0;
  int32_t lonE7 = 0;
  int32_t altMeters = 0;
  uint32_t epochSec = 0;
};

struct ThreadKey {
  MeshProtocol protocol = MeshProtocol::Meshtastic;
  bool isChannel = true;
  uint8_t channelId = 0;
  uint32_t peerNodeId = 0;
};

}  // namespace lily::core
