#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "lily/core/crypto_primitives.hpp"
#include "lily/core/curve25519.hpp"
#include "lily/core/mesh_types.hpp"

// Official MeshCore v1 (+ v1.14 multi-byte path) over-the-air LoRa wire codec:
// - Frame: [header:1B] [transport_codes:4B if route==0||3] [path_len:1B] [path] [payload]
//   path_len: bits 0..5 = hopCount (0..63), bits 6..7 = hashSizeCode (hashSize = code + 1)
// - GRP_TXT (0x05): [channel_hash:1B] [MAC:2B HMAC-SHA256] [AES-128-ECB ciphertext]
//   Plaintext: [timestamp:4B LE] [txt_type_attempt:1B] [UTF-8 "NodeName: text"] (0-padded to 16B)
// - ADVERT (0x04): [pub_key:32B Ed25519] [timestamp:4B LE] [sig:64B Ed25519] [app_data]
//   Signed message: pub_key[32] || timestamp[4 LE] || app_data[N]
// - TXT_MSG (0x02): [dest_hash:1B] [src_hash:1B] [MAC:2B] [AES-128-ECB ciphertext]
//   Keyed by X25519(myEd25519Scalar, ed25519PubToX25519(peerEd25519Pub)) (32B HMAC, 16B AES)
// - ACK (0x03): [checksum:4B LE]

namespace lily::core::meshcore {

inline constexpr uint8_t kPublicKey[16] = {0x8b, 0x33, 0x87, 0xe9, 0xc5, 0xcd, 0xea, 0x6a,
                                           0xc9, 0xe5, 0xed, 0xba, 0xa1, 0x15, 0xcd, 0x72};
inline constexpr size_t kCipherMacSize = 2;
inline constexpr size_t kCipherBlockSize = 16;

enum class RouteType : uint8_t {
  TransportFlood = 0x00,
  Flood = 0x01,
  Direct = 0x02,
  TransportDirect = 0x03,
};

enum class PayloadType : uint8_t {
  Req = 0x00,
  Response = 0x01,
  TxtMsg = 0x02,
  Ack = 0x03,
  Advert = 0x04,
  GrpTxt = 0x05,
  GrpData = 0x06,
  AnonReq = 0x07,
  Path = 0x08,
  Trace = 0x09,
  Control = 0x0B,
  RawCustom = 0x0F,
};

enum class NodeRole : uint8_t {
  Unknown = 0x00,
  Chat = 0x01,
  Repeater = 0x02,
  RoomServer = 0x03,
  Sensor = 0x04,
};

inline const char* nodeRoleLabel(uint8_t role) {
  switch (static_cast<NodeRole>(role)) {
    case NodeRole::Chat:
      return "User";
    case NodeRole::Repeater:
      return "Rpt";
    case NodeRole::RoomServer:
      return "Room";
    case NodeRole::Sensor:
      return "Sens";
    default:
      return "Node";
  }
}

struct FrameView {
  RouteType routeType = RouteType::Flood;
  PayloadType payloadType = PayloadType::RawCustom;
  uint8_t payloadVersion = 0;
  bool hasTransportCodes = false;
  uint16_t transportCode0 = 0;
  uint16_t transportCode1 = 0;
  uint8_t hopCount = 0;
  uint8_t pathHashSize = 1;
  const uint8_t* path = nullptr;
  size_t pathByteLen = 0;
  const uint8_t* payload = nullptr;
  size_t payloadLen = 0;
};

struct DecodedPacket {
  FrameView frame{};
  PayloadType payloadType = PayloadType::RawCustom;
  bool decrypted = false;
  bool signatureValid = false;
  uint8_t matchedChannelId = 0;
  uint8_t rawChannelHash = 0;
  bool hasUnmatchedChannelHash = false;

  uint32_t timestampSec = 0;
  uint8_t txtTypeAttempt = 0;
  uint32_t senderNodeId = 0;
  char senderName[28] = "";
  char text[180] = "";

  // ADVERT fields
  uint8_t advertPubKey[32]{};
  NodeRole advertRole = NodeRole::Unknown;
  char advertName[28] = "";
  bool hasPosition = false;
  int32_t latE7 = 0;
  int32_t lonE7 = 0;

