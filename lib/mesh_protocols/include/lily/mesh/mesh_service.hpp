#pragma once

#include <cstddef>
#include <cstdint>
#include "lily/bsp/bsp.hpp"
#include "lily/core/mesh_types.hpp"
#include "lily/core/meshcore_codec.hpp"
#include "lily/core/meshtastic_codec.hpp"
#include "lily/core/mqtt_protocol.hpp"
#include "lily/core/repeater_engine.hpp"
#include "lily/core/result.hpp"
#include "lily/core/reticulum_codec.hpp"
#include "lily/core/rnode_protocol.hpp"
#include "lily/radio/radio_service.hpp"

namespace lily::mesh {

using PositionProviderFn = bool (*)(core::PositionSample& out, void* ctx);
using MeshMessageCallback = void (*)(const core::MeshMessage& msg, void* ctx);
using MeshRawDataCallback = void (*)(core::MeshProtocol proto,
                                     uint32_t fromNode,
                                     const uint8_t* data,
                                     size_t len,
                                     float rssiDbm,
                                     float snrDb,
                                     uint8_t hops,
                                     void* ctx);
using MeshRoutingAckCallback = void (*)(uint32_t requestId,
                                        uint32_t errorReason,
                                        uint32_t fromNode,
                                        void* ctx);
using MeshPeerUpdatedCallback = void (*)(const core::MeshPeer& peer, void* ctx);
using MeshMqttUplinkCallback = void (*)(const char* channelId,
                                        const uint8_t* wirePacket,
                                        size_t wireLen,
                                        bool isOwnPacket,
                                        void* ctx);
using MeshReticulumTcpTxCallback = bool (*)(const uint8_t* rnsRaw, size_t len, void* ctx);

struct MeshIdentity {
  static constexpr uint16_t kVersion = 1;

  uint16_t version = kVersion;
  uint32_t meshtasticNodeId = 0;
  uint8_t x25519Priv[32]{};
  uint8_t x25519Pub[32]{};
  uint8_t ed25519Seed[32]{};
  uint8_t ed25519Pub[32]{};
  uint8_t ed25519Scalar[32]{};
};

struct MeshtasticSlotSpec {
  uint8_t role = 0;  // 0=DISABLED, 1=PRIMARY, 2=SECONDARY
  char name[24]{};
  uint8_t psk[32]{};
  size_t pskLen = 0;
};

enum class TraceStatus : uint8_t {
  Idle = 0,
  Pending = 1,
  Done = 2,
  Timeout = 3,
};

struct TraceResult {
  TraceStatus status = TraceStatus::Idle;
  core::MeshProtocol protocol = core::MeshProtocol::Meshtastic;
  uint32_t targetNodeId = 0;
  char targetName[28]{};
  uint32_t startedMs = 0;
  uint32_t rttMs = 0;
  uint32_t requestId = 0;
  uint32_t traceTag = 0;
  uint32_t hopsTowards[8]{};
  int8_t snrTowards[8]{};  // Q4 (snrDb = val / 4.0f; -128 = unknown)
  uint8_t hopsTowardsCount = 0;
  uint8_t snrTowardsCount = 0;
  uint32_t hopsBack[8]{};
  int8_t snrBack[8]{};     // Q4
  uint8_t hopsBackCount = 0;
  uint8_t snrBackCount = 0;
  float rxSnrDb = 0.0f;
  float rxRssiDbm = 0.0f;
  char error[64]{};
};

// Lightweight parallel sidecar for repeater hop IDs & Meshtastic Data.reply_id
// (RAM-only, keeps sizeof(MeshMessage) ABI 100% intact for LittleFS/NVS compatibility)
struct MessageRoute {
  uint8_t hopHashCount = 0;
  uint8_t hopHashes[8]{};
  uint32_t replyToPacketId = 0;
};

class MeshService {
 public:
#if defined(LILYOS_COMPACT_RAM)
  static constexpr size_t kMaxChannels = 24;
  static constexpr size_t kMaxPeers = 40;
  static constexpr size_t kMaxMessages = 32;
  static constexpr size_t kMaxHeardHints = 12;
  static constexpr size_t kDedupCap = 64;
  static constexpr size_t kRelayQueueCap = 4;
  static constexpr size_t kRelayDedupCap = 64;
  static constexpr size_t kMaxRepeaterClients = 6;
  static constexpr size_t kMaxRepeaterNeighbors = 12;
  static constexpr size_t kMaxRnsPeers = 16;
  static constexpr size_t kMaxRnsTcpPeers = 10;
  static constexpr size_t kMaxRnsLinks = 2;
  static constexpr size_t kRnsTxQueueCap = 2;
  static constexpr size_t kMaxRnsLocalAnnCache = 4;
#else
  static constexpr size_t kMaxChannels = 48;
  static constexpr size_t kMaxPeers = 160;
  static constexpr size_t kMaxMessages = 96;
  static constexpr size_t kMaxHeardHints = 16;
  static constexpr size_t kDedupCap = 128;
  static constexpr size_t kRelayQueueCap = 8;
  static constexpr size_t kRelayDedupCap = 128;
  static constexpr size_t kMaxRepeaterClients = 8;
  static constexpr size_t kMaxRepeaterNeighbors = 24;
  static constexpr size_t kMaxRnsPeers = 48;
  static constexpr size_t kMaxRnsTcpPeers = 32;
  static constexpr size_t kMaxRnsLinks = 4;
  static constexpr size_t kRnsTxQueueCap = 4;
  static constexpr size_t kMaxRnsLocalAnnCache = 8;
#endif
  static constexpr size_t kMaxRnsAnnRaw = 320;

