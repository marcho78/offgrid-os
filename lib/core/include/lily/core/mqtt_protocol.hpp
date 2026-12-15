#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "lily/core/meshtastic_codec.hpp"

// Pure zero-dependency MQTT 3.1.1 framing & Meshtastic ServiceEnvelope protobuf codec.
// Designed for non-blocking ESP32-S3 Wi-Fi transport and native unit testing.

namespace lily::core::mqtt {

inline constexpr uint16_t kMqttConfigSchemaVersion = 1;
inline constexpr uint16_t kDefaultPortTcp = 1883;
inline constexpr uint16_t kDefaultPortTls = 8883;

struct MqttConfig {
  uint16_t schemaVersion = kMqttConfigSchemaVersion;
  bool enabled = false;
  bool tlsEnabled = false;
  bool subscribeEnabled = true;  // Display-only RX into T-Deck / Web Chat / App (NEVER LoRa downlink)
  bool uplinkEnabled = true;     // Publish own outgoing Meshtastic messages to MQTT
  bool gatewayUplink = false;    // Opt-in: forward heard RF packets that carry OK to MQTT bit
  uint16_t port = kDefaultPortTcp;
  char host[64] = "mqtt.socalmesh.org";
  char username[32] = "meshdev";
  char password[32] = "large4cats";
  char rootTopic[48] = "msh/US/CA/socalmesh";
};

inline MqttConfig defaultMqttConfig() {
  return MqttConfig{};
}

namespace detail {

inline void trimCopy(const char* src, char* dst, size_t cap, bool stripSlashes) {
  if (cap == 0) return;
  if (src == nullptr) {
    dst[0] = '\0';
    return;
  }
  size_t len = std::strlen(src);
  size_t start = 0;
  while (start < len && (src[start] == ' ' || src[start] == '\t' || src[start] == '\r' ||
                         src[start] == '\n' || (stripSlashes && src[start] == '/'))) {
    ++start;
  }
  size_t end = len;
  while (end > start &&
         (src[end - 1] == ' ' || src[end - 1] == '\t' || src[end - 1] == '\r' ||
          src[end - 1] == '\n' || (stripSlashes && src[end - 1] == '/'))) {
    --end;
  }
  size_t out = 0;
  for (size_t i = start; i < end && out + 1 < cap; ++i) {
    const unsigned char c = static_cast<unsigned char>(src[i]);
    if (c >= 0x20U && c <= 0x7EU) {
      dst[out++] = static_cast<char>(c);
    }
  }
  dst[out] = '\0';
}

inline size_t encodeRemLen(uint32_t rem, uint8_t out[4]) {
  size_t n = 0;
  do {
    uint8_t b = static_cast<uint8_t>(rem & 0x7FU);
    rem >>= 7;
    if (rem > 0U) b |= 0x80U;
    out[n++] = b;
  } while (rem > 0U && n < 4U);
  return n;
}

inline bool writeUtf8(uint8_t* buf, size_t cap, size_t& pos, const char* s) {
  const size_t len = (s != nullptr) ? std::strlen(s) : 0U;
  if (len > 0xFFFFU || pos + 2U + len > cap) return false;
  buf[pos++] = static_cast<uint8_t>((len >> 8) & 0xFFU);
  buf[pos++] = static_cast<uint8_t>(len & 0xFFU);
  if (len > 0U) {
    std::memcpy(buf + pos, s, len);
    pos += len;
  }
  return true;
}

inline float readFloatLe(const uint8_t* p) {
  const uint32_t u = core::meshtastic::detail::readLe32(p);
  float f = 0.0f;
  std::memcpy(&f, &u, sizeof(f));
  return f;
}

}  // namespace detail

inline MqttConfig sanitizeMqttConfig(MqttConfig in) {
  if (in.schemaVersion != kMqttConfigSchemaVersion) {
    return defaultMqttConfig();
  }
  MqttConfig out = in;
  out.schemaVersion = kMqttConfigSchemaVersion;
  if (out.port == 0U) {
    out.port = out.tlsEnabled ? kDefaultPortTls : kDefaultPortTcp;
  }
  detail::trimCopy(in.host, out.host, sizeof(out.host), false);
  detail::trimCopy(in.username, out.username, sizeof(out.username), false);
  detail::trimCopy(in.password, out.password, sizeof(out.password), false);
  detail::trimCopy(in.rootTopic, out.rootTopic, sizeof(out.rootTopic), true);
  if (out.host[0] == '\0') {
    std::strcpy(out.host, "mqtt.socalmesh.org");
  }
  if (out.rootTopic[0] == '\0') {
    std::strcpy(out.rootTopic, "msh/US/CA/socalmesh");
  }
  return out;
}

inline void formatSubscribeTopic(const char* rootTopic,
                                 const char* channelId,
                                 char* out,
                                 size_t cap) {
  if (out == nullptr || cap == 0) return;
  const char* root = (rootTopic != nullptr && rootTopic[0] != '\0') ? rootTopic : "msh";
  const char* ch = (channelId != nullptr && channelId[0] != '\0') ? channelId : "LongTurbo";
  snprintf(out, cap, "%s/2/e/%s/+", root, ch);
}

inline void formatPublishTopic(const char* rootTopic,
                               const char* channelId,
                               const char* gatewayId,
                               char* out,
                               size_t cap) {
  if (out == nullptr || cap == 0) return;
  const char* root = (rootTopic != nullptr && rootTopic[0] != '\0') ? rootTopic : "msh";
  const char* ch = (channelId != nullptr && channelId[0] != '\0') ? channelId : "LongTurbo";
  const char* gw = (gatewayId != nullptr && gatewayId[0] != '\0') ? gatewayId : "!00000000";
  snprintf(out, cap, "%s/2/e/%s/%s", root, ch, gw);
}

// ============================================================
// MQTT 3.1.1 Packet Encoders
// ============================================================

inline size_t encodeConnect(const char* clientId,
                            const char* username,
                            const char* password,
                            uint16_t keepAliveSec,
                            uint8_t* out,
                            size_t cap) {
  if (clientId == nullptr || clientId[0] == '\0' || out == nullptr) return 0;
  const bool hasUser = (username != nullptr && username[0] != '\0');
  const bool hasPass = hasUser && (password != nullptr && password[0] != '\0');

  uint8_t body[256]{};
  size_t bpos = 0;
  // Variable header: "MQTT", level 4 (3.1.1), flags, keep-alive
  if (!detail::writeUtf8(body, sizeof(body), bpos, "MQTT")) return 0;
  if (bpos + 4U > sizeof(body)) return 0;
  body[bpos++] = 0x04U;
  uint8_t flags = 0x02U;  // Clean Session
  if (hasUser) flags |= 0x80U;
  if (hasPass) flags |= 0x40U;
  body[bpos++] = flags;
  body[bpos++] = static_cast<uint8_t>((keepAliveSec >> 8) & 0xFFU);
  body[bpos++] = static_cast<uint8_t>(keepAliveSec & 0xFFU);

  // Payload
  if (!detail::writeUtf8(body, sizeof(body), bpos, clientId)) return 0;
  if (hasUser && !detail::writeUtf8(body, sizeof(body), bpos, username)) return 0;
  if (hasPass && !detail::writeUtf8(body, sizeof(body), bpos, password)) return 0;

  uint8_t remBuf[4]{};
  const size_t remLen = detail::encodeRemLen(static_cast<uint32_t>(bpos), remBuf);
  if (1U + remLen + bpos > cap) return 0;
  size_t pos = 0;
  out[pos++] = 0x10U;  // CONNECT
  std::memcpy(out + pos, remBuf, remLen);
  pos += remLen;
  std::memcpy(out + pos, body, bpos);
  pos += bpos;
  return pos;
}

inline size_t encodeSubscribe(uint16_t packetId,
                              const char* topicFilter,
                              uint8_t qos,
                              uint8_t* out,
                              size_t cap) {
  if (packetId == 0U || topicFilter == nullptr || topicFilter[0] == '\0' || out == nullptr) {
    return 0;
  }
  uint8_t body[160]{};
  size_t bpos = 0;
  body[bpos++] = static_cast<uint8_t>((packetId >> 8) & 0xFFU);
  body[bpos++] = static_cast<uint8_t>(packetId & 0xFFU);
  if (!detail::writeUtf8(body, sizeof(body), bpos, topicFilter)) return 0;
  if (bpos + 1U > sizeof(body)) return 0;
  body[bpos++] = (qos > 2U) ? 0U : qos;

  uint8_t remBuf[4]{};
  const size_t remLen = detail::encodeRemLen(static_cast<uint32_t>(bpos), remBuf);
  if (1U + remLen + bpos > cap) return 0;
  size_t pos = 0;
  out[pos++] = 0x82U;  // SUBSCRIBE (flags must be 0b0010)
  std::memcpy(out + pos, remBuf, remLen);
  pos += remLen;
  std::memcpy(out + pos, body, bpos);
  pos += bpos;
  return pos;
}

inline size_t encodePublish(const char* topic,
                            const uint8_t* payload,
                            size_t payloadLen,
                            bool retain,
                            uint8_t* out,
                            size_t cap) {
  if (topic == nullptr || topic[0] == '\0' || out == nullptr) return 0;
  const size_t topicLen = std::strlen(topic);
  if (topicLen > 0xFFFFU) return 0;
  const uint32_t rem = static_cast<uint32_t>(2U + topicLen + payloadLen);
  uint8_t remBuf[4]{};
  const size_t remLen = detail::encodeRemLen(rem, remBuf);
  if (1U + remLen + rem > cap) return 0;
  size_t pos = 0;
  out[pos++] = static_cast<uint8_t>(0x30U | (retain ? 0x01U : 0x00U));  // PUBLISH QoS 0
  std::memcpy(out + pos, remBuf, remLen);
  pos += remLen;
  out[pos++] = static_cast<uint8_t>((topicLen >> 8) & 0xFFU);
  out[pos++] = static_cast<uint8_t>(topicLen & 0xFFU);
  std::memcpy(out + pos, topic, topicLen);
  pos += topicLen;
  if (payload != nullptr && payloadLen > 0U) {
    std::memcpy(out + pos, payload, payloadLen);
    pos += payloadLen;
  }
  return pos;
}

inline size_t encodePubAck(uint16_t packetId, uint8_t* out, size_t cap) {
  if (out == nullptr || cap < 4U) return 0;
  out[0] = 0x40U;
  out[1] = 0x02U;
  out[2] = static_cast<uint8_t>((packetId >> 8) & 0xFFU);
  out[3] = static_cast<uint8_t>(packetId & 0xFFU);
  return 4U;
}

inline size_t encodePingReq(uint8_t* out, size_t cap) {
  if (out == nullptr || cap < 2U) return 0;
  out[0] = 0xC0U;
  out[1] = 0x00U;
  return 2U;
}

inline size_t encodeDisconnect(uint8_t* out, size_t cap) {
  if (out == nullptr || cap < 2U) return 0;
  out[0] = 0xE0U;
  out[1] = 0x00U;
  return 2U;
}

// ============================================================
// MQTT 3.1.1 Non-Blocking Stream Parser
// ============================================================

enum class PacketType : uint8_t {
  None = 0,
  ConnAck = 2,
  Publish = 3,
  SubAck = 9,
  PingResp = 13,
  Other = 15,
};

struct ParsedMqttPacket {
  PacketType type = PacketType::None;
  uint8_t connAckCode = 0xFFU;
  uint8_t qos = 0;
  uint16_t packetId = 0;
  char topic[128]{};
  const uint8_t* payload = nullptr;
  size_t payloadLen = 0;
};

class MqttStreamParser {
 public:
  static constexpr size_t kBufCap = 1024;

