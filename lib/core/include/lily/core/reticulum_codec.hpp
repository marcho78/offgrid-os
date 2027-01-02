#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include "lily/core/crypto_primitives.hpp"
#include "lily/core/curve25519.hpp"
#include "lily/core/mesh_types.hpp"

// Pure, header-only, zero-heap Reticulum (RNS 1.6.x) + LXMF (1.3.x) wire protocol codec.
// Grounded directly against official markqvist/Reticulum & markqvist/LXMF sources:
//   - Identity: X25519(32B) || Ed25519(32B), truncated SHA-256 identity_hash(16B)
//   - Destination: SHA-256(name_hash(10B) || identity_hash(16B))[:16]
//   - Token: IV(16B) || AES-CBC-PKCS7(plain) || HMAC-SHA256(signingKey, IV||cipher)
//   - Identity.encrypt: ephX25519Pub(32B) || Token(HKDF-SHA256(64B, shared, salt=idHash))
//   - Packets: HEADER_1 (19B) / HEADER_2 (35B), hashable_part = (flags&0x0F)||raw[2 or 18..]
//   - ANNOUNCE: pubKey(64B)||nameHash(10B)||randHash(10B)||[ratchet(32B)]||sig(64B)||[appData]
//   - LXMF: Opportunistic (single-packet SINGLE DATA) & Direct (Link DATA) + Proofs
//   - Reticulum Link Responder: LINKREQUEST -> LRPROOF -> LRRTT -> encrypted Link DATA + PROOF