  core::Error init(bsp::Bsp& bsp, radio::RadioService& radio);
  void tick(uint32_t nowMs);

  // Called by RadioService callbacks wired in main.cpp
  void handleRxPacket(const radio::RadioPacket& pkt);
  void handleTxDone(uint32_t airtimeMs, bool ok);
  // Display-only Meshtastic MQTT ingress (NEVER retransmitted onto LoRa RF)
  bool handleMeshtasticMqttRx(const core::mqtt::ServiceEnvelopeParsed& env);
  // Opt-in Reticulum TCP Hub ingress (NEVER retransmitted onto LoRa RF)
  void handleReticulumTcpPacket(const uint8_t* raw, size_t len);
  bool sendReticulumTunnelSynthesizeOverTcp();
  bool sendReticulumAnnounceOverTcp();

  // Keeps default Meshtastic primary channel synced with active RadioConfig preset
  void syncDefaultMeshtasticChannel();

  // Active protocol inferred from RadioConfig (RawLoRa defaults UI view to Meshtastic)
  core::MeshProtocol activeProtocol() const;

  // Channel management
  core::Error addMeshtasticChannel(const char* name, const char* keyStr, uint8_t* outId = nullptr);
  core::Error addMeshtasticChannelRaw(const char* name,
                                      const uint8_t* expandedPsk,
                                      size_t pskLen,
                                      uint8_t* outId = nullptr);
  core::Error applyMeshtasticChannelTable(const MeshtasticSlotSpec slots[8]);
  core::Error addMeshCoreHashtagChannel(const char* name, uint8_t* outId = nullptr);
  core::Error addMeshCorePskChannel(const char* name, const char* keyStr, uint8_t* outId = nullptr);
  core::Error removeChannel(uint8_t channelId);

  // Messaging, Announce & Path Diagnostics (Traceroute / MeshCore Trace)
  core::Error sendChannelMessage(uint8_t channelId,
                                 const char* text,
                                 uint32_t externalPacketId = 0,
                                 bool wantAck = false,
                                 uint32_t replyToPacketId = 0);
  core::Error sendDirectMessage(uint32_t peerNodeId,
                                const char* text,
                                uint32_t externalPacketId = 0,
                                bool wantAck = true,
                                uint32_t replyToPacketId = 0);
  core::Error sendAnnounce(bool zeroHop = false);
  core::Error sendPosition(int32_t latE7, int32_t lonE7, int32_t altMeters, uint32_t epochSec);
  core::Error sendTraceroute(core::MeshProtocol proto, uint32_t targetNodeId);
  const TraceResult& lastTrace() const { return activeTrace_; }