  void reset() {
    state_ = State::FixedHeader;
    hdr_ = 0;
    remLen_ = 0;
    remMult_ = 1;
    remBytes_ = 0;
    pos_ = 0;
    skipRem_ = 0;
  }

  // Feed one byte; returns true when a complete packet is ready in `out`.
  bool feedByte(uint8_t b, ParsedMqttPacket& out) {
    switch (state_) {
      case State::FixedHeader:
        hdr_ = b;
        remLen_ = 0;
        remMult_ = 1;
        remBytes_ = 0;
        state_ = State::RemLen;
        return false;

      case State::RemLen:
        remLen_ += static_cast<uint32_t>(b & 0x7FU) * remMult_;
        ++remBytes_;
        if ((b & 0x80U) != 0U) {
          if (remBytes_ >= 4U) {
            reset();  // Malformed remaining length
            return false;
          }
          remMult_ *= 128U;
          return false;
        }
        pos_ = 0;
        if (remLen_ == 0U) {
          const bool ok = finalizePacket(out);
          state_ = State::FixedHeader;
          return ok;
        }
        if (remLen_ > kBufCap) {
          skipRem_ = remLen_;
          state_ = State::SkipOversize;
          return false;
        }
        state_ = State::Body;
        return false;

      case State::Body:
        buf_[pos_++] = b;
        if (pos_ >= remLen_) {
          const bool ok = finalizePacket(out);
          state_ = State::FixedHeader;
          return ok;
        }
        return false;

      case State::SkipOversize:
        if (skipRem_ > 0U) --skipRem_;
        if (skipRem_ == 0U) {
          state_ = State::FixedHeader;
        }
        return false;
    }
    return false;
  }