namespace lily::core::reticulum {

inline constexpr size_t kTruncHashLen = 16;   // TRUNCATED_HASHLENGTH / 8
inline constexpr size_t kFullHashLen = 32;    // SHA-256 digest
inline constexpr size_t kNameHashLen = 10;    // NAME_HASH_LENGTH / 8
inline constexpr size_t kPubKeyLen = 64;      // X25519(32) || Ed25519(32)
inline constexpr size_t kSigLen = 64;         // Ed25519 signature
inline constexpr size_t kRatchetLen = 32;     // X25519 ratchet pubkey
inline constexpr size_t kMtu = 500;           // RNS.Reticulum.MTU
inline constexpr size_t kHeader1Len = 19;     // flags(1) + hops(1) + dest(16) + ctx(1)
inline constexpr size_t kHeader2Len = 35;     // flags(1) + hops(1) + transport(16) + dest(16) + ctx(1)
inline constexpr uint8_t kExtPayloadMarker = 0xC1U;
inline constexpr size_t kExtPayloadLen = 18;  // RNS 1.6.x announce stamp trailer
inline constexpr size_t kDestStampLen = 14;   // RNS 1.6.x destination stamp bytes

// Packet header fields
inline constexpr uint8_t kHeader1 = 0x00U;
inline constexpr uint8_t kHeader2 = 0x01U;

inline constexpr uint8_t kDestSingle = 0x00U;
inline constexpr uint8_t kDestGroup = 0x01U;
inline constexpr uint8_t kDestPlain = 0x02U;
inline constexpr uint8_t kDestLink = 0x03U;

inline constexpr uint8_t kPktData = 0x00U;
inline constexpr uint8_t kPktAnnounce = 0x01U;
inline constexpr uint8_t kPktLinkRequest = 0x02U;
inline constexpr uint8_t kPktProof = 0x03U;

// Packet contexts
inline constexpr uint8_t kCtxNone = 0x00U;
inline constexpr uint8_t kCtxPathResponse = 0x0BU;
inline constexpr uint8_t kCtxKeepalive = 0xFAU;
inline constexpr uint8_t kCtxLinkClose = 0xFCU;
inline constexpr uint8_t kCtxLrRtt = 0xFEU;
inline constexpr uint8_t kCtxLrProof = 0xFFU;

// Link keepalive payloads (RNS/Link.py:913,1253-1255: initiator sends 0xFF, responder echoes 0xFE)
inline constexpr uint8_t kKeepalivePing = 0xFFU;
inline constexpr uint8_t kKeepaliveReply = 0xFEU;

// LXMF 0-round message stamp constants (LXMF/LXStamper.py:16-22, RNS/Stamps.py:22)
inline constexpr size_t kLxmfStampLen = 32;
inline constexpr uint8_t kMaxAutoLxmfStampCost = 16;

// Link constants
inline constexpr size_t kLinkEcPubSize = 64;      // X25519(32) || Ed25519(32)
inline constexpr size_t kLinkMtuSignalling = 3;
inline constexpr uint32_t kLinkMtuMask = 0x1FFFFFU;
inline constexpr uint8_t kLinkModeMask = 0xE0U;
inline constexpr uint8_t kLinkModeAes128Cbc = 0x00U;
inline constexpr uint8_t kLinkModeAes256Cbc = 0x01U;

// Well-known Reticulum hashes:
//   SHA256("lxmf.delivery")[:10] = 6ec60bc318e2c0f0d908
inline constexpr uint8_t kLxmfDeliveryNameHash[kNameHashLen] = {
    0x6e, 0xc6, 0x0b, 0xc3, 0x18, 0xe2, 0xc0, 0xf0, 0xd9, 0x08,
};
//   Destination.hash(None, "rnstransport", "path", "request") = 6b9f66014d9853faab220fba47d02761
inline constexpr uint8_t kPathRequestDestHash[kTruncHashLen] = {
    0x6b, 0x9f, 0x66, 0x01, 0x4d, 0x98, 0x53, 0xfa,
    0xab, 0x22, 0x0f, 0xba, 0x47, 0xd0, 0x27, 0x61,
};
//   Destination.hash(None, "rnstransport", "tunnel", "synthesize") = 91bf0910267b59b0e864e0d4c91602ca
//   Source: https://github.com/markqvist/Reticulum/blob/master/RNS/Transport.py#L502
inline constexpr uint8_t kTunnelSynthesizeDestHash[kTruncHashLen] = {
    0x91, 0xbf, 0x09, 0x10, 0x26, 0x7b, 0x59, 0xb0,
    0xe8, 0x64, 0xe0, 0xd4, 0xc9, 0x16, 0x02, 0xca,
};

struct ReticulumIdentity {
  uint8_t x25519Priv[32]{};
  uint8_t x25519Pub[32]{};
  uint8_t ed25519Seed[32]{};
  uint8_t ed25519Pub[32]{};
  uint8_t identityHash[kTruncHashLen]{};
  uint8_t lxmfDestHash[kTruncHashLen]{};
};

struct PacketView {
  uint8_t flags = 0;
  uint8_t headerType = 0;
  uint8_t contextFlag = 0;
  uint8_t transportType = 0;
  uint8_t destType = 0;
  uint8_t packetType = 0;
  uint8_t hops = 0;
  uint8_t context = 0;
  bool hasTransportId = false;
  uint8_t transportId[kTruncHashLen]{};
  uint8_t destHash[kTruncHashLen]{};
  uint8_t packetHash[kFullHashLen]{};
  const uint8_t* data = nullptr;
  size_t dataLen = 0;
};

struct AnnounceView {
  uint8_t destHash[kTruncHashLen]{};
  uint8_t identityHash[kTruncHashLen]{};
  uint8_t x25519Pub[32]{};
  uint8_t ed25519Pub[32]{};
  uint8_t nameHash[kNameHashLen]{};
  uint8_t randomHash[10]{};
  bool hasRatchet = false;
  uint8_t ratchetPub[kRatchetLen]{};
  uint8_t hops = 0;
  bool isLxmfDelivery = false;
  bool signatureValid = false;
  uint8_t stampCost = 0;
  char displayName[28]{};
};

struct LxmfParsed {
  uint8_t destHash[kTruncHashLen]{};
  uint8_t sourceHash[kTruncHashLen]{};
  uint8_t signature[kSigLen]{};
  uint8_t messageHash[kFullHashLen]{};
  uint32_t timestampSec = 0;
  bool hasStamp = false;
  bool signatureChecked = false;
  bool signatureValid = false;
  char title[32]{};
  char text[180]{};
};

struct LinkRequestView {
  uint8_t linkId[kTruncHashLen]{};
  uint8_t peerX25519Pub[32]{};
  uint8_t peerEd25519Pub[32]{};
  uint32_t mtu = kMtu;
  uint8_t mode = kLinkModeAes256Cbc;
};

inline uint32_t destHashToNodeId(const uint8_t destHash[kTruncHashLen]) {
  return (static_cast<uint32_t>(destHash[0]) << 24) |
         (static_cast<uint32_t>(destHash[1]) << 16) |
         (static_cast<uint32_t>(destHash[2]) << 8) |
         static_cast<uint32_t>(destHash[3]);
}

inline uint8_t packFlags(uint8_t headerType,
                         uint8_t contextFlag,
                         uint8_t transportType,
                         uint8_t destType,
                         uint8_t packetType) {
  return static_cast<uint8_t>(((headerType & 0x01U) << 6) | ((contextFlag & 0x01U) << 5) |
                              ((transportType & 0x01U) << 4) | ((destType & 0x03U) << 2) |
                              (packetType & 0x03U));
}

inline void computeDestinationHash(const uint8_t nameHash[kNameHashLen],
                                   const uint8_t identityHash[kTruncHashLen],
                                   uint8_t out16[kTruncHashLen]) {
  uint8_t mat[kNameHashLen + kTruncHashLen];
  std::memcpy(mat, nameHash, kNameHashLen);
  std::memcpy(mat + kNameHashLen, identityHash, kTruncHashLen);
  uint8_t full[32];
  crypto::sha256(mat, sizeof(mat), full);
  std::memcpy(out16, full, kTruncHashLen);
}

inline void deriveReticulumIdentity(const uint8_t x25519Priv32[32],
                                    const uint8_t ed25519Seed32[32],
                                    ReticulumIdentity& out) {
  std::memcpy(out.x25519Priv, x25519Priv32, 32);
  crypto::x25519Clamp(out.x25519Priv);
  crypto::x25519PublicFromPrivate(out.x25519Pub, out.x25519Priv);

  std::memcpy(out.ed25519Seed, ed25519Seed32, 32);
  crypto::ed25519KeypairFromSeed(out.ed25519Seed, out.ed25519Pub, nullptr);

  uint8_t pub64[kPubKeyLen];
  std::memcpy(pub64, out.x25519Pub, 32);
  std::memcpy(pub64 + 32, out.ed25519Pub, 32);

  uint8_t full[32];
  crypto::sha256(pub64, sizeof(pub64), full);
  std::memcpy(out.identityHash, full, kTruncHashLen);
  computeDestinationHash(kLxmfDeliveryNameHash, out.identityHash, out.lxmfDestHash);
}

// ============================================================================
// Reticulum Token (AES-128/256-CBC + PKCS7 + HMAC-SHA256)
// ============================================================================

inline bool tokenEncrypt(const uint8_t* key,
                         size_t keyLen,
                         const uint8_t iv16[16],
                         const uint8_t* plain,
                         size_t plainLen,
                         uint8_t* out,
                         size_t outCap,
                         size_t& outLen) {
  outLen = 0;
  if (key == nullptr || (keyLen != 32U && keyLen != 64U) || iv16 == nullptr || out == nullptr) {
    return false;
  }
  const size_t half = keyLen / 2U;
  const uint8_t* signKey = key;
  const uint8_t* encKey = key + half;
  const size_t cipherNeed = plainLen + (16U - (plainLen % 16U));
  if (16U + cipherNeed + 32U > outCap) return false;

  std::memcpy(out, iv16, 16);
  size_t cLen = 0;
  if (!crypto::aesCbcPkcs7Encrypt(encKey, half, iv16, plain, plainLen, out + 16, outCap - 48U,
                                  cLen)) {
    return false;
  }
  crypto::hmacSha256(signKey, half, out, 16U + cLen, out + 16U + cLen);
  outLen = 16U + cLen + 32U;
  return true;
}

inline bool tokenDecrypt(const uint8_t* key,
                         size_t keyLen,
                         const uint8_t* token,
                         size_t tokenLen,
                         uint8_t* out,
                         size_t outCap,
                         size_t& outLen) {
  outLen = 0;
  if (key == nullptr || (keyLen != 32U && keyLen != 64U) || token == nullptr || out == nullptr) {
    return false;
  }
  if (tokenLen < 16U + 16U + 32U) return false;
  const size_t cipherLen = tokenLen - 48U;
  if ((cipherLen % 16U) != 0U) return false;

  const size_t half = keyLen / 2U;
  const uint8_t* signKey = key;
  const uint8_t* encKey = key + half;

  uint8_t expectedMac[32];
  crypto::hmacSha256(signKey, half, token, tokenLen - 32U, expectedMac);
  if (!crypto::ctEqual(expectedMac, token + tokenLen - 32U, 32)) {
    return false;
  }
  return crypto::aesCbcPkcs7Decrypt(encKey, half, token, token + 16, cipherLen, out, outCap,
                                    outLen);
}

inline bool identityEncrypt(const uint8_t peerIdentityHash[kTruncHashLen],
                            const uint8_t peerX25519Pub32[32],
                            const uint8_t ephPriv32[32],
                            const uint8_t iv16[16],
                            const uint8_t* plain,
                            size_t plainLen,
                            uint8_t* out,
                            size_t outCap,
                            size_t& outLen) {
  outLen = 0;
  if (outCap < 32U + 64U) return false;
  uint8_t ephPub[32];
  crypto::x25519PublicFromPrivate(ephPub, ephPriv32);
  uint8_t shared[32];
  crypto::x25519(shared, ephPriv32, peerX25519Pub32);

  uint8_t derived[64];
  if (!crypto::hkdfSha256(peerIdentityHash, kTruncHashLen, shared, sizeof(shared), nullptr, 0,
                          derived, sizeof(derived))) {
    return false;
  }
  std::memcpy(out, ephPub, 32);
  size_t tokLen = 0;
  if (!tokenEncrypt(derived, sizeof(derived), iv16, plain, plainLen, out + 32, outCap - 32U,
                    tokLen)) {
    return false;
  }
  outLen = 32U + tokLen;
  return true;
}

inline bool identityDecrypt(const uint8_t myIdentityHash[kTruncHashLen],
                            const uint8_t myX25519Priv32[32],
                            const uint8_t* ciphertext,
                            size_t ciphertextLen,
                            uint8_t* out,
                            size_t outCap,
                            size_t& outLen) {
  outLen = 0;
  if (ciphertext == nullptr || ciphertextLen < 32U + 64U) return false;
  uint8_t shared[32];
  crypto::x25519(shared, myX25519Priv32, ciphertext);
  uint8_t derived[64];
  if (!crypto::hkdfSha256(myIdentityHash, kTruncHashLen, shared, sizeof(shared), nullptr, 0,
                          derived, sizeof(derived))) {
    return false;
  }
  return tokenDecrypt(derived, sizeof(derived), ciphertext + 32, ciphertextLen - 32U, out, outCap,
                      outLen);
}

// ============================================================================
// Reticulum Packet Framing (HEADER_1 & HEADER_2)
// ============================================================================

inline void computePacketHash(const uint8_t* raw, size_t len, uint8_t headerType, uint8_t out32[32]) {
  const uint8_t lowFlags = static_cast<uint8_t>(raw[0] & 0x0FU);
  const size_t bodyOff = (headerType == kHeader2) ? (kTruncHashLen + 2U) : 2U;
  crypto::Sha256 sha;
  sha.update(&lowFlags, 1);
  if (len > bodyOff) {
    sha.update(raw + bodyOff, len - bodyOff);
  }
  sha.finalize(out32);
}

inline bool parsePacket(const uint8_t* raw, size_t len, PacketView& out) {
  out = PacketView{};
  if (raw == nullptr || len < kHeader1Len + 1U || len > kMtu + 16U) return false;

  out.flags = raw[0];
  out.hops = raw[1];
  if (out.hops >= 128U) return false;  // PATHFINDER_M = 128

  out.headerType = static_cast<uint8_t>((out.flags >> 6) & 0x01U);
  out.contextFlag = static_cast<uint8_t>((out.flags >> 5) & 0x01U);
  out.transportType = static_cast<uint8_t>((out.flags >> 4) & 0x01U);
  out.destType = static_cast<uint8_t>((out.flags >> 2) & 0x03U);
  out.packetType = static_cast<uint8_t>(out.flags & 0x03U);

  if (out.headerType == kHeader2) {
    if (len < kHeader2Len + 1U) return false;
    out.hasTransportId = true;
    std::memcpy(out.transportId, raw + 2, kTruncHashLen);
    std::memcpy(out.destHash, raw + 2 + kTruncHashLen, kTruncHashLen);
    out.context = raw[2 + 2 * kTruncHashLen];
    out.data = raw + kHeader2Len;
    out.dataLen = len - kHeader2Len;
  } else {
    out.hasTransportId = false;
    std::memcpy(out.destHash, raw + 2, kTruncHashLen);
    out.context = raw[2 + kTruncHashLen];
    out.data = raw + kHeader1Len;
    out.dataLen = len - kHeader1Len;
  }
  if (out.dataLen == 0U) return false;
  computePacketHash(raw, len, out.headerType, out.packetHash);
  return true;
}

inline size_t buildPacketHeader1(uint8_t flags,
                                 uint8_t hops,
                                 const uint8_t destHash[kTruncHashLen],
                                 uint8_t context,
                                 const uint8_t* payload,
                                 size_t payloadLen,
                                 uint8_t* out,
                                 size_t outCap,
                                 uint8_t outPacketHash32[32] = nullptr) {
  if (destHash == nullptr || payload == nullptr || payloadLen == 0U || out == nullptr) return 0;
  const size_t total = kHeader1Len + payloadLen;
  if (total > outCap || total > kMtu) return 0;
  out[0] = flags;
  out[1] = hops;
  std::memcpy(out + 2, destHash, kTruncHashLen);
  out[kHeader1Len - 1U] = context;
  std::memcpy(out + kHeader1Len, payload, payloadLen);
  if (outPacketHash32 != nullptr) {
    computePacketHash(out, total, kHeader1, outPacketHash32);
  }
  return total;
}

// ============================================================================
// Minimal Strict Msgpack Helpers (for LXMF announce app_data & LXMF messages)
// ============================================================================

namespace mp {

inline bool readBytesOrStr(const uint8_t* buf,
                           size_t len,
                           size_t& pos,
                           const uint8_t*& ptrOut,
                           size_t& sizeOut) {
  ptrOut = nullptr;
  sizeOut = 0;
  if (pos >= len) return false;
  const uint8_t b = buf[pos++];
  if (b == 0xC0U) {  // nil
    return true;
  }
  size_t n = 0;
  if ((b & 0xE0U) == 0xA0U) {  // fixstr
    n = b & 0x1FU;
  } else if (b == 0xC4U || b == 0xD9U) {  // bin8 / str8
    if (pos >= len) return false;
    n = buf[pos++];
  } else if (b == 0xC5U || b == 0xDAU) {  // bin16 / str16
    if (pos + 2U > len) return false;
    n = (static_cast<size_t>(buf[pos]) << 8) | buf[pos + 1U];
    pos += 2U;
  } else {
    return false;
  }
  if (pos + n > len) return false;
  ptrOut = buf + pos;
  sizeOut = n;
  pos += n;
  return true;
}

inline bool readTimestampSec(const uint8_t* buf, size_t len, size_t& pos, uint32_t& secOut) {
  secOut = 0;
  if (pos >= len) return false;
  const uint8_t b = buf[pos++];
  if (b == 0xCBU) {  // float64 big-endian
    if (pos + 8U > len) return false;
    uint64_t bits = 0;
    for (int i = 0; i < 8; ++i) bits = (bits << 8) | buf[pos++];
    double d = 0.0;
    std::memcpy(&d, &bits, sizeof(d));
    if (d > 0.0 && d < 4294967295.0) secOut = static_cast<uint32_t>(d);
    return true;
  }
  if (b == 0xCAU) {  // float32 big-endian
    if (pos + 4U > len) return false;
    uint32_t bits = 0;
    for (int i = 0; i < 4; ++i) bits = (bits << 8) | buf[pos++];
    float f = 0.0f;
    std::memcpy(&f, &bits, sizeof(f));
    if (f > 0.0f && f < 4294967295.0f) secOut = static_cast<uint32_t>(f);
    return true;
  }
  if (b <= 0x7FU) {
    secOut = b;
    return true;
  }
  if (b == 0xCCU && pos + 1U <= len) {
    secOut = buf[pos++];
    return true;
  }
  if (b == 0xCDU && pos + 2U <= len) {
    secOut = (static_cast<uint32_t>(buf[pos]) << 8) | buf[pos + 1U];
    pos += 2U;
    return true;
  }
  if ((b == 0xCEU || b == 0xD2U) && pos + 4U <= len) {
    secOut = (static_cast<uint32_t>(buf[pos]) << 24) | (static_cast<uint32_t>(buf[pos + 1U]) << 16) |
             (static_cast<uint32_t>(buf[pos + 2U]) << 8) | buf[pos + 3U];
    pos += 4U;
    return true;
  }
  if ((b == 0xCFU || b == 0xD3U) && pos + 8U <= len) {
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) v = (v << 8) | buf[pos++];
    secOut = static_cast<uint32_t>(v & 0xFFFFFFFFULL);
    return true;
  }
  return false;
}

// Skips one arbitrary msgpack value (bounded depth for embedded stack safety).
inline bool skipValue(const uint8_t* buf, size_t len, size_t& pos, uint8_t depth = 0) {
  if (pos >= len || depth > 8U) return false;
  const uint8_t b = buf[pos++];
  if (b <= 0x7FU || b >= 0xE0U) return true;            // fixint
  if (b == 0xC0U || b == 0xC2U || b == 0xC3U) return true;  // nil / bool
  if ((b & 0xE0U) == 0xA0U) {                            // fixstr
    const size_t n = b & 0x1FU;
    if (pos + n > len) return false;
    pos += n;
    return true;
  }
  if ((b & 0xF0U) == 0x90U) {  // fixarray
    const size_t cnt = b & 0x0FU;
    for (size_t i = 0; i < cnt; ++i) {
      if (!skipValue(buf, len, pos, static_cast<uint8_t>(depth + 1U))) return false;
    }
    return true;
  }
  if ((b & 0xF0U) == 0x80U) {  // fixmap
    const size_t cnt = b & 0x0FU;
    for (size_t i = 0; i < cnt * 2U; ++i) {
      if (!skipValue(buf, len, pos, static_cast<uint8_t>(depth + 1U))) return false;
    }
    return true;
  }
  switch (b) {
    case 0xCCU:
    case 0xD0U:
      if (pos + 1U > len) return false;
      pos += 1U;
      return true;
    case 0xCDU:
    case 0xD1U:
      if (pos + 2U > len) return false;
      pos += 2U;
      return true;
    case 0xCAU:
    case 0xCEU:
    case 0xD2U:
      if (pos + 4U > len) return false;
      pos += 4U;
      return true;
    case 0xCBU:
    case 0xCFU:
    case 0xD3U:
      if (pos + 8U > len) return false;
      pos += 8U;
      return true;
    case 0xC4U:
    case 0xD9U: {
      if (pos + 1U > len) return false;
      const size_t n = buf[pos++];
      if (pos + n > len) return false;
      pos += n;
      return true;
    }
    case 0xC5U:
    case 0xDAU: {
      if (pos + 2U > len) return false;
      const size_t n = (static_cast<size_t>(buf[pos]) << 8) | buf[pos + 1U];
      pos += 2U;
      if (pos + n > len) return false;
      pos += n;
      return true;
    }
    case 0xDCU: {
      if (pos + 2U > len) return false;
      const size_t cnt = (static_cast<size_t>(buf[pos]) << 8) | buf[pos + 1U];
      pos += 2U;
      for (size_t i = 0; i < cnt; ++i) {
        if (!skipValue(buf, len, pos, static_cast<uint8_t>(depth + 1U))) return false;
      }
      return true;
    }
    case 0xDEU: {
      if (pos + 2U > len) return false;
      const size_t cnt = (static_cast<size_t>(buf[pos]) << 8) | buf[pos + 1U];
      pos += 2U;
      for (size_t i = 0; i < cnt * 2U; ++i) {
        if (!skipValue(buf, len, pos, static_cast<uint8_t>(depth + 1U))) return false;
      }
      return true;
    }
    default:
      return false;
  }
}

inline size_t writeBin(const uint8_t* data, size_t len, uint8_t* out, size_t outCap) {
  if (out == nullptr || (len > 0U && data == nullptr)) return 0;
  if (len <= 255U) {
    if (outCap < 2U || len > outCap - 2U) return 0;
    out[0] = 0xC4U;
    out[1] = static_cast<uint8_t>(len);
    if (len > 0U) std::memcpy(out + 2, data, len);
    return 2U + len;
  }
  if (len > 0xFFFFU || outCap < 3U || len > outCap - 3U) return 0;
  out[0] = 0xC5U;
  out[1] = static_cast<uint8_t>((len >> 8) & 0xFFU);
  out[2] = static_cast<uint8_t>(len & 0xFFU);
  std::memcpy(out + 3, data, len);
  return 3U + len;
}

inline size_t writeFloat64Be(double val, uint8_t* out, size_t outCap) {
  if (outCap < 9U) return 0;
  uint64_t bits = 0;
  std::memcpy(&bits, &val, sizeof(bits));
  out[0] = 0xCBU;
  for (int i = 0; i < 8; ++i) {
    out[1 + i] = static_cast<uint8_t>((bits >> (56 - i * 8)) & 0xFFU);
  }
  return 9U;
}

inline void extractLxmfAppData(const uint8_t* appData,
                               size_t appDataLen,
                               char outName[28],
                               uint8_t& outStampCost) {
  outName[0] = '\0';
  outStampCost = 0U;
  if (appData == nullptr || appDataLen == 0U) return;

  // LXMF 0.5.0+ msgpack array format: [display_name_bytes_or_nil, stamp_cost_or_nil, ...]
  if ((appData[0] >= 0x90U && appData[0] <= 0x9FU) || appData[0] == 0xDCU) {
    size_t pos = 0;
    size_t cnt = 0;
    if (appData[0] == 0xDCU) {
      if (appDataLen < 3U) return;
      cnt = (static_cast<size_t>(appData[1]) << 8) | appData[2];
      pos = 3U;
    } else {
      cnt = appData[0] & 0x0FU;
      pos = 1U;
    }
    if (cnt < 1U || pos >= appDataLen) return;
    if (appData[pos] == 0xC0U) {
      ++pos;  // display_name is nil
    } else {
      const uint8_t* namePtr = nullptr;
      size_t nameLen = 0;
      if (!readBytesOrStr(appData, appDataLen, pos, namePtr, nameLen)) return;
      if (namePtr != nullptr && nameLen > 0U) {
        char tmp[32]{};
        const size_t cp = (nameLen < sizeof(tmp) - 1U) ? nameLen : (sizeof(tmp) - 1U);
        std::memcpy(tmp, namePtr, cp);
        tmp[cp] = '\0';
        sanitizeUtf8Copy(tmp, outName, 28);
      }
    }
    if (cnt >= 2U && pos < appDataLen) {
      const uint8_t b = appData[pos];
      if (b <= 0x7FU) {
        outStampCost = (b > 64U) ? 64U : b;
      } else if (b == 0xCCU && pos + 1U < appDataLen) {
        const uint8_t v = appData[pos + 1U];
        outStampCost = (v > 64U) ? 64U : v;
      }
    }
    return;
  }

  // Legacy raw UTF-8 display name (strip RNS 1.6.x extended stamp trailer if present)
  size_t rawLen = appDataLen;
  if (rawLen >= kExtPayloadLen && appData[rawLen - kExtPayloadLen] == kExtPayloadMarker) {
    rawLen -= kExtPayloadLen;
  }
  if (rawLen == 0U) return;
  char tmp[32]{};
  const size_t cp = (rawLen < sizeof(tmp) - 1U) ? rawLen : (sizeof(tmp) - 1U);
  std::memcpy(tmp, appData, cp);
  tmp[cp] = '\0';
  sanitizeUtf8Copy(tmp, outName, 28);
}

inline void extractLxmfDisplayName(const uint8_t* appData,
                                   size_t appDataLen,
                                   char out[28]) {
  uint8_t unusedCost = 0U;
  extractLxmfAppData(appData, appDataLen, out, unusedCost);
}

}  // namespace mp