  // Optional GPS provider (wired in Module 5 gps-service)
  void setPositionProvider(PositionProviderFn fn, void* ctx) {
    posProvider_ = fn;
    posCtx_ = ctx;
  }

  void setIncomingCallback(MeshMessageCallback cb, void* ctx) {
    msgCb_ = cb;
    msgCtx_ = ctx;
  }

  void setRawDataCallback(MeshRawDataCallback cb, void* ctx) {
    rawDataCb_ = cb;
    rawDataCtx_ = ctx;
  }

  void setRoutingAckCallback(MeshRoutingAckCallback cb, void* ctx) {
    routingAckCb_ = cb;
    routingAckCtx_ = ctx;
  }

  void setPeerUpdatedCallback(MeshPeerUpdatedCallback cb, void* ctx) {
    peerUpdatedCb_ = cb;
    peerUpdatedCtx_ = ctx;
  }

  void setMqttUplinkCallback(MeshMqttUplinkCallback cb, void* ctx) {
    mqttUplinkCb_ = cb;
    mqttUplinkCtx_ = ctx;
  }

  void setReticulumTcpTxCallback(MeshReticulumTcpTxCallback cb, void* ctx) {
    rnsTcpTxCb_ = cb;
    rnsTcpTxCtx_ = ctx;
  }

  uint32_t nextExternalPacketId() { return nextPacketId(); }

  // Identity & node naming
  const MeshIdentity& identity() const { return id_; }
  const core::reticulum::ReticulumIdentity& reticulumIdentity() const { return rnsId_; }
  bool reticulumStampReady() const { return rnsHasDestStamp_; }
  void formatReticulumDestHex(char out[33]) const;
  void formatReticulumPubKeyHex(char out[129]) const;
  bool formatReticulumPeerHashHex(uint32_t nodeId, char out[33]) const;
  bool isReticulumPeerViaTcp(uint32_t nodeId) const;
  void clearTransientReticulumTcpPeers();
  size_t reticulumPeerCount() const;
  bool rnsLoRaRelay() const { return rnsLoRaRelay_; }
  void setRnsLoRaRelay(bool on, bool saveToNvs = true);
  struct ReticulumGatewayStats {
    uint32_t loraToTcp = 0;
    uint32_t tcpToLora = 0;
    uint32_t pathRequests = 0;
    uint32_t pathResponses = 0;
    uint32_t droppedRate = 0;
  };
  bool rnsGateway() const { return rnsGateway_; }
  void setRnsGateway(bool on, bool saveToNvs = true);
  uint16_t rnsAutoAnnounceMin() const { return rnsAutoAnnounceMin_; }
  void setRnsAutoAnnounceMin(uint16_t mins, bool saveToNvs = true);
  const ReticulumGatewayStats& rnsGatewayStats() const { return rnsGwStats_; }
  void resetRnsGatewayStats() { rnsGwStats_ = ReticulumGatewayStats{}; }
  core::Error sendReticulumPathRequest(const uint8_t targetDestHash[core::reticulum::kTruncHashLen]);
  void formatShortName(char out[5]) const;

  // Accessors
  size_t channelCount() const { return channelCount_; }
  const core::MeshChannel* channelAt(size_t idx) const {
    return (idx < channelCount_) ? &channels_[idx] : nullptr;
  }
  const core::MeshChannel* findChannelById(uint8_t id) const;

  size_t peerCount() const { return peerCount_; }
  const core::MeshPeer* peerAt(size_t idx) const {
    return (idx < peerCount_) ? &peers_[idx] : nullptr;
  }
  const core::MeshPeer* findPeer(core::MeshProtocol proto, uint32_t nodeId) const;
  bool setPeerPinned(core::MeshProtocol proto, uint32_t nodeId, bool pinned);

  size_t messageCount() const { return msgCount_; }
  const core::MeshMessage* messageAt(size_t chronoIdx) const;
  const MessageRoute* messageRouteAt(size_t chronoIdx) const;
  const MessageRoute* messageRouteBySeq(uint32_t seqId) const;
  const MessageRoute* messageRouteByPacketId(uint32_t packetId) const;