 private:
  bool finalizePacket(ParsedMqttPacket& out) {
    out = ParsedMqttPacket{};
    const uint8_t rawType = static_cast<uint8_t>((hdr_ >> 4) & 0x0FU);
    if (rawType == 2U && remLen_ >= 2U) {
      out.type = PacketType::ConnAck;
      out.connAckCode = buf_[1];
      return true;
    }
    if (rawType == 9U && remLen_ >= 2U) {
      out.type = PacketType::SubAck;
      out.packetId = static_cast<uint16_t>((static_cast<uint16_t>(buf_[0]) << 8) | buf_[1]);
      return true;
    }
    if (rawType == 13U) {
      out.type = PacketType::PingResp;
      return true;
    }
    if (rawType == 3U && remLen_ >= 2U) {
      out.type = PacketType::Publish;
      out.qos = static_cast<uint8_t>((hdr_ >> 1) & 0x03U);
      const size_t tLen =
          static_cast<size_t>((static_cast<uint16_t>(buf_[0]) << 8) | buf_[1]);
      size_t cursor = 2U;
      if (cursor + tLen > remLen_) {
        out.type = PacketType::Other;
        return false;
      }
      const size_t copy =
          (tLen < sizeof(out.topic) - 1U) ? tLen : (sizeof(out.topic) - 1U);
      if (copy > 0U) std::memcpy(out.topic, buf_ + cursor, copy);
      out.topic[copy] = '\0';
      cursor += tLen;
      if (out.qos > 0U) {
        if (cursor + 2U > remLen_) {
          out.type = PacketType::Other;
          return false;
        }
        out.packetId =
            static_cast<uint16_t>((static_cast<uint16_t>(buf_[cursor]) << 8) | buf_[cursor + 1U]);
        cursor += 2U;
      }
      out.payload = buf_ + cursor;
      out.payloadLen = remLen_ - cursor;
      return true;
    }
    out.type = PacketType::Other;
    return true;
  }