  // TXT_MSG / ACK fields
  uint32_t expectedAckHash = 0;
  uint32_t ackHash = 0;
};

namespace detail {

inline uint16_t readLe16(const uint8_t* p) {
  return static_cast<uint16_t>(p[0]) | static_cast<uint16_t>(static_cast<uint16_t>(p[1]) << 8);
}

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

inline char toLowerAscii(char c) {
  return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
}

inline void copyCleanStr(const uint8_t* src, size_t len, char* dst, size_t cap) {
  if (dst == nullptr || cap == 0) return;
  size_t pos = 0;
  for (size_t i = 0; i < len && pos + 1 < cap; ++i) {
    const uint8_t c = src[i];
    if (c == 0) break;
    if (c >= 0x20 || c == '\n' || c == '\t') {
      dst[pos++] = static_cast<char>(c);
    }
  }
  dst[pos] = '\0';
}

inline size_t encryptThenMac(const uint8_t* secret,
                             size_t secretLen,
                             const uint8_t* plain,
                             size_t plainLen,
                             uint8_t* out,
                             size_t outCap) {
  if (secret == nullptr || secretLen < 16 || plain == nullptr || plainLen == 0) return 0;
  const size_t encLen = ((plainLen + kCipherBlockSize - 1U) / kCipherBlockSize) * kCipherBlockSize;
  if (kCipherMacSize + encLen > outCap || encLen > 208) return 0;

  uint8_t padded[208]{};
  std::memcpy(padded, plain, plainLen);
  if (!crypto::aes128EcbEncrypt(secret, padded, out + kCipherMacSize, encLen)) return 0;

  uint8_t macFull[32]{};
  crypto::hmacSha256(secret, secretLen, out + kCipherMacSize, encLen, macFull);
  out[0] = macFull[0];
  out[1] = macFull[1];
  return kCipherMacSize + encLen;
}

inline size_t macThenDecrypt(const uint8_t* secret,
                             size_t secretLen,
                             const uint8_t* in,
                             size_t inLen,
                             uint8_t* plainOut,
                             size_t plainCap) {
  if (secret == nullptr || secretLen < 16 || in == nullptr || inLen <= kCipherMacSize) return 0;
  const size_t encLen = inLen - kCipherMacSize;
  if ((encLen % kCipherBlockSize) != 0 || encLen > plainCap) return 0;

  uint8_t macFull[32]{};
  crypto::hmacSha256(secret, secretLen, in + kCipherMacSize, encLen, macFull);
  if (!crypto::ctEqual(macFull, in, kCipherMacSize)) return 0;

  if (!crypto::aes128EcbDecrypt(secret, in + kCipherMacSize, plainOut, encLen)) return 0;
  return encLen;
}

}  // namespace detail

// ============================================================
// Keys, Hashes & Node ID Helpers
// ============================================================

inline uint8_t computeChannelHash(const uint8_t key16[16]) {
  uint8_t dig[32]{};
  crypto::sha256(key16, 16, dig);
  return dig[0];
}

inline uint32_t pubKeyToNodeId(const uint8_t pubKey32[32]) {
  return (static_cast<uint32_t>(pubKey32[0]) << 24) | (static_cast<uint32_t>(pubKey32[1]) << 16) |
         (static_cast<uint32_t>(pubKey32[2]) << 8) | static_cast<uint32_t>(pubKey32[3]);
}

inline bool deriveHashtagKey(const char* rawName,
                             uint8_t outKey16[16],
                             char* outNormName = nullptr,
                             size_t outNormCap = 0) {
  if (rawName == nullptr || outKey16 == nullptr) return false;
  char norm[28]{};
  size_t pos = 0;
  norm[pos++] = '#';
  const char* p = rawName;
  while (*p == ' ' || *p == '\t') ++p;
  if (*p == '#') ++p;
  while (*p != '\0' && pos + 1 < sizeof(norm)) {
    if (*p != ' ' && *p != '\t') {
      norm[pos++] = detail::toLowerAscii(*p);
    }
    ++p;
  }
  norm[pos] = '\0';
  if (pos <= 1) return false;

  if (outNormName != nullptr && outNormCap > 0) {
    snprintf(outNormName, outNormCap, "%s", norm);
  }
  if (std::strcmp(norm, "#public") == 0) {
    std::memcpy(outKey16, kPublicKey, 16);
    return true;
  }
  uint8_t dig[32]{};
  crypto::sha256(reinterpret_cast<const uint8_t*>(norm), pos, dig);
  std::memcpy(outKey16, dig, 16);
  return true;
}

inline const char* const* knownHashtagsList(size_t& outCount) {
  static constexpr const char* kKnownTags[] = {
      "#public",       "#test",          "#testing",       "#meshbud",      "#emergency",
      "#socalalert",   "#breakingnews",  "#emcommplanning", "#emcomm",      "#prepping",
      "#socal",        "#wcmesh",        "#socalmesh",     "#general",      "#mesh",
      "#meshcore",     "#weather",       "#wx",            "#losangeles",   "#orangecounty",
      "#sandiego",     "#inlandempire",  "#bayarea",       "#norcal",       "#westcoast",
      "#california",   "#la",            "#oc",            "#sd",           "#ie",
      "#sfv",          "#sgv",           "#ventura",       "#santabarbara", "#sb",
      "#mojave",       "#highdesert",    "#palmdale",      "#lancaster",    "#pasadena",
      "#burbank",      "#glendale",      "#tujunga",       "#sunland",      "#lacrescenta",
      "#malibu",       "#southbay",      "#longbeach",     "#3dprinting",   "#bot-test",
      "#hollywood",    "#dtla",          "#anaheim",       "#irvine",       "#riverside",
      "#sanbernardino","#crestline",     "#bigbear",       "#joshuatree",   "#coachella",
      "#bakersfield",  "#pnw",           "#seattle",       "#portland",     "#vegas",
      "#az",           "#ham",           "#gmrs",          "#ares",         "#races",
      "#cert",         "#offgrid",       "#bot",           "#bots",         "#meshbot",
      "#ping",         "#chatter",       "#random",        "#help",         "#events",
      "#repeater",     "#repeaters",     "#nodes",         "#hardware",     "#solar",
      "#flight",       "#adsb",          "#traffic",       "#news",         "#alerts",
      "#hiking",       "#offroad",       "#4x4",           "#camping",      "#radio",
      "#lora",         "#tech",          "#dev",
  };
  outCount = sizeof(kKnownTags) / sizeof(kKnownTags[0]);
  return kKnownTags;
}

inline bool matchKnownHashtagHash(uint8_t hashByte, char* outName, size_t outCap) {
  if (outName == nullptr || outCap == 0) return false;
  outName[0] = '\0';
  size_t count = 0;
  const char* const* tags = knownHashtagsList(count);
  for (size_t i = 0; i < count; ++i) {
    uint8_t key16[16]{};
    if (deriveHashtagKey(tags[i], key16) && computeChannelHash(key16) == hashByte) {
      snprintf(outName, outCap, "%s", tags[i]);
      return true;
    }
  }
  return false;
}

// Cryptographically verifies BOTH the 1-byte channel hash AND 2-byte HMAC-SHA256 against an
// actual received MeshCore GRP_TXT payload ([1B hash][2B MAC][ciphertext]) — zero false guesses!
inline bool matchKnownHashtagPacket(const uint8_t* grpPayload,
                                    size_t grpPayloadLen,
                                    char* outName,
                                    size_t outCap) {
  if (grpPayload == nullptr || outName == nullptr || outCap == 0) return false;
  outName[0] = '\0';
  if (grpPayloadLen < 1U + kCipherMacSize + kCipherBlockSize) return false;
  const size_t encLen = grpPayloadLen - 1U - kCipherMacSize;
  if ((encLen % kCipherBlockSize) != 0) return false;

  const uint8_t rxHash = grpPayload[0];
  size_t count = 0;
  const char* const* tags = knownHashtagsList(count);
  for (size_t i = 0; i < count; ++i) {
    uint8_t key16[16]{};
    if (!deriveHashtagKey(tags[i], key16)) continue;
    if (computeChannelHash(key16) != rxHash) continue;

    uint8_t macFull[32]{};
    crypto::hmacSha256(key16, 16, grpPayload + 1U + kCipherMacSize, encLen, macFull);
    if (macFull[0] == grpPayload[1] && macFull[1] == grpPayload[2]) {
      snprintf(outName, outCap, "%s", tags[i]);
      return true;
    }
  }
  return false;
}

inline uint32_t computeTxtAckHash(uint32_t timestampSec,
                                  uint8_t txtTypeAttempt,
                                  const char* text,
                                  const uint8_t senderPub32[32]) {
  crypto::Sha256 sha;
  uint8_t ts[4];
  detail::writeLe32(ts, timestampSec);
  sha.update(ts, 4);
  sha.update(&txtTypeAttempt, 1);
  if (text != nullptr) {
    sha.update(reinterpret_cast<const uint8_t*>(text), std::strlen(text));
  }
  if (senderPub32 != nullptr) {
    sha.update(senderPub32, 32);
  }
  uint8_t dig[32]{};
  sha.finalize(dig);
  return detail::readLe32(dig);
}

// ============================================================
// Frame Parsing
// ============================================================

inline bool parseFrame(const uint8_t* raw, size_t len, FrameView& out) {
  out = FrameView{};
  if (raw == nullptr || len < 2) return false;

  const uint8_t hdr = raw[0];
  out.routeType = static_cast<RouteType>(hdr & 0x03U);
  out.payloadType = static_cast<PayloadType>((hdr >> 2) & 0x0FU);
  out.payloadVersion = static_cast<uint8_t>((hdr >> 6) & 0x03U);

  size_t pos = 1;
  if (out.routeType == RouteType::TransportFlood || out.routeType == RouteType::TransportDirect) {
    if (pos + 4 > len) return false;
    out.hasTransportCodes = true;
    out.transportCode0 = detail::readLe16(raw + pos);
    out.transportCode1 = detail::readLe16(raw + pos + 2);
    pos += 4;
  }

  if (pos >= len) return false;
  const uint8_t pathLenByte = raw[pos++];
  out.hopCount = static_cast<uint8_t>(pathLenByte & 0x3FU);
  out.pathHashSize = static_cast<uint8_t>(((pathLenByte >> 6) & 0x03U) + 1U);
  out.pathByteLen = static_cast<size_t>(out.hopCount) * static_cast<size_t>(out.pathHashSize);

  if (pos + out.pathByteLen > len) return false;
  out.path = raw + pos;
  pos += out.pathByteLen;

  out.payload = raw + pos;
  out.payloadLen = len - pos;
  return true;
}

// ============================================================
// Encoders (GRP_TXT, ADVERT, TXT_MSG, ACK)
// ============================================================

inline size_t encodeGrpTxtPacket(const MeshChannel& ch,
                                 uint32_t timestampSec,
                                 const char* senderName,
                                 const char* text,
                                 uint8_t* outBuf,
                                 size_t outCap) {
  if (ch.pskLen < 16 || text == nullptr || text[0] == '\0' || outBuf == nullptr) return 0;

  uint8_t plain[208]{};
  detail::writeLe32(plain, timestampSec);
  plain[4] = 0x00;  // txt_type = plain (0), attempt = 0
  size_t pos = 5;
  if (senderName != nullptr && senderName[0] != '\0') {
    const int n = snprintf(reinterpret_cast<char*>(plain + pos), sizeof(plain) - pos, "%s: %s",
                           senderName, text);
    if (n <= 0) return 0;
    pos += (static_cast<size_t>(n) < sizeof(plain) - pos) ? static_cast<size_t>(n)
                                                          : (sizeof(plain) - pos - 1U);
  } else {
    const int n = snprintf(reinterpret_cast<char*>(plain + pos), sizeof(plain) - pos, "%s", text);
    if (n <= 0) return 0;
    pos += (static_cast<size_t>(n) < sizeof(plain) - pos) ? static_cast<size_t>(n)
                                                          : (sizeof(plain) - pos - 1U);
  }

  // Header: Flood (0x01) + GrpTxt (0x05) + ver 0
  if (outCap < 5) return 0;
  outBuf[0] = static_cast<uint8_t>((static_cast<uint8_t>(PayloadType::GrpTxt) << 2) |
                                   static_cast<uint8_t>(RouteType::Flood));
  outBuf[1] = 0x00;  // path_len = 0 hops
  outBuf[2] = ch.hashByte;

  const size_t macEncLen =
      detail::encryptThenMac(ch.psk, 16, plain, pos, outBuf + 3, outCap - 3);
  if (macEncLen == 0) return 0;
  return 3 + macEncLen;
}

inline size_t encodeAdvertPacket(const uint8_t edSeed32[32],
                                 const uint8_t edPub32[32],
                                 uint32_t timestampSec,
                                 NodeRole role,
                                 const char* nodeName,
                                 bool hasPos,
                                 int32_t latE7,
                                 int32_t lonE7,
                                 uint8_t* outBuf,
                                 size_t outCap,
                                 bool zeroHop = false) {
  if (edSeed32 == nullptr || edPub32 == nullptr || outBuf == nullptr) return 0;

  uint8_t appData[48]{};
  size_t appLen = 0;
  uint8_t flags = static_cast<uint8_t>(role) & 0x0FU;
  if (hasPos) flags |= 0x10U;
  if (nodeName != nullptr && nodeName[0] != '\0') flags |= 0x80U;
  appData[appLen++] = flags;

  if (hasPos) {
    const int32_t latE6 = latE7 / 10;
    const int32_t lonE6 = lonE7 / 10;
    detail::writeLe32(appData + appLen, static_cast<uint32_t>(latE6));
    appLen += 4;
    detail::writeLe32(appData + appLen, static_cast<uint32_t>(lonE6));
    appLen += 4;
  }
  if (nodeName != nullptr && nodeName[0] != '\0') {
    size_t nlen = std::strlen(nodeName);
    if (nlen > 24) nlen = 24;
    if (appLen + nlen > sizeof(appData)) nlen = sizeof(appData) - appLen;
    std::memcpy(appData + appLen, nodeName, nlen);
    appLen += nlen;
  }

  // Signed message: pub_key[32] || timestamp[4 LE] || app_data[appLen]
  uint8_t signMsg[32 + 4 + 48]{};
  std::memcpy(signMsg, edPub32, 32);
  detail::writeLe32(signMsg + 32, timestampSec);
  std::memcpy(signMsg + 36, appData, appLen);
  const size_t signMsgLen = 36 + appLen;

  uint8_t sig64[64]{};
  crypto::ed25519Sign(edSeed32, edPub32, signMsg, signMsgLen, sig64);

  const size_t totalLen = 2 + 32 + 4 + 64 + appLen;
  if (totalLen > outCap) return 0;

  const RouteType rt = zeroHop ? RouteType::Direct : RouteType::Flood;
  outBuf[0] = static_cast<uint8_t>((static_cast<uint8_t>(PayloadType::Advert) << 2) |
                                   static_cast<uint8_t>(rt));
  outBuf[1] = 0x00;  // path_len = 0
  std::memcpy(outBuf + 2, edPub32, 32);
  detail::writeLe32(outBuf + 34, timestampSec);
  std::memcpy(outBuf + 38, sig64, 64);
  std::memcpy(outBuf + 102, appData, appLen);
  return totalLen;
}

inline size_t encodeTxtMsgPacket(const uint8_t myEdScalar32[32],
                                 const uint8_t myEdPub32[32],
                                 const uint8_t peerEdPub32[32],
                                 uint32_t timestampSec,
                                 uint8_t attempt,
                                 const char* text,
                                 uint8_t* outBuf,
                                 size_t outCap,
                                 uint32_t* outExpectedAck = nullptr) {
  if (myEdScalar32 == nullptr || myEdPub32 == nullptr || peerEdPub32 == nullptr ||
      text == nullptr || text[0] == '\0' || outBuf == nullptr) {
    return 0;
  }

  uint8_t peerXPub[32]{};
  crypto::ed25519PubToX25519(peerXPub, peerEdPub32);
  uint8_t shared[32]{};
  crypto::x25519(shared, myEdScalar32, peerXPub);

  uint8_t plain[208]{};
  detail::writeLe32(plain, timestampSec);
  const uint8_t txtTypeAttempt = static_cast<uint8_t>(attempt & 0x03U);
  plain[4] = txtTypeAttempt;
  size_t tlen = std::strlen(text);
  if (tlen > 175) tlen = 175;
  std::memcpy(plain + 5, text, tlen);
  const size_t plainLen = 5 + tlen;

  if (outExpectedAck != nullptr) {
    *outExpectedAck = computeTxtAckHash(timestampSec, txtTypeAttempt, text, myEdPub32);
  }

  if (outCap < 6) return 0;
  outBuf[0] = static_cast<uint8_t>((static_cast<uint8_t>(PayloadType::TxtMsg) << 2) |
                                   static_cast<uint8_t>(RouteType::Flood));
  outBuf[1] = 0x00;  // path_len = 0
  outBuf[2] = peerEdPub32[0];  // dest_hash
  outBuf[3] = myEdPub32[0];    // src_hash

  const size_t macEncLen =
      detail::encryptThenMac(shared, 32, plain, plainLen, outBuf + 4, outCap - 4);
  if (macEncLen == 0) return 0;
  return 4 + macEncLen;
}

inline size_t encodeAckPacket(uint32_t ackHash, uint8_t* outBuf, size_t outCap) {
  if (outBuf == nullptr || outCap < 6) return 0;
  outBuf[0] = static_cast<uint8_t>((static_cast<uint8_t>(PayloadType::Ack) << 2) |
                                   static_cast<uint8_t>(RouteType::Flood));
  outBuf[1] = 0x00;
  detail::writeLe32(outBuf + 2, ackHash);
  return 6;
}

// Flood-routed GRP_DATA (PayloadType::GrpData = 0x06) opaque binary carrier.
// Standard MeshCore repeaters flood-relay GrpData frames while chat clients ignore them.
inline size_t encodeGrpDataPacket(const uint8_t* payload,
                                  size_t payloadLen,
                                  uint8_t* outBuf,
                                  size_t outCap) {
  if (payload == nullptr || payloadLen == 0 || payloadLen > 160U || outBuf == nullptr ||
      outCap < 2U + payloadLen) {
    return 0;
  }
  outBuf[0] = static_cast<uint8_t>((static_cast<uint8_t>(PayloadType::GrpData) << 2) |
                                   static_cast<uint8_t>(RouteType::Flood));
  outBuf[1] = 0x00;  // path_len = 0
  std::memcpy(outBuf + 2, payload, payloadLen);
  return 2U + payloadLen;
}

// ============================================================
// Decoder (GRP_TXT, ADVERT, TXT_MSG, ACK)
// ============================================================

inline bool decodePacket(const uint8_t* raw,
                         size_t rawLen,
                         const uint8_t* myEdScalar32,
                         const uint8_t* myEdPub32,
                         const MeshPeer* peers,
                         size_t peerCount,
                         const MeshChannel* channels,
                         size_t channelCount,
                         DecodedPacket& out) {
  out = DecodedPacket{};
  if (!parseFrame(raw, rawLen, out.frame)) return false;
  out.payloadType = out.frame.payloadType;

  const uint8_t* pl = out.frame.payload;
  const size_t plLen = out.frame.payloadLen;

  // --- GRP_TXT (Channel Broadcast) ---
  if (out.payloadType == PayloadType::GrpTxt) {
    if (plLen < 1 + kCipherMacSize + kCipherBlockSize) return false;
    const uint8_t chHash = pl[0];
    out.rawChannelHash = chHash;

    bool foundHash = false;
    for (size_t i = 0; i < channelCount; ++i) {
      if (channels[i].protocol != MeshProtocol::MeshCore || channels[i].pskLen < 16) continue;
      if (channels[i].hashByte != chHash) continue;
      foundHash = true;

      uint8_t plain[208]{};
      const size_t ptLen =
          detail::macThenDecrypt(channels[i].psk, 16, pl + 1, plLen - 1, plain, sizeof(plain));
      if (ptLen < 6) continue;

      out.timestampSec = detail::readLe32(plain);
      out.txtTypeAttempt = plain[4];
      char fullText[200]{};
      detail::copyCleanStr(plain + 5, ptLen - 5, fullText, sizeof(fullText));
      if (fullText[0] == '\0') continue;

      // Split "SenderName: message" if colon-space separator present within first 27 chars
      const char* sep = std::strstr(fullText, ": ");
      if (sep != nullptr && (sep - fullText) > 0 && (sep - fullText) < 26) {
        const size_t sLen = static_cast<size_t>(sep - fullText);
        std::memcpy(out.senderName, fullText, sLen);
        out.senderName[sLen] = '\0';
        const char* body = sep + 2;
        detail::copyCleanStr(reinterpret_cast<const uint8_t*>(body), std::strlen(body), out.text,
                             sizeof(out.text));
      } else {
        snprintf(out.senderName, sizeof(out.senderName), "MeshCore");
        detail::copyCleanStr(reinterpret_cast<const uint8_t*>(fullText), std::strlen(fullText),
                             out.text, sizeof(out.text));
      }
      out.matchedChannelId = channels[i].id;
      out.decrypted = true;
      return true;
    }

    if (!foundHash) {
      out.hasUnmatchedChannelHash = true;
    }
    return false;
  }

  // --- ADVERT (Signed Node Announcement) ---
  if (out.payloadType == PayloadType::Advert) {
    if (plLen < 100) return false;  // pub(32) + ts(4) + sig(64)
    const uint8_t* pub = pl;
    const uint32_t ts = detail::readLe32(pl + 32);
    const uint8_t* sig = pl + 36;
    const uint8_t* app = pl + 100;
    const size_t appLen = plLen - 100;
    if (appLen > 120) return false;

    uint8_t signMsg[32 + 4 + 120]{};
    std::memcpy(signMsg, pub, 32);
    detail::writeLe32(signMsg + 32, ts);
    if (appLen > 0) std::memcpy(signMsg + 36, app, appLen);
    if (!crypto::ed25519Verify(pub, signMsg, 36 + appLen, sig)) {
      return false;
    }

    std::memcpy(out.advertPubKey, pub, 32);
    out.senderNodeId = pubKeyToNodeId(pub);
    out.timestampSec = ts;
    out.signatureValid = true;

    if (appLen >= 1) {
      size_t p = 0;
      const uint8_t flags = app[p++];
      out.advertRole = static_cast<NodeRole>(flags & 0x0FU);
      if ((flags & 0x10U) != 0 && p + 8 <= appLen) {
        const int32_t latE6 = static_cast<int32_t>(detail::readLe32(app + p));
        const int32_t lonE6 = static_cast<int32_t>(detail::readLe32(app + p + 4));
        p += 8;
        if (latE6 >= -90000000 && latE6 <= 90000000 && lonE6 >= -180000000 && lonE6 <= 180000000) {
          out.hasPosition = true;
          out.latE7 = latE6 * 10;
          out.lonE7 = lonE6 * 10;
        }
      }
      if ((flags & 0x20U) != 0 && p + 2 <= appLen) p += 2;  // feat1
      if ((flags & 0x40U) != 0 && p + 2 <= appLen) p += 2;  // feat2
      if ((flags & 0x80U) != 0 && p < appLen) {
        detail::copyCleanStr(app + p, appLen - p, out.advertName, sizeof(out.advertName));
      }
    }
    return true;
  }

  // --- TXT_MSG (Direct Encrypted Message) ---
  if (out.payloadType == PayloadType::TxtMsg) {
    if (myEdScalar32 == nullptr || myEdPub32 == nullptr) return false;
    if (plLen < 2 + kCipherMacSize + kCipherBlockSize) return false;
    const uint8_t destHash = pl[0];
    const uint8_t srcHash = pl[1];
    if (destHash != myEdPub32[0]) return false;

    for (size_t i = 0; i < peerCount; ++i) {
      if (peers[i].protocol != MeshProtocol::MeshCore || !peers[i].hasPubKey) continue;
      if (peers[i].pubKey[0] != srcHash) continue;

      uint8_t peerXPub[32]{};
      crypto::ed25519PubToX25519(peerXPub, peers[i].pubKey);
      uint8_t shared[32]{};
      crypto::x25519(shared, myEdScalar32, peerXPub);

      uint8_t plain[208]{};
      const size_t ptLen =
          detail::macThenDecrypt(shared, 32, pl + 2, plLen - 2, plain, sizeof(plain));
      if (ptLen < 6) continue;

      out.timestampSec = detail::readLe32(plain);
      out.txtTypeAttempt = plain[4];
      detail::copyCleanStr(plain + 5, ptLen - 5, out.text, sizeof(out.text));
      if (out.text[0] == '\0') continue;

      out.senderNodeId = peers[i].nodeId;
      snprintf(out.senderName, sizeof(out.senderName), "%s", peers[i].longName);
      out.expectedAckHash =
          computeTxtAckHash(out.timestampSec, out.txtTypeAttempt, out.text, peers[i].pubKey);
      out.decrypted = true;
      return true;
    }
    return false;
  }

  // --- ACK (4-byte Checksum) ---
  if (out.payloadType == PayloadType::Ack) {
    if (plLen < 4) return false;
    out.ackHash = detail::readLe32(pl);
    out.decrypted = true;
    return true;
  }

  return false;
}

// Encodes an official MeshCore Direct TRACE packet (PayloadType::Trace = 0x09, RouteType::Direct = 0x02)
// Wire: [0x26][path_len=0][tag:4B LE][auth:4B LE][flags=0x00][path_hashes:N]
inline size_t encodeTracePacket(uint32_t tag,
                                uint32_t authCode,
                                const uint8_t* pathHashes,
                                size_t hashCount,
                                uint8_t* outBuf,
                                size_t outCap) {
  if (outBuf == nullptr || hashCount > 8U || outCap < 11U + hashCount) return 0;
  outBuf[0] = static_cast<uint8_t>((static_cast<uint8_t>(PayloadType::Trace) << 2) |
                                   static_cast<uint8_t>(RouteType::Direct));
  outBuf[1] = 0x00;  // hop count starts at 0; each matched repeater appends its SNR byte
  detail::writeLe32(outBuf + 2, tag);
  detail::writeLe32(outBuf + 6, authCode);
  outBuf[10] = 0x00;  // flags: 1-byte hashes (bits 0..1 = 0)
  if (hashCount > 0 && pathHashes != nullptr) {
    std::memcpy(outBuf + 11, pathHashes, hashCount);
  }
  return 11U + hashCount;
}

// Decodes a received MeshCore Direct TRACE frame and extracts recorded per-hop SNR (Q4) values
inline bool decodeTracePacket(const uint8_t* raw,
                              size_t rawLen,
                              uint32_t& outTag,
                              uint32_t& outAuth,
                              uint8_t outHashes[8],
                              size_t& outHashCount,
                              int8_t outSnrQ4[8],
                              size_t& outSnrCount) {
  outTag = 0;
  outAuth = 0;
  outHashCount = 0;
  outSnrCount = 0;
  FrameView fv{};
  if (!parseFrame(raw, rawLen, fv)) return false;
  if (fv.payloadType != PayloadType::Trace || fv.payload == nullptr || fv.payloadLen < 9U) {
    return false;
  }
  outTag = detail::readLe32(fv.payload);
  outAuth = detail::readLe32(fv.payload + 4);
  const uint8_t flags = fv.payload[8];
  const size_t entrySize = static_cast<size_t>(1U << (flags & 0x03U));
  const size_t hashBytes = fv.payloadLen - 9U;
  if (entrySize == 1U) {
    outHashCount = (hashBytes > 8U) ? 8U : hashBytes;
    if (outHashCount > 0) std::memcpy(outHashes, fv.payload + 9U, outHashCount);
  }
  if (fv.path != nullptr && fv.pathByteLen > 0) {
    outSnrCount = (fv.pathByteLen > 8U) ? 8U : fv.pathByteLen;
    for (size_t i = 0; i < outSnrCount; ++i) {
      outSnrQ4[i] = static_cast<int8_t>(fv.path[i]);
    }
  }
  return true;
}

}  // namespace lily::core::meshcore