  size_t heardHintCount() const { return hintCount_; }
  const core::HeardChannelHint* heardHintAt(size_t idx) const {
    return (idx < hintCount_) ? &hints_[idx] : nullptr;
  }
  void clearHeardHints();

  uint16_t totalUnreadCount() const;
  void markThreadRead(const core::ThreadKey& key);

  void setSelectedThread(const core::ThreadKey& key) { selectedThread_ = key; }
  const core::ThreadKey& selectedThread() const { return selectedThread_; }

  uint32_t revision() const { return revision_; }
  void flushPersistence();

  // Repeater Mode (dual-protocol MeshCore + Meshtastic, OFF by default)
  // & Meshtastic Client Role (false = CLIENT_MUTE default, true = CLIENT smart SNR-weighted relay)
  const core::RepeaterConfig& repeaterConfig() const { return repeaterCfg_; }
  const core::RepeaterStats& repeaterStats() const { return repeaterStats_; }
  size_t repeaterNeighborCount() const;
  core::Error setRepeaterConfig(const core::RepeaterConfig& cfg, bool saveToNvs = true);
  void resetRepeaterStats();
  bool mtClientRebroadcast() const { return mtClientRebroadcast_; }
  void setMtClientRebroadcast(bool on, bool saveToNvs = true);

 private:
  struct DedupEntry {
    uint32_t from = 0;
    uint32_t id = 0;
  };

  struct PendingAck {
    bool active = false;
    uint32_t sendAtMs = 0;
    uint32_t toNode = 0;
    uint32_t requestId = 0;
    uint8_t channelId = 0;
  };

  struct PendingMcAck {
    bool active = false;
    uint32_t sendAtMs = 0;
    uint32_t ackHash = 0;
  };

  struct PendingMtTx {
    bool active = false;
    bool wantAck = false;
    bool txDone = false;
    uint32_t packetId = 0;
    uint32_t msgSeqId = 0;
    uint32_t nextActionMs = 0;
    uint8_t retriesLeft = 0;
    uint8_t wire[255]{};
    size_t wireLen = 0;
  };

  struct PendingNodeInfoReply {
    bool active = false;
    uint32_t sendAtMs = 0;
    uint32_t toNode = 0;
    uint32_t requestId = 0;
    uint8_t channelId = 0;
  };

  struct PendingTraceReply {
    bool active = false;
    uint32_t sendAtMs = 0;
    uint32_t toNode = 0;
    uint32_t requestId = 0;
    uint8_t channelId = 0;
    uint32_t routeTowards[8]{};
    uint8_t routeTowardsCount = 0;
    int8_t snrTowards[8]{};
    uint8_t snrTowardsCount = 0;
  };

  struct PendingRelay {
    bool active = false;
    bool isDirect = false;
    uint32_t sendAtMs = 0;
    uint32_t estAirtimeMs = 0;
    uint64_t dedupKey = 0;
    uint8_t wire[255]{};
    size_t wireLen = 0;
  };

  struct RepeaterClient {
    bool active = false;
    uint8_t pubKey[32]{};
    uint8_t sharedSecret[32]{};
    uint8_t permissions = 0;
    uint32_t lastTimestamp = 0;
    uint32_t lastActivitySec = 0;
  };

  struct RepeaterNeighbor {
    bool active = false;
    uint8_t pubKey[32]{};
    uint32_t advertTs = 0;
    uint32_t heardSec = 0;
    int8_t snrQ4 = 0;
  };

  struct ReticulumPeerInfo {
    bool active = false;
    bool hasRatchet = false;
    bool viaTcp = false;
    bool hasTransportNextHop = false;
    uint32_t nodeId = 0;
    uint8_t destHash[core::reticulum::kTruncHashLen]{};
    uint8_t identityHash[core::reticulum::kTruncHashLen]{};
    uint8_t transportNextHop[core::reticulum::kTruncHashLen]{};
    uint8_t x25519Pub[32]{};
    uint8_t ed25519Pub[32]{};
    uint8_t ratchetPub[core::reticulum::kRatchetLen]{};
    uint32_t lastSeenSec = 0;
  };