// ============================================================================
// RNS 1.6.x Destination Announce Stamp (SHA-256(destHash||pubKey||nameHash||stamp14) <= target)
// ============================================================================

inline void buildDestStampMaterial(const ReticulumIdentity& id, uint8_t material90[90]) {
  std::memcpy(material90, id.lxmfDestHash, kTruncHashLen);
  std::memcpy(material90 + kTruncHashLen, id.x25519Pub, 32);
  std::memcpy(material90 + kTruncHashLen + 32U, id.ed25519Pub, 32);
  std::memcpy(material90 + kTruncHashLen + 64U, kLxmfDeliveryNameHash, kNameHashLen);
}

// Target for RNS 1.6.2 DESTINATION_COST = 23.5:
//   0x0000016a09e66780... (23.5+ leading zero bits)
inline bool hashMeetsDestStamp23_5(const uint8_t hash32[32]) {
  if (hash32[0] != 0x00U || hash32[1] != 0x00U) return false;
  if (hash32[2] == 0x00U) return true;
  if (hash32[2] == 0x01U && hash32[3] < 0x6AU) return true;
  return false;
}

inline bool verifyDestStamp(const ReticulumIdentity& id, const uint8_t stamp14[kDestStampLen]) {
  uint8_t material[90];
  buildDestStampMaterial(id, material);
  crypto::Sha256 ctx;
  ctx.update(material, sizeof(material));
  ctx.update(stamp14, kDestStampLen);
  uint8_t hash[32];
  ctx.finalize(hash);
  return hashMeetsDestStamp23_5(hash);
}

// ============================================================================
// Reticulum ANNOUNCE Encode & Validate
// ============================================================================

inline size_t buildLxmfAnnounce(const ReticulumIdentity& id,
                                const char* displayName,
                                const uint8_t random5[5],
                                uint64_t epochSec,
                                uint8_t* out,
                                size_t outCap,
                                bool pathResponse = false,
                                uint8_t outPacketHash32[32] = nullptr,
                                const uint8_t* destStamp14 = nullptr) {
  if (random5 == nullptr || out == nullptr) return 0;

  // Encode LXMF 0.5+ app_data = msgpack([bytes(displayName), nil]) [+ optional 18B RNS 1.6.x stamp]
  uint8_t appData[68]{};
  size_t appDataLen = 0;
  if (displayName != nullptr && displayName[0] != '\0') {
    char clean[28]{};
    const size_t nLen = sanitizeUtf8Copy(displayName, clean, sizeof(clean));
    if (nLen > 0U) {
      appData[0] = 0x92U;  // fixarray(2)
      const size_t bn = mp::writeBin(reinterpret_cast<const uint8_t*>(clean), nLen, appData + 1,
                                     sizeof(appData) - 2U - kExtPayloadLen);
      if (bn > 0U) {
        appData[1U + bn] = 0xC0U;  // nil (stamp_cost = None)
        appDataLen = 2U + bn;
      }
    }
  }
  if (destStamp14 != nullptr && appDataLen + kExtPayloadLen <= sizeof(appData)) {
    appData[appDataLen++] = kExtPayloadMarker;  // 0xC1
    appData[appDataLen++] = 0x00U;              // ext_flags
    std::memcpy(appData + appDataLen, destStamp14, kDestStampLen);
    appDataLen += kDestStampLen;
    appData[appDataLen++] = 0x00U;  // lr_cost frac (0)
    appData[appDataLen++] = 0x00U;  // lr_cost int  (0)
  }

  uint8_t randomHash[10];
  std::memcpy(randomHash, random5, 5);
  randomHash[5] = static_cast<uint8_t>((epochSec >> 32) & 0xFFU);
  randomHash[6] = static_cast<uint8_t>((epochSec >> 24) & 0xFFU);
  randomHash[7] = static_cast<uint8_t>((epochSec >> 16) & 0xFFU);
  randomHash[8] = static_cast<uint8_t>((epochSec >> 8) & 0xFFU);
  randomHash[9] = static_cast<uint8_t>(epochSec & 0xFFU);

  // signed_data = dest_hash(16) || pub_key(64) || name_hash(10) || random_hash(10) || app_data
  uint8_t signedBuf[kTruncHashLen + kPubKeyLen + kNameHashLen + 10U + sizeof(appData)];
  size_t sPos = 0;
  std::memcpy(signedBuf + sPos, id.lxmfDestHash, kTruncHashLen);
  sPos += kTruncHashLen;
  std::memcpy(signedBuf + sPos, id.x25519Pub, 32);
  sPos += 32;
  std::memcpy(signedBuf + sPos, id.ed25519Pub, 32);
  sPos += 32;
  std::memcpy(signedBuf + sPos, kLxmfDeliveryNameHash, kNameHashLen);
  sPos += kNameHashLen;
  std::memcpy(signedBuf + sPos, randomHash, 10);
  sPos += 10;
  if (appDataLen > 0U) {
    std::memcpy(signedBuf + sPos, appData, appDataLen);
    sPos += appDataLen;
  }

  uint8_t sig[kSigLen];
  crypto::ed25519Sign(id.ed25519Seed, id.ed25519Pub, signedBuf, sPos, sig);

  // announce_data = pub_key(64) || name_hash(10) || random_hash(10) || sig(64) || app_data
  uint8_t payload[kPubKeyLen + kNameHashLen + 10U + kSigLen + sizeof(appData)];
  size_t pPos = 0;
  std::memcpy(payload + pPos, id.x25519Pub, 32);
  pPos += 32;
  std::memcpy(payload + pPos, id.ed25519Pub, 32);
  pPos += 32;
  std::memcpy(payload + pPos, kLxmfDeliveryNameHash, kNameHashLen);
  pPos += kNameHashLen;
  std::memcpy(payload + pPos, randomHash, 10);
  pPos += 10;
  std::memcpy(payload + pPos, sig, kSigLen);
  pPos += kSigLen;
  if (appDataLen > 0U) {
    std::memcpy(payload + pPos, appData, appDataLen);
    pPos += appDataLen;
  }

  const uint8_t flags = packFlags(kHeader1, 0U, 0U, kDestSingle, kPktAnnounce);
  const uint8_t ctx = pathResponse ? kCtxPathResponse : kCtxNone;
  return buildPacketHeader1(flags, 0U, id.lxmfDestHash, ctx, payload, pPos, out, outCap,
                            outPacketHash32);
}

