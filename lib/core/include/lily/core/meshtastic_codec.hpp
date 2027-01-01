#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "lily/core/crypto_primitives.hpp"
#include "lily/core/curve25519.hpp"
#include "lily/core/mesh_types.hpp"

// Official Meshtastic over-the-air LoRa wire format & Protobuf codec:
// - 16-byte PacketHeader (to, from, id, flags, channel_hash, next_hop, relay_node)
// - Channel AES-128/256-CTR (nonce = [id:8B LE | from:4B LE | 0:4B], big-endian block counter)
// - Meshtastic 2.5+ PKI DMs: X25519 + SHA-256 + AES-256-CCM (13B nonce, 8B tag, 4B extraNonce, ch=0)
// - Zero-dependency Protobuf encode/decode for Data, User (NodeInfo), Position, Routing (ACK)

namespace lily::core::meshtastic {

inline constexpr size_t kHeaderSize = 16;
inline constexpr uint32_t kBroadcastAddr = 0xFFFFFFFFU;
inline constexpr size_t kPkiOverhead = 12;  // 8B CCM tag + 4B extraNonce
inline constexpr uint32_t kHwModelTDeck = 50U;
inline constexpr uint32_t kBitfieldOkToMqtt = 0x01U;  // Data.bitfield bit 0 (mesh.proto)

enum class PortNum : uint32_t {
  Unknown = 0,
  TextMessage = 1,
  Position = 3,
  NodeInfo = 4,
  Routing = 5,
  Admin = 6,
  Telemetry = 67,
  Traceroute = 70,
  PrivateApp = 256,
};

// Default Meshtastic AQ== 16-byte PSK
inline constexpr uint8_t kDefaultPsk[16] = {0xd4, 0xf1, 0xbb, 0x3a, 0x20, 0x29, 0x07, 0x59,
                                            0xf0, 0xbc, 0xff, 0xab, 0xcf, 0x4e, 0x69, 0x01};

struct PacketHeader {
  uint32_t to = kBroadcastAddr;
  uint32_t from = 0;
  uint32_t id = 0;
  uint8_t hopLimit = 3;
  bool wantAck = false;
  bool viaMqtt = false;
  uint8_t hopStart = 3;
  uint8_t channelHash = 0;
  uint8_t nextHop = 0;
  uint8_t relayNode = 0;
};

struct DecodedPacket {
  PacketHeader header{};
  PortNum port = PortNum::Unknown;
  bool decrypted = false;
  bool pkiEncrypted = false;
  bool wantResponse = false;
  uint8_t matchedChannelId = 0;
  uint32_t requestId = 0;
  uint32_t replyId = 0;
  uint32_t bitfield = 0;
  uint32_t routingError = 0;  // 0 = NONE (delivery ACK)

  // TextMessage
  char text[180] = "";

  // NodeInfo (User)
  char userId[16] = "";
  char longName[28] = "";
  char shortName[8] = "";
  uint8_t publicKey[32]{};
  bool hasPublicKey = false;

  // Position
  bool hasPosition = false;
  int32_t latE7 = 0;
  int32_t lonE7 = 0;
  int32_t altMeters = 0;
  uint32_t posTimeSec = 0;

  // Traceroute (PortNum::Traceroute = 70, RouteDiscovery proto)
  uint32_t routeTowards[8]{};
  uint8_t routeTowardsCount = 0;
  int8_t snrTowards[8]{};  // Q4: snrDb = val / 4.0f (-128 = unknown)
  uint8_t snrTowardsCount = 0;
  uint32_t routeBack[8]{};
  uint8_t routeBackCount = 0;
  int8_t snrBack[8]{};     // Q4: snrDb = val / 4.0f (-128 = unknown)
  uint8_t snrBackCount = 0;