  struct ReticulumReverseEntry {
    bool active = false;
    bool returnViaTcp = false;
    uint8_t truncPacketHash[core::reticulum::kTruncHashLen]{};
    uint32_t seenMs = 0;
  };

  struct ReticulumLinkRelayEntry {
    bool active = false;
    bool validated = false;
    bool fromTcp = false;
    bool toTcp = false;
    uint8_t linkId[core::reticulum::kTruncHashLen]{};
    uint32_t lastActivityMs = 0;
  };

  struct ReticulumPendingPathReq {
    bool active = false;
    uint8_t destHash[core::reticulum::kTruncHashLen]{};
    uint32_t requestedAtMs = 0;
  };

  struct ReticulumCachedAnnounce {
    bool active = false;
    uint8_t destHash[core::reticulum::kTruncHashLen]{};
    uint16_t rawLen = 0;
    uint32_t heardSec = 0;
    uint8_t raw[kMaxRnsAnnRaw]{};
  };

  struct ReticulumLinkSlot {
    bool active = false;
    bool viaTcp = false;
    uint8_t linkId[core::reticulum::kTruncHashLen]{};
    uint8_t derivedKey[64]{};
    uint8_t derivedKeyLen = 64;
    uint32_t lastActiveMs = 0;
  };

  struct PendingRnsTx {
    uint16_t len = 0;
    uint32_t msgSeqId = 0;
    uint8_t raw[core::reticulum::kMtu]{};
  };

  struct PendingRnsProof {
    bool active = false;
    uint32_t msgSeqId = 0;
    uint32_t peerNodeId = 0;
    uint32_t sentMs = 0;
    uint8_t packetHash[core::reticulum::kFullHashLen]{};
  };

  struct PendingGwTcpFwd {
    bool active = false;
    bool isLinkReq = false;
    uint8_t hops = 0;
    uint16_t len = 0;
    uint32_t queuedMs = 0;
    uint8_t destHash[core::reticulum::kTruncHashLen]{};
    uint8_t packetHash[core::reticulum::kFullHashLen]{};
    uint8_t linkId[core::reticulum::kTruncHashLen]{};
    uint8_t raw[core::reticulum::kMtu]{};
  };

  static constexpr size_t kPendingMtTxCap = 4;
  static constexpr size_t kPendingRnsProofCap = 4;
  static constexpr size_t kRnsReverseCap = 8;
  static constexpr size_t kRnsLinkRelayCap = 4;
  static constexpr size_t kRnsGwPathReqCap = 6;
  static constexpr size_t kRnsGwMaxLoraTxPerMin = 12;
  static constexpr uint32_t kRnsGwPathReqTtlMs = 15000U;
  static constexpr uint32_t kRnsGwTcpProbeHoldMs = 3500U;
  void trackMeshtasticTx(uint32_t packetId,
                         uint32_t msgSeqId,
                         bool wantAck,
                         const uint8_t* wire,
                         size_t wireLen);
  void resolveMeshtasticTx(uint32_t packetId, uint32_t errorReason, uint32_t ackFromNode);