inline bool parseAndVerifyAnnounce(const PacketView& pkt, AnnounceView& out) {
  out = AnnounceView{};
  if (pkt.packetType != kPktAnnounce || pkt.data == nullptr) return false;
  const bool hasRatchet = (pkt.contextFlag != 0U);
  const size_t ratchetBytes = hasRatchet ? kRatchetLen : 0U;
  const size_t minLen = kPubKeyLen + kNameHashLen + 10U + ratchetBytes + kSigLen;
  if (pkt.dataLen < minLen) return false;

  const uint8_t* pubKey = pkt.data;
  const uint8_t* nameHash = pkt.data + kPubKeyLen;
  const uint8_t* randomHash = nameHash + kNameHashLen;
  const uint8_t* ratchetPtr = randomHash + 10U;
  const uint8_t* sigPtr = ratchetPtr + ratchetBytes;
  const uint8_t* appDataPtr = sigPtr + kSigLen;
  const size_t appDataLen = pkt.dataLen - minLen;

  // Verify destination hash == SHA256(name_hash || SHA256(pubKey)[:16])[:16]
  uint8_t idFull[32];
  crypto::sha256(pubKey, kPubKeyLen, idFull);
  uint8_t expectedDest[kTruncHashLen];
  computeDestinationHash(nameHash, idFull, expectedDest);
  if (!crypto::ctEqual(expectedDest, pkt.destHash, kTruncHashLen)) return false;

  // Reconstruct signed_data = dest_hash || pubKey || nameHash || randomHash || [ratchet] || [appData]
  uint8_t signedBuf[kMtu + kTruncHashLen];
  const size_t signedLen = kTruncHashLen + kPubKeyLen + kNameHashLen + 10U + ratchetBytes + appDataLen;
  if (signedLen > sizeof(signedBuf)) return false;

  size_t sPos = 0;
  std::memcpy(signedBuf + sPos, pkt.destHash, kTruncHashLen);
  sPos += kTruncHashLen;
  std::memcpy(signedBuf + sPos, pubKey, kPubKeyLen);
  sPos += kPubKeyLen;
  std::memcpy(signedBuf + sPos, nameHash, kNameHashLen);
  sPos += kNameHashLen;
  std::memcpy(signedBuf + sPos, randomHash, 10U);
  sPos += 10U;
  if (hasRatchet) {
    std::memcpy(signedBuf + sPos, ratchetPtr, kRatchetLen);
    sPos += kRatchetLen;
  }
  if (appDataLen > 0U) {
    std::memcpy(signedBuf + sPos, appDataPtr, appDataLen);
    sPos += appDataLen;
  }

  if (!crypto::ed25519Verify(pubKey + 32, signedBuf, sPos, sigPtr)) {
    return false;
  }

  std::memcpy(out.destHash, pkt.destHash, kTruncHashLen);
  std::memcpy(out.identityHash, idFull, kTruncHashLen);
  std::memcpy(out.x25519Pub, pubKey, 32);
  std::memcpy(out.ed25519Pub, pubKey + 32, 32);
  std::memcpy(out.nameHash, nameHash, kNameHashLen);
  std::memcpy(out.randomHash, randomHash, 10U);
  out.hasRatchet = hasRatchet;
  if (hasRatchet) std::memcpy(out.ratchetPub, ratchetPtr, kRatchetLen);
  out.hops = pkt.hops;
  out.isLxmfDelivery = crypto::ctEqual(nameHash, kLxmfDeliveryNameHash, kNameHashLen);
  out.signatureValid = true;
  if (out.isLxmfDelivery && appDataLen > 0U) {
    mp::extractLxmfAppData(appDataPtr, appDataLen, out.displayName, out.stampCost);
  }
  return true;
}

// ============================================================================
// LXMF 0-Round Message Stamp (LXMF/LXStamper.py:16-28 + RNS/Stamps.py:937-950)
// For integer cost C, target_from_fp(C*256) = 1 << (256 - C), so >= C leading
// zero bits in SHA-256(message_id || stamp32) is guaranteed valid.
// ============================================================================

inline bool hashMeetsLeadingZeroBits(const uint8_t hash32[32], uint8_t minBits) {
  if (minBits == 0U) return true;
  const size_t fullBytes = minBits / 8U;
  const uint8_t remBits = static_cast<uint8_t>(minBits % 8U);
  for (size_t i = 0; i < fullBytes; ++i) {
    if (hash32[i] != 0U) return false;
  }
  if (remBits > 0U) {
    if ((hash32[fullBytes] >> (8U - remBits)) != 0U) return false;
  }
  return true;
}

inline bool verifyLxmfStamp0Round(const uint8_t msgHash32[32],
                                  const uint8_t stamp32[kLxmfStampLen],
                                  uint8_t targetCost) {
  if (msgHash32 == nullptr || stamp32 == nullptr) return false;
  if (targetCost == 0U) return true;
  crypto::Sha256 ctx;
  ctx.update(msgHash32, 32U);
  ctx.update(stamp32, kLxmfStampLen);
  uint8_t digest[32];
  ctx.finalize(digest);
  return hashMeetsLeadingZeroBits(digest, targetCost);
}

inline bool mineLxmfStamp0Round(const uint8_t msgHash32[32],
                                uint8_t targetCost,
                                const uint8_t seed16[16],
                                uint8_t outStamp32[kLxmfStampLen],
                                uint32_t maxIters = 250000U) {
  if (msgHash32 == nullptr || outStamp32 == nullptr || targetCost == 0U ||
      targetCost > kMaxAutoLxmfStampCost) {
    return false;
  }
  crypto::Sha256 base;
  base.update(msgHash32, 32U);
  uint8_t cand[kLxmfStampLen]{};
  if (seed16 != nullptr) {
    std::memcpy(cand + 16U, seed16, 16U);
  }
  for (uint32_t ctr = 0; ctr < maxIters; ++ctr) {
    cand[0] = static_cast<uint8_t>(ctr & 0xFFU);
    cand[1] = static_cast<uint8_t>((ctr >> 8) & 0xFFU);
    cand[2] = static_cast<uint8_t>((ctr >> 16) & 0xFFU);
    cand[3] = static_cast<uint8_t>((ctr >> 24) & 0xFFU);
    crypto::Sha256 ctx = base;
    ctx.update(cand, sizeof(cand));
    uint8_t digest[32];
    ctx.finalize(digest);
    if (hashMeetsLeadingZeroBits(digest, targetCost)) {
      std::memcpy(outStamp32, cand, sizeof(cand));
      return true;
    }
  }
  return false;
}

// ============================================================================
// LXMF Message Encode (Opportunistic) & Decode (Opportunistic or Direct Link)
// ============================================================================

