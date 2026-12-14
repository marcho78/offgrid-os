#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "lily/core/crypto_primitives.hpp"
#include "lily/core/curve25519.hpp"

// ============================================================================
// Off Grid OS Secure Notes Protocol (OGSN v1)
//
// End-to-end encrypted, forward-secret, tamper-evident secure notes designed
// to travel over LoRa across ALL three radio profiles:
//   - MeshCore   (PayloadType::GrpData flood-relayed by repeaters)
//   - Meshtastic (PortNum::PrivateApp=256 relayed by repeaters)
//   - Raw LoRa   (point-to-point direct frames)
//   - Air-Gap    (OGSN1:<base64> armored text drop)
//
// Cryptographic Design:
//   - PeerE2EE mode:
//       * Ephemeral X25519 keypair per note (forward secrecy)
//       * Shared secret = X25519(ephPriv, recipientX25519Pub)
//       * Optional extra passphrase stretched via PBKDF2-HMAC-SHA256 (2048 rounds)
//       * Inner Ed25519 signature over SHA-256(header || metadata || body) (sealed sender)
//   - SealedDrop mode (no prior key exchange needed):
//       * Passphrase stretched via PBKDF2-HMAC-SHA256 (4096 rounds)
//       * Optional inner Ed25519 signature
//   - AEAD:
//       * Header-bound AES-256-CCM (13B unique nonce, 8B MAC tag)
//       * aeadKey = HMAC-SHA256(baseKey, header64) — binds flags, TTL, noteId, salt,
//         ephPub, and length so modifying BurnAfterRead or TTL invalidates decryption.
// ============================================================================

namespace lily::core::secnote {

inline constexpr uint8_t kEnvelopeVersion = 1U;
inline constexpr size_t kHeaderSize = 64U;
inline constexpr size_t kTagSize = 8U;
inline constexpr size_t kMaxTitleLen = 32U;
inline constexpr size_t kMaxSenderNameLen = 24U;
inline constexpr size_t kMaxBodyLen = 1400U;
inline constexpr size_t kMaxPlainInnerLen = 4U + 96U + kMaxTitleLen + kMaxSenderNameLen + kMaxBodyLen;
inline constexpr size_t kMaxEnvelopeBytes = 2048U;  // Fits in <= 16 chunks of 128 B

inline constexpr size_t kChunkHeaderSize = 12U;
inline constexpr size_t kChunkDataMax = 128U;       // 140 B wire frame -> safe on MT/MC/Raw
inline constexpr size_t kChunkFrameMax = kChunkHeaderSize + kChunkDataMax;
inline constexpr uint8_t kMaxChunks = 16U;
inline constexpr size_t kAckFrameSize = 12U;

inline constexpr uint32_t kPbkdf2RoundsPeer = 2048U;
inline constexpr uint32_t kPbkdf2RoundsDrop = 4096U;

// Envelope flags (authenticated via header-bound AEAD key)
inline constexpr uint8_t kFlagSealedDrop    = 0x01U;  // 0 = Peer X25519 E2EE, 1 = Passphrase Drop
inline constexpr uint8_t kFlagPassphrase    = 0x02U;  // Requires passphrase to unlock
inline constexpr uint8_t kFlagBurnAfterRead = 0x04U;  // RAM-only plaintext, wipe on close
inline constexpr uint8_t kFlagCompressed    = 0x08U;  // Compact LZSS compressed inner payload
inline constexpr uint8_t kFlagSigned        = 0x10U;  // Inner Ed25519 pubkey + signature present

// Wire chunk flags
inline constexpr uint8_t kChunkFlagWantAck = 0x01U;

enum class KeyMode : uint8_t {
  PeerE2EE = 0,
  SealedDrop = 1,
};

struct EnvelopeHeader {
  uint8_t version = kEnvelopeVersion;
  uint8_t flags = 0;
  uint16_t cipherLen = 0;
  uint32_t noteId = 0;
  uint32_t ttlSec = 0;       // 0 = never expires
  uint8_t salt16[16]{};
  uint8_t ephPub32[32]{};    // Ephemeral X25519 public key (PeerE2EE) or random (SealedDrop)

  bool isSealedDrop() const { return (flags & kFlagSealedDrop) != 0; }
  bool needsPassphrase() const { return (flags & kFlagPassphrase) != 0; }
  bool isBurnAfterRead() const { return (flags & kFlagBurnAfterRead) != 0; }
  bool isCompressed() const { return (flags & kFlagCompressed) != 0; }
  bool isSigned() const { return (flags & kFlagSigned) != 0; }
};

struct SealParams {
  KeyMode mode = KeyMode::PeerE2EE;
  uint32_t noteId = 0;
  uint32_t ttlSec = 3600U;
  bool burnAfterRead = true;
  bool signNote = true;

  // Required for PeerE2EE
  const uint8_t* recipientX25519Pub32 = nullptr;

  // Optional for PeerE2EE; required (non-empty) for SealedDrop
  const char* passphrase = nullptr;