  void loadOrCreateIdentity();
  void loadOrCreateReticulumIdentity();
  void saveReticulumIdentityToNvs() const;
  void loadRnsPeersFromFs();
  void saveRnsPeersToFs();
  void loadRnsAnnCacheFromFs();
  void saveRnsAnnCacheToFs();
  void cacheLocalRnsAnnounce(const uint8_t destHash[core::reticulum::kTruncHashLen],
                             const uint8_t* raw,
                             size_t len);
  void invalidateLocalRnsAnnounce(const uint8_t destHash[core::reticulum::kTruncHashLen]);
  const ReticulumCachedAnnounce* findLocalRnsAnnounce(
      const uint8_t destHash[core::reticulum::kTruncHashLen]) const;
  size_t upliftCachedLocalAnnouncesOverTcp();
  static void rnsStampMinerTask(void* arg);
  ReticulumPeerInfo* findRnsPeerByNodeId(uint32_t nodeId);
  const ReticulumPeerInfo* findRnsPeerByNodeId(uint32_t nodeId) const;
  ReticulumPeerInfo* findRnsPeerByDestHash(const uint8_t destHash[core::reticulum::kTruncHashLen]);
  ReticulumPeerInfo* upsertRnsPeer(const uint8_t destHash[core::reticulum::kTruncHashLen],
                                   const uint8_t idHash[core::reticulum::kTruncHashLen],
                                   const uint8_t xPub[32],
                                   const uint8_t edPub[32],
                                   const uint8_t* ratchetPub,
                                   bool viaTcp,
                                   const uint8_t* transportNextHop,
                                   bool forceViaTcp = false,
                                   uint32_t* outEvictedNodeId = nullptr,
                                   const uint8_t* annRandomHash = nullptr,
                                   uint8_t stampCost = 0U);
  core::MeshPeer* upsertRnsDisplayPeer(uint32_t nodeId,
                                       bool fromTcp,
                                       uint32_t evictedNodeId = 0U);
  bool enqueueRnsTx(const uint8_t* rnsRaw, size_t len, uint32_t msgSeqId = 0);
  void pumpRnsTx();
  void handleReticulumRx(const radio::RadioPacket& pkt);
  void handleReticulumPacket(const uint8_t* raw,
                             size_t len,
                             float rssiDbm,
                             float snrDb,
                             bool fromTcp);
  void deliverIncomingLxmf(const core::reticulum::LxmfParsed& lx,
                           float rssiDbm,
                           float snrDb,
                           uint8_t hops,
                           bool fromTcp);
  void recordRnsReverse(const uint8_t packetHash[core::reticulum::kFullHashLen],
                        bool returnViaTcp = false);
  bool consumeRnsReverse(const uint8_t truncHash[core::reticulum::kTruncHashLen],
                         bool& outReturnViaTcp);
  void recordRnsLinkRelay(const uint8_t linkId[core::reticulum::kTruncHashLen],
                          bool fromTcp,
                          bool toTcp);
  ReticulumLinkRelayEntry* findRnsLinkRelay(const uint8_t linkId[core::reticulum::kTruncHashLen]);
  void recordGwPathRequest(const uint8_t destHash[core::reticulum::kTruncHashLen]);
  bool hasActiveGwPathRequest(const uint8_t destHash[core::reticulum::kTruncHashLen]) const;
  bool consumeGwPathRequest(const uint8_t destHash[core::reticulum::kTruncHashLen]);
  bool canGatewaySendToLoRa(size_t pktLen, uint32_t& outAirMs);
  bool sendGatewayToLoRa(const uint8_t* buf, size_t len);
  bool sendGatewayToTcp(const uint8_t* buf, size_t len);
  bool sendReticulumPathRequestOverTcp(const uint8_t targetDestHash[core::reticulum::kTruncHashLen]);
  bool flushPendingGwTcpForward(const uint8_t* freshNextHopOrNull);
  void trackRnsProof(uint32_t msgSeqId, uint32_t peerNodeId, const uint8_t packetHash[32]);
  void ensureDefaultChannels();
  void loadChannelsFromFs();
  void saveChannelsToFs();
  void loadPeersFromFs();
  void savePeersToFs();
  void loadMessagesFromFs();
  void saveMessagesToFs();

  void handleMeshtasticRx(const radio::RadioPacket& pkt);
  void handleMeshCoreRx(const radio::RadioPacket& pkt);
  void loadRepeaterConfigFromNvs();
  void saveRepeaterConfigToNvs() const;
  void considerRepeaterRelay(const radio::RadioPacket& pkt);
  bool handleRepeaterServerRx(const radio::RadioPacket& pkt);
  void recordRepeaterNeighbor(const uint8_t pubKey[32], uint32_t advertTs, float snrDb);
  bool enqueueRepeaterTx(const uint8_t* wire, size_t len, bool isDirect, uint32_t delayMs);
  void tickRepeater(uint32_t nowMs);
  void scanTextForHashtagHints(const char* text, float rssiDbm);
  bool isDuplicate(uint32_t from, uint32_t id);
  void recordHeardHash(core::MeshProtocol proto,
                       uint8_t hashByte,
                       float rssiDbm,
                       const char* verifiedName = nullptr);
  void removeHeardHint(core::MeshProtocol proto, uint8_t hashByte);
  void suggestNameForHash(core::MeshProtocol proto, uint8_t hashByte, char out[24]) const;