inline size_t buildLxmfOpportunisticPacket(const ReticulumIdentity& myId,
                                           const uint8_t peerDestHash[kTruncHashLen],
                                           const uint8_t peerIdHash[kTruncHashLen],
                                           const uint8_t peerEncryptPub32[32],
                                           uint32_t timestampSec,
                                           const char* title,
                                           const char* text,
                                           const uint8_t ephPriv32[32],
                                           const uint8_t iv16[16],
                                           uint8_t* out,
                                           size_t outCap,
                                           uint8_t outPacketHash32[32] = nullptr,
                                           uint8_t targetStampCost = 0U) {
  if (peerDestHash == nullptr || peerIdHash == nullptr || peerEncryptPub32 == nullptr ||
      text == nullptr || ephPriv32 == nullptr || iv16 == nullptr || out == nullptr) {
    return 0;
  }

  char cleanTitle[32]{};
  const size_t titleLen = (title != nullptr) ? sanitizeUtf8Copy(title, cleanTitle, sizeof(cleanTitle)) : 0U;
  char cleanText[180]{};
  const size_t textLen = sanitizeUtf8Copy(text, cleanText, sizeof(cleanText));
  if (textLen == 0U) return 0;

  // 1. Pack msgpack payload: [float64(timestampSec), bin(title), bin(text), {}]
  //    (+ optional 34B bin8(32) LXMF 0-round stamp if peer requires stamp_cost)
  uint8_t mpPayload[296]{};
  size_t mpLen = 0;
  mpPayload[mpLen++] = 0x94U;  // fixarray(4)
  const size_t tn = mp::writeFloat64Be(static_cast<double>(timestampSec), mpPayload + mpLen,
                                       sizeof(mpPayload) - mpLen);
  if (tn == 0U) return 0;
  mpLen += tn;
  const size_t tln = mp::writeBin(reinterpret_cast<const uint8_t*>(cleanTitle), titleLen,
                                  mpPayload + mpLen, sizeof(mpPayload) - mpLen);
  if (tln == 0U) return 0;
  mpLen += tln;
  const size_t txn = mp::writeBin(reinterpret_cast<const uint8_t*>(cleanText), textLen,
                                  mpPayload + mpLen, sizeof(mpPayload) - mpLen);
  if (txn == 0U) return 0;
  mpLen += txn;
  if (mpLen >= sizeof(mpPayload)) return 0;
  mpPayload[mpLen++] = 0x80U;  // fixmap(0) = {}

  // 2. hashed_part = dest_hash(16) || source_hash(16) || packed_payload(4 elements)
  uint8_t hashedBuf[2 * kTruncHashLen + sizeof(mpPayload)];
  std::memcpy(hashedBuf, peerDestHash, kTruncHashLen);
  std::memcpy(hashedBuf + kTruncHashLen, myId.lxmfDestHash, kTruncHashLen);
  std::memcpy(hashedBuf + 2 * kTruncHashLen, mpPayload, mpLen);
  const size_t hashedLen = 2 * kTruncHashLen + mpLen;

  uint8_t msgHash[32];
  crypto::sha256(hashedBuf, hashedLen, msgHash);

  // 3. signed_part = hashed_part || msg_hash(32) (always signed over 4-element payload)
  uint8_t signedBuf[sizeof(hashedBuf) + 32U];
  std::memcpy(signedBuf, hashedBuf, hashedLen);
  std::memcpy(signedBuf + hashedLen, msgHash, 32);

  uint8_t sig[kSigLen];
  crypto::ed25519Sign(myId.ed25519Seed, myId.ed25519Pub, signedBuf, hashedLen + 32U, sig);

  // 3b. Optional LXMF 0-round stamp (LXMF/LXMessage.py:385-388) if peer requested stamp_cost
  //     and plaintext still fits comfortably inside 500B MTU even after HEADER_2 wrapping.
  if (targetStampCost > 0U && targetStampCost <= kMaxAutoLxmfStampCost &&
      (kTruncHashLen + kSigLen + mpLen + 2U + kLxmfStampLen) <= 350U) {
    uint8_t stamp32[kLxmfStampLen]{};
    if (mineLxmfStamp0Round(msgHash, targetStampCost, iv16, stamp32)) {
      const size_t sn = mp::writeBin(stamp32, sizeof(stamp32), mpPayload + mpLen,
                                     sizeof(mpPayload) - mpLen);
      if (sn > 0U) {
        mpPayload[0] = 0x95U;  // fixarray(5)
        mpLen += sn;
      }
    }
  }

  // 4. Opportunistic packet plaintext omits leading destination_hash(16):
  //    source_hash(16) || sig(64) || packed_payload
  uint8_t plain[kTruncHashLen + kSigLen + sizeof(mpPayload)];
  std::memcpy(plain, myId.lxmfDestHash, kTruncHashLen);
  std::memcpy(plain + kTruncHashLen, sig, kSigLen);
  std::memcpy(plain + kTruncHashLen + kSigLen, mpPayload, mpLen);
  const size_t plainLen = kTruncHashLen + kSigLen + mpLen;

  // 5. Encrypt for peer's Identity (or ratchet) using ephemeral X25519 + HKDF + AES-256-CBC Token
  uint8_t cipher[kMtu];
  size_t cipherLen = 0;
  if (!identityEncrypt(peerIdHash, peerEncryptPub32, ephPriv32, iv16, plain, plainLen, cipher,
                       sizeof(cipher), cipherLen)) {
    return 0;
  }

  // 6. Wrap in HEADER_1 DATA packet addressed to peer's lxmf.delivery destination hash
  const uint8_t flags = packFlags(kHeader1, 0U, 0U, kDestSingle, kPktData);
  return buildPacketHeader1(flags, 0U, peerDestHash, kCtxNone, cipher, cipherLen, out, outCap,
                            outPacketHash32);
}

inline bool parseLxmfPlaintext(const uint8_t expectedDestHash[kTruncHashLen],
                               const uint8_t* data,
                               size_t len,
                               bool hasLeadingDestHash,
                               const uint8_t* knownSenderEd25519Pub32,
                               LxmfParsed& out) {
  out = LxmfParsed{};
  if (expectedDestHash == nullptr || data == nullptr) return false;
  const size_t hdrLen = (hasLeadingDestHash ? 2 * kTruncHashLen : kTruncHashLen) + kSigLen;
  if (len <= hdrLen) return false;

  size_t off = 0;
  if (hasLeadingDestHash) {
    std::memcpy(out.destHash, data, kTruncHashLen);
    off += kTruncHashLen;
  } else {
    std::memcpy(out.destHash, expectedDestHash, kTruncHashLen);
  }
  std::memcpy(out.sourceHash, data + off, kTruncHashLen);
  off += kTruncHashLen;
  std::memcpy(out.signature, data + off, kSigLen);
  off += kSigLen;

  const uint8_t* mpBuf = data + off;
  const size_t mpLen = len - off;
  if (mpLen < 5U) return false;

  // Must be msgpack fixarray(4) or fixarray(5) (4 elements + optional stamp)
  const uint8_t arrHdr = mpBuf[0];
  if (arrHdr != 0x94U && arrHdr != 0x95U) return false;
  const bool hasStamp = (arrHdr == 0x95U);
  out.hasStamp = hasStamp;

  size_t pos = 1U;
  if (!mp::readTimestampSec(mpBuf, mpLen, pos, out.timestampSec)) return false;

  const uint8_t* titlePtr = nullptr;
  size_t titleLen = 0;
  if (!mp::readBytesOrStr(mpBuf, mpLen, pos, titlePtr, titleLen)) return false;

  const uint8_t* textPtr = nullptr;
  size_t textLen = 0;
  if (!mp::readBytesOrStr(mpBuf, mpLen, pos, textPtr, textLen)) return false;

  // Skip element 3 (fields map) to find exact byte end of the 4-element canonical payload!
  if (!mp::skipValue(mpBuf, mpLen, pos)) return false;
  const size_t canonPayloadLen = pos;  // Includes arrHdr(1B) + elements 0..3

  if (titlePtr != nullptr && titleLen > 0U) {
    char tmp[36]{};
    const size_t cp = (titleLen < sizeof(tmp) - 1U) ? titleLen : (sizeof(tmp) - 1U);
    std::memcpy(tmp, titlePtr, cp);
    tmp[cp] = '\0';
    sanitizeUtf8Copy(tmp, out.title, sizeof(out.title));
  }
  if (textPtr != nullptr && textLen > 0U) {
    char tmp[220]{};
    const size_t cp = (textLen < sizeof(tmp) - 1U) ? textLen : (sizeof(tmp) - 1U);
    std::memcpy(tmp, textPtr, cp);
    tmp[cp] = '\0';
    sanitizeUtf8Copy(tmp, out.text, sizeof(out.text));
  }

  // Recompute canonical 4-element hashed_part (rewriting 0x95 -> 0x94 if stamp was attached)
  if (2 * kTruncHashLen + canonPayloadLen + 32U > 560U) return false;
  uint8_t signedBuf[560];
  std::memcpy(signedBuf, out.destHash, kTruncHashLen);
  std::memcpy(signedBuf + kTruncHashLen, out.sourceHash, kTruncHashLen);
  signedBuf[2 * kTruncHashLen] = 0x94U;  // Canonical 4-element fixarray header
  std::memcpy(signedBuf + 2 * kTruncHashLen + 1U, mpBuf + 1U, canonPayloadLen - 1U);
  const size_t hashedLen = 2 * kTruncHashLen + canonPayloadLen;

  crypto::sha256(signedBuf, hashedLen, out.messageHash);
  std::memcpy(signedBuf + hashedLen, out.messageHash, 32);

  if (knownSenderEd25519Pub32 != nullptr) {
    out.signatureChecked = true;
    out.signatureValid =
        crypto::ed25519Verify(knownSenderEd25519Pub32, signedBuf, hashedLen + 32U, out.signature);
  }
  return true;
}

// ============================================================================
// Reticulum Delivery Proofs (Implicit 64B & Explicit 96B)
// ============================================================================

inline size_t buildSinglePacketProof(const ReticulumIdentity& myId,
                                     const uint8_t origPacketHash[kFullHashLen],
                                     uint8_t* out,
                                     size_t outCap,
                                     bool implicitProof = true) {
  if (origPacketHash == nullptr || out == nullptr) return 0;
  uint8_t sig[kSigLen];
  crypto::ed25519Sign(myId.ed25519Seed, myId.ed25519Pub, origPacketHash, kFullHashLen, sig);

  uint8_t proofData[kFullHashLen + kSigLen];
  size_t proofLen = 0;
  if (implicitProof) {
    std::memcpy(proofData, sig, kSigLen);
    proofLen = kSigLen;
  } else {
    std::memcpy(proofData, origPacketHash, kFullHashLen);
    std::memcpy(proofData + kFullHashLen, sig, kSigLen);
    proofLen = kFullHashLen + kSigLen;
  }
  const uint8_t flags = packFlags(kHeader1, 0U, 0U, kDestSingle, kPktProof);
  return buildPacketHeader1(flags, 0U, origPacketHash, kCtxNone, proofData, proofLen, out, outCap);
}

inline bool verifyPacketProof(const uint8_t peerEd25519Pub32[32],
                              const uint8_t expectedPacketHash[kFullHashLen],
                              const PacketView& proofPkt) {
  if (proofPkt.packetType != kPktProof || proofPkt.data == nullptr) return false;
  if (!crypto::ctEqual(proofPkt.destHash, expectedPacketHash, kTruncHashLen)) return false;

  if (proofPkt.dataLen == kSigLen) {
    return crypto::ed25519Verify(peerEd25519Pub32, expectedPacketHash, kFullHashLen, proofPkt.data);
  }
  if (proofPkt.dataLen == kFullHashLen + kSigLen) {
    if (!crypto::ctEqual(proofPkt.data, expectedPacketHash, kFullHashLen)) return false;
    return crypto::ed25519Verify(peerEd25519Pub32, expectedPacketHash, kFullHashLen,
                                 proofPkt.data + kFullHashLen);
  }
  return false;
}

// Check if an incoming PLAIN DATA packet is a Reticulum path request and extract target destHash
inline bool parsePathRequest(const PacketView& pkt, uint8_t outTargetDest[kTruncHashLen]) {
  if (pkt.packetType != kPktData || pkt.destType != kDestPlain || pkt.data == nullptr ||
      outTargetDest == nullptr) {
    return false;
  }
  if (pkt.dataLen < kTruncHashLen) return false;
  if (!crypto::ctEqual(pkt.destHash, kPathRequestDestHash, kTruncHashLen)) return false;
  std::memcpy(outTargetDest, pkt.data, kTruncHashLen);
  return true;
}

// Check if an incoming PLAIN DATA packet is a path request for our destination hash
inline bool isPathRequestFor(const PacketView& pkt, const uint8_t myDestHash[kTruncHashLen]) {
  uint8_t target[kTruncHashLen]{};
  return parsePathRequest(pkt, target) && crypto::ctEqual(target, myDestHash, kTruncHashLen);
}

// Exact RNS 1.6.2 PR_VALUE = 15.8 bit target (target_from_fp(cost_to_fp(15.8))):
// 0x000125e857118000000000000000000000000000000000000000000000000000
inline bool hashMeetsPrStamp15_8(const uint8_t hash32[32]) {
  static constexpr uint8_t kTargetPrefix[7] = {0x00U, 0x01U, 0x25U, 0xE8U, 0x57U, 0x11U, 0x80U};
  for (size_t i = 0; i < sizeof(kTargetPrefix); ++i) {
    if (hash32[i] < kTargetPrefix[i]) return true;
    if (hash32[i] > kTargetPrefix[i]) return false;
  }
  for (size_t i = sizeof(kTargetPrefix); i < 32U; ++i) {
    if (hash32[i] != 0U) return false;
  }
  return true;
}