  // Required when signNote == true
  const uint8_t* senderEdSeed32 = nullptr;
  const uint8_t* senderEdPub32 = nullptr;

  // Caller-supplied CSPRNG material (16B salt + 32B ephemeral secret)
  const uint8_t* salt16 = nullptr;
  const uint8_t* ephPriv32 = nullptr;

  const char* title = nullptr;
  const char* senderName = nullptr;
  const char* body = nullptr;
};

struct OpenedNote {
  EnvelopeHeader header{};
  char title[kMaxTitleLen + 1]{};
  char senderName[kMaxSenderNameLen + 1]{};
  char body[kMaxBodyLen + 1]{};
  uint8_t senderEdPub32[32]{};
  bool signaturePresent = false;
  bool signatureValid = false;
};

// Optional caller-owned scratch workspace (kept in PSRAM on ESP32-S3 to save ~3.1 KB of stack)
struct CodecScratch {
  uint8_t bufA[kMaxPlainInnerLen]{};
  uint8_t bufB[kMaxPlainInnerLen]{};
};

struct ChunkView {
  bool isAck = false;
  uint8_t chunkIdx = 0;
  uint8_t totalChunks = 0;
  uint8_t flags = 0;
  uint16_t ackBitmask = 0;
  uint32_t noteId = 0;
  const uint8_t* data = nullptr;
  size_t dataLen = 0;
};

// Volatile-safe memory wipe (prevents compiler dead-store elimination)
inline void secureZero(void* ptr, size_t len) {
  if (ptr == nullptr || len == 0) return;
  volatile uint8_t* p = static_cast<volatile uint8_t*>(ptr);
  for (size_t i = 0; i < len; ++i) {
    p[i] = 0U;
  }
}

namespace detail {

inline uint16_t readLe16(const uint8_t* p) {
  return static_cast<uint16_t>(p[0]) | static_cast<uint16_t>(static_cast<uint16_t>(p[1]) << 8);
}

inline uint32_t readLe32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

inline void writeLe16(uint8_t* p, uint16_t v) {
  p[0] = static_cast<uint8_t>(v & 0xFFU);
  p[1] = static_cast<uint8_t>((v >> 8) & 0xFFU);
}

inline void writeLe32(uint8_t* p, uint32_t v) {
  p[0] = static_cast<uint8_t>(v & 0xFFU);
  p[1] = static_cast<uint8_t>((v >> 8) & 0xFFU);
  p[2] = static_cast<uint8_t>((v >> 16) & 0xFFU);
  p[3] = static_cast<uint8_t>((v >> 24) & 0xFFU);
}

inline void writeBe32(uint8_t* p, uint32_t v) {
  p[0] = static_cast<uint8_t>((v >> 24) & 0xFFU);
  p[1] = static_cast<uint8_t>((v >> 16) & 0xFFU);
  p[2] = static_cast<uint8_t>((v >> 8) & 0xFFU);
  p[3] = static_cast<uint8_t>(v & 0xFFU);
}

// RFC 2898 PBKDF2-HMAC-SHA256 (32-byte single-block output)
inline void pbkdf2HmacSha256(const uint8_t* password,
                             size_t passwordLen,
                             const uint8_t* salt,
                             size_t saltLen,
                             uint32_t iterations,
                             uint8_t out32[32]) {
  if (iterations == 0) iterations = 1;
  uint8_t saltBlock[64]{};
  const size_t sLen = (saltLen > 60U) ? 60U : saltLen;
  if (salt != nullptr && sLen > 0) {
    std::memcpy(saltBlock, salt, sLen);
  }
  writeBe32(saltBlock + sLen, 1U);  // Block index = 1

  uint8_t u[32]{};
  uint8_t acc[32]{};
  crypto::hmacSha256(password, passwordLen, saltBlock, sLen + 4U, u);
  std::memcpy(acc, u, 32);

  for (uint32_t it = 1; it < iterations; ++it) {
    uint8_t nextU[32]{};
    crypto::hmacSha256(password, passwordLen, u, 32, nextU);
    std::memcpy(u, nextU, 32);
    for (int i = 0; i < 32; ++i) {
      acc[i] ^= u[i];
    }
  }
  std::memcpy(out32, acc, 32);
  secureZero(u, sizeof(u));
  secureZero(acc, sizeof(acc));
  secureZero(saltBlock, sizeof(saltBlock));
}

// Compact deterministic LZSS compressor (255-byte sliding window, 3..18 byte matches).
// Format: [rawLen:2B LE] followed by groups of [flagByte:1B] + 8 tokens
// (bit=0 -> 1 literal byte; bit=1 -> 2 bytes: [dist(1..255), len-3(0..15)]).
// Returns compressed size, or 0 if output wouldn't fit or isn't smaller than input.
inline size_t lzssCompress(const uint8_t* in, size_t inLen, uint8_t* out, size_t outCap) {
  if (in == nullptr || out == nullptr || inLen < 24U || inLen > 0xFFFFU || outCap < 4U) return 0;
  writeLe16(out, static_cast<uint16_t>(inLen));
  size_t op = 2U;
  size_t ip = 0U;

  while (ip < inLen) {
    if (op >= outCap) return 0;
    const size_t flagPos = op++;
    uint8_t flags = 0U;

    for (uint8_t bit = 0; bit < 8U && ip < inLen; ++bit) {
      size_t bestLen = 0U;
      size_t bestDist = 0U;
      const size_t winStart = (ip > 255U) ? (ip - 255U) : 0U;
      const size_t maxMatch = ((inLen - ip) < 18U) ? (inLen - ip) : 18U;
      if (maxMatch >= 3U) {
        for (size_t cand = ip; cand > winStart; ) {
          --cand;
          if (in[cand] != in[ip] || in[cand + 1] != in[ip + 1] || in[cand + 2] != in[ip + 2]) {
            continue;
          }
          size_t m = 3U;
          while (m < maxMatch && in[cand + m] == in[ip + m]) {
            ++m;
          }
          if (m > bestLen) {
            bestLen = m;
            bestDist = ip - cand;
            if (bestLen == maxMatch) break;
          }
        }
      }
      if (bestLen >= 3U) {
        if (op + 2U > outCap) return 0;
        flags |= static_cast<uint8_t>(1U << bit);
        out[op++] = static_cast<uint8_t>(bestDist);
        out[op++] = static_cast<uint8_t>(bestLen - 3U);
        ip += bestLen;
      } else {
        if (op + 1U > outCap) return 0;
        out[op++] = in[ip++];
      }
    }
    out[flagPos] = flags;
    if (op >= inLen) return 0;  // Abort early if compression isn't saving space
  }
  return (op < inLen) ? op : 0U;
}

inline size_t lzssDecompress(const uint8_t* in, size_t inLen, uint8_t* out, size_t outCap) {
  if (in == nullptr || out == nullptr || inLen < 3U) return 0;
  const size_t expectedLen = readLe16(in);
  if (expectedLen == 0 || expectedLen > outCap) return 0;

  size_t ip = 2U;
  size_t op = 0U;
  while (ip < inLen && op < expectedLen) {
    const uint8_t flags = in[ip++];
    for (uint8_t bit = 0; bit < 8U && op < expectedLen; ++bit) {
      if ((flags & static_cast<uint8_t>(1U << bit)) != 0U) {
        if (ip + 2U > inLen) return 0;
        const size_t dist = in[ip++];
        const size_t mLen = static_cast<size_t>(in[ip++]) + 3U;
        if (dist == 0 || dist > op || op + mLen > expectedLen) return 0;
        for (size_t k = 0; k < mLen; ++k) {
          out[op] = out[op - dist];
          ++op;
        }
      } else {
        if (ip >= inLen) return 0;
        out[op++] = in[ip++];
      }
    }
  }
  return (op == expectedLen) ? op : 0U;
}

inline void encodeHeaderBytes(const EnvelopeHeader& h, uint8_t out64[kHeaderSize]) {
  out64[0] = 'O';
  out64[1] = 'G';
  out64[2] = 'S';
  out64[3] = 'N';
  out64[4] = h.version;
  out64[5] = h.flags;
  writeLe16(out64 + 6, h.cipherLen);
  writeLe32(out64 + 8, h.noteId);
  writeLe32(out64 + 12, h.ttlSec);
  std::memcpy(out64 + 16, h.salt16, 16);
  std::memcpy(out64 + 32, h.ephPub32, 32);
}

inline void deriveNonce13(uint32_t noteId, const uint8_t salt16[16], uint8_t nonce13[13]) {
  uint8_t msg[13 + 4 + 16]{};
  std::memcpy(msg, "OGSN-v1-NONCE", 13);
  writeLe32(msg + 13, noteId);
  std::memcpy(msg + 17, salt16, 16);
  uint8_t dig[32]{};
  crypto::sha256(msg, sizeof(msg), dig);
  std::memcpy(nonce13, dig, 13);
  secureZero(dig, sizeof(dig));
}

inline void deriveAeadKey(const uint8_t header64[kHeaderSize],
                          const uint8_t* shared32,
                          const char* passphrase,
                          bool sealedDrop,
                          bool needsPassphrase,
                          uint8_t aeadKey32[32]) {
  uint8_t baseKey[32]{};
  const uint8_t* salt16 = header64 + 16;
  const size_t passLen = (passphrase != nullptr) ? std::strlen(passphrase) : 0U;

  if (sealedDrop) {
    uint8_t dropSalt[12 + 16]{};
    std::memcpy(dropSalt, "OGSN-v1-DROP", 12);
    std::memcpy(dropSalt + 12, salt16, 16);
    pbkdf2HmacSha256(reinterpret_cast<const uint8_t*>(passphrase ? passphrase : ""), passLen,
                     dropSalt, sizeof(dropSalt), kPbkdf2RoundsDrop, baseKey);
    secureZero(dropSalt, sizeof(dropSalt));
  } else {
    uint8_t kdfInput[11 + 16 + 32]{};
    std::memcpy(kdfInput, "OGSN-v1-KEY", 11);
    std::memcpy(kdfInput + 11, salt16, 16);
    size_t kdfLen = 11U + 16U;
    if (needsPassphrase) {
      uint8_t pSalt[12 + 16]{};
      std::memcpy(pSalt, "OGSN-v1-PASS", 12);
      std::memcpy(pSalt + 12, salt16, 16);
      pbkdf2HmacSha256(reinterpret_cast<const uint8_t*>(passphrase ? passphrase : ""), passLen,
                       pSalt, sizeof(pSalt), kPbkdf2RoundsPeer, kdfInput + kdfLen);
      kdfLen += 32U;
      secureZero(pSalt, sizeof(pSalt));
    }
    crypto::hmacSha256(shared32, 32U, kdfInput, kdfLen, baseKey);
    secureZero(kdfInput, sizeof(kdfInput));
  }

  // Bind the ENTIRE 64-byte header into the AEAD key so tampering with flags/TTL/ID fails CCM!
  crypto::hmacSha256(baseKey, 32U, header64, kHeaderSize, aeadKey32);
  secureZero(baseKey, sizeof(baseKey));
}

inline void computeSignDigest(const uint8_t header64[kHeaderSize],
                              const uint8_t* title,
                              size_t titleLen,
                              const uint8_t* senderName,
                              size_t senderNameLen,
                              const uint8_t* body,
                              size_t bodyLen,
                              uint8_t out32[32]) {
  crypto::Sha256 sha;
  static constexpr const char kCtx[] = "OGSN-v1-SIG";
  sha.update(reinterpret_cast<const uint8_t*>(kCtx), 11U);
  // Hash header fields excluding cipherLen (bytes 6..7) so signing works pre-compression!
  sha.update(header64, 6U);
  sha.update(header64 + 8U, kHeaderSize - 8U);
  uint8_t lens[4]{static_cast<uint8_t>(titleLen), static_cast<uint8_t>(senderNameLen),
                  static_cast<uint8_t>(bodyLen & 0xFFU),
                  static_cast<uint8_t>((bodyLen >> 8) & 0xFFU)};
  sha.update(lens, 4U);
  if (titleLen > 0) sha.update(title, titleLen);
  if (senderNameLen > 0) sha.update(senderName, senderNameLen);
  if (bodyLen > 0) sha.update(body, bodyLen);
  sha.finalize(out32);
}

inline size_t copyCleanUtf8(const uint8_t* src, size_t srcLen, char* dst, size_t dstCap) {
  if (dst == nullptr || dstCap == 0) return 0;
  size_t w = 0;
  for (size_t i = 0; i < srcLen && w + 1 < dstCap; ++i) {
    const uint8_t c = src[i];
    if (c == 0) break;
    if (c == '\n' || c == '\r' || c == '\t' || c >= 0x20U) {
      dst[w++] = static_cast<char>(c);
    }
  }
  dst[w] = '\0';
  return w;
}

}  // namespace detail

// ============================================================================
// Envelope Header Parser
// ============================================================================

inline bool parseEnvelopeHeader(const uint8_t* blob, size_t blobLen, EnvelopeHeader& out) {
  out = EnvelopeHeader{};
  if (blob == nullptr || blobLen < kHeaderSize + kTagSize + 4U || blobLen > kMaxEnvelopeBytes) {
    return false;
  }
  if (blob[0] != 'O' || blob[1] != 'G' || blob[2] != 'S' || blob[3] != 'N') return false;
  if (blob[4] != kEnvelopeVersion) return false;

  out.version = blob[4];
  out.flags = blob[5];
  out.cipherLen = detail::readLe16(blob + 6);
  out.noteId = detail::readLe32(blob + 8);
  out.ttlSec = detail::readLe32(blob + 12);
  std::memcpy(out.salt16, blob + 16, 16);
  std::memcpy(out.ephPub32, blob + 32, 32);

  if (out.cipherLen < 4U || (kHeaderSize + out.cipherLen + kTagSize) != blobLen) {
    return false;
  }
  return true;
}

// ============================================================================
// Seal (Compress + Sign + Forward-Secret X25519/PBKDF2 + AES-256-CCM)
// ============================================================================

inline size_t sealNoteWithScratch(const SealParams& p,
                                  uint8_t* outBlob,
                                  size_t outCap,
                                  CodecScratch& scratch) {
  if (outBlob == nullptr || p.body == nullptr || p.salt16 == nullptr) return 0;

  const size_t bodyLen = std::strlen(p.body);
  if (bodyLen == 0 || bodyLen > kMaxBodyLen) return 0;

  const size_t rawTitleLen = (p.title != nullptr) ? std::strlen(p.title) : 0U;
  const size_t titleLen = (rawTitleLen > kMaxTitleLen) ? kMaxTitleLen : rawTitleLen;
  const size_t rawSenderLen = (p.senderName != nullptr) ? std::strlen(p.senderName) : 0U;
  const size_t senderLen = (rawSenderLen > kMaxSenderNameLen) ? kMaxSenderNameLen : rawSenderLen;
  const size_t passLen = (p.passphrase != nullptr) ? std::strlen(p.passphrase) : 0U;

  const bool sealedDrop = (p.mode == KeyMode::SealedDrop);
  if (sealedDrop && passLen == 0) return 0;
  if (!sealedDrop && (p.recipientX25519Pub32 == nullptr || p.ephPriv32 == nullptr)) return 0;

  const bool doSign = p.signNote && (p.senderEdSeed32 != nullptr) && (p.senderEdPub32 != nullptr);

  EnvelopeHeader hdr{};
  hdr.version = kEnvelopeVersion;
  hdr.flags = 0U;
  if (sealedDrop) hdr.flags |= kFlagSealedDrop;
  if (sealedDrop || passLen > 0) hdr.flags |= kFlagPassphrase;
  if (p.burnAfterRead) hdr.flags |= kFlagBurnAfterRead;
  if (doSign) hdr.flags |= kFlagSigned;
  hdr.noteId = p.noteId;
  hdr.ttlSec = p.ttlSec;
  std::memcpy(hdr.salt16, p.salt16, 16);

  uint8_t ephPriv[32]{};
  uint8_t shared[32]{};
  if (!sealedDrop) {
    std::memcpy(ephPriv, p.ephPriv32, 32);
    crypto::x25519Clamp(ephPriv);
    crypto::x25519PublicFromPrivate(hdr.ephPub32, ephPriv);
    crypto::x25519(shared, ephPriv, p.recipientX25519Pub32);
    // Reject all-zero low-order shared secret
    uint8_t acc = 0U;
    for (int i = 0; i < 32; ++i) acc |= shared[i];
    if (acc == 0U) {
      secureZero(ephPriv, sizeof(ephPriv));
      secureZero(shared, sizeof(shared));
      return 0;
    }
  } else if (p.ephPriv32 != nullptr) {
    // Fill ephPub32 with random bytes in SealedDrop mode so drops are indistinguishable on air
    std::memcpy(hdr.ephPub32, p.ephPriv32, 32);
  }

  // Assemble uncompressed inner plaintext in caller-supplied workspace (zero stack bloat)
  uint8_t* plainBuf = scratch.bufA;
  uint8_t* compBuf = scratch.bufB;
  size_t plainLen = 0U;
  plainBuf[plainLen++] = static_cast<uint8_t>(titleLen);
  plainBuf[plainLen++] = static_cast<uint8_t>(senderLen);
  detail::writeLe16(plainBuf + plainLen, static_cast<uint16_t>(bodyLen));
  plainLen += 2U;

  if (doSign) {
    uint8_t hdrPre[kHeaderSize]{};
    detail::encodeHeaderBytes(hdr, hdrPre);
    uint8_t dig32[32]{};
    detail::computeSignDigest(hdrPre, reinterpret_cast<const uint8_t*>(p.title), titleLen,
                              reinterpret_cast<const uint8_t*>(p.senderName), senderLen,
                              reinterpret_cast<const uint8_t*>(p.body), bodyLen, dig32);
    std::memcpy(plainBuf + plainLen, p.senderEdPub32, 32);
    plainLen += 32U;
    crypto::ed25519Sign(p.senderEdSeed32, p.senderEdPub32, dig32, 32U, plainBuf + plainLen);
    plainLen += 64U;
    secureZero(dig32, sizeof(dig32));
  }

  if (titleLen > 0) {
    std::memcpy(plainBuf + plainLen, p.title, titleLen);
    plainLen += titleLen;
  }
  if (senderLen > 0) {
    std::memcpy(plainBuf + plainLen, p.senderName, senderLen);
    plainLen += senderLen;
  }
  std::memcpy(plainBuf + plainLen, p.body, bodyLen);
  plainLen += bodyLen;

  // Opportunistic LZSS compression (only enabled when it actually shrinks payload)
  const uint8_t* payloadToEnc = plainBuf;
  size_t payloadLen = plainLen;
  const size_t compLen = detail::lzssCompress(plainBuf, plainLen, compBuf, kMaxPlainInnerLen);
  if (compLen > 0 && compLen < plainLen) {
    hdr.flags |= kFlagCompressed;
    payloadToEnc = compBuf;
    payloadLen = compLen;
  }

  const size_t totalLen = kHeaderSize + payloadLen + kTagSize;
  if (totalLen > outCap || totalLen > kMaxEnvelopeBytes) {
    secureZero(ephPriv, sizeof(ephPriv));
    secureZero(shared, sizeof(shared));
    secureZero(plainBuf, kMaxPlainInnerLen);
    secureZero(compBuf, kMaxPlainInnerLen);
    return 0;
  }

  hdr.cipherLen = static_cast<uint16_t>(payloadLen);
  uint8_t hdrBytes[kHeaderSize]{};
  detail::encodeHeaderBytes(hdr, hdrBytes);

  uint8_t aeadKey[32]{};
  uint8_t nonce13[13]{};
  detail::deriveAeadKey(hdrBytes, shared, p.passphrase, sealedDrop, hdr.needsPassphrase(), aeadKey);
  detail::deriveNonce13(hdr.noteId, hdr.salt16, nonce13);

  std::memcpy(outBlob, hdrBytes, kHeaderSize);
  const bool ok = crypto::aes256CcmEncrypt(aeadKey, nonce13, payloadToEnc, payloadLen,
                                           outBlob + kHeaderSize,
                                           outBlob + kHeaderSize + payloadLen);

  secureZero(ephPriv, sizeof(ephPriv));
  secureZero(shared, sizeof(shared));
  secureZero(aeadKey, sizeof(aeadKey));
  secureZero(nonce13, sizeof(nonce13));
  secureZero(plainBuf, kMaxPlainInnerLen);
  secureZero(compBuf, kMaxPlainInnerLen);

  return ok ? totalLen : 0U;
}

inline size_t sealNote(const SealParams& p, uint8_t* outBlob, size_t outCap) {
  CodecScratch local{};
  return sealNoteWithScratch(p, outBlob, outCap, local);
}

// ============================================================================
// Open (Verify Header-Bound AES-256-CCM + Decompress + Verify Ed25519 Sig)
// ============================================================================

inline bool openNoteWithScratch(const uint8_t* blob,
                                size_t blobLen,
                                const uint8_t* myX25519Priv32,
                                const uint8_t* myAltX25519Priv32,
                                const char* passphrase,
                                OpenedNote& out,
                                CodecScratch& scratch) {
  secureZero(&out, sizeof(out));
  EnvelopeHeader hdr{};
  if (!parseEnvelopeHeader(blob, blobLen, hdr)) return false;

  const size_t passLen = (passphrase != nullptr) ? std::strlen(passphrase) : 0U;
  if (hdr.needsPassphrase() && passLen == 0) return false;

  const uint8_t* cipher = blob + kHeaderSize;
  const uint8_t* tag8 = blob + kHeaderSize + hdr.cipherLen;

  uint8_t* decBuf = scratch.bufA;
  uint8_t* plainBuf = scratch.bufB;
  bool decrypted = false;

  auto tryDecryptWithShared = [&](const uint8_t* shared32) -> bool {
    uint8_t aeadKey[32]{};
    uint8_t nonce13[13]{};
    detail::deriveAeadKey(blob, shared32, passphrase, hdr.isSealedDrop(), hdr.needsPassphrase(),
                          aeadKey);
    detail::deriveNonce13(hdr.noteId, hdr.salt16, nonce13);
    const bool ok =
        crypto::aes256CcmDecrypt(aeadKey, nonce13, cipher, hdr.cipherLen, tag8, decBuf);
    secureZero(aeadKey, sizeof(aeadKey));
    secureZero(nonce13, sizeof(nonce13));
    return ok;
  };

  if (hdr.isSealedDrop()) {
    decrypted = tryDecryptWithShared(nullptr);
  } else {
    const uint8_t* keys[2] = {myX25519Priv32, myAltX25519Priv32};
    for (int k = 0; k < 2 && !decrypted; ++k) {
      if (keys[k] == nullptr) continue;
      uint8_t shared[32]{};
      crypto::x25519(shared, keys[k], hdr.ephPub32);
      decrypted = tryDecryptWithShared(shared);
      secureZero(shared, sizeof(shared));
    }
  }

  if (!decrypted) {
    secureZero(decBuf, kMaxPlainInnerLen);
    return false;
  }

  const uint8_t* inner = decBuf;
  size_t innerLen = hdr.cipherLen;
  if (hdr.isCompressed()) {
    innerLen = detail::lzssDecompress(decBuf, hdr.cipherLen, plainBuf, kMaxPlainInnerLen);
    if (innerLen < 4U) {
      secureZero(decBuf, kMaxPlainInnerLen);
      secureZero(plainBuf, kMaxPlainInnerLen);
      return false;
    }
    inner = plainBuf;
  }

  const size_t titleLen = inner[0];
  const size_t senderLen = inner[1];
  const size_t bodyLen = detail::readLe16(inner + 2);
  const size_t sigBlock = hdr.isSigned() ? 96U : 0U;

  if (titleLen > kMaxTitleLen || senderLen > kMaxSenderNameLen || bodyLen == 0 ||
      bodyLen > kMaxBodyLen || (4U + sigBlock + titleLen + senderLen + bodyLen) != innerLen) {
    secureZero(decBuf, kMaxPlainInnerLen);
    secureZero(plainBuf, kMaxPlainInnerLen);
    return false;
  }

  size_t pos = 4U;
  const uint8_t* sigPub = nullptr;
  const uint8_t* sig64 = nullptr;
  if (hdr.isSigned()) {
    sigPub = inner + pos;
    pos += 32U;
    sig64 = inner + pos;
    pos += 64U;
  }
  const uint8_t* titlePtr = inner + pos;
  pos += titleLen;
  const uint8_t* senderPtr = inner + pos;
  pos += senderLen;
  const uint8_t* bodyPtr = inner + pos;

  out.header = hdr;
  detail::copyCleanUtf8(titlePtr, titleLen, out.title, sizeof(out.title));
  detail::copyCleanUtf8(senderPtr, senderLen, out.senderName, sizeof(out.senderName));
  detail::copyCleanUtf8(bodyPtr, bodyLen, out.body, sizeof(out.body));

  if (hdr.isSigned()) {
    out.signaturePresent = true;
    std::memcpy(out.senderEdPub32, sigPub, 32);
    uint8_t dig32[32]{};
    // Mask kFlagCompressed when computing signature digest (signed before compression decision)
    uint8_t hdrForSig[kHeaderSize]{};
    std::memcpy(hdrForSig, blob, kHeaderSize);
    hdrForSig[5] &= static_cast<uint8_t>(~kFlagCompressed);
    detail::computeSignDigest(hdrForSig, titlePtr, titleLen, senderPtr, senderLen, bodyPtr, bodyLen,
                              dig32);
    out.signatureValid = crypto::ed25519Verify(sigPub, dig32, 32U, sig64);
    secureZero(dig32, sizeof(dig32));
  }

  secureZero(decBuf, kMaxPlainInnerLen);
  secureZero(plainBuf, kMaxPlainInnerLen);
  return true;
}

inline bool openNote(const uint8_t* blob,
                     size_t blobLen,
                     const uint8_t* myX25519Priv32,
                     const uint8_t* myAltX25519Priv32,
                     const char* passphrase,
                     OpenedNote& out) {
  CodecScratch local{};
  return openNoteWithScratch(blob, blobLen, myX25519Priv32, myAltX25519Priv32, passphrase, out,
                             local);
}

// ============================================================================
// LoRa Chunk & Selective ACK Framing ("OGSC" / "OGSA")
// ============================================================================

inline uint8_t computeChunkCount(size_t blobLen) {
  if (blobLen == 0 || blobLen > kMaxEnvelopeBytes) return 0U;
  return static_cast<uint8_t>((blobLen + kChunkDataMax - 1U) / kChunkDataMax);
}

inline size_t encodeChunkFrame(uint32_t noteId,
                               uint8_t chunkIdx,
                               uint8_t totalChunks,
                               bool wantAck,
                               const uint8_t* blob,
                               size_t blobLen,
                               uint8_t* outBuf,
                               size_t outCap) {
  if (blob == nullptr || outBuf == nullptr || totalChunks == 0 || totalChunks > kMaxChunks ||
      chunkIdx >= totalChunks) {
    return 0;
  }
  const size_t offset = static_cast<size_t>(chunkIdx) * kChunkDataMax;
  if (offset >= blobLen) return 0;
  size_t dLen = blobLen - offset;
  if (dLen > kChunkDataMax) dLen = kChunkDataMax;
  if (kChunkHeaderSize + dLen > outCap) return 0;

  outBuf[0] = 'O';
  outBuf[1] = 'G';
  outBuf[2] = 'S';
  outBuf[3] = 'C';
  outBuf[4] = 0x10U;  // v1 data chunk
  outBuf[5] = chunkIdx;
  outBuf[6] = totalChunks;
  outBuf[7] = wantAck ? kChunkFlagWantAck : 0U;
  detail::writeLe32(outBuf + 8, noteId);
  std::memcpy(outBuf + kChunkHeaderSize, blob + offset, dLen);
  return kChunkHeaderSize + dLen;
}

inline size_t encodeAckFrame(uint32_t noteId,
                             uint8_t totalChunks,
                             uint16_t receivedBitmask,
                             uint8_t* outBuf,
                             size_t outCap) {
  if (outBuf == nullptr || outCap < kAckFrameSize || totalChunks == 0 || totalChunks > kMaxChunks) {
    return 0;
  }
  outBuf[0] = 'O';
  outBuf[1] = 'G';
  outBuf[2] = 'S';
  outBuf[3] = 'A';
  outBuf[4] = 0x11U;  // v1 selective ACK
  outBuf[5] = totalChunks;
  detail::writeLe16(outBuf + 6, receivedBitmask);
  detail::writeLe32(outBuf + 8, noteId);
  return kAckFrameSize;
}

inline bool isSecureNoteWireFrame(const uint8_t* buf, size_t len) {
  if (buf == nullptr || len < kAckFrameSize) return false;
  return buf[0] == 'O' && buf[1] == 'G' && buf[2] == 'S' && (buf[3] == 'C' || buf[3] == 'A');
}

inline bool decodeChunkOrAckFrame(const uint8_t* buf, size_t len, ChunkView& out) {
  out = ChunkView{};
  if (!isSecureNoteWireFrame(buf, len)) return false;

  if (buf[3] == 'A') {
    if (len < kAckFrameSize || buf[4] != 0x11U) return false;
    out.isAck = true;
    out.totalChunks = buf[5];
    out.ackBitmask = detail::readLe16(buf + 6);
    out.noteId = detail::readLe32(buf + 8);
    return out.totalChunks > 0 && out.totalChunks <= kMaxChunks;
  }

  if (buf[3] == 'C') {
    if (len <= kChunkHeaderSize || buf[4] != 0x10U) return false;
    out.isAck = false;
    out.chunkIdx = buf[5];
    out.totalChunks = buf[6];
    out.flags = buf[7];
    out.noteId = detail::readLe32(buf + 8);
    out.data = buf + kChunkHeaderSize;
    out.dataLen = len - kChunkHeaderSize;
    if (out.totalChunks == 0 || out.totalChunks > kMaxChunks || out.chunkIdx >= out.totalChunks ||
        out.dataLen > kChunkDataMax) {
      return false;
    }
    return true;
  }
  return false;
}

inline uint16_t fullChunkMask(uint8_t totalChunks) {
  if (totalChunks == 0 || totalChunks > kMaxChunks) return 0U;
  return (totalChunks == 16U) ? 0xFFFFU : static_cast<uint16_t>((1U << totalChunks) - 1U);
}

// ============================================================================
// Armored String Codec ("OGSN1:<base64>") for Air-Gap / Web Console Import/Export
// ============================================================================

inline size_t encodeArmoredBlob(const uint8_t* blob, size_t blobLen, char* out, size_t outCap) {
  static constexpr char kB64[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  if (blob == nullptr || blobLen == 0 || out == nullptr) return 0;
  const size_t b64Len = ((blobLen + 2U) / 3U) * 4U;
  if (6U + b64Len + 1U > outCap) return 0;

  std::memcpy(out, "OGSN1:", 6U);
  size_t w = 6U;
  for (size_t i = 0; i < blobLen; i += 3U) {
    const uint32_t a = blob[i];
    const uint32_t b = (i + 1U < blobLen) ? blob[i + 1U] : 0U;
    const uint32_t c = (i + 2U < blobLen) ? blob[i + 2U] : 0U;
    const uint32_t tri = (a << 16) | (b << 8) | c;
    out[w++] = kB64[(tri >> 18) & 0x3FU];
    out[w++] = kB64[(tri >> 12) & 0x3FU];
    out[w++] = (i + 1U < blobLen) ? kB64[(tri >> 6) & 0x3FU] : '=';
    out[w++] = (i + 2U < blobLen) ? kB64[tri & 0x3FU] : '=';
  }
  out[w] = '\0';
  return w;
}

inline size_t decodeArmoredBlob(const char* text, uint8_t* out, size_t outCap) {
  if (text == nullptr || out == nullptr) return 0;
  // Skip leading whitespace
  while (*text == ' ' || *text == '\t' || *text == '\r' || *text == '\n') ++text;
  if (std::strncmp(text, "OGSN1:", 6U) == 0) {
    text += 6U;
  }

  auto val = [](char c) -> int {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+' || c == '-') return 62;
    if (c == '/' || c == '_') return 63;
    return -1;
  };

  uint8_t quad[4]{};
  size_t q = 0U;
  size_t pad = 0U;
  size_t w = 0U;
  for (const char* p = text; *p != '\0'; ++p) {
    const char c = *p;
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
    if (c == '=') {
      quad[q++] = 0;
      ++pad;
    } else {
      if (pad > 0) return 0;
      const int v = val(c);
      if (v < 0) return 0;
      quad[q++] = static_cast<uint8_t>(v);
    }
    if (q == 4U) {
      if (pad > 2U) return 0;
      const uint32_t tri = (static_cast<uint32_t>(quad[0]) << 18) |
                           (static_cast<uint32_t>(quad[1]) << 12) |
                           (static_cast<uint32_t>(quad[2]) << 6) |
                           static_cast<uint32_t>(quad[3]);
      if (w >= outCap) return 0;
      out[w++] = static_cast<uint8_t>((tri >> 16) & 0xFFU);
      if (pad < 2U) {
        if (w >= outCap) return 0;
        out[w++] = static_cast<uint8_t>((tri >> 8) & 0xFFU);
      }
      if (pad < 1U) {
        if (w >= outCap) return 0;
        out[w++] = static_cast<uint8_t>(tri & 0xFFU);
      }
      q = 0U;
      pad = 0U;
    }
  }
  if (q != 0U) return 0;
  EnvelopeHeader check{};
  if (!parseEnvelopeHeader(out, w, check)) return 0;
  return w;
}

}  // namespace lily::core::secnote