  core::MeshPeer* upsertPeer(core::MeshProtocol proto, uint32_t nodeId, bool fromRawHeader = false);
  core::MeshChannel* findChannelMut(uint8_t id);
  uint8_t allocateChannelId() const;
  void appendMessage(const core::MeshMessage& msg, const MessageRoute* route = nullptr);
  uint32_t nextPacketId();
  uint32_t currentEpochSec() const;

  bsp::Bsp* bsp_ = nullptr;
  radio::RadioService* radio_ = nullptr;
  MeshIdentity id_{};

  core::MeshChannel channels_[kMaxChannels]{};
  size_t channelCount_ = 0;

  core::MeshPeer peers_[kMaxPeers]{};
  size_t peerCount_ = 0;

  core::MeshMessage messages_[kMaxMessages]{};
  MessageRoute msgRoutes_[kMaxMessages]{};
  size_t msgHead_ = 0;
  size_t msgCount_ = 0;
  uint32_t nextSeqId_ = 1;

  core::HeardChannelHint hints_[kMaxHeardHints]{};
  size_t hintCount_ = 0;

  DedupEntry dedup_[kDedupCap]{};
  size_t dedupHead_ = 0;

  PendingAck pendingAck_{};
  PendingMcAck pendingMcAck_{};
  PendingMtTx pendingMtTx_[kPendingMtTxCap]{};
  PendingNodeInfoReply pendingNodeInfoReply_{};
  PendingTraceReply pendingTraceReply_{};
  TraceResult activeTrace_{};
  uint32_t lastAutoNodeInfoReplyMs_ = 0;
  uint32_t nextAutoMtAnnounceMs_ = 0;

  core::RepeaterConfig repeaterCfg_ = core::defaultRepeaterConfig();
  bool mtClientRebroadcast_ = false;  // false = CLIENT_MUTE (default), true = CLIENT smart relay
  core::RepeaterStats repeaterStats_{};
  core::repeater::DedupCache<kRelayDedupCap> relayDedup_{};
  core::repeater::AirtimeDutyTracker dutyTracker_{};
  PendingRelay relayQueue_[kRelayQueueCap]{};
  RepeaterClient repeaterClients_[kMaxRepeaterClients]{};
  RepeaterNeighbor repeaterNeighbors_[kMaxRepeaterNeighbors]{};
  uint32_t nextRepeaterAdvertMs_ = 0;
  uint32_t nextLocalAdvertMs_ = 0;
  uint32_t lastRepeaterDutySyncMs_ = 0;
  uint32_t lastDiscoverRespMs_ = 0;
  uint32_t pendingRepeaterRebootAtMs_ = 0;
  uint32_t pendingTxMsgSeq_ = 0;
  uint32_t packetIdCounter_ = 0;
  uint32_t revision_ = 1;
  bool dirtyMessages_ = false;
  bool dirtyPeers_ = false;
  uint32_t lastMsgSaveMs_ = 0;
  core::RadioProfile lastRadioProfile_ = core::RadioProfile::Meshtastic;
  core::ModemPresetId lastRadioPreset_ = core::ModemPresetId::MeshLongFast;
  uint8_t lastRadioSf_ = 0;
  uint32_t lastRadioBw_ = 0;

  core::ThreadKey selectedThread_{};
  PositionProviderFn posProvider_ = nullptr;
  void* posCtx_ = nullptr;
  MeshMessageCallback msgCb_ = nullptr;
  void* msgCtx_ = nullptr;
  MeshRawDataCallback rawDataCb_ = nullptr;
  void* rawDataCtx_ = nullptr;
  MeshRoutingAckCallback routingAckCb_ = nullptr;
  void* routingAckCtx_ = nullptr;
  MeshPeerUpdatedCallback peerUpdatedCb_ = nullptr;
  void* peerUpdatedCtx_ = nullptr;
  MeshMqttUplinkCallback mqttUplinkCb_ = nullptr;
  void* mqttUplinkCtx_ = nullptr;
  MeshReticulumTcpTxCallback rnsTcpTxCb_ = nullptr;
  void* rnsTcpTxCtx_ = nullptr;