// Mine a 14-byte RNS 1.6.2 path request stamp: SHA256(destHash[16] || tag[16] || stamp[14]) <= target_15.8
inline bool minePrStamp15_8(const uint8_t targetDest[kTruncHashLen],
                            const uint8_t tag[kTruncHashLen],
                            uint8_t outStamp[kDestStampLen],
                            uint32_t maxIters = 400000U) {
  if (targetDest == nullptr || tag == nullptr || outStamp == nullptr) return false;
  crypto::Sha256 base;
  base.update(targetDest, kTruncHashLen);
  base.update(tag, kTruncHashLen);

  uint8_t cand[kDestStampLen]{};
  std::memcpy(cand + 6, tag, kDestStampLen - 6U);
  for (uint32_t ctr = 0; ctr < maxIters; ++ctr) {
    cand[0] = static_cast<uint8_t>(ctr & 0xFFU);
    cand[1] = static_cast<uint8_t>((ctr >> 8) & 0xFFU);
    cand[2] = static_cast<uint8_t>((ctr >> 16) & 0xFFU);
    cand[3] = static_cast<uint8_t>((ctr >> 24) & 0xFFU);
    crypto::Sha256 ctx = base;
    ctx.update(cand, sizeof(cand));
    uint8_t hash[32];
    ctx.finalize(hash);
    if (hashMeetsPrStamp15_8(hash)) {
      std::memcpy(outStamp, cand, sizeof(cand));
      return true;
    }
  }
  return false;
}

// Build a standard RNS 1.6.2 PATH_REQUEST packet (64 B stamped or 48 B unstamped payload)
inline size_t buildPathRequest(const uint8_t targetDest[kTruncHashLen],
                               const uint8_t myTransportId[kTruncHashLen],
                               const uint8_t tag[kTruncHashLen],
                               const uint8_t* prStamp14OrNull,
                               uint8_t* out,
                               size_t outCap) {
  if (targetDest == nullptr || myTransportId == nullptr || tag == nullptr || out == nullptr) {
    return 0;
  }
  uint8_t payload[kTruncHashLen * 3U + 2U + kDestStampLen]{};
  size_t pos = 0;
  std::memcpy(payload + pos, targetDest, kTruncHashLen);
  pos += kTruncHashLen;
  std::memcpy(payload + pos, myTransportId, kTruncHashLen);
  pos += kTruncHashLen;
  std::memcpy(payload + pos, tag, kTruncHashLen);
  pos += kTruncHashLen;
  if (prStamp14OrNull != nullptr) {
    payload[pos++] = kExtPayloadMarker;
    payload[pos++] = 0x00U;
    std::memcpy(payload + pos, prStamp14OrNull, kDestStampLen);
    pos += kDestStampLen;
  }
  const uint8_t flags = packFlags(kHeader1, 0U, 0U, kDestPlain, kPktData);
  return buildPacketHeader1(flags, 0U, kPathRequestDestHash, kCtxNone, payload, pos, out, outCap);
}

// ============================================================================
// Reticulum Link Responder (accepts incoming DIRECT LXMF messages from Columba/Sideband)
// ============================================================================

inline bool parseLinkRequest(const uint8_t* rawPacket,
                             size_t rawLen,
                             const PacketView& pkt,
                             LinkRequestView& out) {
  out = LinkRequestView{};
  if (pkt.packetType != kPktLinkRequest || pkt.data == nullptr) return false;
  if (pkt.dataLen != kLinkEcPubSize && pkt.dataLen != kLinkEcPubSize + kLinkMtuSignalling) {
    return false;
  }

  std::memcpy(out.peerX25519Pub, pkt.data, 32);
  std::memcpy(out.peerEd25519Pub, pkt.data + 32, 32);

  if (pkt.dataLen == kLinkEcPubSize + kLinkMtuSignalling) {
    const uint32_t sigVal = (static_cast<uint32_t>(pkt.data[kLinkEcPubSize]) << 16) |
                            (static_cast<uint32_t>(pkt.data[kLinkEcPubSize + 1U]) << 8) |
                            static_cast<uint32_t>(pkt.data[kLinkEcPubSize + 2U]);
    out.mtu = sigVal & kLinkMtuMask;
    if (out.mtu == 0U) out.mtu = kMtu;
    out.mode = static_cast<uint8_t>((pkt.data[kLinkEcPubSize] & kLinkModeMask) >> 5);
  } else {
    out.mtu = kMtu;
    out.mode = kLinkModeAes256Cbc;
  }
  if (out.mode != kLinkModeAes128Cbc && out.mode != kLinkModeAes256Cbc) return false;

  // link_id = SHA256(hashable_part[:-diff])[:16]
  const size_t diff = (pkt.dataLen > kLinkEcPubSize) ? (pkt.dataLen - kLinkEcPubSize) : 0U;
  const uint8_t lowFlags = static_cast<uint8_t>(rawPacket[0] & 0x0FU);
  const size_t bodyOff = (pkt.headerType == kHeader2) ? (kTruncHashLen + 2U) : 2U;
  if (rawLen <= bodyOff + diff) return false;

  crypto::Sha256 sha;
  sha.update(&lowFlags, 1);
  sha.update(rawPacket + bodyOff, rawLen - bodyOff - diff);
  uint8_t full[32];
  sha.finalize(full);
  std::memcpy(out.linkId, full, kTruncHashLen);
  return true;
}

inline size_t buildLinkProofAndDeriveKey(const ReticulumIdentity& myId,
                                         const LinkRequestView& req,
                                         const uint8_t ephPriv32[32],
                                         uint8_t derivedKeyOut[64],
                                         size_t& derivedKeyLenOut,
                                         uint8_t* out,
                                         size_t outCap) {
  derivedKeyLenOut = 0;
  if (ephPriv32 == nullptr || derivedKeyOut == nullptr || out == nullptr) return 0;

  uint8_t ephPub[32];
  crypto::x25519PublicFromPrivate(ephPub, ephPriv32);
  uint8_t shared[32];
  crypto::x25519(shared, ephPriv32, req.peerX25519Pub);

  derivedKeyLenOut = (req.mode == kLinkModeAes128Cbc) ? 32U : 64U;
  if (!crypto::hkdfSha256(req.linkId, kTruncHashLen, shared, sizeof(shared), nullptr, 0,
                          derivedKeyOut, derivedKeyLenOut)) {
    derivedKeyLenOut = 0;
    return 0;
  }

  const uint32_t sigVal = (req.mtu & kLinkMtuMask) |
                          ((static_cast<uint32_t>(req.mode) << 5) << 16);
  const uint8_t signalling[3] = {
      static_cast<uint8_t>((sigVal >> 16) & 0xFFU),
      static_cast<uint8_t>((sigVal >> 8) & 0xFFU),
      static_cast<uint8_t>(sigVal & 0xFFU),
  };

  // signed_data = link_id(16) || ephPub(32) || owner_sig_pub(32) || signalling(3)
  uint8_t signedBuf[kTruncHashLen + 32U + 32U + 3U];
  size_t sPos = 0;
  std::memcpy(signedBuf + sPos, req.linkId, kTruncHashLen);
  sPos += kTruncHashLen;
  std::memcpy(signedBuf + sPos, ephPub, 32);
  sPos += 32;
  std::memcpy(signedBuf + sPos, myId.ed25519Pub, 32);
  sPos += 32;
  std::memcpy(signedBuf + sPos, signalling, 3);
  sPos += 3;

  uint8_t sig[kSigLen];
  crypto::ed25519Sign(myId.ed25519Seed, myId.ed25519Pub, signedBuf, sPos, sig);

  // proof_data = signature(64) || ephPub(32) || signalling(3)
  uint8_t proofData[kSigLen + 32U + 3U];
  std::memcpy(proofData, sig, kSigLen);
  std::memcpy(proofData + kSigLen, ephPub, 32);
  std::memcpy(proofData + kSigLen + 32U, signalling, 3);

  const uint8_t flags = packFlags(kHeader1, 0U, 0U, kDestLink, kPktProof);
  return buildPacketHeader1(flags, 0U, req.linkId, kCtxLrProof, proofData, sizeof(proofData), out,
                            outCap);
}

inline size_t buildLinkPacketProof(const ReticulumIdentity& myId,
                                   const uint8_t linkId[kTruncHashLen],
                                   const uint8_t origPacketHash[kFullHashLen],
                                   uint8_t* out,
                                   size_t outCap) {
  if (linkId == nullptr || origPacketHash == nullptr || out == nullptr) return 0;
  uint8_t sig[kSigLen];
  crypto::ed25519Sign(myId.ed25519Seed, myId.ed25519Pub, origPacketHash, kFullHashLen, sig);
  uint8_t proofData[kFullHashLen + kSigLen];
  std::memcpy(proofData, origPacketHash, kFullHashLen);
  std::memcpy(proofData + kFullHashLen, sig, kSigLen);
  const uint8_t flags = packFlags(kHeader1, 0U, 0U, kDestLink, kPktProof);
  return buildPacketHeader1(flags, 0U, linkId, kCtxNone, proofData, sizeof(proofData), out, outCap);
}

// ============================================================================
// Multi-Hop Reticulum Transport Routing (HEADER_1 <-> HEADER_2)
// Matches official RNS/Transport.py (_outbound & announce/transport forwarding).
// ============================================================================

inline constexpr uint8_t kTransportBroadcast = 0x00U;
inline constexpr uint8_t kTransportRelay = 0x01U;

inline size_t wrapHeader1ToHeader2(const uint8_t* h1Raw,
                                   size_t h1Len,
                                   const uint8_t transportId[kTruncHashLen],
                                   uint8_t hops,
                                   uint8_t* out,
                                   size_t outCap) {
  if (h1Raw == nullptr || transportId == nullptr || out == nullptr || h1Len < kHeader1Len + 1U) {
    return 0;
  }
  const size_t total = h1Len + kTruncHashLen;
  if (total > outCap || total > kMtu) return 0;
  const uint8_t lowNib = static_cast<uint8_t>(h1Raw[0] & 0x0FU);
  const uint8_t ctxBit = static_cast<uint8_t>((h1Raw[0] >> 5) & 0x01U);
  out[0] = static_cast<uint8_t>((kHeader2 << 6) | (ctxBit << 5) | (kTransportRelay << 4) | lowNib);
  out[1] = hops;
  std::memcpy(out + 2, transportId, kTruncHashLen);
  std::memcpy(out + 2 + kTruncHashLen, h1Raw + 2, h1Len - 2U);
  return total;
}