  // PrivateApp (PortNum::PrivateApp = 256, e.g. Off Grid OS Secure Notes chunks/ACKs)
  uint8_t rawPayload[160]{};
  size_t rawPayloadLen = 0;
};

namespace detail {

inline uint32_t readLe32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

inline void writeLe32(uint8_t* p, uint32_t v) {
  p[0] = static_cast<uint8_t>(v & 0xFFU);
  p[1] = static_cast<uint8_t>((v >> 8) & 0xFFU);
  p[2] = static_cast<uint8_t>((v >> 16) & 0xFFU);
  p[3] = static_cast<uint8_t>((v >> 24) & 0xFFU);
}

inline bool pbReadVarint(const uint8_t* buf, size_t len, size_t& pos, uint64_t& out) {
  out = 0;
  uint32_t shift = 0;
  while (pos < len && shift < 64) {
    const uint8_t b = buf[pos++];
    out |= static_cast<uint64_t>(b & 0x7FU) << shift;
    if ((b & 0x80U) == 0) return true;
    shift += 7;
  }
  return false;
}

inline bool pbWriteVarint(uint8_t* buf, size_t cap, size_t& pos, uint64_t val) {
  do {
    if (pos >= cap) return false;
    uint8_t b = static_cast<uint8_t>(val & 0x7FU);
    val >>= 7;
    if (val != 0) b |= 0x80U;
    buf[pos++] = b;
  } while (val != 0);
  return true;
}

inline bool pbWriteBytesField(uint8_t* buf,
                              size_t cap,
                              size_t& pos,
                              uint32_t fieldNum,
                              const uint8_t* data,
                              size_t dataLen) {
  if (!pbWriteVarint(buf, cap, pos, (static_cast<uint64_t>(fieldNum) << 3) | 2ULL)) return false;
  if (!pbWriteVarint(buf, cap, pos, dataLen)) return false;
  if (pos + dataLen > cap) return false;
  if (dataLen > 0) std::memcpy(buf + pos, data, dataLen);
  pos += dataLen;
  return true;
}

inline bool pbWriteStringField(uint8_t* buf,
                               size_t cap,
                               size_t& pos,
                               uint32_t fieldNum,
                               const char* str) {
  if (str == nullptr || str[0] == '\0') return true;
  return pbWriteBytesField(buf, cap, pos, fieldNum, reinterpret_cast<const uint8_t*>(str),
                           std::strlen(str));
}

inline bool pbWriteVarintField(uint8_t* buf,
                               size_t cap,
                               size_t& pos,
                               uint32_t fieldNum,
                               uint64_t val) {
  if (!pbWriteVarint(buf, cap, pos, (static_cast<uint64_t>(fieldNum) << 3) | 0ULL)) return false;
  return pbWriteVarint(buf, cap, pos, val);
}

inline bool pbWriteFixed32Field(uint8_t* buf,
                                size_t cap,
                                size_t& pos,
                                uint32_t fieldNum,
                                uint32_t val) {
  if (!pbWriteVarint(buf, cap, pos, (static_cast<uint64_t>(fieldNum) << 3) | 5ULL)) return false;
  if (pos + 4 > cap) return false;
  writeLe32(buf + pos, val);
  pos += 4;
  return true;
}

inline bool pbSkipField(const uint8_t* buf, size_t len, size_t& pos, uint8_t wireType) {
  uint64_t tmp = 0;
  switch (wireType) {
    case 0:
      return pbReadVarint(buf, len, pos, tmp);
    case 1:
      if (pos + 8 > len) return false;
      pos += 8;
      return true;
    case 2:
      if (!pbReadVarint(buf, len, pos, tmp)) return false;
      if (tmp > len - pos) return false;
      pos += static_cast<size_t>(tmp);
      return true;
    case 5:
      if (pos + 4 > len) return false;
      pos += 4;
      return true;
    default:
      return false;
  }
}

inline bool isPlausibleUtf8Text(const uint8_t* data, size_t len) {
  if (len == 0) return false;
  size_t printable = 0;
  for (size_t i = 0; i < len; ++i) {
    const uint8_t c = data[i];
    if (c == 0x00) return false;
    if (c == '\n' || c == '\r' || c == '\t' || (c >= 0x20 && c <= 0x7E) || c >= 0x80) {
      ++printable;
    } else {
      return false;
    }
  }
  return printable > 0;
}

inline void copyCleanString(const uint8_t* src, size_t srcLen, char* dst, size_t dstCap) {
  if (dstCap == 0) return;
  size_t out = 0;
  for (size_t i = 0; i < srcLen && out + 1 < dstCap; ++i) {
    const uint8_t c = src[i];
    if (c == 0) break;
    if (c == '\n' || c == '\r' || c == '\t' || c >= 0x20) {
      dst[out++] = static_cast<char>(c);
    }
  }
  dst[out] = '\0';
}

inline void buildCtrNonce(uint32_t fromNode, uint32_t packetId, uint8_t nonce16[16]) {
  std::memset(nonce16, 0, 16);
  writeLe32(nonce16 + 0, packetId);
  writeLe32(nonce16 + 8, fromNode);
}

// Meshtastic 2.5+ PKI 13-byte CCM nonce: [packetId:4B LE | extraNonce:4B LE | fromNode:4B LE | 0:1B]
inline void buildPkiNonce(uint32_t fromNode,
                          uint32_t packetId,
                          uint32_t extraNonce,
                          uint8_t nonce13[13]) {
  std::memset(nonce13, 0, 13);
  writeLe32(nonce13 + 0, packetId);
  writeLe32(nonce13 + 4, extraNonce);
  writeLe32(nonce13 + 8, fromNode);
  nonce13[12] = 0;
}

inline bool decodeUserPb(const uint8_t* buf, size_t len, DecodedPacket& out) {
  size_t pos = 0;
  while (pos < len) {
    uint64_t tag = 0;
    if (!pbReadVarint(buf, len, pos, tag)) return false;
    const uint32_t field = static_cast<uint32_t>(tag >> 3);
    const uint8_t wt = static_cast<uint8_t>(tag & 0x07U);
    if (wt == 2) {
      uint64_t slen = 0;
      if (!pbReadVarint(buf, len, pos, slen) || slen > len - pos) return false;
      const uint8_t* data = buf + pos;
      pos += static_cast<size_t>(slen);
      if (field == 1) {
        copyCleanString(data, static_cast<size_t>(slen), out.userId, sizeof(out.userId));
      } else if (field == 2) {
        copyCleanString(data, static_cast<size_t>(slen), out.longName, sizeof(out.longName));
      } else if (field == 3) {
        copyCleanString(data, static_cast<size_t>(slen), out.shortName, sizeof(out.shortName));
      } else if (field == 8 && slen == 32) {
        std::memcpy(out.publicKey, data, 32);
        out.hasPublicKey = true;
      }
    } else {
      if (!pbSkipField(buf, len, pos, wt)) return false;
    }
  }
  return out.longName[0] != '\0' || out.shortName[0] != '\0' || out.userId[0] != '\0';
}

inline bool decodePositionPb(const uint8_t* buf, size_t len, DecodedPacket& out) {
  size_t pos = 0;
  bool gotLat = false;
  bool gotLon = false;
  while (pos < len) {
    uint64_t tag = 0;
    if (!pbReadVarint(buf, len, pos, tag)) return false;
    const uint32_t field = static_cast<uint32_t>(tag >> 3);
    const uint8_t wt = static_cast<uint8_t>(tag & 0x07U);
    if (field == 1 && wt == 5) {
      if (pos + 4 > len) return false;
      out.latE7 = static_cast<int32_t>(readLe32(buf + pos));
      pos += 4;
      gotLat = true;
    } else if (field == 2 && wt == 5) {
      if (pos + 4 > len) return false;
      out.lonE7 = static_cast<int32_t>(readLe32(buf + pos));
      pos += 4;
      gotLon = true;
    } else if (field == 3 && wt == 0) {
      uint64_t v = 0;
      if (!pbReadVarint(buf, len, pos, v)) return false;
      out.altMeters = static_cast<int32_t>(static_cast<uint32_t>(v));
    } else if (field == 4 && wt == 5) {
      if (pos + 4 > len) return false;
      out.posTimeSec = readLe32(buf + pos);
      pos += 4;
    } else {
      if (!pbSkipField(buf, len, pos, wt)) return false;
    }
  }
  out.hasPosition = gotLat && gotLon && (out.latE7 >= -900000000 && out.latE7 <= 900000000) &&
                    (out.lonE7 >= -1800000000 && out.lonE7 <= 1800000000);
  return out.hasPosition;
}

inline bool decodeRoutingPb(const uint8_t* buf, size_t len, DecodedPacket& out) {
  out.routingError = 0;
  size_t pos = 0;
  while (pos < len) {
    uint64_t tag = 0;
    if (!pbReadVarint(buf, len, pos, tag)) return false;
    const uint32_t field = static_cast<uint32_t>(tag >> 3);
    const uint8_t wt = static_cast<uint8_t>(tag & 0x07U);
    if (field == 3 && wt == 0) {
      uint64_t v = 0;
      if (!pbReadVarint(buf, len, pos, v)) return false;
      out.routingError = static_cast<uint32_t>(v);
    } else {
      if (!pbSkipField(buf, len, pos, wt)) return false;
    }
  }
  return true;
}

inline bool decodeDataPb(const uint8_t* buf, size_t len, DecodedPacket& out) {
  if (len == 0) return false;
  size_t pos = 0;
  uint32_t portRaw = 0;
  const uint8_t* payload = nullptr;
  size_t payloadLen = 0;

  while (pos < len) {
    uint64_t tag = 0;
    if (!pbReadVarint(buf, len, pos, tag)) return false;
    const uint32_t field = static_cast<uint32_t>(tag >> 3);
    const uint8_t wt = static_cast<uint8_t>(tag & 0x07U);
    if (field == 0) return false;
    if (field == 1 && wt == 0) {
      uint64_t v = 0;
      if (!pbReadVarint(buf, len, pos, v)) return false;
      portRaw = static_cast<uint32_t>(v);
    } else if (field == 2 && wt == 2) {
      uint64_t slen = 0;
      if (!pbReadVarint(buf, len, pos, slen) || slen > len - pos) return false;
      payload = buf + pos;
      payloadLen = static_cast<size_t>(slen);
      pos += payloadLen;
    } else if (field == 3 && wt == 0) {
      uint64_t wr = 0;
      if (!pbReadVarint(buf, len, pos, wr)) return false;
      out.wantResponse = (wr != 0);
    } else if (field == 6 && wt == 5) {
      if (pos + 4 > len) return false;
      out.requestId = readLe32(buf + pos);
      pos += 4;
    } else if (field == 7 && wt == 5) {
      if (pos + 4 > len) return false;
      out.replyId = readLe32(buf + pos);
      pos += 4;
    } else if (field == 9 && wt == 0) {
      uint64_t bf = 0;
      if (!pbReadVarint(buf, len, pos, bf)) return false;
      out.bitfield = static_cast<uint32_t>(bf);
    } else {
      if (!pbSkipField(buf, len, pos, wt)) return false;
    }
  }

  if (portRaw == 0 || portRaw > 512U) return false;
  out.port = static_cast<PortNum>(portRaw);

  if (out.port == PortNum::TextMessage) {
    if (payload == nullptr || !isPlausibleUtf8Text(payload, payloadLen)) return false;
    copyCleanString(payload, payloadLen, out.text, sizeof(out.text));
    return out.text[0] != '\0';
  }
  if (out.port == PortNum::NodeInfo) {
    return payload != nullptr && decodeUserPb(payload, payloadLen, out);
  }
  if (out.port == PortNum::Position) {
    return payload != nullptr && decodePositionPb(payload, payloadLen, out);
  }
  if (out.port == PortNum::Routing) {
    return payload == nullptr || decodeRoutingPb(payload, payloadLen, out);
  }
  if (out.port == PortNum::Traceroute) {
    if (payload == nullptr || payloadLen == 0) return true;
    size_t rpos = 0;
    while (rpos < payloadLen) {
      uint64_t rtag = 0;
      if (!pbReadVarint(payload, payloadLen, rpos, rtag)) return false;
      const uint32_t rf = static_cast<uint32_t>(rtag >> 3);
      const uint8_t rwt = static_cast<uint8_t>(rtag & 0x07U);
      if ((rf == 1U || rf == 3U) && rwt == 5U) {
        if (rpos + 4 > payloadLen) return false;
        const uint32_t node = readLe32(payload + rpos);
        rpos += 4;
        if (rf == 1U && out.routeTowardsCount < 8U) out.routeTowards[out.routeTowardsCount++] = node;
        if (rf == 3U && out.routeBackCount < 8U) out.routeBack[out.routeBackCount++] = node;
      } else if ((rf == 1U || rf == 3U) && rwt == 2U) {
        uint64_t sl = 0;
        if (!pbReadVarint(payload, payloadLen, rpos, sl) || sl > payloadLen - rpos) return false;
        const size_t end = rpos + static_cast<size_t>(sl);
        while (rpos + 4 <= end) {
          const uint32_t node = readLe32(payload + rpos);
          rpos += 4;
          if (rf == 1U && out.routeTowardsCount < 8U) out.routeTowards[out.routeTowardsCount++] = node;
          if (rf == 3U && out.routeBackCount < 8U) out.routeBack[out.routeBackCount++] = node;
        }
        rpos = end;
      } else if ((rf == 2U || rf == 4U) && rwt == 0U) {
        uint64_t sv = 0;
        if (!pbReadVarint(payload, payloadLen, rpos, sv)) return false;
        const int8_t snr = static_cast<int8_t>(static_cast<int32_t>(sv));
        if (rf == 2U && out.snrTowardsCount < 8U) out.snrTowards[out.snrTowardsCount++] = snr;
        if (rf == 4U && out.snrBackCount < 8U) out.snrBack[out.snrBackCount++] = snr;
      } else if ((rf == 2U || rf == 4U) && rwt == 2U) {
        uint64_t sl = 0;
        if (!pbReadVarint(payload, payloadLen, rpos, sl) || sl > payloadLen - rpos) return false;
        const size_t end = rpos + static_cast<size_t>(sl);
        while (rpos < end) {
          uint64_t sv = 0;
          if (!pbReadVarint(payload, end, rpos, sv)) break;
          const int8_t snr = static_cast<int8_t>(static_cast<int32_t>(sv));
          if (rf == 2U && out.snrTowardsCount < 8U) out.snrTowards[out.snrTowardsCount++] = snr;
          if (rf == 4U && out.snrBackCount < 8U) out.snrBack[out.snrBackCount++] = snr;
        }
        rpos = end;
      } else {
        if (!pbSkipField(payload, payloadLen, rpos, rwt)) return false;
      }
    }
    return true;
  }
  if (out.port == PortNum::PrivateApp) {
    if (payload == nullptr || payloadLen == 0 || payloadLen > sizeof(out.rawPayload)) return false;
    std::memcpy(out.rawPayload, payload, payloadLen);
    out.rawPayloadLen = payloadLen;
    return true;
  }
  return true;  // Valid protobuf Data for other known portnum (e.g., Telemetry)
}

}  // namespace detail

// ============================================================
// Channel Hash & PSK Expansion
// ============================================================

inline uint8_t xorHash(const uint8_t* p, size_t len) {
  uint8_t code = 0;
  for (size_t i = 0; i < len; ++i) code ^= p[i];
  return code;
}

// Expand Meshtastic shorthand PSKs (0B -> unencrypted, 1B 0x01 "AQ==" -> 16B default key,
// 1B 0x02..0x0A -> default prefix + bumped last byte, <=16B -> zero-padded 16B, <=32B -> 32B).
inline void expandPsk(const uint8_t* raw, size_t rawLen, uint8_t outKey[32], uint8_t& outLen) {
  std::memset(outKey, 0, 32);
  if (raw == nullptr || rawLen == 0) {
    outLen = 0;
    return;
  }
  if (rawLen == 1) {
    if (raw[0] == 0x00) {
      outLen = 0;
      return;
    }
    std::memcpy(outKey, kDefaultPsk, 16);
    outKey[15] = static_cast<uint8_t>(kDefaultPsk[15] + (raw[0] - 1U));
    outLen = 16;
    return;
  }
  if (rawLen <= 16) {
    std::memcpy(outKey, raw, rawLen);
    outLen = 16;
    return;
  }
  const size_t n = (rawLen > 32) ? 32 : rawLen;
  std::memcpy(outKey, raw, n);
  outLen = 32;
}

inline uint8_t computeChannelHash(const char* channelName,
                                  const uint8_t* expandedKey,
                                  size_t expandedKeyLen) {
  const uint8_t nameHash =
      (channelName != nullptr)
          ? xorHash(reinterpret_cast<const uint8_t*>(channelName), std::strlen(channelName))
          : 0U;
  const uint8_t keyHash = (expandedKey != nullptr && expandedKeyLen > 0)
                              ? xorHash(expandedKey, expandedKeyLen)
                              : 0U;
  return static_cast<uint8_t>(nameHash ^ keyHash);
}

// ============================================================
// Header Encode / Decode
// ============================================================

inline bool decodeHeader(const uint8_t* raw, size_t len, PacketHeader& out) {
  if (raw == nullptr || len < kHeaderSize) return false;
  out.to = detail::readLe32(raw + 0);
  out.from = detail::readLe32(raw + 4);
  out.id = detail::readLe32(raw + 8);
  const uint8_t flags = raw[12];
  out.hopLimit = flags & 0x07U;
  out.wantAck = ((flags >> 3) & 0x01U) != 0;
  out.viaMqtt = ((flags >> 4) & 0x01U) != 0;
  out.hopStart = (flags >> 5) & 0x07U;
  out.channelHash = raw[13];
  out.nextHop = raw[14];
  out.relayNode = raw[15];
  return true;
}

inline void encodeHeader(const PacketHeader& h, uint8_t out16[16]) {
  detail::writeLe32(out16 + 0, h.to);
  detail::writeLe32(out16 + 4, h.from);
  detail::writeLe32(out16 + 8, h.id);
  const uint8_t flags = static_cast<uint8_t>((h.hopLimit & 0x07U) |
                                             (h.wantAck ? 0x08U : 0x00U) |
                                             (h.viaMqtt ? 0x10U : 0x00U) |
                                             ((h.hopStart & 0x07U) << 5));
  out16[12] = flags;
  out16[13] = h.channelHash;
  out16[14] = h.nextHop;
  out16[15] = h.relayNode;
}

// ============================================================
// Encode Meshtastic LoRa Packets (Channel AES-CTR & PKI AES-256-CCM)
// ============================================================

inline size_t encodeChannelDataPacket(const PacketHeader& header,
                                      PortNum port,
                                      const uint8_t* appPayload,
                                      size_t appPayloadLen,
                                      uint32_t requestId,
                                      const uint8_t* expandedKey,
                                      size_t expandedKeyLen,
                                      uint8_t* outBuf,
                                      size_t outCap,
                                      bool wantResponse = false,
                                      uint32_t bitfield = 0,
                                      uint32_t replyId = 0) {
  uint8_t pb[224];
  size_t pbLen = 0;
  if (!detail::pbWriteVarintField(pb, sizeof(pb), pbLen, 1, static_cast<uint32_t>(port))) return 0;
  if (appPayload != nullptr && appPayloadLen > 0) {
    if (!detail::pbWriteBytesField(pb, sizeof(pb), pbLen, 2, appPayload, appPayloadLen)) return 0;
  }
  if (wantResponse) {
    if (!detail::pbWriteVarintField(pb, sizeof(pb), pbLen, 3, 1U)) return 0;
  }
  if (requestId != 0) {
    if (!detail::pbWriteFixed32Field(pb, sizeof(pb), pbLen, 6, requestId)) return 0;
  }
  if (replyId != 0U) {
    if (!detail::pbWriteFixed32Field(pb, sizeof(pb), pbLen, 7, replyId)) return 0;
  }
  if (bitfield != 0U) {
    if (!detail::pbWriteVarintField(pb, sizeof(pb), pbLen, 9, bitfield)) return 0;
  }
  if (kHeaderSize + pbLen > outCap) return 0;

  encodeHeader(header, outBuf);
  if (expandedKey != nullptr && (expandedKeyLen == 16 || expandedKeyLen == 32)) {
    uint8_t nonce[16];
    detail::buildCtrNonce(header.from, header.id, nonce);
    if (!crypto::aesCtrCrypt(expandedKey, expandedKeyLen, nonce, pb, outBuf + kHeaderSize, pbLen)) {
      return 0;
    }
  } else {
    std::memcpy(outBuf + kHeaderSize, pb, pbLen);
  }
  return kHeaderSize + pbLen;
}

inline size_t encodeTextPacket(uint32_t fromNode,
                               uint32_t toNode,
                               uint32_t packetId,
                               const MeshChannel& ch,
                               const char* text,
                               bool wantAck,
                               uint8_t* outBuf,
                               size_t outCap,
                               uint32_t bitfield = kBitfieldOkToMqtt,
                               uint32_t replyId = 0) {
  if (text == nullptr || text[0] == '\0') return 0;
  PacketHeader h{};
  h.to = toNode;
  h.from = fromNode;
  h.id = packetId;
  h.hopLimit = 3;
  h.hopStart = 3;
  h.wantAck = wantAck;
  h.channelHash = ch.hashByte;
  return encodeChannelDataPacket(h, PortNum::TextMessage,
                                 reinterpret_cast<const uint8_t*>(text), std::strlen(text), 0,
                                 ch.psk, ch.pskLen, outBuf, outCap, false, bitfield, replyId);
}

inline size_t encodeNodeInfoPacket(uint32_t fromNode,
                                   uint32_t packetId,
                                   const MeshChannel& ch,
                                   const char* longName,
                                   const char* shortName,
                                   const uint8_t x25519Pub32[32],
                                   uint8_t* outBuf,
                                   size_t outCap,
                                   bool wantResponse = true,
                                   uint32_t toNode = kBroadcastAddr,
                                   uint32_t requestId = 0,
                                   uint32_t bitfield = kBitfieldOkToMqtt) {
  char idStr[12];
  snprintf(idStr, sizeof(idStr), "!%08lx", static_cast<unsigned long>(fromNode));

  uint8_t userPb[128];
  size_t userLen = 0;
  if (!detail::pbWriteStringField(userPb, sizeof(userPb), userLen, 1, idStr)) return 0;
  if (!detail::pbWriteStringField(userPb, sizeof(userPb), userLen, 2, longName)) return 0;
  if (!detail::pbWriteStringField(userPb, sizeof(userPb), userLen, 3, shortName)) return 0;
  if (!detail::pbWriteVarintField(userPb, sizeof(userPb), userLen, 5, kHwModelTDeck)) return 0;
  if (x25519Pub32 != nullptr) {
    if (!detail::pbWriteBytesField(userPb, sizeof(userPb), userLen, 8, x25519Pub32, 32)) return 0;
  }

  PacketHeader h{};
  h.to = toNode;
  h.from = fromNode;
  h.id = packetId;
  h.hopLimit = 3;
  h.hopStart = 3;
  h.wantAck = false;
  h.channelHash = ch.hashByte;
  return encodeChannelDataPacket(h, PortNum::NodeInfo, userPb, userLen, requestId, ch.psk,
                                 ch.pskLen, outBuf, outCap, wantResponse, bitfield);
}

inline size_t encodePositionPacket(uint32_t fromNode,
                                   uint32_t packetId,
                                   const MeshChannel& ch,
                                   int32_t latE7,
                                   int32_t lonE7,
                                   int32_t altMeters,
                                   uint32_t epochSec,
                                   uint8_t* outBuf,
                                   size_t outCap,
                                   uint32_t bitfield = kBitfieldOkToMqtt) {
  uint8_t posPb[32]{};
  size_t posLen = 0;
  // Position proto: 1=sfixed32 latitude_i, 2=sfixed32 longitude_i, 3=int32 altitude, 4=fixed32 time
  if (!detail::pbWriteFixed32Field(posPb, sizeof(posPb), posLen, 1, static_cast<uint32_t>(latE7))) {
    return 0;
  }
  if (!detail::pbWriteFixed32Field(posPb, sizeof(posPb), posLen, 2, static_cast<uint32_t>(lonE7))) {
    return 0;
  }
  if (altMeters != 0) {
    if (!detail::pbWriteVarintField(posPb, sizeof(posPb), posLen, 3,
                                    static_cast<uint64_t>(static_cast<uint32_t>(altMeters)))) {
      return 0;
    }
  }
  if (epochSec != 0) {
    if (!detail::pbWriteFixed32Field(posPb, sizeof(posPb), posLen, 4, epochSec)) {
      return 0;
    }
  }

  PacketHeader h{};
  h.to = kBroadcastAddr;
  h.from = fromNode;
  h.id = packetId;
  h.hopLimit = 3;
  h.hopStart = 3;
  h.wantAck = false;
  h.channelHash = ch.hashByte;
  return encodeChannelDataPacket(h, PortNum::Position, posPb, posLen, 0, ch.psk, ch.pskLen, outBuf,
                                 outCap, false, bitfield);
}

inline size_t encodeAckPacket(uint32_t fromNode,
                              uint32_t toNode,
                              uint32_t packetId,
                              uint32_t requestId,
                              const MeshChannel& ch,
                              uint8_t* outBuf,
                              size_t outCap,
                              uint32_t bitfield = kBitfieldOkToMqtt) {
  uint8_t routingPb[8];
  size_t routingLen = 0;
  // Routing.error_reason = NONE (0)
  if (!detail::pbWriteVarintField(routingPb, sizeof(routingPb), routingLen, 3, 0)) return 0;

  PacketHeader h{};
  h.to = toNode;
  h.from = fromNode;
  h.id = packetId;
  h.hopLimit = 3;
  h.hopStart = 3;
  h.wantAck = false;
  h.channelHash = ch.hashByte;
  return encodeChannelDataPacket(h, PortNum::Routing, routingPb, routingLen, requestId, ch.psk,
                                 ch.pskLen, outBuf, outCap, false, bitfield);
}

// Meshtastic TRACEROUTE_APP (PortNum 70, RouteDiscovery proto)
inline size_t encodeTraceroutePacket(uint32_t fromNode,
                                     uint32_t toNode,
                                     uint32_t packetId,
                                     uint32_t requestId,
                                     const MeshChannel& ch,
                                     const uint32_t* routeTowards,
                                     size_t routeTowardsCount,
                                     const int8_t* snrTowards,
                                     size_t snrTowardsCount,
                                     const uint32_t* routeBack,
                                     size_t routeBackCount,
                                     const int8_t* snrBack,
                                     size_t snrBackCount,
                                     bool wantResponse,
                                     uint8_t* outBuf,
                                     size_t outCap,
                                     uint8_t hopLimit = 5U,
                                     uint32_t bitfield = kBitfieldOkToMqtt) {
  uint8_t rdPb[128]{};
  size_t rdLen = 0;
  for (size_t i = 0; i < routeTowardsCount && i < 8U; ++i) {
    if (!detail::pbWriteFixed32Field(rdPb, sizeof(rdPb), rdLen, 1U, routeTowards[i])) return 0;
  }
  for (size_t i = 0; i < snrTowardsCount && i < 8U; ++i) {
    const uint64_t sv = static_cast<uint64_t>(static_cast<int64_t>(snrTowards[i]));
    if (!detail::pbWriteVarintField(rdPb, sizeof(rdPb), rdLen, 2U, sv)) return 0;
  }
  for (size_t i = 0; i < routeBackCount && i < 8U; ++i) {
    if (!detail::pbWriteFixed32Field(rdPb, sizeof(rdPb), rdLen, 3U, routeBack[i])) return 0;
  }
  for (size_t i = 0; i < snrBackCount && i < 8U; ++i) {
    const uint64_t sv = static_cast<uint64_t>(static_cast<int64_t>(snrBack[i]));
    if (!detail::pbWriteVarintField(rdPb, sizeof(rdPb), rdLen, 4U, sv)) return 0;
  }

  PacketHeader h{};
  h.to = toNode;
  h.from = fromNode;
  h.id = packetId;
  h.hopLimit = hopLimit > 7U ? 7U : hopLimit;
  h.hopStart = h.hopLimit;
  h.wantAck = false;
  h.channelHash = ch.hashByte;
  return encodeChannelDataPacket(h, PortNum::Traceroute, rdPb, rdLen, requestId, ch.psk, ch.pskLen,
                                 outBuf, outCap, wantResponse, bitfield);
}

// Meshtastic PRIVATE_APP (PortNum 256) opaque binary carrier (relayed by Meshtastic repeaters,
// ignored by chat UIs — used for Off Grid OS end-to-end encrypted Secure Note chunks & ACKs).
inline size_t encodePrivateAppPacket(uint32_t fromNode,
                                     uint32_t toNode,
                                     uint32_t packetId,
                                     const MeshChannel& ch,
                                     const uint8_t* data,
                                     size_t dataLen,
                                     uint8_t* outBuf,
                                     size_t outCap) {
  if (data == nullptr || dataLen == 0 || dataLen > 160U) return 0;
  PacketHeader h{};
  h.to = toNode;
  h.from = fromNode;
  h.id = packetId;
  h.hopLimit = 3;
  h.hopStart = 3;
  h.wantAck = false;
  h.channelHash = ch.hashByte;
  return encodeChannelDataPacket(h, PortNum::PrivateApp, data, dataLen, 0, ch.psk, ch.pskLen,
                                 outBuf, outCap, false);
}

// Meshtastic 2.5+ PKI Direct Message (X25519 + SHA-256 + AES-256-CCM, channel == 0)
inline size_t encodePkiTextPacket(uint32_t fromNode,
                                  uint32_t toNode,
                                  uint32_t packetId,
                                  uint32_t extraNonce,
                                  const uint8_t myX25519Priv32[32],
                                  const uint8_t peerX25519Pub32[32],
                                  const char* text,
                                  bool wantAck,
                                  uint8_t* outBuf,
                                  size_t outCap,
                                  uint32_t bitfield = kBitfieldOkToMqtt,
                                  uint32_t replyId = 0) {
  if (text == nullptr || text[0] == '\0' || toNode == kBroadcastAddr) return 0;

  uint8_t pb[208];
  size_t pbLen = 0;
  if (!detail::pbWriteVarintField(pb, sizeof(pb), pbLen, 1,
                                  static_cast<uint32_t>(PortNum::TextMessage))) {
    return 0;
  }
  if (!detail::pbWriteBytesField(pb, sizeof(pb), pbLen, 2,
                                 reinterpret_cast<const uint8_t*>(text), std::strlen(text))) {
    return 0;
  }
  if (replyId != 0U) {
    if (!detail::pbWriteFixed32Field(pb, sizeof(pb), pbLen, 7, replyId)) {
      return 0;
    }
  }
  if (bitfield != 0U) {
    if (!detail::pbWriteVarintField(pb, sizeof(pb), pbLen, 9, bitfield)) {
      return 0;
    }
  }
  if (kHeaderSize + pbLen + kPkiOverhead > outCap) return 0;

  uint8_t shared[32], aesKey[32];
  crypto::x25519(shared, myX25519Priv32, peerX25519Pub32);
  crypto::sha256(shared, 32, aesKey);

  uint8_t nonce13[13];
  detail::buildPkiNonce(fromNode, packetId, extraNonce, nonce13);

  PacketHeader h{};
  h.to = toNode;
  h.from = fromNode;
  h.id = packetId;
  h.hopLimit = 3;
  h.hopStart = 3;
  h.wantAck = wantAck;
  h.channelHash = 0;  // Signals PKI encryption on Meshtastic 2.5+
  encodeHeader(h, outBuf);

  uint8_t tag8[8];
  if (!crypto::aes256CcmEncrypt(aesKey, nonce13, pb, pbLen, outBuf + kHeaderSize, tag8)) {
    return 0;
  }
  std::memcpy(outBuf + kHeaderSize + pbLen, tag8, 8);
  detail::writeLe32(outBuf + kHeaderSize + pbLen + 8, extraNonce);
  return kHeaderSize + pbLen + kPkiOverhead;
}

// ============================================================
// Decode Meshtastic Packet (Auto-tries PKI if ch==0 & addressed to us, else matching channels)
// ============================================================

inline bool decodePacket(const uint8_t* raw,
                         size_t rawLen,
                         uint32_t myNodeId,
                         const uint8_t* myX25519Priv32,
                         const MeshPeer* peers,
                         size_t peerCount,
                         const MeshChannel* channels,
                         size_t channelCount,
                         DecodedPacket& out) {
  out = DecodedPacket{};
  if (!decodeHeader(raw, rawLen, out.header)) return false;
  const size_t bodyLen = rawLen - kHeaderSize;
  const uint8_t* body = raw + kHeaderSize;
  if (bodyLen == 0 || bodyLen > 239) return false;

  // 1. Meshtastic 2.5+ PKI Direct Message (channel == 0, unicast to us, >= 13 bytes)
  if (out.header.channelHash == 0 && out.header.to == myNodeId && myX25519Priv32 != nullptr &&
      bodyLen > kPkiOverhead && peers != nullptr) {
    for (size_t i = 0; i < peerCount; ++i) {
      if (peers[i].protocol == MeshProtocol::Meshtastic && peers[i].nodeId == out.header.from &&
          peers[i].hasPubKey) {
        const size_t cipherLen = bodyLen - kPkiOverhead;
        const uint8_t* tag8 = body + cipherLen;
        const uint32_t extraNonce = detail::readLe32(body + cipherLen + 8);
        uint8_t shared[32], aesKey[32], nonce13[13], plain[239];
        crypto::x25519(shared, myX25519Priv32, peers[i].pubKey);
        crypto::sha256(shared, 32, aesKey);
        detail::buildPkiNonce(out.header.from, out.header.id, extraNonce, nonce13);
        if (crypto::aes256CcmDecrypt(aesKey, nonce13, body, cipherLen, tag8, plain)) {
          if (detail::decodeDataPb(plain, cipherLen, out)) {
            out.decrypted = true;
            out.pkiEncrypted = true;
            return true;
          }
        }
        break;
      }
    }
  }

  // 2. Try matching joined Meshtastic channels by 1-byte channel_hash
  uint8_t nonce[16];
  detail::buildCtrNonce(out.header.from, out.header.id, nonce);
  uint8_t plain[239];

  for (size_t i = 0; i < channelCount; ++i) {
    const MeshChannel& ch = channels[i];
    if (ch.protocol != MeshProtocol::Meshtastic) continue;
    if (ch.hashByte != out.header.channelHash) continue;

    if (ch.pskLen == 16 || ch.pskLen == 32) {
      if (!crypto::aesCtrCrypt(ch.psk, ch.pskLen, nonce, body, plain, bodyLen)) continue;
    } else if (ch.pskLen == 0) {
      std::memcpy(plain, body, bodyLen);
    } else {
      continue;
    }

    DecodedPacket candidate{};
    candidate.header = out.header;
    if (detail::decodeDataPb(plain, bodyLen, candidate)) {
      candidate.decrypted = true;
      candidate.pkiEncrypted = false;
      candidate.matchedChannelId = ch.id;
      out = candidate;
      return true;
    }
  }

  // 3. Official Meshtastic fallback (Channels::setDefaultPresetCryptoForHash):
  // Auto-decrypt packets using standard preset channel names + default AQ== PSK
  // even when the node only has its current preset channel in channels_[].
  static constexpr const char* kDefaultPresetNames[] = {
      "LongTurbo",  "LongFast",  "MediumFast", "MediumSlow", "ShortFast",
      "ShortSlow",  "ShortTurbo", "LongMod",   "LongSlow",   "VLongSlow",
      "SoCalMesh",  "Socal",
  };
  for (const char* pName : kDefaultPresetNames) {
    if (computeChannelHash(pName, kDefaultPsk, 16) != out.header.channelHash) continue;
    if (!crypto::aesCtrCrypt(kDefaultPsk, 16, nonce, body, plain, bodyLen)) break;
    DecodedPacket candidate{};
    candidate.header = out.header;
    if (detail::decodeDataPb(plain, bodyLen, candidate)) {
      candidate.decrypted = true;
      candidate.pkiEncrypted = false;
      candidate.matchedChannelId = 0;  // Map to default primary channel slot
      out = candidate;
      return true;
    }
    break;
  }
  return false;
}

}  // namespace lily::core::meshtastic