  enum class State : uint8_t { FixedHeader, RemLen, Body, SkipOversize };
  State state_ = State::FixedHeader;
  uint8_t hdr_ = 0;
  uint32_t remLen_ = 0;
  uint32_t remMult_ = 1;
  uint8_t remBytes_ = 0;
  size_t pos_ = 0;
  uint32_t skipRem_ = 0;
  uint8_t buf_[kBufCap]{};
};

// ============================================================
// Meshtastic ServiceEnvelope Protobuf Codec (mqtt.proto)
// ============================================================

struct ServiceEnvelopeParsed {
  bool valid = false;
  uint32_t from = 0;
  uint32_t to = core::meshtastic::kBroadcastAddr;
  uint32_t id = 0;
  uint8_t channelHash = 0;
  uint8_t hopLimit = 0;
  uint8_t hopStart = 0;
  bool wantAck = false;
  bool viaMqtt = true;
  bool pkiEncrypted = false;
  uint32_t rxTime = 0;
  float rxSnr = 0.0f;
  int32_t rxRssi = -100;

  bool hasEncrypted = false;
  uint8_t encrypted[256]{};
  size_t encryptedLen = 0;

  bool hasDecoded = false;
  uint8_t decodedData[256]{};
  size_t decodedLen = 0;

  char channelId[28]{};
  char gatewayId[20]{};
};

inline bool parseServiceEnvelope(const uint8_t* buf, size_t len, ServiceEnvelopeParsed& out) {
  out = ServiceEnvelopeParsed{};
  if (buf == nullptr || len == 0) return false;

  namespace pbd = core::meshtastic::detail;
  bool gotPacket = false;
  size_t pos = 0;
  while (pos < len) {
    uint64_t tag = 0;
    if (!pbd::pbReadVarint(buf, len, pos, tag)) return false;
    const uint32_t field = static_cast<uint32_t>(tag >> 3);
    const uint8_t wt = static_cast<uint8_t>(tag & 0x07U);

    if (field == 1U && wt == 2U) {
      // MeshPacket
      uint64_t subLen = 0;
      if (!pbd::pbReadVarint(buf, len, pos, subLen) || pos + subLen > len) return false;
      const uint8_t* pb = buf + pos;
      const size_t pl = static_cast<size_t>(subLen);
      pos += pl;
      gotPacket = true;

      size_t pp = 0;
      while (pp < pl) {
        uint64_t pt = 0;
        if (!pbd::pbReadVarint(pb, pl, pp, pt)) return false;
        const uint32_t pf = static_cast<uint32_t>(pt >> 3);
        const uint8_t pwt = static_cast<uint8_t>(pt & 0x07U);

        if (pf == 1U && pwt == 5U && pp + 4 <= pl) {
          out.from = pbd::readLe32(pb + pp);
          pp += 4;
        } else if (pf == 2U && pwt == 5U && pp + 4 <= pl) {
          out.to = pbd::readLe32(pb + pp);
          pp += 4;
        } else if (pf == 3U && pwt == 0U) {
          uint64_t v = 0;
          if (!pbd::pbReadVarint(pb, pl, pp, v)) return false;
          out.channelHash = static_cast<uint8_t>(v & 0xFFU);
        } else if (pf == 4U && pwt == 2U) {
          uint64_t dl = 0;
          if (!pbd::pbReadVarint(pb, pl, pp, dl) || pp + dl > pl) return false;
          if (dl > 0U && dl <= sizeof(out.decodedData)) {
            std::memcpy(out.decodedData, pb + pp, static_cast<size_t>(dl));
            out.decodedLen = static_cast<size_t>(dl);
            out.hasDecoded = true;
          }
          pp += static_cast<size_t>(dl);
        } else if (pf == 5U && pwt == 2U) {
          uint64_t el = 0;
          if (!pbd::pbReadVarint(pb, pl, pp, el) || pp + el > pl) return false;
          if (el > 0U && el <= sizeof(out.encrypted)) {
            std::memcpy(out.encrypted, pb + pp, static_cast<size_t>(el));
            out.encryptedLen = static_cast<size_t>(el);
            out.hasEncrypted = true;
          }
          pp += static_cast<size_t>(el);
        } else if (pf == 6U && pwt == 5U && pp + 4 <= pl) {
          out.id = pbd::readLe32(pb + pp);
          pp += 4;
        } else if (pf == 7U && pwt == 5U && pp + 4 <= pl) {
          out.rxTime = pbd::readLe32(pb + pp);
          pp += 4;
        } else if (pf == 8U && pwt == 5U && pp + 4 <= pl) {
          out.rxSnr = detail::readFloatLe(pb + pp);
          pp += 4;
        } else if (pf == 9U && pwt == 0U) {
          uint64_t v = 0;
          if (!pbd::pbReadVarint(pb, pl, pp, v)) return false;
          out.hopLimit = static_cast<uint8_t>(v & 0x07U);
        } else if (pf == 10U && pwt == 0U) {
          uint64_t v = 0;
          if (!pbd::pbReadVarint(pb, pl, pp, v)) return false;
          out.wantAck = (v != 0U);
        } else if (pf == 12U && pwt == 0U) {
          uint64_t v = 0;
          if (!pbd::pbReadVarint(pb, pl, pp, v)) return false;
          out.rxRssi = static_cast<int32_t>(static_cast<uint32_t>(v));
        } else if (pf == 14U && pwt == 0U) {
          uint64_t v = 0;
          if (!pbd::pbReadVarint(pb, pl, pp, v)) return false;
          out.viaMqtt = (v != 0U);
        } else if (pf == 15U && pwt == 0U) {
          uint64_t v = 0;
          if (!pbd::pbReadVarint(pb, pl, pp, v)) return false;
          out.hopStart = static_cast<uint8_t>(v & 0x07U);
        } else if (pf == 17U && pwt == 0U) {
          uint64_t v = 0;
          if (!pbd::pbReadVarint(pb, pl, pp, v)) return false;
          out.pkiEncrypted = (v != 0U);
        } else {
          if (!pbd::pbSkipField(pb, pl, pp, pwt)) return false;
        }
      }
    } else if (field == 2U && wt == 2U) {
      uint64_t sl = 0;
      if (!pbd::pbReadVarint(buf, len, pos, sl) || pos + sl > len) return false;
      pbd::copyCleanString(buf + pos, static_cast<size_t>(sl), out.channelId,
                           sizeof(out.channelId));
      pos += static_cast<size_t>(sl);
    } else if (field == 3U && wt == 2U) {
      uint64_t sl = 0;
      if (!pbd::pbReadVarint(buf, len, pos, sl) || pos + sl > len) return false;
      pbd::copyCleanString(buf + pos, static_cast<size_t>(sl), out.gatewayId,
                           sizeof(out.gatewayId));
      pos += static_cast<size_t>(sl);
    } else {
      if (!pbd::pbSkipField(buf, len, pos, wt)) return false;
    }
  }

  out.valid = gotPacket && out.from != 0U && (out.hasEncrypted || out.hasDecoded);
  return out.valid;
}

inline size_t encodeServiceEnvelopeEncrypted(uint32_t fromNode,
                                             uint32_t toNode,
                                             uint32_t packetId,
                                             uint8_t channelHash,
                                             uint8_t hopLimit,
                                             uint8_t hopStart,
                                             bool wantAck,
                                             const uint8_t* encrypted,
                                             size_t encryptedLen,
                                             const char* channelId,
                                             const char* gatewayId,
                                             uint8_t* out,
                                             size_t cap) {
  if (encrypted == nullptr || encryptedLen == 0U || encryptedLen > 240U || out == nullptr) {
    return 0;
  }
  namespace pbd = core::meshtastic::detail;
  uint8_t pkt[300]{};
  size_t ppos = 0;
  if (!pbd::pbWriteFixed32Field(pkt, sizeof(pkt), ppos, 1, fromNode)) return 0;
  if (!pbd::pbWriteFixed32Field(pkt, sizeof(pkt), ppos, 2, toNode)) return 0;
  if (channelHash != 0U) {
    if (!pbd::pbWriteVarintField(pkt, sizeof(pkt), ppos, 3, channelHash)) return 0;
  }
  if (!pbd::pbWriteBytesField(pkt, sizeof(pkt), ppos, 5, encrypted, encryptedLen)) return 0;
  if (!pbd::pbWriteFixed32Field(pkt, sizeof(pkt), ppos, 6, packetId)) return 0;
  if (hopLimit > 0U) {
    if (!pbd::pbWriteVarintField(pkt, sizeof(pkt), ppos, 9, hopLimit)) return 0;
  }
  if (wantAck) {
    if (!pbd::pbWriteVarintField(pkt, sizeof(pkt), ppos, 10, 1U)) return 0;
  }
  if (hopStart > 0U) {
    if (!pbd::pbWriteVarintField(pkt, sizeof(pkt), ppos, 15, hopStart)) return 0;
  }
  if (channelHash == 0U && toNode != core::meshtastic::kBroadcastAddr) {
    if (!pbd::pbWriteVarintField(pkt, sizeof(pkt), ppos, 17, 1U)) return 0;  // pki_encrypted
  }

  size_t pos = 0;
  if (!pbd::pbWriteBytesField(out, cap, pos, 1, pkt, ppos)) return 0;
  if (channelId != nullptr && channelId[0] != '\0') {
    if (!pbd::pbWriteStringField(out, cap, pos, 2, channelId)) return 0;
  }
  if (gatewayId != nullptr && gatewayId[0] != '\0') {
    if (!pbd::pbWriteStringField(out, cap, pos, 3, gatewayId)) return 0;
  }
  return pos;
}

inline size_t encodeServiceEnvelopeFromLoRaWire(const uint8_t* wire,
                                                size_t wireLen,
                                                const char* channelId,
                                                const char* gatewayId,
                                                uint8_t* out,
                                                size_t cap) {
  if (wire == nullptr || wireLen <= core::meshtastic::kHeaderSize) return 0;
  core::meshtastic::PacketHeader hdr{};
  if (!core::meshtastic::decodeHeader(wire, wireLen, hdr)) return 0;
  return encodeServiceEnvelopeEncrypted(
      hdr.from, hdr.to, hdr.id, hdr.channelHash, hdr.hopLimit, hdr.hopStart, hdr.wantAck,
      wire + core::meshtastic::kHeaderSize, wireLen - core::meshtastic::kHeaderSize, channelId,
      gatewayId, out, cap);
}

}  // namespace lily::core::mqtt