inline size_t buildRelayedAnnounce(const PacketView& pkt,
                                   const uint8_t myTransportId[kTruncHashLen],
                                   uint8_t* out,
                                   size_t outCap,
                                   bool forcePathResponse = false) {
  if (pkt.packetType != kPktAnnounce || pkt.data == nullptr || pkt.dataLen == 0U ||
      myTransportId == nullptr || out == nullptr) {
    return 0;
  }
  if (pkt.hops >= 127U) return 0;
  const size_t total = kHeader2Len + pkt.dataLen;
  if (total > outCap || total > kMtu) return 0;

  out[0] = packFlags(kHeader2, pkt.contextFlag, kTransportRelay, pkt.destType, kPktAnnounce);
  out[1] = static_cast<uint8_t>(pkt.hops + 1U);
  std::memcpy(out + 2, myTransportId, kTruncHashLen);
  std::memcpy(out + 2 + kTruncHashLen, pkt.destHash, kTruncHashLen);
  out[kHeader2Len - 1U] = forcePathResponse ? kCtxPathResponse : pkt.context;
  std::memcpy(out + kHeader2Len, pkt.data, pkt.dataLen);
  return total;
}

inline size_t buildForwardedTransportPacket(const PacketView& pkt,
                                            const uint8_t* nextTransportIdOrNull,
                                            uint8_t* out,
                                            size_t outCap,
                                            bool stripLinkMtu = false) {
  if (pkt.data == nullptr || pkt.dataLen == 0U || out == nullptr || pkt.hops >= 127U) return 0;
  const uint8_t nextHops = static_cast<uint8_t>(pkt.hops + 1U);
  size_t payloadLen = pkt.dataLen;
  if (stripLinkMtu && pkt.packetType == kPktLinkRequest && payloadLen > kLinkEcPubSize) {
    payloadLen = kLinkEcPubSize;
  }
  if (nextTransportIdOrNull == nullptr) {
    const uint8_t flags =
        packFlags(kHeader1, pkt.contextFlag, kTransportBroadcast, pkt.destType, pkt.packetType);
    return buildPacketHeader1(flags, nextHops, pkt.destHash, pkt.context, pkt.data, payloadLen, out,
                              outCap);
  }
  const size_t total = kHeader2Len + payloadLen;
  if (total > outCap || total > kMtu) return 0;
  out[0] = packFlags(kHeader2, pkt.contextFlag, kTransportRelay, pkt.destType, pkt.packetType);
  out[1] = nextHops;
  std::memcpy(out + 2, nextTransportIdOrNull, kTruncHashLen);
  std::memcpy(out + 2 + kTruncHashLen, pkt.destHash, kTruncHashLen);
  out[kHeader2Len - 1U] = pkt.context;
  std::memcpy(out + kHeader2Len, pkt.data, payloadLen);
  return total;
}

// Forward an existing raw packet (PROOF, LRPROOF, PATH_REQUEST, LINK data) with hops + 1
inline size_t buildIncrementedHopPacket(const uint8_t* raw,
                                        size_t len,
                                        uint8_t* out,
                                        size_t outCap) {
  if (raw == nullptr || out == nullptr || len < kHeader1Len + 1U || len > outCap || len > kMtu) {
    return 0;
  }
  if (raw[1] >= 127U) return 0;
  std::memcpy(out, raw, len);
  out[1] = static_cast<uint8_t>(raw[1] + 1U);
  return len;
}

// ============================================================================
// HDLC Framing for Reticulum TCPClientInterface (matches RNS/Interfaces/TCPInterface.py)
// ============================================================================

inline constexpr uint8_t kHdlcFlag = 0x7EU;
inline constexpr uint8_t kHdlcEsc = 0x7DU;
inline constexpr uint8_t kHdlcEscMask = 0x20U;

inline size_t hdlcEncodeFrame(const uint8_t* raw, size_t len, uint8_t* out, size_t outCap) {
  if (raw == nullptr || len == 0U || out == nullptr || outCap < 3U) return 0;
  size_t pos = 0;
  out[pos++] = kHdlcFlag;
  for (size_t i = 0; i < len; ++i) {
    const uint8_t b = raw[i];
    if (b == kHdlcFlag || b == kHdlcEsc) {
      if (pos + 2U >= outCap) return 0;
      out[pos++] = kHdlcEsc;
      out[pos++] = static_cast<uint8_t>(b ^ kHdlcEscMask);
    } else {
      if (pos + 1U >= outCap) return 0;
      out[pos++] = b;
    }
  }
  if (pos >= outCap) return 0;
  out[pos++] = kHdlcFlag;
  return pos;
}

class HdlcStreamDecoder {
 public:
  static constexpr size_t kMaxFrame = kMtu + 32U;

  void reset() {
    inFrame_ = false;
    escaped_ = false;
    len_ = 0;
    readyLen_ = 0;
  }

  // Feed one wire byte. Returns true when a complete non-empty frame is ready in frame()/frameLen().
  bool feedByte(uint8_t b) {
    if (b == kHdlcFlag) {
      const bool emit = inFrame_ && len_ > 0U && !escaped_;
      if (emit) {
        readyLen_ = len_;
      }
      inFrame_ = true;
      escaped_ = false;
      len_ = 0;
      return emit;
    }
    if (!inFrame_) return false;
    if (escaped_) {
      escaped_ = false;
      b = static_cast<uint8_t>(b ^ kHdlcEscMask);
    } else if (b == kHdlcEsc) {
      escaped_ = true;
      return false;
    }
    if (len_ < kMaxFrame) {
      buf_[len_++] = b;
    } else {
      // Oversized frame: drop and wait for next FLAG boundary
      inFrame_ = false;
      escaped_ = false;
      len_ = 0;
    }
    return false;
  }

  const uint8_t* frame() const { return buf_; }
  size_t frameLen() const { return readyLen_; }

 private:
  uint8_t buf_[kMaxFrame]{};
  size_t len_ = 0;
  size_t readyLen_ = 0;
  bool inFrame_ = false;
  bool escaped_ = false;
};

// Extracts the 40-bit big-endian Unix creation timestamp embedded in bytes 5..9 of an
// announce's 10-byte random_hash (per RNS Destination.announce).
inline uint64_t announceRandomHashTimestamp(const uint8_t randomHash[10]) {
  if (randomHash == nullptr) return 0ULL;
  uint64_t ts = 0ULL;
  for (size_t i = 5; i < 10; ++i) {
    ts = (ts << 8) | static_cast<uint64_t>(randomHash[i]);
  }
  return ts;
}

// Returns true when an incoming TCP announce is an exact loopback echo (identical 10-byte
// random_hash) or carries an older/equal announce timestamp compared to the last direct
// LoRa announce heard from this peer — preventing multi-hop internet echoes of our own
// gateway uplifts from overwriting a live local LoRa peer route.
inline bool isStaleOrEchoTcpAnnounce(const uint8_t prevLoRaRand[10],
                                     bool hasPrevLoRaRand,
                                     const uint8_t newRand[10]) {
  if (!hasPrevLoRaRand || prevLoRaRand == nullptr || newRand == nullptr) return false;
  if (std::memcmp(prevLoRaRand, newRand, 10U) == 0) return true;
  const uint64_t prevTs = announceRandomHashTimestamp(prevLoRaRand);
  const uint64_t newTs = announceRandomHashTimestamp(newRand);
  if (prevTs > 0ULL && newTs > 0ULL && newTs <= prevTs) return true;
  return false;
}

// Decides whether an incoming TCP Hub announce may transition an existing Reticulum peer's
// route to viaTcp=true. Keeps a recent direct LoRa route sticky (default 30s) and rejects
// exact/stale internet loopback echoes of our own uplifted LoRa announces, while allowing
// genuinely newer TCP announces (or explicit gateway PATH_RESPONSEs) to switch cleanly.
inline bool shouldSwitchPeerRouteToTcp(bool currentlyViaTcp,
                                       uint32_t lastSeenSec,
                                       uint32_t nowSec,
                                       bool forceViaTcp,
                                       uint32_t loraStickinessSec = 30U,
                                       const uint8_t* prevLoRaRand = nullptr,
                                       bool hasPrevLoRaRand = false,
                                       const uint8_t* newRand = nullptr) {
  if (currentlyViaTcp || forceViaTcp) return true;
  if (isStaleOrEchoTcpAnnounce(prevLoRaRand, hasPrevLoRaRand, newRand)) return false;
  if (nowSec < lastSeenSec) return true;
  return (nowSec - lastSeenSec) > loraStickinessSec;
}

enum class GatewayLoRaForwardAction : uint8_t {
  Drop = 0,
  ForwardLoRa = 1,
  ForwardTcp = 2,
};

// Decides how to forward a HEADER_2 DATA/LINKREQ packet received over LoRa that is
// explicitly addressed to this node's transportId.
// - If LoRa relay is enabled and dstPeer is a fresh local LoRa peer (or Gateway is off),
//   forward over LoRa.
// - Otherwise, if Gateway is enabled, forward up to the TCP Hub — including when a peer
//   has a stale historical LoRa record (e.g. a mobile client that moved from RNode LoRa
//   to an internet TCP hub) or when LoRa relay is disabled.
inline GatewayLoRaForwardAction decideGatewayForwardFromLoRa(bool canLoRaRelay,
                                                             bool canGateway,
                                                             bool hasDstPeer,
                                                             bool dstViaTcp,
                                                             uint32_t dstLastSeenSec,
                                                             uint32_t nowSec,
                                                             uint32_t loraRouteFreshSec = 1800U) {
  if (hasDstPeer && !dstViaTcp && canLoRaRelay) {
    if (!canGateway) return GatewayLoRaForwardAction::ForwardLoRa;
    const bool isFresh =
        (dstLastSeenSec > 0U && nowSec >= dstLastSeenSec &&
         (nowSec - dstLastSeenSec) <= loraRouteFreshSec);
    if (isFresh) return GatewayLoRaForwardAction::ForwardLoRa;
    return GatewayLoRaForwardAction::ForwardTcp;
  }
  if (canGateway) {
    return GatewayLoRaForwardAction::ForwardTcp;
  }
  return GatewayLoRaForwardAction::Drop;
}

enum class GatewayTcpPrAction : uint8_t {
  Ignore = 0,
  AnswerFromCache = 1,
  ForwardToLoRa = 2,
};

