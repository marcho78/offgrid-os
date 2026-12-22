#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "lily/core/crypto_primitives.hpp"
#include "lily/core/curve25519.hpp"
#include "lily/core/meshcore_codec.hpp"
#include "lily/core/meshtastic_codec.hpp"

namespace lily::core {

struct RepeaterConfig {
  static constexpr uint16_t kSchemaVersion = 2;

  uint16_t schemaVersion = kSchemaVersion;
  bool enabled = false;                // OFF by default; opt-in per device
  bool relayMeshCore = true;           // Relay MeshCore Flood, Direct & Trace frames
  bool relayMeshtastic = true;         // Relay Meshtastic frames when hop_limit > 0
  uint8_t maxFloodHops = 16;           // MeshCore max flood hop count (1..63)
  uint8_t maxDutyCyclePct = 10;        // Rolling 60s TX airtime cap (1..50%)
  uint8_t loopDetect = 2;              // 0=off, 1=minimal, 2=moderate (official default), 3=strict
  uint16_t localAdvertIntervalMin = 60;   // Zero-hop local neighbor advert (0=off, 10..720m)
  uint16_t advertIntervalMin = 180;       // Flood advert interval (0=manual only, 10..720m)
  char adminPassword[16] = "password";    // Official MeshCore remote repeater admin password
  char guestPassword[16] = "";            // Blank = allow guest read-only status/telemetry/neighbors
};

inline RepeaterConfig defaultRepeaterConfig() {
  return RepeaterConfig{};
}

inline RepeaterConfig sanitizeRepeaterConfig(RepeaterConfig cfg) {
  if (cfg.schemaVersion != RepeaterConfig::kSchemaVersion) {
    return defaultRepeaterConfig();
  }
  if (cfg.maxFloodHops < 1U) cfg.maxFloodHops = 1U;
  if (cfg.maxFloodHops > 63U) cfg.maxFloodHops = 63U;
  if (cfg.maxDutyCyclePct < 1U) cfg.maxDutyCyclePct = 1U;
  if (cfg.maxDutyCyclePct > 50U) cfg.maxDutyCyclePct = 50U;
  if (cfg.loopDetect > 3U) cfg.loopDetect = 2U;
  if (cfg.localAdvertIntervalMin > 0U && cfg.localAdvertIntervalMin < 10U) {
    cfg.localAdvertIntervalMin = 10U;
  }
  if (cfg.localAdvertIntervalMin > 720U) cfg.localAdvertIntervalMin = 720U;
  if (cfg.advertIntervalMin > 0U && cfg.advertIntervalMin < 10U) cfg.advertIntervalMin = 10U;
  if (cfg.advertIntervalMin > 720U) cfg.advertIntervalMin = 720U;
  cfg.adminPassword[sizeof(cfg.adminPassword) - 1] = '\0';
  cfg.guestPassword[sizeof(cfg.guestPassword) - 1] = '\0';
  if (cfg.adminPassword[0] == '\0') {
    std::strcpy(cfg.adminPassword, "password");
  }
  return cfg;
}

struct RepeaterStats {
  uint32_t rxConsidered = 0;
  uint32_t relayedFlood = 0;
  uint32_t relayedDirect = 0;
  uint32_t droppedDup = 0;
  uint32_t droppedLoop = 0;
  uint32_t droppedMaxHops = 0;
  uint32_t droppedDuty = 0;
  uint32_t droppedQueue = 0;
  uint32_t advertsSent = 0;
  uint32_t remoteLogins = 0;
  uint32_t remoteRequests = 0;
  uint32_t totalTxAirtimeMs = 0;
  uint32_t airtimeMs60s = 0;
  uint8_t dutyPct = 0;
};

namespace repeater {

// Official MeshCore Repeater protocol constants (examples/simple_repeater/MyMesh.cpp)
inline constexpr uint8_t kFirmwareVerLevel = 2;
inline constexpr uint8_t kPermAclRoleMask = 0x03;
inline constexpr uint8_t kPermAclGuest = 0x00;
inline constexpr uint8_t kPermAclReadOnly = 0x01;
inline constexpr uint8_t kPermAclReadWrite = 0x02;
inline constexpr uint8_t kPermAclAdmin = 0x03;

inline constexpr uint8_t kReqTypeGetStatus = 0x01;
inline constexpr uint8_t kReqTypeKeepAlive = 0x02;
inline constexpr uint8_t kReqTypeGetTelemetryData = 0x03;
inline constexpr uint8_t kReqTypeGetAccessList = 0x05;
inline constexpr uint8_t kReqTypeGetNeighbours = 0x06;
inline constexpr uint8_t kReqTypeGetOwnerInfo = 0x07;

inline constexpr uint8_t kAnonReqTypeRegions = 0x01;
inline constexpr uint8_t kAnonReqTypeOwner = 0x02;
inline constexpr uint8_t kAnonReqTypeBasic = 0x03;

inline constexpr uint8_t kRespServerLoginOk = 0x00;
inline constexpr uint8_t kTxtTypePlain = 0x00;
inline constexpr uint8_t kTxtTypeCliData = 0x01;
inline constexpr uint8_t kTxtTypeSignedPlain = 0x02;
inline constexpr uint8_t kTxtTypeCliCommand = 0x03;

enum class RelayDecision : uint8_t {
  Ignore = 0,      // Not a relayable packet (own packet, destination reached, control, invalid)
  MaxHops = 1,     // Exceeded max hop limit or max wire length
  Looped = 2,      // Rejected by official full-path loop detector
  RelayFlood = 3,  // Rebroadcast flood frame with SNR-weighted backoff
  RelayDirect = 4, // Forward direct-routed or trace frame with fast priority
};

inline uint64_t fnv1a64Init() {
  return 14695981039346656037ULL;
}

inline uint64_t fnv1a64Update(uint64_t h, const uint8_t* data, size_t len) {
  if (data == nullptr) return h;
  for (size_t i = 0; i < len; ++i) {
    h ^= static_cast<uint64_t>(data[i]);
    h *= 1099511628211ULL;
  }
  return h;
}

inline uint64_t fnv1a64Byte(uint64_t h, uint8_t b) {
  h ^= static_cast<uint64_t>(b);
  return h * 1099511628211ULL;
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

// Ring deduplication table keyed by 64-bit canonical packet digest (path-independent).
template <size_t Cap = 128>
class DedupCache {
 public:
  void clear() {
    head_ = 0;
    count_ = 0;
    std::memset(keys_, 0, sizeof(keys_));
  }

  bool contains(uint64_t key) const {
    if (key == 0ULL) return false;
    const size_t n = count_ < Cap ? count_ : Cap;
    for (size_t i = 0; i < n; ++i) {
      if (keys_[i] == key) return true;
    }
    return false;
  }

  bool checkAndInsert(uint64_t key) {
    if (key == 0ULL) return false;
    if (contains(key)) return true;
    keys_[head_] = key;
    head_ = (head_ + 1U) % Cap;
    if (count_ < Cap) ++count_;
    return false;
  }

 private:
  uint64_t keys_[Cap]{};
  size_t head_ = 0;
  size_t count_ = 0;
};

// Rolling 60-second airtime duty-cycle tracker (6 x 10-second buckets).
class AirtimeDutyTracker {
 public:
  static constexpr uint32_t kBucketMs = 10000U;
  static constexpr size_t kBuckets = 6U;

  void reset(uint32_t nowMs = 0) {
    std::memset(bucketMs_, 0, sizeof(bucketMs_));
    lastBucketIdx_ = nowMs / kBucketMs;
  }

  void advance(uint32_t nowMs) {
    const uint32_t cur = nowMs / kBucketMs;
    if (cur <= lastBucketIdx_) return;
    const uint32_t delta = cur - lastBucketIdx_;
    if (delta >= kBuckets) {
      std::memset(bucketMs_, 0, sizeof(bucketMs_));
    } else {
      for (uint32_t step = 1; step <= delta; ++step) {
        bucketMs_[(lastBucketIdx_ + step) % kBuckets] = 0U;
      }
    }
    lastBucketIdx_ = cur;
  }

  void recordTx(uint32_t nowMs, uint32_t airtimeMs) {
    advance(nowMs);
    bucketMs_[lastBucketIdx_ % kBuckets] += airtimeMs;
  }

  uint32_t windowAirtimeMs(uint32_t nowMs) {
    advance(nowMs);
    uint32_t sum = 0;
    for (size_t i = 0; i < kBuckets; ++i) sum += bucketMs_[i];
    return sum;
  }

  uint8_t dutyPct(uint32_t nowMs) {
    const uint32_t sum = windowAirtimeMs(nowMs);
    const uint32_t pct = (sum * 100U) / (kBucketMs * kBuckets);
    return static_cast<uint8_t>(pct > 100U ? 100U : pct);
  }

  bool canTransmit(uint32_t nowMs, uint32_t estAirtimeMs, uint8_t maxDutyPct) {
    const uint32_t capMs = (kBucketMs * kBuckets * static_cast<uint32_t>(maxDutyPct)) / 100U;
    return (windowAirtimeMs(nowMs) + estAirtimeMs) <= capMs;
  }

 private:
  uint32_t bucketMs_[kBuckets]{};
  uint32_t lastBucketIdx_ = 0;
};

inline bool isRelayableMeshCoreFloodPayload(meshcore::PayloadType pt) {
  switch (pt) {
    case meshcore::PayloadType::Req:
    case meshcore::PayloadType::Response:
    case meshcore::PayloadType::TxtMsg:
    case meshcore::PayloadType::Ack:
    case meshcore::PayloadType::Advert:
    case meshcore::PayloadType::GrpTxt:
    case meshcore::PayloadType::GrpData:
    case meshcore::PayloadType::AnonReq:
    case meshcore::PayloadType::Path:
      return true;
    default:
      return false;
  }
}

// Official MeshCore full-path loop detection (examples/simple_repeater/MyMesh.cpp lines 524-539)
inline bool isMeshCorePathLooped(const uint8_t* path,
                                 uint8_t hopCount,
                                 uint8_t hashSize,
                                 const uint8_t myEdPub32[32],
                                 uint8_t loopDetectLevel) {
  if (loopDetectLevel == 0U || path == nullptr || myEdPub32 == nullptr || hopCount == 0U ||
      hashSize == 0U || hashSize > 4U) {
    return false;
  }
  static constexpr uint8_t kMinLimits[5] = {0, 4, 2, 1, 1};
  static constexpr uint8_t kModLimits[5] = {0, 2, 1, 1, 1};
  static constexpr uint8_t kStrLimits[5] = {0, 1, 1, 1, 1};
  const uint8_t limit = (loopDetectLevel == 1U)
                            ? kMinLimits[hashSize]
                            : ((loopDetectLevel == 2U) ? kModLimits[hashSize] : kStrLimits[hashSize]);

  uint8_t count = 0;
  for (uint8_t i = 0; i < hopCount; ++i) {
    if (std::memcmp(path + static_cast<size_t>(i) * hashSize, myEdPub32, hashSize) == 0) {
      ++count;
      if (count >= limit) return true;
    }
  }
  return false;
}

// Transforms an incoming MeshCore RF packet for repeater forwarding (matching MeshCore Mesh.cpp).
inline RelayDecision prepareMeshCoreRelay(const uint8_t* raw,
                                          size_t rawLen,
                                          const uint8_t myEdPub32[32],
                                          float rxSnrDb,
                                          uint8_t maxFloodHops,
                                          uint8_t* outBuf,
                                          size_t outCap,
                                          size_t& outLen,
                                          uint64_t& outDedupKey,
                                          uint8_t loopDetectLevel = 2U) {
  outLen = 0;
  outDedupKey = 0;
  if (raw == nullptr || myEdPub32 == nullptr || outBuf == nullptr || rawLen < 3 || rawLen > 255) {
    return RelayDecision::Ignore;
  }

  meshcore::FrameView fv{};
  if (!meshcore::parseFrame(raw, rawLen, fv) || fv.payload == nullptr || fv.payloadLen == 0) {
    return RelayDecision::Ignore;
  }

  const size_t pathLenPos = fv.hasTransportCodes ? 5U : 1U;
  if (pathLenPos >= rawLen) return RelayDecision::Ignore;

  // Canonical dedup digest: payloadType + payload bytes (independent of route/path hops)
  uint64_t h = fnv1a64Init();
  h = fnv1a64Byte(h, 0x4DU);
  h = fnv1a64Byte(h, static_cast<uint8_t>(fv.payloadType));
  if (fv.payloadType == meshcore::PayloadType::Trace) {
    h = fnv1a64Byte(h, fv.hopCount);
  }
  h = fnv1a64Update(h, fv.payload, fv.payloadLen);
  outDedupKey = (h == 0ULL) ? 1ULL : h;

  const bool isDirect = (fv.routeType == meshcore::RouteType::Direct ||
                         fv.routeType == meshcore::RouteType::TransportDirect);
  const bool isFlood = (fv.routeType == meshcore::RouteType::Flood ||
                        fv.routeType == meshcore::RouteType::TransportFlood);

  // 1. Direct TRACE packet: append SNR byte if we are the next expected hop
  if (isDirect && fv.payloadType == meshcore::PayloadType::Trace) {
    if (fv.payloadLen < 10U) return RelayDecision::Ignore;
    const uint8_t flags = fv.payload[8];
    const uint8_t pathSzBits = flags & 0x03U;
    const size_t entrySize = static_cast<size_t>(1U << pathSzBits);
    const size_t traceHashesLen = fv.payloadLen - 9U;
    const size_t offset = static_cast<size_t>(fv.hopCount) * entrySize;
    if (offset + entrySize > traceHashesLen) return RelayDecision::Ignore;
    if (std::memcmp(fv.payload + 9U + offset, myEdPub32, entrySize) != 0) {
      return RelayDecision::Ignore;
    }
    if (fv.hopCount >= 63U || rawLen + 1U > outCap || rawLen + 1U > 255U) {
      return RelayDecision::MaxHops;
    }
    int32_t snrQ = static_cast<int32_t>(rxSnrDb * 4.0f);
    if (snrQ < -128) snrQ = -128;
    if (snrQ > 127) snrQ = 127;

    std::memcpy(outBuf, raw, pathLenPos);
    outBuf[pathLenPos] = static_cast<uint8_t>(fv.hopCount + 1U);
    const size_t pathStart = pathLenPos + 1U;
    if (fv.pathByteLen > 0) {
      std::memcpy(outBuf + pathStart, raw + pathStart, fv.pathByteLen);
    }
    outBuf[pathStart + fv.pathByteLen] = static_cast<uint8_t>(static_cast<int8_t>(snrQ));
    std::memcpy(outBuf + pathStart + fv.pathByteLen + 1U, fv.payload, fv.payloadLen);
    outLen = rawLen + 1U;
    return RelayDecision::RelayDirect;
  }

  // 2. Direct source-routed packet: forward ONLY if our node hash is at the head of path
  if (isDirect) {
    if (fv.payloadType == meshcore::PayloadType::Control || fv.hopCount == 0U ||
        fv.pathByteLen < fv.pathHashSize) {
      return RelayDecision::Ignore;
    }
    if (std::memcmp(fv.path, myEdPub32, fv.pathHashSize) != 0) {
      return RelayDecision::Ignore;
    }
    const uint8_t newHops = static_cast<uint8_t>(fv.hopCount - 1U);
    const size_t newPathBytes = static_cast<size_t>(newHops) * static_cast<size_t>(fv.pathHashSize);
    const size_t newLen = pathLenPos + 1U + newPathBytes + fv.payloadLen;
    if (newLen > outCap || newLen > 255U) return RelayDecision::MaxHops;

    std::memcpy(outBuf, raw, pathLenPos);
    outBuf[pathLenPos] = static_cast<uint8_t>((raw[pathLenPos] & 0xC0U) | (newHops & 0x3FU));
    const size_t pathStart = pathLenPos + 1U;
    if (newPathBytes > 0) {
      std::memcpy(outBuf + pathStart, fv.path + fv.pathHashSize, newPathBytes);
    }
    std::memcpy(outBuf + pathStart + newPathBytes, fv.payload, fv.payloadLen);
    outLen = newLen;
    return RelayDecision::RelayDirect;
  }

  // 3. Flood / TransportFlood packet: append our node hash and retransmit
  if (!isFlood || !isRelayableMeshCoreFloodPayload(fv.payloadType)) {
    return RelayDecision::Ignore;
  }

  if (fv.payloadType == meshcore::PayloadType::Advert && fv.payloadLen >= 32U &&
      std::memcmp(fv.payload, myEdPub32, 32U) == 0) {
    return RelayDecision::Ignore;
  }

  // Official full-path loop detection + immediate last-hop guard
  if (isMeshCorePathLooped(fv.path, fv.hopCount, fv.pathHashSize, myEdPub32, loopDetectLevel)) {
    return RelayDecision::Looped;
  }
  if (fv.hopCount > 0U && fv.pathByteLen >= fv.pathHashSize &&
      std::memcmp(fv.path + fv.pathByteLen - fv.pathHashSize, myEdPub32, fv.pathHashSize) == 0) {
    return RelayDecision::Looped;
  }

  const uint8_t effMaxHops = (maxFloodHops >= 1U && maxFloodHops <= 63U) ? maxFloodHops : 16U;
  if (fv.hopCount >= effMaxHops || fv.hopCount >= 63U ||
      (static_cast<size_t>(fv.hopCount + 1U) * static_cast<size_t>(fv.pathHashSize)) > 64U) {
    return RelayDecision::MaxHops;
  }

  const size_t newLen = rawLen + fv.pathHashSize;
  if (newLen > outCap || newLen > 255U) {
    return RelayDecision::MaxHops;
  }

  const uint8_t newHops = static_cast<uint8_t>(fv.hopCount + 1U);
  std::memcpy(outBuf, raw, pathLenPos);
  outBuf[pathLenPos] = static_cast<uint8_t>((raw[pathLenPos] & 0xC0U) | (newHops & 0x3FU));
  const size_t pathStart = pathLenPos + 1U;
  if (fv.pathByteLen > 0) {
    std::memcpy(outBuf + pathStart, fv.path, fv.pathByteLen);
  }
  std::memcpy(outBuf + pathStart + fv.pathByteLen, myEdPub32, fv.pathHashSize);
  std::memcpy(outBuf + pathStart + fv.pathByteLen + fv.pathHashSize, fv.payload, fv.payloadLen);
  outLen = newLen;
  return RelayDecision::RelayFlood;
}

// Transforms an incoming Meshtastic RF packet for repeater rebroadcast (exact Meshtastic 2.7 wire).
inline RelayDecision prepareMeshtasticRelay(const uint8_t* raw,
                                            size_t rawLen,
                                            uint32_t myNodeId,
                                            uint8_t* outBuf,
                                            size_t outCap,
                                            size_t& outLen,
                                            uint64_t& outDedupKey) {
  outLen = 0;
  outDedupKey = 0;
  if (raw == nullptr || outBuf == nullptr || rawLen <= meshtastic::kHeaderSize || rawLen > 255U ||
      rawLen > outCap) {
    return RelayDecision::Ignore;
  }

  meshtastic::PacketHeader hdr{};
  if (!meshtastic::decodeHeader(raw, rawLen, hdr)) {
    return RelayDecision::Ignore;
  }
  if (hdr.from == 0U || hdr.from == myNodeId || hdr.to == myNodeId) {
    return RelayDecision::Ignore;
  }
  if (hdr.hopLimit == 0U) {
    return RelayDecision::MaxHops;
  }

  uint64_t h = fnv1a64Init();
  h = fnv1a64Byte(h, 0x54U);
  h = fnv1a64Update(h, raw + 4, 8);
  outDedupKey = (h == 0ULL) ? 1ULL : h;

  std::memcpy(outBuf, raw, rawLen);
  const uint8_t newHopLimit = static_cast<uint8_t>((hdr.hopLimit - 1U) & 0x07U);
  outBuf[12] = static_cast<uint8_t>((outBuf[12] & ~0x07U) | newHopLimit);
  outBuf[15] = static_cast<uint8_t>(myNodeId & 0xFFU);
  outLen = rawLen;
  return RelayDecision::RelayFlood;
}

// SNR-weighted polite contention backoff (ms)
inline uint32_t computeRelayBackoffMs(float snrDb,
                                      uint32_t estAirtimeMs,
                                      bool isDirect,
                                      uint8_t randByte) {
  const uint32_t slot = estAirtimeMs < 60U ? 60U : (estAirtimeMs > 300U ? 300U : estAirtimeMs);
  if (isDirect) {
    return 40U + (static_cast<uint32_t>(randByte) % 90U);
  }
  int32_t snrScore = static_cast<int32_t>(snrDb) + 12;
  if (snrScore < 0) snrScore = 0;
  if (snrScore > 24) snrScore = 24;
  const uint32_t baseMs = 140U + (static_cast<uint32_t>(snrScore) * slot) / 10U;
  const uint32_t jitterMs = (static_cast<uint32_t>(randByte) * slot) / 256U;
  return baseMs + jitterMs;
}

// ============================================================================
// Official MeshCore Remote Repeater Server Wire Encoders / Decoders
// (matches examples/simple_repeater/MyMesh.cpp & MyMesh.h byte-for-byte)
// ============================================================================

struct WireRepeaterStatus {
  uint16_t battMilliVolts = 0;
  uint16_t txQueueLen = 0;
  int16_t noiseFloorDbm = -120;
  int16_t lastRssiDbm = -120;
  uint32_t packetsRecv = 0;
  uint32_t packetsSent = 0;
  uint32_t totalAirTimeSec = 0;
  uint32_t totalUpTimeSec = 0;
  uint32_t sentFlood = 0;
  uint32_t sentDirect = 0;
  uint32_t recvFlood = 0;
  uint32_t recvDirect = 0;
  uint16_t errEvents = 0;
  int16_t lastSnrQ4 = 0;
  uint16_t directDups = 0;
  uint16_t floodDups = 0;
  uint32_t totalRxAirTimeSec = 0;
  uint32_t recvErrors = 0;
};

// Encodes [senderTimestamp:4B][RepeaterStats:56B] = 60 bytes total
inline size_t encodeRepeaterStatusPayload(uint32_t senderTimestamp,
                                          const WireRepeaterStatus& st,
                                          uint8_t* out,
                                          size_t cap) {
  if (out == nullptr || cap < 60U) return 0;
  size_t pos = 0;
  writeLe32(out + pos, senderTimestamp); pos += 4;
  writeLe16(out + pos, st.battMilliVolts); pos += 2;
  writeLe16(out + pos, st.txQueueLen); pos += 2;
  writeLe16(out + pos, static_cast<uint16_t>(st.noiseFloorDbm)); pos += 2;
  writeLe16(out + pos, static_cast<uint16_t>(st.lastRssiDbm)); pos += 2;
  writeLe32(out + pos, st.packetsRecv); pos += 4;
  writeLe32(out + pos, st.packetsSent); pos += 4;
  writeLe32(out + pos, st.totalAirTimeSec); pos += 4;
  writeLe32(out + pos, st.totalUpTimeSec); pos += 4;
  writeLe32(out + pos, st.sentFlood); pos += 4;
  writeLe32(out + pos, st.sentDirect); pos += 4;
  writeLe32(out + pos, st.recvFlood); pos += 4;
  writeLe32(out + pos, st.recvDirect); pos += 4;
  writeLe16(out + pos, st.errEvents); pos += 2;
  writeLe16(out + pos, static_cast<uint16_t>(st.lastSnrQ4)); pos += 2;
  writeLe16(out + pos, st.directDups); pos += 2;
  writeLe16(out + pos, st.floodDups); pos += 2;
  writeLe32(out + pos, st.totalRxAirTimeSec); pos += 4;
  writeLe32(out + pos, st.recvErrors); pos += 4;
  return pos;  // 60 bytes
}

// Encodes 13-byte RESP_SERVER_LOGIN_OK reply payload (matches MyMesh::handleLoginReq lines 155-164)
inline size_t encodeRepeaterLoginOkPayload(uint32_t nowSec,
                                           bool isAdmin,
                                           uint8_t permissions,
                                           uint32_t randBlob,
                                           uint8_t* out,
                                           size_t cap) {
  if (out == nullptr || cap < 13U) return 0;
  writeLe32(out, nowSec);
  out[4] = kRespServerLoginOk;
  out[5] = 0U;  // legacy keep-alive
  out[6] = isAdmin ? 1U : 0U;
  out[7] = permissions;
  writeLe32(out + 8, randBlob);
  out[12] = kFirmwareVerLevel;
  return 13U;
}

// Encodes [senderTimestamp:4B][CayenneLPP self voltage:4B] = 8 bytes
inline size_t encodeRepeaterTelemetryPayload(uint32_t senderTimestamp,
                                             uint16_t batteryMv,
                                             uint8_t* out,
                                             size_t cap) {
  if (out == nullptr || cap < 8U) return 0;
  writeLe32(out, senderTimestamp);
  const uint16_t cV = static_cast<uint16_t>(batteryMv / 10U);
  out[4] = 0x01;  // TELEM_CHANNEL_SELF
  out[5] = 0x74;  // LPP_VOLTAGE (0.01V BE)
  out[6] = static_cast<uint8_t>((cV >> 8) & 0xFFU);
  out[7] = static_cast<uint8_t>(cV & 0xFFU);
  return 8U;
}

// Decrypts PAYLOAD_TYPE_ANON_REQ payload: [destHash:1B][senderPub:32B][MAC:2B][AES-128-ECB]
inline size_t decryptMeshCoreAnonReq(const uint8_t* payload,
                                     size_t payloadLen,
                                     const uint8_t myEdScalar32[32],
                                     const uint8_t myEdPub32[32],
                                     uint8_t outSenderPub32[32],
                                     uint8_t outSharedSecret32[32],
                                     uint8_t* outPlain,
                                     size_t outPlainCap) {
  if (payload == nullptr || myEdScalar32 == nullptr || myEdPub32 == nullptr ||
      outSenderPub32 == nullptr || outSharedSecret32 == nullptr || outPlain == nullptr) {
    return 0;
  }
  if (payloadLen < 1U + 32U + meshcore::kCipherMacSize + meshcore::kCipherBlockSize) return 0;
  if (payload[0] != myEdPub32[0]) return 0;

  std::memcpy(outSenderPub32, payload + 1, 32);
  uint8_t senderX25519[32]{};
  crypto::ed25519PubToX25519(senderX25519, outSenderPub32);
  crypto::x25519(outSharedSecret32, myEdScalar32, senderX25519);
  return meshcore::detail::macThenDecrypt(outSharedSecret32, 32, payload + 33, payloadLen - 33,
                                          outPlain, outPlainCap);
}

// Decrypts PAYLOAD_TYPE_REQ / PAYLOAD_TYPE_TXT_MSG payload using known 32B shared secret
inline size_t decryptMeshCorePeerPayload(const uint8_t* payload,
                                         size_t payloadLen,
                                         const uint8_t sharedSecret32[32],
                                         uint8_t* outPlain,
                                         size_t outPlainCap) {
  if (payload == nullptr || sharedSecret32 == nullptr || outPlain == nullptr) return 0;
  if (payloadLen < 2U + meshcore::kCipherMacSize + meshcore::kCipherBlockSize) return 0;
  return meshcore::detail::macThenDecrypt(sharedSecret32, 32, payload + 2, payloadLen - 2,
                                          outPlain, outPlainCap);
}

// Encodes encrypted MeshCore Flood PAYLOAD_TYPE_RESPONSE or PAYLOAD_TYPE_TXT_MSG wire packet
inline size_t encodeRepeaterDatagram(meshcore::PayloadType pt,
                                     uint8_t destHash,
                                     uint8_t srcHash,
                                     const uint8_t sharedSecret32[32],
                                     const uint8_t* plain,
                                     size_t plainLen,
                                     uint8_t* outWire,
                                     size_t outCap) {
  if (sharedSecret32 == nullptr || plain == nullptr || plainLen == 0 || outWire == nullptr ||
      outCap < 24U) {
    return 0;
  }
  outWire[0] = static_cast<uint8_t>((static_cast<uint8_t>(pt) << 2) |
                                    static_cast<uint8_t>(meshcore::RouteType::Flood));
  outWire[1] = 0x00;  // path_len = 0
  outWire[2] = destHash;
  outWire[3] = srcHash;
  const size_t macEncLen =
      meshcore::detail::encryptThenMac(sharedSecret32, 32, plain, plainLen, outWire + 4, outCap - 4);
  if (macEncLen == 0) return 0;
  return 4U + macEncLen;
}

inline size_t encodeRepeaterCliReplyPacket(uint8_t destHash,
                                           uint8_t srcHash,
                                           const uint8_t sharedSecret32[32],
                                           uint32_t nowSec,
                                           const char* replyText,
                                           uint8_t* outWire,
                                           size_t outCap) {
  if (replyText == nullptr) return 0;
  uint8_t plain[176]{};
  writeLe32(plain, nowSec);
  plain[4] = static_cast<uint8_t>(kTxtTypeCliData << 2);
  size_t tlen = std::strlen(replyText);
  if (tlen > sizeof(plain) - 6U) tlen = sizeof(plain) - 6U;
  std::memcpy(plain + 5, replyText, tlen);
  return encodeRepeaterDatagram(meshcore::PayloadType::TxtMsg, destHash, srcHash, sharedSecret32,
                                plain, 5U + tlen, outWire, outCap);
}

}  // namespace repeater
}  // namespace lily::core