  // Scratch buffers kept off loopTask stack
  uint8_t txWire_[255]{};
  uint8_t mqttRxWire_[255]{};
  core::meshtastic::DecodedPacket meshDecScratch_{};
  core::meshcore::DecodedPacket mcDecScratch_{};
  core::MeshChannel oldChScratch_[kMaxChannels]{};
  core::MeshChannel nextChScratch_[kMaxChannels]{};

  // Native standalone Reticulum + LXMF state (Phase 2 + Phase 3 TCP Hub & LoRa Relay)
  core::reticulum::ReticulumIdentity rnsId_{};
  volatile bool rnsHasDestStamp_ = false;
  volatile bool rnsStampDirtyNvs_ = false;
  bool rnsLoRaRelay_ = false;  // Opt-in multi-hop LoRa Reticulum Transport Relay (OFF by default)
  bool rnsGateway_ = false;    // Opt-in selective LoRa <-> TCP Hub Gateway (OFF by default)
  uint16_t rnsAutoAnnounceMin_ = 0;  // Opt-in periodic Reticulum announce (0=Off by default)
  uint32_t nextRnsAutoAnnounceMs_ = 0;
  bool hasRnsTcpHubTransportId_ = false;
  uint8_t rnsTcpHubTransportId_[core::reticulum::kTruncHashLen]{};
  ReticulumGatewayStats rnsGwStats_{};
  uint32_t rnsGwLoraTxMs_[kRnsGwMaxLoraTxPerMin]{};
  uint8_t rnsDestStamp_[core::reticulum::kDestStampLen]{};
  ReticulumPeerInfo rnsPeers_[kMaxRnsPeers]{};
  uint8_t rnsPeerAnnRand_[kMaxRnsPeers][10]{};
  bool rnsPeerHasAnnRand_[kMaxRnsPeers]{};
  uint8_t rnsPeerStampCost_[kMaxRnsPeers]{};
  uint32_t rnsPeerTcpPrCacheMs_[kMaxRnsPeers]{};
  uint32_t rnsPeerTcpPrLoraMs_[kMaxRnsPeers]{};
  ReticulumCachedAnnounce rnsLocalAnnCache_[kMaxRnsLocalAnnCache]{};
  uint8_t lastAutoPrHash_[core::reticulum::kTruncHashLen]{};
  uint32_t lastAutoPrMs_ = 0;
  PendingGwTcpFwd pendingGwTcpFwd_{};
  uint8_t lastGwTcpProbeHash_[core::reticulum::kTruncHashLen]{};
  uint32_t lastGwTcpProbeMs_ = 0;
  ReticulumLinkSlot rnsLinks_[kMaxRnsLinks]{};
  ReticulumReverseEntry rnsReverse_[kRnsReverseCap]{};
  ReticulumLinkRelayEntry rnsLinkRelays_[kRnsLinkRelayCap]{};
  ReticulumPendingPathReq rnsGwPathReqs_[kRnsGwPathReqCap]{};
  PendingRnsTx rnsTxQueue_[kRnsTxQueueCap]{};
  size_t rnsTxHead_ = 0;
  size_t rnsTxTail_ = 0;
  size_t rnsTxCount_ = 0;
  uint8_t rnsTxStage_ = 0;  // 0=idle, 1=split part 1 in flight, 2=final part in flight, 3=waiting 25ms for part 2
  uint32_t rnsTxStartedMs_ = 0;
  uint32_t rnsTxCooldownUntilMs_ = 0;
  uint32_t rnsSplitPart2AtMs_ = 0;
  uint32_t rnsActiveTxMsgSeq_ = 0;
  core::rnode::AirReassembler rnsReassembler_{};
  core::rnode::AirSplitFrames rnsActiveSplit_{};
  PendingRnsProof pendingRnsProofs_[kPendingRnsProofCap]{};
  uint8_t rnsScratch_[core::reticulum::kMtu]{};
  uint8_t rnsH2Scratch_[core::reticulum::kMtu]{};
  uint8_t rnsDecScratch_[core::reticulum::kMtu]{};
  bool initialized_ = false;
};

}  // namespace lily::mesh