// Decides how a LoRa<->TCP Gateway handles an incoming TCP PATH_REQUEST.
// Grounded in official Reticulum 1.6.2 RNS/Transport.py (path_request):
// - Ignore anything that is not a known local LoRa peer (anti-flood guard).
// - Answer immediately over TCP as a HEADER_2 PATH_RESPONSE when a cached signed announce
//   exists and was not already answered within cacheRetryWindowMs (0 LoRa airtime).
// - Otherwise, if no cached announce exists yet (cold boot) or the hub retries >= 3s after a
//   cached answer (e.g. rejected stale random_blob), forward ONE rate-limited PATH_REQUEST
//   onto LoRa (max once per loraCooldownMs = 60s per peer) so the local node emits a fresh
//   signed announce.
inline GatewayTcpPrAction decideGatewayTcpPathRequest(bool isKnownLocalLoraPeer,
                                                      bool hasCachedAnnounce,
                                                      uint32_t nowMs,
                                                      uint32_t lastCacheAnswerMs,
                                                      uint32_t lastLoraForwardMs,
                                                      uint32_t cacheRetryWindowMs = 15000U,
                                                      uint32_t loraCooldownMs = 60000U) {
  if (!isKnownLocalLoraPeer) return GatewayTcpPrAction::Ignore;
  const bool answeredCacheRecently =
      (lastCacheAnswerMs != 0U &&
       static_cast<int32_t>(nowMs - lastCacheAnswerMs) >= 0 &&
       static_cast<uint32_t>(nowMs - lastCacheAnswerMs) < cacheRetryWindowMs);
  if (hasCachedAnnounce && !answeredCacheRecently) {
    return GatewayTcpPrAction::AnswerFromCache;
  }
  const bool tooSoonAfterCache =
      (hasCachedAnnounce && lastCacheAnswerMs != 0U &&
       static_cast<int32_t>(nowMs - lastCacheAnswerMs) >= 0 &&
       static_cast<uint32_t>(nowMs - lastCacheAnswerMs) < 3000U);
  const bool loraOnCooldown =
      (lastLoraForwardMs != 0U &&
       static_cast<int32_t>(nowMs - lastLoraForwardMs) >= 0 &&
       static_cast<uint32_t>(nowMs - lastLoraForwardMs) < loraCooldownMs);
  if (!tooSoonAfterCache && !loraOnCooldown) {
    return GatewayTcpPrAction::ForwardToLoRa;
  }
  return GatewayTcpPrAction::Ignore;
}

// Decides whether the LoRa->TCP Gateway should send a TCP-only stamped PATH_REQUEST and
// briefly hold an outbound DATA/LINKREQ packet (~3.5s) before forwarding it over TCP.
// Grounded in official Reticulum 1.6.2 RNS/Transport.py:
// - Line 2339 adds every inbound DATA packet_hash to packet_hashlist BEFORE checking
//   path_table (line 2399), so forwarding before the hub has a fresh route both drops the
//   packet AND poisons packet_hashlist against any later replay.
// - Probing first triggers Transport.py:4018-4022 on a reopened peer (e.g. Columba) to
//   automatically emit a fresh announce, rebuilding hub routes BEFORE the held packet is
//   transmitted (0 LoRa airtime).
inline bool shouldProbeTcpPathBeforeGatewayForward(bool hasDstPeer,
                                                   bool dstViaTcp,
                                                   uint32_t dstLastSeenSec,
                                                   uint32_t nowSec,
                                                   uint32_t nowMs,
                                                   uint32_t lastProbeMs,
                                                   bool sameProbeTarget,
                                                   uint32_t tcpRouteFreshSec = 120U,
                                                   uint32_t probeCooldownMs = 15000U) {
  const bool hasFreshTcpRoute =
      hasDstPeer && dstViaTcp && dstLastSeenSec > 0U && nowSec >= dstLastSeenSec &&
      (nowSec - dstLastSeenSec) <= tcpRouteFreshSec;
  if (hasFreshTcpRoute) return false;
  if (sameProbeTarget && lastProbeMs != 0U &&
      static_cast<int32_t>(nowMs - lastProbeMs) >= 0 &&
      static_cast<uint32_t>(nowMs - lastProbeMs) < probeCooldownMs) {
    return false;
  }
  return true;
}

// Patches an already-built forwarded packet's next-hop transportId in-place (or upgrades
// HEADER_1 to HEADER_2 preserving hops and packetHash) once a TCP PATH_RESPONSE arrives.
inline bool updateForwardedPacketNextHop(uint8_t* pkt,
                                         size_t& len,
                                         size_t cap,
                                         const uint8_t nextHop[kTruncHashLen]) {
  if (pkt == nullptr || nextHop == nullptr || len < kHeader1Len + 1U) return false;
  const uint8_t hdrType = static_cast<uint8_t>((pkt[0] >> 6) & 0x03U);
  if (hdrType == kHeader2) {
    if (len < kHeader2Len + 1U) return false;
    std::memcpy(pkt + 2, nextHop, kTruncHashLen);
    return true;
  }
  if (hdrType == kHeader1) {
    const size_t newLen = len + kTruncHashLen;
    if (newLen > cap || newLen > kMtu) return false;
    const uint8_t lowNib = static_cast<uint8_t>(pkt[0] & 0x0FU);
    const uint8_t ctxBit = static_cast<uint8_t>((pkt[0] >> 5) & 0x01U);
    std::memmove(pkt + 2 + kTruncHashLen, pkt + 2, len - 2U);
    pkt[0] =
        static_cast<uint8_t>((kHeader2 << 6) | (ctxBit << 5) | (kTransportRelay << 4) | lowNib);
    std::memcpy(pkt + 2, nextHop, kTruncHashLen);
    len = newLen;
    return true;
  }
  return false;
}

// Build a 20-byte Reticulum Link KEEPALIVE echo (0xFE) in response to an initiator's 0xFF ping.
// Source: https://github.com/markqvist/Reticulum/blob/master/RNS/Link.py#L1252-L1257
inline size_t buildLinkKeepaliveEcho(const uint8_t linkId[kTruncHashLen],
                                     uint8_t* out,
                                     size_t outCap) {
  if (linkId == nullptr || out == nullptr) return 0;
  const uint8_t flags = packFlags(kHeader1, 0U, kTransportBroadcast, kDestLink, kPktData);
  const uint8_t payload[1] = {kKeepaliveReply};
  return buildPacketHeader1(flags, 0U, linkId, kCtxKeepalive, payload, 1U, out, outCap);
}

// Build a 195-byte Reticulum TCP Tunnel Synthesis packet (176B signed payload + 19B HEADER_1).
// Associates announced local LoRa paths with this node's persistent tunnel_id on the TCP Hub
// so reconnects/reboots restore path_table entries immediately.
// Source: https://github.com/markqvist/Reticulum/blob/master/RNS/Transport.py#L3170-L3352
inline size_t buildTunnelSynthesizePacket(const ReticulumIdentity& myId,
                                          const uint8_t interfaceHash32[32],
                                          const uint8_t randomHash16[kTruncHashLen],
                                          uint8_t* out,
                                          size_t outCap) {
  if (interfaceHash32 == nullptr || randomHash16 == nullptr || out == nullptr) return 0;
  // payload = pubKey(64) || interfaceHash(32) || randomHash(16) || ed25519Sig(64) = 176 bytes
  uint8_t payload[kPubKeyLen + 32U + kTruncHashLen + kSigLen]{};
  size_t pos = 0;
  std::memcpy(payload + pos, myId.x25519Pub, 32U);
  pos += 32U;
  std::memcpy(payload + pos, myId.ed25519Pub, 32U);
  pos += 32U;
  std::memcpy(payload + pos, interfaceHash32, 32U);
  pos += 32U;
  std::memcpy(payload + pos, randomHash16, kTruncHashLen);
  pos += kTruncHashLen;
  // signed_data = pubKey(64) || interfaceHash(32) || randomHash(16) (empty ext_payload)
  crypto::ed25519Sign(myId.ed25519Seed, myId.ed25519Pub, payload, pos, payload + pos);
  pos += kSigLen;
  const uint8_t flags = packFlags(kHeader1, 0U, kTransportBroadcast, kDestPlain, kPktData);
  return buildPacketHeader1(flags, 0U, kTunnelSynthesizeDestHash, kCtxNone, payload, pos, out,
                            outCap);
}

inline bool verifyTunnelSynthesizePacket(const uint8_t* raw,
                                         size_t len,
                                         uint8_t outTunnelId32[32] = nullptr) {
  PacketView pv{};
  if (!parsePacket(raw, len, pv)) return false;
  if (pv.packetType != kPktData || pv.destType != kDestPlain) return false;
  if (!crypto::ctEqual(pv.destHash, kTunnelSynthesizeDestHash, kTruncHashLen)) return false;
  constexpr size_t kMinLen = kPubKeyLen + 32U + kTruncHashLen + kSigLen;
  if (pv.data == nullptr || pv.dataLen < kMinLen) return false;
  const uint8_t* pubKey = pv.data;
  const uint8_t* sig = pv.data + (kPubKeyLen + 32U + kTruncHashLen);
  if (!crypto::ed25519Verify(pubKey + 32U, pv.data, kPubKeyLen + 32U + kTruncHashLen, sig)) {
    return false;
  }
  if (outTunnelId32 != nullptr) {
    crypto::sha256(pv.data, kPubKeyLen + 32U, outTunnelId32);
  }
  return true;
}

// Polite Reticulum auto-announce interval presets (minutes): 0=Off (default), 30, 60, 180, 360.
inline uint16_t sanitizeRnsAutoAnnounceMin(uint16_t mins) {
  if (mins == 0U) return 0U;
  if (mins < 45U) return 30U;
  if (mins < 120U) return 60U;
  if (mins < 270U) return 180U;
  return 360U;
}

// Built-in verified public Reticulum community hubs (used for automatic failover only when
// the user selected one of these public presets; custom private hosts never rotate).
inline constexpr const char* kPublicRnsHubs[] = {
    "rns.beleth.net",
    "intr.cx",
    "rmap.world",
};

inline int findPublicRnsHubIndex(const char* host, uint16_t port) {
  if (host == nullptr || port != 4242U) return -1;
  constexpr size_t kCount = sizeof(kPublicRnsHubs) / sizeof(kPublicRnsHubs[0]);
  for (size_t i = 0; i < kCount; ++i) {
    if (std::strcmp(host, kPublicRnsHubs[i]) == 0) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

// Polite exponential reconnect backoff (5s -> 10s -> 20s -> 40s -> 60s cap) so rapid hub drops
// or rate-limits never hammer community servers every 5 seconds.
inline uint32_t nextRnsHubBackoffMs(uint32_t currentBackoffMs, bool wasHealthySession) {
  if (wasHealthySession) return 5000U;
  const uint32_t base = (currentBackoffMs < 5000U) ? 5000U : currentBackoffMs;
  const uint32_t doubled = base * 2U;
  return (doubled > 60000U) ? 60000U : doubled;
}

// After 2 consecutive connect failures or rapid (<15s) drops on a built-in public preset, rotate
// in RAM to the next healthy community hub without overwriting the user's saved NVS config.
inline const char* selectRnsHubHostAfterFailure(const char* configuredHost,
                                                uint16_t port,
                                                const char* currentActiveHost,
                                                uint8_t consecutiveFailures,
                                                bool& outDidRotate) {
  outDidRotate = false;
  if (configuredHost == nullptr) return "";
  const int cfgIdx = findPublicRnsHubIndex(configuredHost, port);
  if (cfgIdx < 0 || consecutiveFailures < 2U) {
    return (currentActiveHost != nullptr && currentActiveHost[0] != '\0') ? currentActiveHost
                                                                          : configuredHost;
  }
  const int curIdx = findPublicRnsHubIndex(currentActiveHost, port);
  constexpr size_t kCount = sizeof(kPublicRnsHubs) / sizeof(kPublicRnsHubs[0]);
  const size_t nextIdx = (curIdx >= 0) ? ((static_cast<size_t>(curIdx) + 1U) % kCount)
                                       : ((static_cast<size_t>(cfgIdx) + 1U) % kCount);
  outDidRotate = true;
  return kPublicRnsHubs[nextIdx];
}

}  // namespace lily::core::reticulum
