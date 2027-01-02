#include "lily/conn/companion_bridge.hpp"

#include <Arduino.h>
#include <Preferences.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <sys/time.h>
#include "lily/core/meshcore_codec.hpp"
#include "lily/core/version.hpp"

namespace lily::conn {

namespace {

namespace mc = core::companion::meshcore;
namespace mt = core::companion::meshtastic;
namespace cdetail = core::companion::detail;

constexpr uint8_t kMcErrUnsupported = mc::kErrUnsupportedCmd;
constexpr uint8_t kMcErrNotFound = mc::kErrNotFound;
constexpr uint8_t kMcErrTableFull = mc::kErrTableFull;
constexpr uint8_t kMcErrBadState = mc::kErrBadState;
constexpr uint8_t kMcErrIllegalArg = mc::kErrIllegalArg;

constexpr uint32_t kMinValidEpochSec = 1700000000U;

uint32_t validEpochOr(uint32_t ts, uint32_t fallback) {
  return (ts >= kMinValidEpochSec) ? ts : fallback;
}

void bytesToHex(const uint8_t* src, size_t len, char* dst, size_t dstCap) {
  static const char kHex[] = "0123456789abcdef";
  size_t pos = 0;
  for (size_t i = 0; i < len && pos + 2 < dstCap; ++i) {
    dst[pos++] = kHex[(src[i] >> 4) & 0x0FU];
    dst[pos++] = kHex[src[i] & 0x0FU];
  }
  dst[pos] = '\0';
}

}  // namespace

core::Error CompanionBridge::init(bsp::Bsp& bsp,
                                  radio::RadioService& radio,
                                  mesh::MeshService& mesh,
                                  gps::GpsService* gps,
                                  WifiService& wifi,
                                  BleService& ble) {
  if (initialized_) return core::Error::Ok;
  bsp_ = &bsp;
  radio_ = &radio;
  mesh_ = &mesh;
  gps_ = gps;
  wifi_ = &wifi;
  ble_ = &ble;
  esp_fill_random(mtSessionPasskey_, sizeof(mtSessionPasskey_));
  if (mtSessionPasskey_[0] == 0U && mtSessionPasskey_[1] == 0U) {
    mtSessionPasskey_[0] = 0x4FU;
    mtSessionPasskey_[1] = 0x47U;
  }
  initialized_ = true;
  loadRnsHubConfigFromNvs();
  if (mesh_ != nullptr) {
    mesh_->setReticulumTcpTxCallback(&CompanionBridge::onMeshRnsTcpTx, this);
  }
  ++revision_;
  return core::Error::Ok;
}

bool CompanionBridge::bleCompanionConnected() const {
  if (ble_ == nullptr || !ble_->isClientConnected()) return false;
  return ble_->profile() == BleProfile::MeshCore || ble_->profile() == BleProfile::Meshtastic ||
         ble_->profile() == BleProfile::RNode;
}

bool CompanionBridge::rnodeBleConnected() const {
  return ble_ != nullptr && ble_->isClientConnected() && ble_->profile() == BleProfile::RNode;
}

bool CompanionBridge::hasAnyRNodeClient() const {
  return rnodeTcpConn_ || rnodeBleConnected() || rnodeSerialActive_;
}

uint32_t CompanionBridge::currentEpochSec() const {
  const time_t nowT = time(nullptr);
  if (nowT >= static_cast<time_t>(kMinValidEpochSec)) {
    return static_cast<uint32_t>(nowT);
  }
#if defined(LILYOS_HAS_GPS)
  if (gps_ != nullptr && gps_->snapshot().epochSec >= kMinValidEpochSec) {
    return gps_->snapshot().epochSec;
  }
#endif
  if (syncedEpochBase_ >= kMinValidEpochSec) {
    return syncedEpochBase_ + ((millis() - syncedEpochAtMs_) / 1000U);
  }
  return 1740000000U + (millis() / 1000U);
}

void CompanionBridge::startTcpServers() {
  if (tcpActive_) return;
  mcTcpServer_.begin(mc::kTcpPort);
  mcTcpServer_.setNoDelay(true);
  mtTcpServer_.begin(mt::kTcpPort);
  mtTcpServer_.setNoDelay(true);
  rnodeTcpServer_.begin(core::rnode::kTcpPort);
  rnodeTcpServer_.setNoDelay(true);
  mcFramer_.reset();
  mtFramer_.reset();
  rnodeNetDecoder_.reset();
  tcpActive_ = true;
  ++revision_;
  Serial.printf("[COMPANION] TCP APIs listening: Meshtastic %s:%u | MeshCore %s:%u | RNode %s:%u\n",
                wifi_ ? wifi_->ipAddress() : "0.0.0.0", static_cast<unsigned>(mt::kTcpPort),
                wifi_ ? wifi_->ipAddress() : "0.0.0.0", static_cast<unsigned>(mc::kTcpPort),
                wifi_ ? wifi_->ipAddress() : "0.0.0.0", static_cast<unsigned>(core::rnode::kTcpPort));
}

void CompanionBridge::stopTcpServers() {
  if (!tcpActive_) return;
  if (mcTcpClient_) {
    mcTcpClient_.stop();
  }
  if (mtTcpClient_) {
    mtTcpClient_.stop();
  }
  if (rnodeTcpClient_) {
    rnodeTcpClient_.stop();
  }
  mcTcpServer_.end();
  mtTcpServer_.end();
  rnodeTcpServer_.end();
  mcFramer_.reset();
  mtFramer_.reset();
  rnodeNetDecoder_.reset();
  tcpActive_ = false;
  mcTcpConn_ = false;
  mtTcpConn_ = false;
  rnodeTcpConn_ = false;
  mcPeerIp_[0] = '\0';
  mtPeerIp_[0] = '\0';
  rnodePeerIp_[0] = '\0';
  if (!hasAnyRNodeClient() && rnodeHadSession_) {
    restoreAfterRNodeSession();
  }
  ++revision_;
  Serial.println("[COMPANION] TCP APIs stopped");
}

void CompanionBridge::pollTcpClients() {
  if (!tcpActive_) return;

  // --- MeshCore TCP (:5000) ---
  WiFiClient incomingMc = mcTcpServer_.accept();
  if (incomingMc) {
    if (mcTcpClient_) {
      mcTcpClient_.stop();
    }
    mcTcpClient_ = incomingMc;
    mcTcpClient_.setNoDelay(true);
    mcFramer_.reset();
    mcTcpConn_ = true;
    snprintf(mcPeerIp_, sizeof(mcPeerIp_), "%s", mcTcpClient_.remoteIP().toString().c_str());
    ++revision_;
    Serial.printf("[COMPANION] MeshCore TCP client connected: %s\n", mcPeerIp_);
  }

  if (mcTcpConn_) {
    if (!mcTcpClient_ || !mcTcpClient_.connected()) {
      mcTcpClient_.stop();
      mcTcpConn_ = false;
      mcPeerIp_[0] = '\0';
      mcFramer_.reset();
      ++revision_;
      Serial.println("[COMPANION] MeshCore TCP client disconnected");
    } else {
      size_t budget = 256;
      while (mcTcpClient_.available() > 0 && budget-- > 0) {
        const int b = mcTcpClient_.read();
        if (b < 0) break;
        if (mcFramer_.feedByte(static_cast<uint8_t>(b))) {
          handleMeshCoreFrame(mcFramer_.frame(), mcFramer_.frameLen(), true);
        }
      }
    }
  }

  // --- Meshtastic TCP (:4403) ---
  WiFiClient incomingMt = mtTcpServer_.accept();
  if (incomingMt) {
    if (mtTcpClient_) {
      mtTcpClient_.stop();
    }
    mtTcpClient_ = incomingMt;
    mtTcpClient_.setNoDelay(true);
    mtFramer_.reset();
    mtTcpConn_ = true;
    snprintf(mtPeerIp_, sizeof(mtPeerIp_), "%s", mtTcpClient_.remoteIP().toString().c_str());
    ++revision_;
    Serial.printf("[COMPANION] Meshtastic TCP client connected: %s\n", mtPeerIp_);
  }

  if (mtTcpConn_) {
    if (!mtTcpClient_ || !mtTcpClient_.connected()) {
      mtTcpClient_.stop();
      mtTcpConn_ = false;
      mtPeerIp_[0] = '\0';
      mtFramer_.reset();
      ++revision_;
      Serial.println("[COMPANION] Meshtastic TCP client disconnected");
    } else {
      size_t budget = 1024;
      while (mtTcpClient_.available() > 0 && budget-- > 0) {
        const int b = mtTcpClient_.read();
        if (b < 0) break;
        if (mtFramer_.feedByte(static_cast<uint8_t>(b))) {
          handleMeshtasticToRadio(mtFramer_.frame(), mtFramer_.frameLen(), true);
        }
      }
    }
  }

  // --- Reticulum RNode KISS TCP (:7633) ---
  WiFiClient incomingRn = rnodeTcpServer_.accept();
  if (incomingRn) {
    if (rnodeTcpClient_) {
      rnodeTcpClient_.stop();
    }
    rnodeTcpClient_ = incomingRn;
    rnodeTcpClient_.setNoDelay(true);
    rnodeNetDecoder_.reset();
    rnodeTcpConn_ = true;
    snprintf(rnodePeerIp_, sizeof(rnodePeerIp_), "%s", rnodeTcpClient_.remoteIP().toString().c_str());
    ++revision_;
    if (!rnodeSerialActive_) {
      Serial.printf("[RNODE] TCP client connected: %s\n", rnodePeerIp_);
    }
  }

  if (rnodeTcpConn_) {
    if (!rnodeTcpClient_ || !rnodeTcpClient_.connected()) {
      rnodeTcpClient_.stop();
      rnodeTcpConn_ = false;
      rnodePeerIp_[0] = '\0';
      rnodeNetDecoder_.reset();
      if (!hasAnyRNodeClient() && rnodeHadSession_) {
        restoreAfterRNodeSession();
      }
      ++revision_;
      if (!rnodeSerialActive_) {
        Serial.println("[RNODE] TCP client disconnected");
      }
    } else {
      size_t budget = 1024;
      while (rnodeTcpClient_.available() > 0 && budget-- > 0) {
        const int b = rnodeTcpClient_.read();
        if (b < 0) break;
        if (rnodeNetDecoder_.feedByte(static_cast<uint8_t>(b))) {
          handleRNodeEvent(rnodeNetDecoder_.event(), RNodeTransport::Tcp);
        }
      }
    }
  }
}

void CompanionBridge::pollBleInbound() {
  if (ble_ == nullptr || !ble_->isEnabled()) return;
  size_t len = 0;
  size_t budget = 8;
  while (budget-- > 0 && ble_->popInboundPacket(rxScratch_, sizeof(rxScratch_), len)) {
    if (len == 0) continue;
    if (ble_->profile() == BleProfile::MeshCore) {
      handleMeshCoreFrame(rxScratch_, len, false);
    } else if (ble_->profile() == BleProfile::Meshtastic) {
      handleMeshtasticToRadio(rxScratch_, len, false);
    } else if (ble_->profile() == BleProfile::RNode) {
      for (size_t i = 0; i < len; ++i) {
        if (rnodeNetDecoder_.feedByte(rxScratch_[i])) {
          handleRNodeEvent(rnodeNetDecoder_.event(), RNodeTransport::Ble);
        }
      }
    }
  }
}

void CompanionBridge::tick(uint32_t nowMs) {
  if (!initialized_) return;

  const bool wifiConn = (wifi_ != nullptr && wifi_->hasConsoleNetwork());
  if (wifiConn && !tcpActive_) {
    startTcpServers();
  } else if (!wifiConn && tcpActive_) {
    stopTcpServers();
  }

  pollTcpClients();
  pollBleInbound();
  tickRnsHub(nowMs);

  const bool rnBleNow = rnodeBleConnected();
  if (rnodeBleWasConn_ && !rnBleNow && !hasAnyRNodeClient() && rnodeHadSession_) {
    restoreAfterRNodeSession();
    ++revision_;
  }
  rnodeBleWasConn_ = rnBleNow;

  // Safety watchdog & TX pump for Reticulum RNode split-packet TX state machine
  if (rnodeTxStage_ != 0U && radio_ != nullptr && !radio_->metrics().transmitting &&
      (nowMs - rnodeTxStartedMs_) >= 6000U) {
    rnodeTxStage_ = 0U;
    uint8_t readyBuf[8]{};
    const size_t rn = core::rnode::encodeReady(true, readyBuf, sizeof(readyBuf));
    broadcastRNodeBytes(readyBuf, rn);
  }
  pumpRNodeTx();

  // Periodic RNode battery telemetry every 30s while a Reticulum host is attached
  if (rnodeOnline_ && hasAnyRNodeClient() && (nowMs - rnodeLastBatMs_) >= 30000U) {
    rnodeLastBatMs_ = nowMs;
    if (rnodeTcpConn_ && rnodeTcpClient_ && rnodeTcpClient_.connected()) {
      sendRNodeBattery(RNodeTransport::Tcp);
    }
    if (rnodeBleConnected()) {
      sendRNodeBattery(RNodeTransport::Ble);
    }
    if (rnodeSerialActive_) {
      sendRNodeBattery(RNodeTransport::Serial);
    }
  }

  const uint32_t postNow = millis();
  if (mtEditActive_ && static_cast<int32_t>(postNow - mtEditStartedMs_) >= 10000) {
    commitPendingMeshtasticEdits(false, mtEditViaTcp_);
  }
}

// ============================================================================
// Incoming RF Mesh Message -> Push to BLE & TCP Companion Clients
// ============================================================================

void CompanionBridge::onIncomingMeshMessage(const core::MeshMessage& msg) {
  if (!initialized_ || msg.outgoing || mesh_ == nullptr) return;

  if (msg.protocol == core::MeshProtocol::MeshCore) {
    // Queue for CMD_SYNC_NEXT_MESSAGE (even if client isn't connected yet!)
    if (mcMsgCount_ >= kMcMsgQueueCap) {
      mcMsgHead_ = (mcMsgHead_ + 1U) % kMcMsgQueueCap;
      --mcMsgCount_;
    }
    QueuedMcMsg& q = mcMsgQueue_[mcMsgTail_];
    q = QueuedMcMsg{};
    q.isChannel = msg.isChannel;
    q.chSlot = msg.isChannel ? findMeshCoreSlotByChannelId(msg.channelId) : 0;
    q.pathLen = msg.hops;
    q.snrDb = msg.snrDb;
    q.timestampSec = validEpochOr(msg.timestampSec, currentEpochSec());

    if (msg.isChannel) {
      if (msg.senderName[0] != '\0') {
        snprintf(q.text, sizeof(q.text), "%s: %s", msg.senderName, msg.text);
      } else {
        snprintf(q.text, sizeof(q.text), "%s", msg.text);
      }
    } else {
      const auto* peer = mesh_->findPeer(core::MeshProtocol::MeshCore, msg.peerNodeId);
      if (peer != nullptr && peer->hasPubKey) {
        std::memcpy(q.pubKey6, peer->pubKey, 6);
      } else {
        cdetail::writeLe32(q.pubKey6, msg.peerNodeId);
      }
      snprintf(q.text, sizeof(q.text), "%s", msg.text);
    }

    mcMsgTail_ = (mcMsgTail_ + 1U) % kMcMsgQueueCap;
    ++mcMsgCount_;

    const size_t n = mc::encodePushMsgWaiting(txScratch_, sizeof(txScratch_));
    if (n > 0) {
      sendMeshCorePush(txScratch_, n);
    }
  } else if (msg.protocol == core::MeshProtocol::Meshtastic) {
    const uint32_t toNode =
        msg.isChannel ? core::meshtastic::kBroadcastAddr : mesh_->identity().meshtasticNodeId;
    const uint8_t chSlot = msg.isChannel ? findMeshtasticSlotByChannelId(msg.channelId) : 0;
    const uint32_t pktId = (msg.packetId != 0U) ? msg.packetId : mesh_->nextExternalPacketId();
    const core::MeshPeer* senderPeer =
        (!msg.isChannel && msg.pkiEncrypted)
            ? mesh_->findPeer(core::MeshProtocol::Meshtastic, msg.peerNodeId)
            : nullptr;
    const uint8_t* pubKey =
        (senderPeer != nullptr && senderPeer->hasPubKey) ? senderPeer->pubKey : nullptr;
    const auto* rt = (msg.seqId != 0U) ? mesh_->messageRouteBySeq(msg.seqId)
                                       : mesh_->messageRouteByPacketId(msg.packetId);
    const uint32_t replyId = (rt != nullptr) ? rt->replyToPacketId : 0U;
    const size_t n = mt::encodeFromRadioTextPacket(
        nextMtSeq(), msg.peerNodeId, toNode, chSlot, pktId,
        validEpochOr(msg.timestampSec, currentEpochSec()), msg.snrDb,
        static_cast<int32_t>(std::lround(msg.rssiDbm)), msg.text, txScratch_, sizeof(txScratch_),
        msg.pkiEncrypted, pubKey, replyId);
    if (n > 0) {
      sendMeshtasticBroadcast(txScratch_, n);
    }
  }
}

void CompanionBridge::onMeshtasticRoutingAck(uint32_t requestId,
                                             uint32_t errorReason,
                                             uint32_t fromNode) {
  if (!initialized_ || mesh_ == nullptr || requestId == 0U) return;
  const uint32_t myId = mesh_->identity().meshtasticNodeId;
  const size_t n = mt::encodeFromRadioRoutingAck(
      nextMtSeq(), fromNode != 0U ? fromNode : myId, myId, mesh_->nextExternalPacketId(),
      requestId, errorReason, txScratch_, sizeof(txScratch_));
  sendMeshtasticBroadcast(txScratch_, n);
}

void CompanionBridge::onMeshtasticPeerUpdated(const core::MeshPeer& peer) {
  if (!initialized_) return;
  if (peer.protocol == core::MeshProtocol::MeshCore) {
    uint8_t pub[32]{};
    if (peer.hasPubKey) {
      std::memcpy(pub, peer.pubKey, 32);
    } else {
      cdetail::writeLe32(pub, peer.nodeId);
    }
    if ((mcManualAddContacts_ & 0x01U) != 0U) {
      const uint32_t mod = validEpochOr(peer.lastHeardSec, currentEpochSec());
      const char* name = peer.longName[0] != '\0' ? peer.longName : peer.shortName;
      const int32_t latE6 = peer.hasPosition ? (peer.latE7 / 10) : 0;
      const int32_t lonE6 = peer.hasPosition ? (peer.lonE7 / 10) : 0;
      const size_t n = mc::encodeContact(pub, peer.nodeRole, -1, name, mod, latE6, lonE6, mod,
                                         txScratch_, sizeof(txScratch_));
      if (n > 0) {
        txScratch_[0] = mc::kPushNewAdvert;
        sendMeshCorePush(txScratch_, n);
      }
    } else {
      const size_t n = mc::encodePushAdvert(pub, txScratch_, sizeof(txScratch_));
      if (n > 0) {
        sendMeshCorePush(txScratch_, n);
      }
    }
    return;
  }
  if (peer.protocol != core::MeshProtocol::Meshtastic) return;
  const size_t n = mt::encodeFromRadioNodeInfo(
      nextMtSeq(), peer.nodeId, peer.longName, peer.shortName,
      peer.hasPubKey ? peer.pubKey : nullptr, peer.hasPosition, peer.latE7, peer.lonE7,
      peer.altMeters, peer.lastSnrDb,
      validEpochOr(peer.lastHeardSec, currentEpochSec()), peer.lastHops, txScratch_,
      sizeof(txScratch_), peer.pinned);
  sendMeshtasticBroadcast(txScratch_, n);
}

void CompanionBridge::onRawRadioPacket(const radio::RadioPacket& pkt) {
  if (!initialized_ || radio_ == nullptr || pkt.crcError) return;

  // Reticulum RNode mode: strip/reassemble 1-byte RNode air header (up to 508B MTU)
  // and emit CMD_STAT_RSSI + CMD_STAT_SNR + CMD_DATA over active TCP/BLE/Serial RNode links.
  if (radio_->config().profile == core::RadioProfile::Reticulum) {
    if (!hasAnyRNodeClient()) return;
    if (rnodeReassembler_.feedAirPacket(pkt.data, pkt.len, pkt.rssiDbm, pkt.snrDb, rnodePromisc_)) {
      ++rnodeRxPkts_;
      ++txRespCount_;
      uint8_t statBuf[16]{};
      size_t sn = core::rnode::encodeStatRssi(rnodeReassembler_.rssiDbm(), statBuf, sizeof(statBuf));
      if (sn > 0U) broadcastRNodeBytes(statBuf, sn);
      sn = core::rnode::encodeStatSnr(rnodeReassembler_.snrDb(), statBuf, sizeof(statBuf));
      if (sn > 0U) broadcastRNodeBytes(statBuf, sn);
      const size_t dn = core::rnode::encodeKissFrame(
          core::rnode::kCmdData, rnodeReassembler_.payload(), rnodeReassembler_.payloadLen(),
          rnodeWireScratch_, sizeof(rnodeWireScratch_), true);
      if (dn > 0U) broadcastRNodeBytes(rnodeWireScratch_, dn);
    }
    return;
  }

  if (pkt.len < 2) return;
  if (radio_->config().profile != core::RadioProfile::MeshCore) return;
  const bool hasMcClient =
      (mcTcpConn_ && mcTcpClient_ && mcTcpClient_.connected()) ||
      (ble_ != nullptr && ble_->isClientConnected() && ble_->profile() == BleProfile::MeshCore);
  if (!hasMcClient) return;

  // 1. Live RF packet log push (PUSH_CODE_LOG_RX_DATA = 0x88)
  if (pkt.len <= 240U) {
    const size_t n =
        mc::encodePushLogRxData(pkt.snrDb, pkt.rssiDbm, pkt.data, pkt.len, txScratch_,
                                sizeof(txScratch_));
    if (n > 0) {
      sendMeshCorePush(txScratch_, n);
    }
  }

  // 2. MeshCore Control Data replies (e.g. Discover Nodes responses -> PUSH_CODE_CONTROL_DATA = 0x8E)
  core::meshcore::FrameView fv{};
  if (core::meshcore::parseFrame(pkt.data, pkt.len, fv) &&
      fv.payloadType == core::meshcore::PayloadType::Control && fv.payload != nullptr &&
      fv.payloadLen > 0 && fv.payloadLen <= 236U) {
    const size_t pathPos = fv.hasTransportCodes ? 5U : 1U;
    const uint8_t rawPathLenByte = (pathPos < pkt.len) ? pkt.data[pathPos] : 0U;
    const size_t n = mc::encodePushControlData(pkt.snrDb, pkt.rssiDbm, rawPathLenByte, fv.payload,
                                               fv.payloadLen, txScratch_, sizeof(txScratch_));
    if (n > 0) {
      sendMeshCorePush(txScratch_, n);
    }
  }
}

// ============================================================================
// MeshCore Companion Helpers & Command Handler
// ============================================================================

void CompanionBridge::sendMeshCoreResp(const uint8_t* payload, size_t len, bool viaTcp) {
  if (payload == nullptr || len == 0) return;
  if (viaTcp) {
    if (mcTcpConn_ && mcTcpClient_ && mcTcpClient_.connected()) {
      const size_t wlen = mc::MeshCoreTcpFramer::wrapOutbound(payload, len, wrapScratch_,
                                                              sizeof(wrapScratch_));
      if (wlen > 0) {
        mcTcpClient_.write(wrapScratch_, wlen);
        ++txRespCount_;
      }
    }
  } else if (ble_ != nullptr) {
    if (ble_->enqueueMeshCoreTx(payload, len)) {
      ++txRespCount_;
    }
  }
}

void CompanionBridge::sendMeshCorePush(const uint8_t* payload, size_t len) {
  if (payload == nullptr || len == 0) return;
  if (mcTcpConn_ && mcTcpClient_ && mcTcpClient_.connected()) {
    sendMeshCoreResp(payload, len, true);
  }
  if (ble_ != nullptr && ble_->isClientConnected() && ble_->profile() == BleProfile::MeshCore) {
    sendMeshCoreResp(payload, len, false);
  }
}

const core::MeshChannel* CompanionBridge::findMeshCoreChannelBySlot(uint8_t slot) const {
  if (mesh_ == nullptr) return nullptr;
  uint8_t cur = 0;
  const size_t n = mesh_->channelCount();
  for (size_t i = 0; i < n; ++i) {
    const auto* ch = mesh_->channelAt(i);
    if (ch != nullptr && ch->protocol == core::MeshProtocol::MeshCore) {
      if (cur == slot) return ch;
      ++cur;
    }
  }
  return nullptr;
}

uint8_t CompanionBridge::findMeshCoreSlotByChannelId(uint8_t channelId) const {
  if (mesh_ == nullptr) return 0;
  uint8_t cur = 0;
  const size_t n = mesh_->channelCount();
  for (size_t i = 0; i < n; ++i) {
    const auto* ch = mesh_->channelAt(i);
    if (ch != nullptr && ch->protocol == core::MeshProtocol::MeshCore) {
      if (ch->id == channelId) return cur;
      ++cur;
    }
  }
  return 0;
}

void CompanionBridge::handleMeshCoreFrame(const uint8_t* data, size_t len, bool viaTcp) {
  if (data == nullptr || len == 0 || bsp_ == nullptr || radio_ == nullptr || mesh_ == nullptr) {
    return;
  }
  const uint8_t cmd = data[0];
  ++rxCmdCount_;
  ++revision_;

  switch (cmd) {
    case mc::kCmdDeviceQuery: {
#if defined(LILYOS_COMPACT_RAM)
      constexpr uint8_t kMcMaxCh = 16U;
#else
      constexpr uint8_t kMcMaxCh = 32U;
#endif
      const size_t n = mc::encodeDeviceInfo(core::kMeshCoreCompanionProtoVer, 64, kMcMaxCh, mcBlePin_,
                                            core::kMeshCoreCompanionBuildTag, core::kBoardName,
                                            core::kMeshCoreCompanionFwVer, txScratch_,
                                            sizeof(txScratch_), mcClientRepeat_, mcPathHashMode_);
      sendMeshCoreResp(txScratch_, n, viaTcp);
      break;
    }

    case mc::kCmdAppStart: {
      if (len >= 2 && data[1] > 0) {
        mcAppVer_ = data[1];
      }
      const auto& rc = radio_->config();
      int32_t latE6 = mcHasManualPos_ ? mcManualLatE6_ : 0;
      int32_t lonE6 = mcHasManualPos_ ? mcManualLonE6_ : 0;
#if defined(LILYOS_HAS_GPS)
      if (gps_ != nullptr && gps_->snapshot().hasFix) {
        latE6 = gps_->snapshot().latE7 / 10;
        lonE6 = gps_->snapshot().lonE7 / 10;
      }
#endif
      const uint8_t advRole = mesh_->repeaterConfig().enabled
                                  ? static_cast<uint8_t>(core::meshcore::NodeRole::Repeater)
                                  : static_cast<uint8_t>(core::meshcore::NodeRole::Chat);
      const size_t n = mc::encodeSelfInfo(
          advRole, static_cast<uint8_t>(rc.txPowerDbm > 0 ? rc.txPowerDbm : 22),
          static_cast<uint8_t>(radio_->maxTxPowerDbm()),
          mesh_->identity().ed25519Pub, latE6, lonE6, rc.freqKhz, rc.bwHz, rc.sf, rc.crDenom,
          bsp_->settings().nodeName, txScratch_, sizeof(txScratch_), mcMultiAcks_, mcAdvLocPolicy_,
          mcTelemetryModes_, mcManualAddContacts_);
      sendMeshCoreResp(txScratch_, n, viaTcp);
      Serial.printf("[COMPANION MC] APP_START v%u (%s) -> SelfInfo %lu.%03lu MHz\n",
                    static_cast<unsigned>(mcAppVer_), viaTcp ? "TCP" : "BLE",
                    static_cast<unsigned long>(rc.freqKhz / 1000U),
                    static_cast<unsigned long>(rc.freqKhz % 1000U));
      break;
    }

    case mc::kCmdGetContacts: {
      uint32_t since = 0;
      if (len >= 5) {
        since = cdetail::readLe32(data + 1);
      }
      uint32_t matching = 0;
      uint32_t newestMod = 0;
      const size_t total = mesh_->peerCount();
      for (size_t i = 0; i < total; ++i) {
        const auto* p = mesh_->peerAt(i);
        if (p == nullptr || p->protocol != core::MeshProtocol::MeshCore) continue;
        const uint32_t mod = validEpochOr(p->lastHeardSec, currentEpochSec());
        if (since == 0 || mod > since) {
          ++matching;
          if (mod > newestMod) newestMod = mod;
        }
      }
      size_t n = mc::encodeContactsStart(matching, txScratch_, sizeof(txScratch_));
      sendMeshCoreResp(txScratch_, n, viaTcp);

      for (size_t i = 0; i < total; ++i) {
        const auto* p = mesh_->peerAt(i);
        if (p == nullptr || p->protocol != core::MeshProtocol::MeshCore) continue;
        const uint32_t mod = validEpochOr(p->lastHeardSec, currentEpochSec());
        if (since > 0 && mod <= since) continue;

        uint8_t pub[32]{};
        if (p->hasPubKey) {
          std::memcpy(pub, p->pubKey, 32);
        } else {
          cdetail::writeLe32(pub, p->nodeId);
        }
        const char* name = p->longName[0] != '\0' ? p->longName : p->shortName;
        const int32_t latE6 = p->hasPosition ? (p->latE7 / 10) : 0;
        const int32_t lonE6 = p->hasPosition ? (p->lonE7 / 10) : 0;
        n = mc::encodeContact(pub, p->nodeRole, -1, name, mod, latE6, lonE6, mod, txScratch_,
                              sizeof(txScratch_));
        sendMeshCoreResp(txScratch_, n, viaTcp);
      }

      n = mc::encodeEndOfContacts(validEpochOr(newestMod, currentEpochSec()), txScratch_,
                                  sizeof(txScratch_));
      sendMeshCoreResp(txScratch_, n, viaTcp);
      break;
    }

    case mc::kCmdGetChannel: {
#if defined(LILYOS_COMPACT_RAM)
      constexpr uint8_t kMcMaxCh = 16U;
#else
      constexpr uint8_t kMcMaxCh = 32U;
#endif
      if (len < 2 || data[1] >= kMcMaxCh) {
        const size_t n = mc::encodeErr(kMcErrNotFound, txScratch_, sizeof(txScratch_));
        sendMeshCoreResp(txScratch_, n, viaTcp);
        break;
      }
      const uint8_t slot = data[1];
      const auto* ch = findMeshCoreChannelBySlot(slot);
      if (ch != nullptr) {
        const char* repName =
            (slot == 0 && (ch->isDefault || std::strcmp(ch->name, "#public") == 0)) ? "Public"
                                                                                    : ch->name;
        const size_t n = mc::encodeChannelInfo(slot, repName, ch->psk, txScratch_,
                                               sizeof(txScratch_));
        sendMeshCoreResp(txScratch_, n, viaTcp);
      } else {
        const uint8_t zero16[16]{};
        const size_t n = mc::encodeChannelInfo(slot, "", zero16, txScratch_, sizeof(txScratch_));
        sendMeshCoreResp(txScratch_, n, viaTcp);
      }
      break;
    }

    case mc::kCmdSetChannel: {
      if (len < 50) {
        const size_t n = mc::encodeErr(kMcErrBadState, txScratch_, sizeof(txScratch_));
        sendMeshCoreResp(txScratch_, n, viaTcp);
        break;
      }
      const uint8_t slot = data[1];
      char name[33]{};
      std::memcpy(name, data + 2, 32);
      name[32] = '\0';
      const uint8_t* secret = data + 34;

      if (name[0] == '\0') {
        const auto* existing = findMeshCoreChannelBySlot(slot);
        if (existing != nullptr && !existing->isDefault) {
          mesh_->removeChannel(existing->id);
        }
      } else if (name[0] == '#') {
        mesh_->addMeshCoreHashtagChannel(name);
      } else if (std::strcmp(name, "Public") != 0) {
        char hexKey[36]{};
        bytesToHex(secret, 16, hexKey, sizeof(hexKey));
        mesh_->addMeshCorePskChannel(name, hexKey);
      }
      const size_t n = mc::encodeOk(txScratch_, sizeof(txScratch_));
      sendMeshCoreResp(txScratch_, n, viaTcp);
      break;
    }

    case mc::kCmdGetDeviceTime: {
      const size_t n = mc::encodeCurrTime(currentEpochSec(), txScratch_, sizeof(txScratch_));
      sendMeshCoreResp(txScratch_, n, viaTcp);
      break;
    }

    case mc::kCmdSetDeviceTime: {
      if (len >= 5) {
        const uint32_t epoch = cdetail::readLe32(data + 1);
        if (epoch >= kMinValidEpochSec) {
          syncedEpochBase_ = epoch;
          syncedEpochAtMs_ = millis();
          struct timeval tv{};
          tv.tv_sec = static_cast<time_t>(epoch);
          tv.tv_usec = 0;
          settimeofday(&tv, nullptr);
        }
      }
      const size_t n = mc::encodeOk(txScratch_, sizeof(txScratch_));
      sendMeshCoreResp(txScratch_, n, viaTcp);
      break;
    }

    case mc::kCmdGetBattAndStorage: {
      const auto bat = bsp_->power().readBattery();
      const uint16_t mv = bat.millivolts > 0 ? static_cast<uint16_t>(bat.millivolts) : 3950U;
      const auto st = bsp_->storage().stats();
      const uint32_t usedKb = static_cast<uint32_t>(st.littlefsUsedBytes / 1024ULL);
      const uint32_t totalKb = static_cast<uint32_t>(st.littlefsTotalBytes / 1024ULL);
      const size_t n = mc::encodeBattAndStorage(mv, usedKb, totalKb > 0 ? totalKb : 512U,
                                                txScratch_, sizeof(txScratch_));
      sendMeshCoreResp(txScratch_, n, viaTcp);
      break;
    }

    case mc::kCmdSendSelfAdvert: {
      mesh_->sendAnnounce();
      const size_t n = mc::encodeOk(txScratch_, sizeof(txScratch_));
      sendMeshCoreResp(txScratch_, n, viaTcp);
      break;
    }

    case mc::kCmdSetAdvertName: {
      if (len > 1) {
        const size_t nlen = (len - 1) < (sizeof(bsp_->settings().nodeName) - 1)
                                ? (len - 1)
                                : (sizeof(bsp_->settings().nodeName) - 1);
        std::memcpy(bsp_->settings().nodeName, data + 1, nlen);
        bsp_->settings().nodeName[nlen] = '\0';
        bsp_->settingsStore().save(bsp_->settings());
      }
      const size_t n = mc::encodeOk(txScratch_, sizeof(txScratch_));
      sendMeshCoreResp(txScratch_, n, viaTcp);
      break;
    }

    case mc::kCmdSetRadioParams: {
      if (len >= 11) {
        uint32_t freq = cdetail::readLe32(data + 1);
        uint32_t bw = cdetail::readLe32(data + 5);
        const uint8_t sf = data[9];
        const uint8_t cr = data[10];
        if (freq > 10000000UL) freq /= 1000UL;  // Hz -> kHz safety
        if (bw > 0 && bw <= 500UL) bw *= 1000UL;
        auto cfg = radio_->config();
        cfg.profile = core::RadioProfile::MeshCore;
        cfg.syncWord = 0x12;
        if (freq >= 150000UL && freq <= 960000UL) cfg.freqKhz = freq;
        if (bw >= 7800UL && bw <= 500000UL) cfg.bwHz = bw;
        if (sf >= 5 && sf <= 12) cfg.sf = sf;
        if (cr >= 5 && cr <= 8) cfg.crDenom = cr;
        if (len >= 12) {
          mcClientRepeat_ = data[11] != 0 ? 1U : 0U;
        }
        radio_->applyConfig(cfg, true);
      }
      const size_t n = mc::encodeOk(txScratch_, sizeof(txScratch_));
      sendMeshCoreResp(txScratch_, n, viaTcp);
      break;
    }

    case mc::kCmdSetRadioTxPower: {
      if (len >= 2) {
        int8_t pwr = static_cast<int8_t>(data[1]);
        if (pwr < 2) pwr = 2;
        const int8_t maxPwr = radio_->maxTxPowerDbm();
        if (pwr > maxPwr) pwr = maxPwr;
        auto cfg = radio_->config();
        cfg.txPowerDbm = pwr;
        radio_->applyConfig(cfg, true);
      }
      const size_t n = mc::encodeOk(txScratch_, sizeof(txScratch_));
      sendMeshCoreResp(txScratch_, n, viaTcp);
      break;
    }

    case mc::kCmdSendChannelTxtMsg: {
      if (len < 8) {
        const size_t n = mc::encodeErr(kMcErrBadState, txScratch_, sizeof(txScratch_));
        sendMeshCoreResp(txScratch_, n, viaTcp);
        break;
      }
      const uint8_t chSlot = data[2];
      char text[180]{};
      const size_t tlen = (len - 7) < (sizeof(text) - 1) ? (len - 7) : (sizeof(text) - 1);
      std::memcpy(text, data + 7, tlen);
      text[tlen] = '\0';

      const auto* ch = findMeshCoreChannelBySlot(chSlot);
      if (ch == nullptr) ch = findMeshCoreChannelBySlot(0);
      if (ch != nullptr && text[0] != '\0') {
        const auto err = mesh_->sendChannelMessage(ch->id, text);
        const size_t n = (err == core::Error::Ok)
                             ? mc::encodeOk(txScratch_, sizeof(txScratch_))
                             : mc::encodeErr(kMcErrBadState, txScratch_, sizeof(txScratch_));
        sendMeshCoreResp(txScratch_, n, viaTcp);
      } else {
        const size_t n = mc::encodeErr(kMcErrNotFound, txScratch_, sizeof(txScratch_));
        sendMeshCoreResp(txScratch_, n, viaTcp);
      }
      break;
    }

    case mc::kCmdSendTxtMsg: {
      if (len < 14) {
        const size_t n = mc::encodeErr(kMcErrBadState, txScratch_, sizeof(txScratch_));
        sendMeshCoreResp(txScratch_, n, viaTcp);
        break;
      }
      const uint8_t* pub6 = data + 7;
      char text[180]{};
      const size_t tlen = (len - 13) < (sizeof(text) - 1) ? (len - 13) : (sizeof(text) - 1);
      std::memcpy(text, data + 13, tlen);
      text[tlen] = '\0';

      const core::MeshPeer* match = nullptr;
      const size_t pCount = mesh_->peerCount();
      for (size_t i = 0; i < pCount; ++i) {
        const auto* p = mesh_->peerAt(i);
        if (p == nullptr || p->protocol != core::MeshProtocol::MeshCore) continue;
        if (p->hasPubKey && std::memcmp(p->pubKey, pub6, 6) == 0) {
          match = p;
          break;
        }
      }
      if (match == nullptr) {
        for (size_t i = 0; i < pCount; ++i) {
          const auto* p = mesh_->peerAt(i);
          if (p != nullptr && p->protocol == core::MeshProtocol::MeshCore && p->pubHash == pub6[0]) {
            match = p;
            break;
          }
        }
      }

      if (match != nullptr && text[0] != '\0') {
        const auto err = mesh_->sendDirectMessage(match->nodeId, text);
        if (err == core::Error::Ok) {
          const uint32_t ackTag = cdetail::readLe32(data + 3);
          const size_t n = mc::encodeSent(true, ackTag, 4000, txScratch_, sizeof(txScratch_));
          sendMeshCoreResp(txScratch_, n, viaTcp);
        } else {
          const size_t n = mc::encodeErr(kMcErrBadState, txScratch_, sizeof(txScratch_));
          sendMeshCoreResp(txScratch_, n, viaTcp);
        }
      } else {
        const size_t n = mc::encodeErr(kMcErrNotFound, txScratch_, sizeof(txScratch_));
        sendMeshCoreResp(txScratch_, n, viaTcp);
      }
      break;
    }

    case mc::kCmdSyncNextMessage: {
      if (mcMsgCount_ == 0) {
        const size_t n = mc::encodeNoMoreMessages(txScratch_, sizeof(txScratch_));
        sendMeshCoreResp(txScratch_, n, viaTcp);
        break;
      }
      const QueuedMcMsg q = mcMsgQueue_[mcMsgHead_];
      mcMsgHead_ = (mcMsgHead_ + 1U) % kMcMsgQueueCap;
      --mcMsgCount_;

      const bool v3 = (mcAppVer_ >= 3U);
      size_t n = 0;
      if (q.isChannel) {
        n = mc::encodeChannelMsgRecv(v3, q.snrDb, q.chSlot, q.pathLen, 0, q.timestampSec, q.text,
                                     txScratch_, sizeof(txScratch_));
      } else {
        n = mc::encodeContactMsgRecv(v3, q.snrDb, q.pubKey6, q.pathLen, 0, q.timestampSec, q.text,
                                     txScratch_, sizeof(txScratch_));
      }
      sendMeshCoreResp(txScratch_, n, viaTcp);
      break;
    }

    case mc::kCmdGetCustomVars: {
      txScratch_[0] = mc::kRespCustomVars;
      sendMeshCoreResp(txScratch_, 1, viaTcp);
      break;
    }

    case mc::kCmdGetStats: {
      const uint8_t subType = (len >= 2) ? data[1] : mc::kStatsTypeCore;
      size_t n = 0;
      if (subType == mc::kStatsTypeCore) {
        const auto bat = bsp_->power().readBattery();
        n = mc::encodeStatsCore(bat.millivolts, millis() / 1000UL, 0U,
                                static_cast<uint8_t>(mcMsgCount_), txScratch_, sizeof(txScratch_));
      } else if (subType == mc::kStatsTypeRadio) {
        const auto& rm = radio_->metrics();
        const int16_t nf = static_cast<int16_t>(rm.instantRssiDbm < -10.0f ? rm.instantRssiDbm : -110.0f);
        const int8_t lr = static_cast<int8_t>(rm.lastRssiDbm < 0.0f ? rm.lastRssiDbm : -100.0f);
        n = mc::encodeStatsRadio(nf, lr, rm.lastSnrDb, rm.txCount / 4U, millis() / 1000UL,
                                 txScratch_, sizeof(txScratch_));
      } else if (subType == mc::kStatsTypePackets) {
        const auto& rm = radio_->metrics();
        n = mc::encodeStatsPackets(rm.rxCount, rm.txCount, rm.txCount, 0U, rm.rxCount, 0U,
                                   txScratch_, sizeof(txScratch_), rm.crcErrCount);
      } else {
        n = mc::encodeErr(kMcErrIllegalArg, txScratch_, sizeof(txScratch_));
      }
      sendMeshCoreResp(txScratch_, n, viaTcp);
      break;
    }

    case mc::kCmdSetPathHashMode: {
      if (len >= 3 && data[2] <= 2U) {
        mcPathHashMode_ = data[2];
        const size_t n = mc::encodeOk(txScratch_, sizeof(txScratch_));
        sendMeshCoreResp(txScratch_, n, viaTcp);
      } else {
        const size_t n = mc::encodeErr(kMcErrIllegalArg, txScratch_, sizeof(txScratch_));
        sendMeshCoreResp(txScratch_, n, viaTcp);
      }
      break;
    }

    case mc::kCmdSetAdvertLatLon: {
      if (len >= 9) {
        const int32_t lat = static_cast<int32_t>(cdetail::readLe32(data + 1));
        const int32_t lon = static_cast<int32_t>(cdetail::readLe32(data + 5));
        if (lat >= -90000000 && lat <= 90000000 && lon >= -180000000 && lon <= 180000000) {
          mcManualLatE6_ = lat;
          mcManualLonE6_ = lon;
          mcHasManualPos_ = (lat != 0 || lon != 0);
          const size_t n = mc::encodeOk(txScratch_, sizeof(txScratch_));
          sendMeshCoreResp(txScratch_, n, viaTcp);
        } else {
          const size_t n = mc::encodeErr(kMcErrIllegalArg, txScratch_, sizeof(txScratch_));
          sendMeshCoreResp(txScratch_, n, viaTcp);
        }
      } else {
        const size_t n = mc::encodeErr(kMcErrIllegalArg, txScratch_, sizeof(txScratch_));
        sendMeshCoreResp(txScratch_, n, viaTcp);
      }
      break;
    }

    case mc::kCmdGetTuningParams: {
      const size_t n =
          mc::encodeTuningParams(mcRxDelayMs_, mcAirtimeFactorMs_, txScratch_, sizeof(txScratch_));
      sendMeshCoreResp(txScratch_, n, viaTcp);
      break;
    }

    case mc::kCmdSetTuningParams: {
      if (len >= 9) {
        mcRxDelayMs_ = cdetail::readLe32(data + 1);
        mcAirtimeFactorMs_ = cdetail::readLe32(data + 5);
        const size_t n = mc::encodeOk(txScratch_, sizeof(txScratch_));
        sendMeshCoreResp(txScratch_, n, viaTcp);
      } else {
        const size_t n = mc::encodeErr(kMcErrIllegalArg, txScratch_, sizeof(txScratch_));
        sendMeshCoreResp(txScratch_, n, viaTcp);
      }
      break;
    }

    case mc::kCmdSetOtherParams: {
      if (len >= 2) {
        mcManualAddContacts_ = data[1];
        if (len >= 3) mcTelemetryModes_ = data[2];
        if (len >= 4) mcAdvLocPolicy_ = data[3];
        if (len >= 5) mcMultiAcks_ = data[4];
      }
      const size_t n = mc::encodeOk(txScratch_, sizeof(txScratch_));
      sendMeshCoreResp(txScratch_, n, viaTcp);
      break;
    }

    case mc::kCmdGetAutoaddConfig: {
      const size_t n = mc::encodeAutoaddConfig(mcAutoaddConfig_, mcAutoaddMaxHops_, txScratch_,
                                               sizeof(txScratch_));
      sendMeshCoreResp(txScratch_, n, viaTcp);
      break;
    }

    case mc::kCmdSetAutoaddConfig: {
      if (len >= 2) {
        mcAutoaddConfig_ = data[1];
        if (len >= 3) {
          mcAutoaddMaxHops_ = data[2] <= 64U ? data[2] : 64U;
        }
      }
      const size_t n = mc::encodeOk(txScratch_, sizeof(txScratch_));
      sendMeshCoreResp(txScratch_, n, viaTcp);
      break;
    }

    case mc::kCmdGetAllowedRepeatFreq: {
      const size_t n = mc::encodeAllowedRepeatFreq(txScratch_, sizeof(txScratch_));
      sendMeshCoreResp(txScratch_, n, viaTcp);
      break;
    }

    case mc::kCmdGetDefaultFloodScope: {
      const size_t n = mc::encodeDefaultFloodScope(mcDefaultScopeName_, mcDefaultScopeKey_,
                                                   txScratch_, sizeof(txScratch_));
      sendMeshCoreResp(txScratch_, n, viaTcp);
      break;
    }

    case mc::kCmdSetDefaultFloodScope: {
      if (len >= 48) {
        char nameBuf[32]{};
        std::memcpy(nameBuf, data + 1, 31);
        nameBuf[31] = '\0';
        if (nameBuf[0] != '\0') {
          snprintf(mcDefaultScopeName_, sizeof(mcDefaultScopeName_), "%s", nameBuf);
          std::memcpy(mcDefaultScopeKey_, data + 32, 16);
          const size_t n = mc::encodeOk(txScratch_, sizeof(txScratch_));
          sendMeshCoreResp(txScratch_, n, viaTcp);
        } else {
          const size_t n = mc::encodeErr(kMcErrIllegalArg, txScratch_, sizeof(txScratch_));
          sendMeshCoreResp(txScratch_, n, viaTcp);
        }
      } else {
        std::memset(mcDefaultScopeName_, 0, sizeof(mcDefaultScopeName_));
        std::memset(mcDefaultScopeKey_, 0, sizeof(mcDefaultScopeKey_));
        const size_t n = mc::encodeOk(txScratch_, sizeof(txScratch_));
        sendMeshCoreResp(txScratch_, n, viaTcp);
      }
      break;
    }

    case mc::kCmdSetDevicePin: {
      if (len >= 5) {
        const uint32_t pin = cdetail::readLe32(data + 1);
        if (pin == 0U || (pin >= 100000U && pin <= 999999U)) {
          mcBlePin_ = pin;
          const size_t n = mc::encodeOk(txScratch_, sizeof(txScratch_));
          sendMeshCoreResp(txScratch_, n, viaTcp);
          break;
        }
      }
      const size_t n = mc::encodeErr(kMcErrIllegalArg, txScratch_, sizeof(txScratch_));
      sendMeshCoreResp(txScratch_, n, viaTcp);
      break;
    }

    case mc::kCmdSetCustomVar: {
      bool valid = false;
      for (size_t i = 1; i < len; ++i) {
        if (data[i] == ':') {
          valid = (i > 1);
          break;
        }
      }
      const size_t n = valid ? mc::encodeOk(txScratch_, sizeof(txScratch_))
                             : mc::encodeErr(kMcErrIllegalArg, txScratch_, sizeof(txScratch_));
      sendMeshCoreResp(txScratch_, n, viaTcp);
      break;
    }

    case mc::kCmdGetContactByKey: {
      const core::MeshPeer* match = nullptr;
      if (len >= 33) {
        const size_t pCount = mesh_->peerCount();
        for (size_t i = 0; i < pCount; ++i) {
          const auto* p = mesh_->peerAt(i);
          if (p != nullptr && p->protocol == core::MeshProtocol::MeshCore && p->hasPubKey &&
              std::memcmp(p->pubKey, data + 1, 32) == 0) {
            match = p;
            break;
          }
        }
      }
      if (match != nullptr) {
        const uint32_t mod = validEpochOr(match->lastHeardSec, currentEpochSec());
        const char* name = match->longName[0] != '\0' ? match->longName : match->shortName;
        const int32_t latE6 = match->hasPosition ? (match->latE7 / 10) : 0;
        const int32_t lonE6 = match->hasPosition ? (match->lonE7 / 10) : 0;
        const size_t n = mc::encodeContact(match->pubKey, match->nodeRole, -1, name, mod, latE6,
                                           lonE6, mod, txScratch_, sizeof(txScratch_));
        sendMeshCoreResp(txScratch_, n, viaTcp);
      } else {
        const size_t n = mc::encodeErr(kMcErrNotFound, txScratch_, sizeof(txScratch_));
        sendMeshCoreResp(txScratch_, n, viaTcp);
      }
      break;
    }

    case mc::kCmdExportContact: {
      if (len < 33) {
        // Export SELF contact advert packet (used by MeshCore app Share / QR Code)
        bool hasPos = mcHasManualPos_;
        int32_t latE7 = mcManualLatE6_ * 10;
        int32_t lonE7 = mcManualLonE6_ * 10;
#if defined(LILYOS_HAS_GPS)
        if (gps_ != nullptr && gps_->snapshot().hasFix) {
          hasPos = true;
          latE7 = gps_->snapshot().latE7;
          lonE7 = gps_->snapshot().lonE7;
        }
#endif
        const auto role = mesh_->repeaterConfig().enabled ? core::meshcore::NodeRole::Repeater
                                                          : core::meshcore::NodeRole::Chat;
        txScratch_[0] = mc::kRespExportContact;
        const size_t pktLen = core::meshcore::encodeAdvertPacket(
            mesh_->identity().ed25519Seed, mesh_->identity().ed25519Pub, currentEpochSec(), role,
            bsp_->settings().nodeName, hasPos, latE7, lonE7, txScratch_ + 1,
            sizeof(txScratch_) - 1);
        if (pktLen > 0) {
          sendMeshCoreResp(txScratch_, 1U + pktLen, viaTcp);
        } else {
          const size_t n = mc::encodeErr(kMcErrTableFull, txScratch_, sizeof(txScratch_));
          sendMeshCoreResp(txScratch_, n, viaTcp);
        }
      } else {
        const size_t n = mc::encodeErr(kMcErrNotFound, txScratch_, sizeof(txScratch_));
        sendMeshCoreResp(txScratch_, n, viaTcp);
      }
      break;
    }

    case mc::kCmdExportPrivateKey:
    case mc::kCmdImportPrivateKey: {
      const size_t n = mc::encodeDisabled(txScratch_, sizeof(txScratch_));
      sendMeshCoreResp(txScratch_, n, viaTcp);
      break;
    }

    case mc::kCmdSendTelemetryReq: {
      if (len == 4) {
        // Self telemetry request -> live CayenneLPP battery voltage push
        const auto bat = bsp_->power().readBattery();
        const uint16_t mv = bat.millivolts > 0 ? static_cast<uint16_t>(bat.millivolts) : 3950U;
        const size_t n = mc::encodeSelfTelemetryPush(mesh_->identity().ed25519Pub, mv, txScratch_,
                                                     sizeof(txScratch_));
        sendMeshCoreResp(txScratch_, n, viaTcp);
      } else {
        const size_t n = mc::encodeErr(kMcErrNotFound, txScratch_, sizeof(txScratch_));
        sendMeshCoreResp(txScratch_, n, viaTcp);
      }
      break;
    }

    case mc::kCmdSendControlData: {
      if (len >= 2 && (data[1] & 0x80U) != 0U) {
        // Transmit MeshCore zero-hop control frame (e.g. Node Discovery) over LoRa
        uint8_t wire[200]{};
        const size_t plen = (len - 1) <= 196 ? (len - 1) : 196;
        wire[0] = static_cast<uint8_t>((0x0BU << 2) | 0x02U);  // PAYLOAD_TYPE_CONTROL | ROUTE_DIRECT
        wire[1] = 0x00;  // zero-hop path
        std::memcpy(wire + 2, data + 1, plen);
        radio_->transmit(wire, 2U + plen);
        const size_t n = mc::encodeOk(txScratch_, sizeof(txScratch_));
        sendMeshCoreResp(txScratch_, n, viaTcp);
      } else {
        const size_t n = mc::encodeErr(kMcErrIllegalArg, txScratch_, sizeof(txScratch_));
        sendMeshCoreResp(txScratch_, n, viaTcp);
      }
      break;
    }

    case mc::kCmdReboot: {
      if (len >= 7 && std::memcmp(data + 1, "reboot", 6) == 0) {
        const size_t n = mc::encodeOk(txScratch_, sizeof(txScratch_));
        sendMeshCoreResp(txScratch_, n, viaTcp);
        delay(120);
        ESP.restart();
      } else {
        const size_t n = mc::encodeErr(kMcErrIllegalArg, txScratch_, sizeof(txScratch_));
        sendMeshCoreResp(txScratch_, n, viaTcp);
      }
      break;
    }

    case mc::kCmdRunCliCommand: {
      char cmdStr[96]{};
      const size_t clen = (len > 1) ? ((len - 1) < sizeof(cmdStr) - 1 ? (len - 1) : sizeof(cmdStr) - 1) : 0;
      if (clen > 0) std::memcpy(cmdStr, data + 1, clen);
      cmdStr[clen] = '\0';
      char reply[160]{};
      if (std::strcmp(cmdStr, "ver") == 0) {
        snprintf(reply, sizeof(reply), "%s (%s, %s)", core::kMeshCoreCompanionFwVer,
                 core::kOsTitleVersion, core::kBoardName);
      } else if (std::strcmp(cmdStr, "clock") == 0) {
        snprintf(reply, sizeof(reply), "%lu", static_cast<unsigned long>(currentEpochSec()));
      } else if (std::strcmp(cmdStr, "get name") == 0) {
        snprintf(reply, sizeof(reply), "-> %s", bsp_->settings().nodeName);
      } else if (std::strcmp(cmdStr, "get freq") == 0) {
        const auto& rc = radio_->config();
        snprintf(reply, sizeof(reply), "-> %lu.%03lu MHz SF%u BW%lu CR4/%u",
                 static_cast<unsigned long>(rc.freqKhz / 1000U),
                 static_cast<unsigned long>(rc.freqKhz % 1000U), static_cast<unsigned>(rc.sf),
                 static_cast<unsigned long>(rc.bwHz / 1000U), static_cast<unsigned>(rc.crDenom));
      } else if (std::strcmp(cmdStr, "get tx") == 0) {
        snprintf(reply, sizeof(reply), "-> %d dBm", static_cast<int>(radio_->config().txPowerDbm));
      } else if (std::strcmp(cmdStr, "advert") == 0) {
        mesh_->sendAnnounce();
        snprintf(reply, sizeof(reply), "OK - Advert sent");
      } else if (std::strcmp(cmdStr, "radio mt") == 0 ||
                 std::strcmp(cmdStr, "radio meshtastic") == 0) {
        radio_->switchProfile(core::RadioProfile::Meshtastic);
        mesh_->syncDefaultMeshtasticChannel();
        if (ble_ != nullptr && ble_->isEnabled()) {
          const size_t n =
              mc::encodeCliReply("OK - Switching to Meshtastic BLE...", txScratch_, sizeof(txScratch_));
          sendMeshCoreResp(txScratch_, n, viaTcp);
          delay(180);
          ESP.restart();
        }
        snprintf(reply, sizeof(reply), "OK - Radio switched to Meshtastic");
      } else if (std::strcmp(cmdStr, "radio mc") == 0 ||
                 std::strcmp(cmdStr, "radio meshcore") == 0) {
        radio_->switchProfile(core::RadioProfile::MeshCore);
        mesh_->syncDefaultMeshtasticChannel();
        snprintf(reply, sizeof(reply), "OK - Radio switched to MeshCore");
      } else if (std::strcmp(cmdStr, "reboot") == 0) {
        const size_t n = mc::encodeCliReply("Rebooting...", txScratch_, sizeof(txScratch_));
        sendMeshCoreResp(txScratch_, n, viaTcp);
        delay(120);
        ESP.restart();
      } else {
        snprintf(reply, sizeof(reply), "Unknown command: %s", cmdStr);
      }
      const size_t n = mc::encodeCliReply(reply, txScratch_, sizeof(txScratch_));
      sendMeshCoreResp(txScratch_, n, viaTcp);
      break;
    }

    case mc::kCmdSendTracePath: {
      if (len > 10) {
        const uint32_t tag = cdetail::readLe32(data + 1);
        const size_t n = mc::encodeSent(false, tag, 3500U, txScratch_, sizeof(txScratch_));
        sendMeshCoreResp(txScratch_, n, viaTcp);
      } else {
        const size_t n = mc::encodeErr(kMcErrIllegalArg, txScratch_, sizeof(txScratch_));
        sendMeshCoreResp(txScratch_, n, viaTcp);
      }
      break;
    }

    case mc::kCmdGetAdvertPath:
    case mc::kCmdHasConnection:
    case mc::kCmdSendLogin:
    case mc::kCmdSendAnonReq:
    case mc::kCmdSendStatusReq:
    case mc::kCmdSendPathDiscoveryReq:
    case mc::kCmdSendBinaryReq: {
      const size_t n = mc::encodeErr(kMcErrNotFound, txScratch_, sizeof(txScratch_));
      sendMeshCoreResp(txScratch_, n, viaTcp);
      break;
    }

    case mc::kCmdAddUpdateContact:
    case mc::kCmdResetPath:
    case mc::kCmdRemoveContact:
    case mc::kCmdShareContact:
    case mc::kCmdImportContact:
    case mc::kCmdLogout:
    case mc::kCmdSetFloodScopeKey:
    case mc::kCmdSendRawData:
    case mc::kCmdSendChannelData:
    case mc::kCmdSendRawPacket: {
      const size_t n = mc::encodeOk(txScratch_, sizeof(txScratch_));
      sendMeshCoreResp(txScratch_, n, viaTcp);
      break;
    }

    default: {
      Serial.printf("[COMPANION MC] UNSUPPORTED cmd=0x%02X len=%u\n",
                    static_cast<unsigned>(cmd), static_cast<unsigned>(len));
      const size_t n = mc::encodeErr(kMcErrUnsupported, txScratch_, sizeof(txScratch_));
      sendMeshCoreResp(txScratch_, n, viaTcp);
      break;
    }
  }
}

// ============================================================================
// Meshtastic Companion Helpers & ToRadio Handler
// ============================================================================

void CompanionBridge::sendMeshtasticFromRadio(const uint8_t* payload, size_t len, bool viaTcp) {
  if (payload == nullptr || len == 0) return;
  if (viaTcp) {
    if (mtTcpConn_ && mtTcpClient_ && mtTcpClient_.connected()) {
      const size_t wlen = mt::MeshtasticTcpFramer::wrapOutbound(payload, len, wrapScratch_,
                                                                sizeof(wrapScratch_));
      if (wlen > 0) {
        mtTcpClient_.write(wrapScratch_, wlen);
        ++txRespCount_;
      }
    }
  } else if (ble_ != nullptr) {
    if (ble_->enqueueMeshtasticFromRadio(payload, len)) {
      ++txRespCount_;
    }
  }
}

void CompanionBridge::sendMeshtasticBroadcast(const uint8_t* payload, size_t len) {
  if (payload == nullptr || len == 0) return;
  if (mtTcpConn_ && mtTcpClient_ && mtTcpClient_.connected()) {
    sendMeshtasticFromRadio(payload, len, true);
  }
  if (ble_ != nullptr && ble_->isClientConnected() && ble_->profile() == BleProfile::Meshtastic) {
    sendMeshtasticFromRadio(payload, len, false);
  }
}

const core::MeshChannel* CompanionBridge::findMeshtasticChannelBySlot(uint8_t slot) const {
  if (mesh_ == nullptr) return nullptr;
  uint8_t cur = 0;
  const size_t n = mesh_->channelCount();
  for (size_t i = 0; i < n; ++i) {
    const auto* ch = mesh_->channelAt(i);
    if (ch != nullptr && ch->protocol == core::MeshProtocol::Meshtastic) {
      if (cur == slot) return ch;
      ++cur;
    }
  }
  return nullptr;
}

uint8_t CompanionBridge::findMeshtasticSlotByChannelId(uint8_t channelId) const {
  if (mesh_ == nullptr) return 0;
  uint8_t cur = 0;
  const size_t n = mesh_->channelCount();
  for (size_t i = 0; i < n; ++i) {
    const auto* ch = mesh_->channelAt(i);
    if (ch != nullptr && ch->protocol == core::MeshProtocol::Meshtastic) {
      if (ch->id == channelId) return cur;
      ++cur;
    }
  }
  return 0;
}

core::RadioConfig CompanionBridge::getMeshtasticRadioConfig() const {
  if (radio_ == nullptr) return core::defaultRadioConfig();
  return (radio_->config().profile == core::RadioProfile::Meshtastic)
             ? radio_->config()
             : radio_->savedProfileConfig(core::RadioProfile::Meshtastic);
}

void CompanionBridge::snapshotMeshtasticSlots(mesh::MeshtasticSlotSpec out[8]) const {
  for (size_t i = 0; i < 8U; ++i) out[i] = mesh::MeshtasticSlotSpec{};
  if (mesh_ == nullptr) return;
  size_t slot = 0;
  const size_t n = mesh_->channelCount();
  for (size_t i = 0; i < n && slot < 8U; ++i) {
    const auto* ch = mesh_->channelAt(i);
    if (ch == nullptr || ch->protocol != core::MeshProtocol::Meshtastic) continue;
    out[slot].role = (slot == 0U) ? 1U : 2U;
    snprintf(out[slot].name, sizeof(out[slot].name), "%s", ch->name);
    out[slot].pskLen = ch->pskLen <= sizeof(out[slot].psk) ? ch->pskLen : sizeof(out[slot].psk);
    if (out[slot].pskLen > 0U) {
      std::memcpy(out[slot].psk, ch->psk, out[slot].pskLen);
    }
    ++slot;
  }
}

void CompanionBridge::sendMeshtasticLoRaConfig(bool viaTcp) {
  if (radio_ == nullptr) return;
  const auto rc = getMeshtasticRadioConfig();
  const auto* primCh = findMeshtasticChannelBySlot(0);
  const char* primName = (primCh != nullptr && primCh->name[0]) ? primCh->name : "LongFast";
  const uint32_t slotFreq =
      core::computeMeshtasticSlotFreqKhz(rc.region, rc.bwHz, rc.channelSlot, primName);
  const bool emitOverride =
      (rc.freqKhz > slotFreq + 10U) || (rc.freqKhz + 10U < slotFreq);
  const size_t n = mt::encodeFromRadioLoRaConfig(
      nextMtSeq(), rc.region, rc.sf, rc.bwHz / 1000U, rc.crDenom,
      static_cast<float>(rc.freqKhz) / 1000.0f, rc.txPowerDbm, !radio_->metrics().listenOnly,
      txScratch_, sizeof(txScratch_), rc.channelSlot, emitOverride, radio_->okToMqtt());
  sendMeshtasticFromRadio(txScratch_, n, viaTcp);
}

void CompanionBridge::sendMeshtasticAllChannels(bool viaTcp) {
  if (mesh_ == nullptr) return;
  const auto mtRc = getMeshtasticRadioConfig();
  const char* presetName = core::presetInfo(mtRc.preset).presetChannelName;
  uint8_t chSlot = 0;
  const size_t totalCh = mesh_->channelCount();
  for (size_t i = 0; i < totalCh && chSlot < 8U; ++i) {
    const auto* ch = mesh_->channelAt(i);
    if (ch == nullptr || ch->protocol != core::MeshProtocol::Meshtastic) continue;
    const uint8_t role = (chSlot == 0U) ? 1U : 2U;
    const char* wireName =
        (chSlot == 0U && ch->isDefault && presetName != nullptr &&
         std::strcmp(ch->name, presetName) == 0)
            ? ""
            : ch->name;
    const size_t n = mt::encodeFromRadioChannel(nextMtSeq(), chSlot, role, wireName, ch->psk,
                                                ch->pskLen, txScratch_, sizeof(txScratch_));
    sendMeshtasticFromRadio(txScratch_, n, viaTcp);
    ++chSlot;
  }
  while (chSlot < 8U) {
    const size_t n = mt::encodeFromRadioChannel(nextMtSeq(), chSlot, 0U, "", nullptr, 0,
                                                txScratch_, sizeof(txScratch_));
    sendMeshtasticFromRadio(txScratch_, n, viaTcp);
    ++chSlot;
  }
}

void CompanionBridge::applyAdminLoRaSpec(const mt::AdminLoRaSpec& spec,
                                         core::RadioConfig& cfg) const {
  cfg = getMeshtasticRadioConfig();
  cfg.profile = core::RadioProfile::Meshtastic;
  cfg.syncWord = 0x2B;
  cfg.preambleLen = 16;
  cfg.crcEnabled = true;

  if (spec.hasRegion && spec.region > 0U) {
    cfg.region = mt::meshtasticEnumToRegionId(spec.region);
  }
  if (spec.hasChannelNum) {
    cfg.channelSlot = static_cast<uint16_t>(spec.channelNum);
  }
  if (spec.hasTxPower && spec.txPower > 0) {
    cfg.txPowerDbm = static_cast<int8_t>(spec.txPower);
  }
  if (spec.hasBoostedGain) {
    cfg.boostedRxGain = spec.boostedGain;
  }
  if (spec.hasTxEnabled && radio_ != nullptr &&
      radio_->config().profile == core::RadioProfile::Meshtastic) {
    radio_->setListenOnly(!spec.txEnabled);
  }

  const bool wantPreset =
      spec.usePreset || (spec.hasModemPreset && !spec.hasBandwidth && !spec.hasSpreadFactor);
  if (wantPreset) {
    const auto pId = mt::meshtasticModemPresetToId(spec.modemPreset);
    core::applyPresetToConfig(cfg, pId);
  } else if (spec.hasBandwidth || spec.hasSpreadFactor) {
    cfg.preset = core::ModemPresetId::Custom;
    if (spec.hasBandwidth && spec.bandwidth > 0U) {
      if (spec.bandwidth == 31U) {
        cfg.bwHz = 31250U;
      } else if (spec.bandwidth == 62U) {
        cfg.bwHz = 62500U;
      } else if (spec.bandwidth <= 1000U) {
        cfg.bwHz = spec.bandwidth * 1000U;
      } else {
        cfg.bwHz = spec.bandwidth;
      }
    }
    if (spec.hasSpreadFactor && spec.spreadFactor >= 5U && spec.spreadFactor <= 12U) {
      cfg.sf = static_cast<uint8_t>(spec.spreadFactor);
    }
    if (spec.hasCodingRate && spec.codingRate >= 5U && spec.codingRate <= 8U) {
      cfg.crDenom = static_cast<uint8_t>(spec.codingRate);
    }
  }

  if (spec.hasOverrideFreq && spec.overrideFreqMhz >= 150.0f && spec.overrideFreqMhz <= 960.0f) {
    cfg.freqKhz = static_cast<uint32_t>(std::lround(spec.overrideFreqMhz * 1000.0f));
  } else {
    const char* primName = nullptr;
    if (mtEditActive_ && mtEditHasChannels_ && mtEditSlots_[0].name[0] != '\0') {
      primName = mtEditSlots_[0].name;
    } else if (const auto* ch0 = findMeshtasticChannelBySlot(0);
               ch0 != nullptr && ch0->name[0] != '\0') {
      primName = ch0->name;
    } else {
      primName = core::presetInfo(cfg.preset).presetChannelName;
    }
    cfg.freqKhz = core::computeMeshtasticSlotFreqKhz(cfg.region, cfg.bwHz, cfg.channelSlot,
                                                     primName ? primName : "LongFast");
  }
  cfg = core::sanitizeRadioConfig(cfg);
}

void CompanionBridge::commitPendingMeshtasticEdits(bool pushUpdates, bool viaTcp) {
  const bool didLora = mtEditHasLora_;
  const bool didCh = mtEditHasChannels_;
  const bool didOkMqtt = mtEditHasOkToMqtt_;
  const bool pendingOkMqtt = mtPendingOkToMqtt_;
  const core::RadioConfig stagedLora = mtPendingLoraCfg_;

  mtEditActive_ = false;
  mtEditHasChannels_ = false;
  mtEditHasLora_ = false;
  mtEditHasOkToMqtt_ = false;

  if (didOkMqtt && radio_ != nullptr) {
    radio_->setOkToMqtt(pendingOkMqtt);
  }
  if (didLora && radio_ != nullptr) {
    radio_->saveProfileConfig(core::RadioProfile::Meshtastic, stagedLora);
  }
  if (didCh && mesh_ != nullptr) {
    mesh_->applyMeshtasticChannelTable(mtEditSlots_);
  }
  if (didLora && didCh && stagedLora.channelSlot == 0U && radio_ != nullptr) {
    // Re-derive auto slot frequency if primary channel name changed in the same batch
    core::RadioConfig re = getMeshtasticRadioConfig();
    if (const auto* ch0 = findMeshtasticChannelBySlot(0);
        ch0 != nullptr && ch0->name[0] != '\0') {
      const uint32_t wantF =
          core::computeMeshtasticSlotFreqKhz(re.region, re.bwHz, 0U, ch0->name);
      if (wantF != re.freqKhz) {
        re.freqKhz = wantF;
        radio_->saveProfileConfig(core::RadioProfile::Meshtastic, re);
      }
    }
  }
  if (mesh_ != nullptr) {
    mesh_->syncDefaultMeshtasticChannel();
  }
  ++revision_;

  if (pushUpdates) {
    sendMeshtasticLoRaConfig(viaTcp);
    sendMeshtasticAllChannels(viaTcp);
  }
}

void CompanionBridge::handleMeshtasticAdmin(const mt::ToRadioParsed& parsed, bool viaTcp) {
  const auto& id = mesh_->identity();
  const uint32_t myId = id.meshtasticNodeId;
  const uint32_t replyTo = (parsed.fromNode != 0U) ? parsed.fromNode : myId;

  // Always acknowledge queue receipt immediately
  const size_t nQ = mt::encodeFromRadioQueueStatus(nextMtSeq(), 0, 16, 16, parsed.packetId,
                                                   txScratch_, sizeof(txScratch_));
  sendMeshtasticFromRadio(txScratch_, nQ, viaTcp);

  auto sendRoutingAck = [&](uint32_t errCode) {
    const size_t nAck = mt::encodeFromRadioRoutingAck(
        nextMtSeq(), myId, replyTo, mesh_->nextExternalPacketId(), parsed.packetId, errCode,
        txScratch_, sizeof(txScratch_));
    sendMeshtasticFromRadio(txScratch_, nAck, viaTcp);
  };

  auto sendAdminReply = [&](size_t respLen) {
    if (respLen == 0U) return;
    const size_t nPkt = mt::encodeFromRadioPacket(
        nextMtSeq(), myId, replyTo, 0, mesh_->nextExternalPacketId(),
        static_cast<uint32_t>(core::meshtastic::PortNum::Admin), mtAdminRespScratch_, respLen,
        parsed.packetId, txScratch_, sizeof(txScratch_));
    sendMeshtasticFromRadio(txScratch_, nPkt, viaTcp);
  };

  if (!mt::parseAdminMessage(parsed.rawPayload, parsed.rawPayloadLen, mtAdminScratch_)) {
    Serial.printf("[COMPANION MT] Unhandled AdminMessage len=%u pktId=0x%08lX\n",
                  static_cast<unsigned>(parsed.rawPayloadLen),
                  static_cast<unsigned long>(parsed.packetId));
    if (parsed.wantAck) sendRoutingAck(0U);
    return;
  }

  const auto& adm = mtAdminScratch_;
  switch (adm.kind) {
    case mt::AdminKind::GetChannelRequest: {
      const uint8_t slot =
          (adm.requestArg > 0U && adm.requestArg <= 8U) ? static_cast<uint8_t>(adm.requestArg - 1U)
                                                        : 0U;
      const auto* ch = findMeshtasticChannelBySlot(slot);
      size_t rLen = 0;
      if (ch != nullptr) {
        const uint8_t role = (slot == 0U) ? 1U : 2U;
        const auto mtRc = getMeshtasticRadioConfig();
        const char* presetName = core::presetInfo(mtRc.preset).presetChannelName;
        const char* wireName =
            (slot == 0U && ch->isDefault && presetName != nullptr &&
             std::strcmp(ch->name, presetName) == 0)
                ? ""
                : ch->name;
        rLen = mt::encodeAdminChannelResponse(slot, role, wireName, ch->psk, ch->pskLen,
                                              mtSessionPasskey_, sizeof(mtSessionPasskey_),
                                              mtAdminRespScratch_, sizeof(mtAdminRespScratch_));
      } else {
        rLen = mt::encodeAdminChannelResponse(slot, 0U, "", nullptr, 0, mtSessionPasskey_,
                                              sizeof(mtSessionPasskey_), mtAdminRespScratch_,
                                              sizeof(mtAdminRespScratch_));
      }
      sendAdminReply(rLen);
      break;
    }

    case mt::AdminKind::GetOwnerRequest: {
      char shortName[5]{};
      mesh_->formatShortName(shortName);
      const size_t rLen = mt::encodeAdminOwnerResponse(
          myId, bsp_->settings().nodeName, shortName, id.x25519Pub, mtSessionPasskey_,
          sizeof(mtSessionPasskey_), mtAdminRespScratch_, sizeof(mtAdminRespScratch_));
      sendAdminReply(rLen);
      break;
    }

    case mt::AdminKind::GetConfigRequest: {
      size_t rLen = 0;
      if (adm.requestArg == 5U) {
        // LORA_CONFIG -> Config.lora (field 6)
        const auto rc = getMeshtasticRadioConfig();
        const auto* primCh = findMeshtasticChannelBySlot(0);
        const char* primName = (primCh != nullptr && primCh->name[0]) ? primCh->name : "LongFast";
        const uint32_t slotFreq =
            core::computeMeshtasticSlotFreqKhz(rc.region, rc.bwHz, rc.channelSlot, primName);
        const bool emitOverride =
            (rc.freqKhz > slotFreq + 10U) || (rc.freqKhz + 10U < slotFreq);
        uint8_t loraInner[80]{};
        const size_t lLen = mt::encodeLoRaConfigInner(
            rc.region, rc.sf, rc.bwHz / 1000U, rc.crDenom,
            static_cast<float>(rc.freqKhz) / 1000.0f, rc.txPowerDbm,
            !radio_->metrics().listenOnly, rc.channelSlot, emitOverride, loraInner,
            sizeof(loraInner), radio_->okToMqtt());
        rLen = mt::encodeAdminConfigResponse(6U, loraInner, lLen, mtSessionPasskey_,
                                             sizeof(mtSessionPasskey_), mtAdminRespScratch_,
                                             sizeof(mtAdminRespScratch_));
      } else if (adm.requestArg == 7U) {
        // SECURITY_CONFIG -> Config.security (field 8)
        uint8_t secInner[48]{};
        size_t sPos = 0;
        core::meshtastic::detail::pbWriteBytesField(secInner, sizeof(secInner), sPos, 1,
                                                    id.x25519Pub, 32);
        rLen = mt::encodeAdminConfigResponse(8U, secInner, sPos, mtSessionPasskey_,
                                             sizeof(mtSessionPasskey_), mtAdminRespScratch_,
                                             sizeof(mtAdminRespScratch_));
      } else {
        // 0=DEVICE(1)..4=DISPLAY(5), 6=BT(7), 8=SESSIONKEY(9), 9=DEVICEUI(10)
        const uint32_t cfgField = (adm.requestArg <= 9U) ? (adm.requestArg + 1U) : 9U;
        rLen = mt::encodeAdminConfigResponse(cfgField, nullptr, 0, mtSessionPasskey_,
                                             sizeof(mtSessionPasskey_), mtAdminRespScratch_,
                                             sizeof(mtAdminRespScratch_));
      }
      sendAdminReply(rLen);
      break;
    }

    case mt::AdminKind::GetModuleConfigRequest: {
      const uint32_t modField = (adm.requestArg < 16U) ? (adm.requestArg + 1U) : 1U;
      const size_t rLen = mt::encodeAdminModuleConfigResponse(
          modField, mtSessionPasskey_, sizeof(mtSessionPasskey_), mtAdminRespScratch_,
          sizeof(mtAdminRespScratch_));
      sendAdminReply(rLen);
      break;
    }

    case mt::AdminKind::GetDeviceMetadataRequest: {
      const size_t rLen = mt::encodeAdminMetadataResponse(
          core::kMeshtasticCompatVersion, true, true, mtSessionPasskey_, sizeof(mtSessionPasskey_),
          mtAdminRespScratch_, sizeof(mtAdminRespScratch_));
      sendAdminReply(rLen);
      break;
    }

    case mt::AdminKind::BeginEditSettings: {
      snapshotMeshtasticSlots(mtEditSlots_);
      mtPendingLoraCfg_ = getMeshtasticRadioConfig();
      mtPendingOkToMqtt_ = (radio_ != nullptr) ? radio_->okToMqtt() : true;
      mtEditActive_ = true;
      mtEditHasChannels_ = false;
      mtEditHasLora_ = false;
      mtEditHasOkToMqtt_ = false;
      mtEditViaTcp_ = viaTcp;
      mtEditStartedMs_ = millis();
      Serial.println("[COMPANION MT] Admin begin_edit_settings");
      sendRoutingAck(0U);
      break;
    }

    case mt::AdminKind::SetChannel: {
      const uint8_t slot = adm.channel.index;
      if (slot >= 8U) {
        sendRoutingAck(32U);  // BAD_REQUEST
        break;
      }
      if (!mtEditActive_) {
        snapshotMeshtasticSlots(mtEditSlots_);
      }
      mtEditSlots_[slot] = mesh::MeshtasticSlotSpec{};
      mtEditSlots_[slot].role = adm.channel.role;
      snprintf(mtEditSlots_[slot].name, sizeof(mtEditSlots_[slot].name), "%s", adm.channel.name);
      mtEditSlots_[slot].pskLen = adm.channel.pskLen <= sizeof(mtEditSlots_[slot].psk)
                                      ? adm.channel.pskLen
                                      : sizeof(mtEditSlots_[slot].psk);
      if (mtEditSlots_[slot].pskLen > 0U) {
        std::memcpy(mtEditSlots_[slot].psk, adm.channel.psk, mtEditSlots_[slot].pskLen);
      }

      Serial.printf("[COMPANION MT] Admin set_channel slot=%u role=%u name='%s' pskLen=%u%s\n",
                    static_cast<unsigned>(slot), static_cast<unsigned>(adm.channel.role),
                    adm.channel.name, static_cast<unsigned>(adm.channel.pskLen),
                    mtEditActive_ ? " (batched)" : " (live)");

      if (mtEditActive_) {
        mtEditHasChannels_ = true;
        mtEditStartedMs_ = millis();
        sendRoutingAck(0U);
      } else {
        mesh_->applyMeshtasticChannelTable(mtEditSlots_);
        sendRoutingAck(0U);
        sendMeshtasticAllChannels(viaTcp);
      }
      break;
    }

    case mt::AdminKind::SetConfig: {
      if (adm.lora.present) {
        core::RadioConfig nextCfg{};
        applyAdminLoRaSpec(adm.lora, nextCfg);
        // Proto3 omits false booleans; full LoRaConfig saves from the app carry region+preset.
        const bool updateOkMqtt =
            adm.lora.hasOkToMqtt || (adm.lora.hasRegion && adm.lora.hasUsePreset);
        const bool nextOkMqtt = adm.lora.hasOkToMqtt ? adm.lora.okToMqtt : false;
        Serial.printf(
            "[COMPANION MT] Admin set_config(LoRa) region=%u preset=%u slot=%u freq=%lu kHz"
            " okMqtt=%s%s\n",
            static_cast<unsigned>(nextCfg.region), static_cast<unsigned>(nextCfg.preset),
            static_cast<unsigned>(nextCfg.channelSlot), static_cast<unsigned long>(nextCfg.freqKhz),
            updateOkMqtt ? (nextOkMqtt ? "true" : "false") : "keep",
            mtEditActive_ ? " (batched)" : " (live)");
        if (mtEditActive_) {
          mtPendingLoraCfg_ = nextCfg;
          mtEditHasLora_ = true;
          if (updateOkMqtt) {
            mtPendingOkToMqtt_ = nextOkMqtt;
            mtEditHasOkToMqtt_ = true;
          }
          mtEditStartedMs_ = millis();
          sendRoutingAck(0U);
        } else {
          if (updateOkMqtt) {
            radio_->setOkToMqtt(nextOkMqtt);
          }
          radio_->saveProfileConfig(core::RadioProfile::Meshtastic, nextCfg);
          mesh_->syncDefaultMeshtasticChannel();
          sendRoutingAck(0U);
          sendMeshtasticLoRaConfig(viaTcp);
        }
      } else {
        Serial.printf("[COMPANION MT] Admin set_config field=%lu (ACKed)\n",
                      static_cast<unsigned long>(adm.setConfigField));
        sendRoutingAck(0U);
      }
      break;
    }

    case mt::AdminKind::SetOwner: {
      if (adm.ownerLongName[0] != '\0') {
        snprintf(bsp_->settings().nodeName, sizeof(bsp_->settings().nodeName), "%.23s",
                 adm.ownerLongName);
        bsp_->settingsStore().save(bsp_->settings());
        Serial.printf("[COMPANION MT] Admin set_owner name='%s'\n", bsp_->settings().nodeName);
      }
      sendRoutingAck(0U);
      break;
    }

    case mt::AdminKind::SetModuleConfig: {
      sendRoutingAck(0U);
      break;
    }

    case mt::AdminKind::SetFavoriteNode: {
      if (adm.targetNodeNum != 0U) {
        mesh_->setPeerPinned(core::MeshProtocol::Meshtastic, adm.targetNodeNum, true);
        Serial.printf("[COMPANION MT] Admin set_favorite_node !%08lx\n",
                      static_cast<unsigned long>(adm.targetNodeNum));
      }
      sendRoutingAck(0U);
      break;
    }

    case mt::AdminKind::RemoveFavoriteNode: {
      if (adm.targetNodeNum != 0U) {
        mesh_->setPeerPinned(core::MeshProtocol::Meshtastic, adm.targetNodeNum, false);
        Serial.printf("[COMPANION MT] Admin remove_favorite_node !%08lx\n",
                      static_cast<unsigned long>(adm.targetNodeNum));
      }
      sendRoutingAck(0U);
      break;
    }

    case mt::AdminKind::CommitEditSettings: {
      Serial.printf("[COMPANION MT] Admin commit_edit_settings (ch=%d lora=%d)\n",
                    mtEditHasChannels_ ? 1 : 0, mtEditHasLora_ ? 1 : 0);
      commitPendingMeshtasticEdits(false, viaTcp);
      sendRoutingAck(0U);
      sendMeshtasticLoRaConfig(viaTcp);
      sendMeshtasticAllChannels(viaTcp);
      break;
    }

    default: {
      if (parsed.wantAck) sendRoutingAck(0U);
      break;
    }
  }
}

void CompanionBridge::handleMeshtasticToRadio(const uint8_t* data, size_t len, bool viaTcp) {
  if (data == nullptr || len == 0 || bsp_ == nullptr || radio_ == nullptr || mesh_ == nullptr) {
    return;
  }
  mt::ToRadioParsed& parsed = mtParsedScratch_;
  if (!mt::parseToRadio(data, len, parsed)) {
    Serial.printf("[COMPANION MT] Unhandled ToRadio len=%u b0=0x%02X port=%lu (%s)\n",
                  static_cast<unsigned>(len), data[0], static_cast<unsigned long>(parsed.portNum),
                  viaTcp ? "TCP" : "BLE");
    return;
  }

  ++rxCmdCount_;
  ++revision_;

  if (parsed.kind == mt::ToRadioKind::WantConfig) {
    mtEditActive_ = false;
    mtEditHasChannels_ = false;
    mtEditHasLora_ = false;
    if (!viaTcp && ble_ != nullptr) {
      // Clear any stale unread FromRadio packets from a prior disconnect so ConfigComplete fits
      ble_->clearTxQueue();
    }
    const auto& id = mesh_->identity();
    const bool configOnly = (parsed.wantConfigId == mt::kSpecialNonceOnlyConfig);
    const bool nodesOnly = (parsed.wantConfigId == mt::kSpecialNonceOnlyNodes);
#if defined(LILYOS_COMPACT_RAM)
    const size_t maxPeers = viaTcp ? 40U : 24U;
#else
    const size_t maxPeers = viaTcp ? mesh::MeshService::kMaxPeers : 100U;
#endif

    // Rank Meshtastic peers so pinned favorites, active DMs, and named/PKI nodes ALWAYS sync first
    // (instead of truncating on raw unsorted storage indices).
    uint16_t rankedIdxs[mesh::MeshService::kMaxPeers]{};
    size_t mtTotal = 0;
    const size_t totalPeers = mesh_->peerCount();
    for (size_t i = 0; i < totalPeers && mtTotal < mesh::MeshService::kMaxPeers; ++i) {
      const auto* p = mesh_->peerAt(i);
      if (p != nullptr && p->protocol == core::MeshProtocol::Meshtastic) {
        rankedIdxs[mtTotal++] = static_cast<uint16_t>(i);
      }
    }
    for (size_t i = 0; i < mtTotal; ++i) {
      for (size_t j = i + 1; j < mtTotal; ++j) {
        const auto* a = mesh_->peerAt(rankedIdxs[i]);
        const auto* b = mesh_->peerAt(rankedIdxs[j]);
        const uint8_t ra = core::meshPeerDisplayRank(*a);
        const uint8_t rb = core::meshPeerDisplayRank(*b);
        if (rb < ra || (rb == ra && b->lastHeardSec > a->lastHeardSec)) {
          const uint16_t tmp = rankedIdxs[i];
          rankedIdxs[i] = rankedIdxs[j];
          rankedIdxs[j] = tmp;
        }
      }
    }
    const size_t mtPeerCount = (mtTotal < maxPeers) ? mtTotal : maxPeers;

    Serial.printf("[COMPANION MT] WantConfig id=%lu mode=%s peers=%u (%s)\n",
                  static_cast<unsigned long>(parsed.wantConfigId),
                  configOnly ? "CONFIG_ONLY" : (nodesOnly ? "NODES_ONLY" : "FULL"),
                  static_cast<unsigned>(mtPeerCount), viaTcp ? "TCP" : "BLE");

    // Stage 1 (69420 CONFIG_ONLY or legacy FULL): MyNodeInfo, Own NodeInfo, Metadata, Configs, Channels 0..7
    if (!nodesOnly) {
      // 1. MyNodeInfo (including nodedb_count = self + remote Meshtastic peers)
      size_t n = mt::encodeFromRadioMyInfo(nextMtSeq(), id.meshtasticNodeId, 1, txScratch_,
                                           sizeof(txScratch_),
                                           static_cast<uint32_t>(1U + mtPeerCount), id.x25519Pub,
#if defined(LILYOS_TARGET_HELTEC_V4)
                                           "heltec-v4"
#elif defined(LILYOS_TARGET_HELTEC_V3)
                                           "heltec-v3"
#else
                                           "t-deck"
#endif
      );
      sendMeshtasticFromRadio(txScratch_, n, viaTcp);

      // 2. Own NodeInfo
      char shortName[5]{};
      mesh_->formatShortName(shortName);
      bool selfPos = false;
      int32_t selfLatE7 = 0;
      int32_t selfLonE7 = 0;
      int32_t selfAltM = 0;
#if defined(LILYOS_HAS_GPS)
      if (gps_ != nullptr && gps_->snapshot().hasFix) {
        selfPos = true;
        selfLatE7 = gps_->snapshot().latE7;
        selfLonE7 = gps_->snapshot().lonE7;
        selfAltM = static_cast<int32_t>(std::lround(gps_->snapshot().altitudeM));
      }
#endif
      n = mt::encodeFromRadioNodeInfo(
          nextMtSeq(), id.meshtasticNodeId, bsp_->settings().nodeName, shortName, id.x25519Pub,
          selfPos, selfLatE7, selfLonE7, selfAltM, 0.0f, currentEpochSec(), 0, txScratch_,
          sizeof(txScratch_));
      sendMeshtasticFromRadio(txScratch_, n, viaTcp);

      // 3. DeviceMetadata (T_DECK=50 on field 9, hasPKC on field 11)
      n = mt::encodeFromRadioMetadata(nextMtSeq(), core::kMeshtasticCompatVersion, true, true,
                                      txScratch_, sizeof(txScratch_));
      sendMeshtasticFromRadio(txScratch_, n, viaTcp);

      // 4. Config sections: device(1), position(2), power(3), network(4), display(5), lora(6), bluetooth(7), security(8)
      static constexpr uint32_t kBasicCfgFields[] = {1U, 2U, 3U, 4U, 5U};
      for (uint32_t f : kBasicCfgFields) {
        n = mt::encodeFromRadioConfigEmpty(nextMtSeq(), f, txScratch_, sizeof(txScratch_));
        sendMeshtasticFromRadio(txScratch_, n, viaTcp);
      }
      sendMeshtasticLoRaConfig(viaTcp);

      n = mt::encodeFromRadioConfigEmpty(nextMtSeq(), 7U, txScratch_, sizeof(txScratch_));
      sendMeshtasticFromRadio(txScratch_, n, viaTcp);

      n = mt::encodeFromRadioSecurityConfig(nextMtSeq(), id.x25519Pub, txScratch_,
                                            sizeof(txScratch_));
      sendMeshtasticFromRadio(txScratch_, n, viaTcp);

      // 5. All 8 Channel slots (0..7): PRIMARY, active SECONDARY, then DISABLED slots
      sendMeshtasticAllChannels(viaTcp);
    }

    // Stage 2 (69421 NODES_ONLY or legacy FULL): Remote Meshtastic peer NodeInfos (ranked!)
    if (!configOnly) {
      for (size_t k = 0; k < mtPeerCount; ++k) {
        const auto* p = mesh_->peerAt(rankedIdxs[k]);
        if (p == nullptr) continue;
        const size_t n = mt::encodeFromRadioNodeInfo(
            nextMtSeq(), p->nodeId, p->longName, p->shortName, p->hasPubKey ? p->pubKey : nullptr,
            p->hasPosition, p->latE7, p->lonE7, p->altMeters, p->lastSnrDb,
            validEpochOr(p->lastHeardSec, currentEpochSec()), p->lastHops, txScratch_,
            sizeof(txScratch_), p->pinned);
        sendMeshtasticFromRadio(txScratch_, n, viaTcp);
      }
    }

    // Final ConfigComplete matching client's requested nonce
    const size_t nDone = mt::encodeFromRadioConfigComplete(nextMtSeq(), parsed.wantConfigId,
                                                           txScratch_, sizeof(txScratch_));
    sendMeshtasticFromRadio(txScratch_, nDone, viaTcp);
  } else if (parsed.kind == mt::ToRadioKind::AdminPacket) {
    handleMeshtasticAdmin(parsed, viaTcp);
  } else if (parsed.kind == mt::ToRadioKind::TextPacket && parsed.text[0] != '\0') {
    core::Error txErr = core::Error::Blocked;
    if (radio_->config().profile == core::RadioProfile::Meshtastic) {
      if (parsed.toNode == core::meshtastic::kBroadcastAddr || parsed.toNode == 0) {
        const auto* ch = findMeshtasticChannelBySlot(parsed.channelIdx);
        if (ch == nullptr) ch = findMeshtasticChannelBySlot(0);
        if (ch != nullptr) {
          txErr = mesh_->sendChannelMessage(ch->id, parsed.text, parsed.packetId, parsed.wantAck,
                                            parsed.replyId);
        } else {
          txErr = core::Error::NotFound;
        }
      } else {
        txErr = mesh_->sendDirectMessage(parsed.toNode, parsed.text, parsed.packetId,
                                         parsed.wantAck, parsed.replyId);
      }
    }
    const size_t nQ = mt::encodeFromRadioQueueStatus(
        nextMtSeq(), txErr == core::Error::Ok ? 0 : -1, 16, 16, parsed.packetId, txScratch_,
        sizeof(txScratch_));
    sendMeshtasticFromRadio(txScratch_, nQ, viaTcp);
    if (txErr != core::Error::Ok && parsed.packetId != 0U) {
      const uint32_t myId = mesh_->identity().meshtasticNodeId;
      const uint32_t replyTo = (parsed.fromNode != 0U) ? parsed.fromNode : myId;
      const size_t nErr = mt::encodeFromRadioRoutingAck(
          nextMtSeq(), myId, replyTo, mesh_->nextExternalPacketId(), parsed.packetId,
          4U /* NO_INTERFACE */, txScratch_, sizeof(txScratch_));
      sendMeshtasticFromRadio(txScratch_, nErr, viaTcp);
    }
  } else if (parsed.kind == mt::ToRadioKind::OtherPacket) {
    const size_t nQ = mt::encodeFromRadioQueueStatus(nextMtSeq(), 0, 16, 16, parsed.packetId,
                                                     txScratch_, sizeof(txScratch_));
    sendMeshtasticFromRadio(txScratch_, nQ, viaTcp);
    if (parsed.wantAck && parsed.packetId != 0U) {
      const uint32_t myId = mesh_->identity().meshtasticNodeId;
      const uint32_t replyTo = (parsed.fromNode != 0U) ? parsed.fromNode : myId;
      const size_t nAck = mt::encodeFromRadioRoutingAck(
          nextMtSeq(), myId, replyTo, mesh_->nextExternalPacketId(), parsed.packetId, 0U,
          txScratch_, sizeof(txScratch_));
      sendMeshtasticFromRadio(txScratch_, nAck, viaTcp);
    }
  } else if (parsed.kind == mt::ToRadioKind::Heartbeat) {
    mtLastHeartbeatMs_ = millis();
  } else if (parsed.kind == mt::ToRadioKind::Disconnect && viaTcp) {
    mtEditActive_ = false;
    if (mtTcpClient_) mtTcpClient_.stop();
    mtTcpConn_ = false;
    mtPeerIp_[0] = '\0';
    ++revision_;
  }
}

// ============================================================================
// Reticulum RNode KISS Protocol Engine (TCP :7633 + BLE NUS + USB Serial)
// Compatible with markqvist/Reticulum RNodeInterface, Sideband & MeshChat.
// ============================================================================

void CompanionBridge::resetRNodeSession() {
  rnodeSerialActive_ = false;
  rnodeOnline_ = false;
  rnodeHadSession_ = false;
  rnodeTxStage_ = 0U;
  rnodeTxHead_ = rnodeTxTail_ = rnodeTxCount_ = 0U;
  rnodeReassembler_.reset();
  rnodeSerialDecoder_.reset();
}

void CompanionBridge::restoreAfterRNodeSession() {
  rnodeOnline_ = false;
  rnodeTxStage_ = 0U;
  rnodeTxHead_ = rnodeTxTail_ = rnodeTxCount_ = 0U;
  rnodeReassembler_.reset();
  if (!rnodeHadSession_ || radio_ == nullptr) return;
  const core::RadioProfile prevProfile = rnodePrevProfile_;
  const bool prevEnabled = rnodePrevEnabled_;
  rnodeHadSession_ = false;
  if (radio_->config().profile == core::RadioProfile::Reticulum) {
    radio_->switchProfile(prevProfile);
    if (prevProfile != core::RadioProfile::Reticulum && mesh_ != nullptr) {
      mesh_->syncDefaultMeshtasticChannel();
    }
    if (!prevEnabled) {
      radio_->setEnabled(false);
    }
  }
}

void CompanionBridge::feedRNodeSerialByte(uint8_t b) {
  if (!initialized_) return;
  if (rnodeSerialDecoder_.feedByte(b)) {
    handleRNodeEvent(rnodeSerialDecoder_.event(), RNodeTransport::Serial);
  }
}

void CompanionBridge::sendRNodeBytes(const uint8_t* data, size_t len, RNodeTransport tr) {
  if (data == nullptr || len == 0U) return;
  if (tr == RNodeTransport::Tcp) {
    if (rnodeTcpConn_ && rnodeTcpClient_ && rnodeTcpClient_.connected()) {
      rnodeTcpClient_.write(data, len);
    }
  } else if (tr == RNodeTransport::Ble) {
    if (rnodeBleConnected()) {
      ble_->enqueueRNodeTx(data, len);
    }
  } else if (tr == RNodeTransport::Serial) {
    Serial.write(data, len);
  }
}

void CompanionBridge::broadcastRNodeBytes(const uint8_t* data, size_t len) {
  if (data == nullptr || len == 0U) return;
  if (rnodeTcpConn_ && rnodeTcpClient_ && rnodeTcpClient_.connected()) {
    rnodeTcpClient_.write(data, len);
  }
  if (rnodeBleConnected()) {
    ble_->enqueueRNodeTx(data, len);
  }
  if (rnodeSerialActive_) {
    Serial.write(data, len);
  }
}

void CompanionBridge::sendRNodeBattery(RNodeTransport tr) {
  if (bsp_ == nullptr) return;
  const auto bat = bsp_->power().readBattery();
  uint8_t state = core::rnode::kBatDischarging;
  if (bat.chargingGuess) {
    state = (bat.percent >= 99U) ? core::rnode::kBatCharged : core::rnode::kBatCharging;
  }
  uint8_t buf[12]{};
  const size_t n = core::rnode::encodeStatBattery(state, bat.percent, buf, sizeof(buf));
  if (n > 0U) sendRNodeBytes(buf, n, tr);
}

void CompanionBridge::onRadioTxDone(uint32_t, bool ok) {
  if (!initialized_ || rnodeTxStage_ == 0U || radio_ == nullptr) return;

  if (rnodeTxStage_ == 1U) {
    if (ok && rnodeActiveSplit_.partCount == 2U && rnodeActiveSplit_.part2Len > 0U) {
      rnodeTxStage_ = 2U;
      rnodeTxStartedMs_ = millis();
      const auto err = radio_->transmit(rnodeActiveSplit_.part2, rnodeActiveSplit_.part2Len);
      if (err == core::Error::Ok) {
        return;
      }
      ok = false;
    } else {
      ok = false;
    }
  }

  rnodeTxStage_ = 0U;
  if (ok) {
    ++rnodeTxPkts_;
  } else {
    uint8_t errBuf[8]{};
    const size_t en = core::rnode::encodeSingleByteCmd(core::rnode::kCmdError,
                                                       core::rnode::kErrTxFailed, errBuf,
                                                       sizeof(errBuf));
    broadcastRNodeBytes(errBuf, en);
  }

  uint8_t readyBuf[8]{};
  const size_t rn =
      core::rnode::encodeReady(rnodeTxCount_ < kRNodeTxQueueCap, readyBuf, sizeof(readyBuf));
  broadcastRNodeBytes(readyBuf, rn);
  pumpRNodeTx();
}

void CompanionBridge::pumpRNodeTx() {
  if (!initialized_ || radio_ == nullptr || rnodeTxStage_ != 0U || rnodeTxCount_ == 0U) return;
  if (radio_->metrics().transmitting) return;
  if (radio_->config().profile != core::RadioProfile::Reticulum || !rnodeOnline_) return;

  const RNodeTxSlot slot = rnodeTxQueue_[rnodeTxHead_];
  rnodeTxHead_ = (rnodeTxHead_ + 1U) % kRNodeTxQueueCap;
  --rnodeTxCount_;

  if (radio_->metrics().listenOnly) {
    uint8_t readyBuf[8]{};
    const size_t rn = core::rnode::encodeReady(true, readyBuf, sizeof(readyBuf));
    broadcastRNodeBytes(readyBuf, rn);
    return;
  }

  const uint8_t seq = static_cast<uint8_t>(esp_random() & 0x0FU);
  if (!core::rnode::buildAirFrames(slot.data, slot.len, seq, rnodePromisc_, rnodeActiveSplit_)) {
    return;
  }

  rnodeTxStage_ = (rnodeActiveSplit_.partCount == 2U) ? 1U : 2U;
  rnodeTxStartedMs_ = millis();
  const auto err = radio_->transmit(rnodeActiveSplit_.part1, rnodeActiveSplit_.part1Len);
  if (err != core::Error::Ok) {
    rnodeTxStage_ = 0U;
    uint8_t errBuf[8]{};
    const size_t en = core::rnode::encodeSingleByteCmd(core::rnode::kCmdError,
                                                       core::rnode::kErrTxFailed, errBuf,
                                                       sizeof(errBuf));
    broadcastRNodeBytes(errBuf, en);
    uint8_t readyBuf[8]{};
    const size_t rn = core::rnode::encodeReady(true, readyBuf, sizeof(readyBuf));
    broadcastRNodeBytes(readyBuf, rn);
  }
}

void CompanionBridge::handleRNodeEvent(const core::rnode::KissEvent& ev, RNodeTransport tr) {
  if (!initialized_ || radio_ == nullptr || ev.data == nullptr || ev.len == 0U) return;
  namespace rn = core::rnode;

  if (tr == RNodeTransport::Serial && !rnodeSerialActive_ &&
      (ev.cmd == rn::kCmdDetect || ev.cmd == rn::kCmdRadioState || ev.cmd == rn::kCmdFrequency)) {
    rnodeSerialActive_ = true;
    ++revision_;
  }
  ++rxCmdCount_;

  uint8_t out[24]{};
  auto sendOut = [&](size_t n) {
    if (n > 0U) {
      sendRNodeBytes(out, n, tr);
      ++txRespCount_;
    }
  };

  switch (ev.cmd) {
    case rn::kCmdDetect:
      if (ev.data[0] == rn::kDetectReq) {
        sendOut(rn::encodeDetectResp(out, sizeof(out)));
      }
      break;

    case rn::kCmdFwVersion:
      sendOut(rn::encodeFwVersion(out, sizeof(out)));
      break;

    case rn::kCmdPlatform:
      sendOut(rn::encodePlatform(out, sizeof(out)));
      break;

    case rn::kCmdMcu:
      sendOut(rn::encodeMcu(out, sizeof(out)));
      break;

    case rn::kCmdBoard:
      sendOut(rn::encodeSingleByteCmd(rn::kCmdBoard, 0x35U, out, sizeof(out)));
      break;

    case rn::kCmdFrequency:
      if (ev.len >= 4U) {
        const uint32_t req = (static_cast<uint32_t>(ev.data[0]) << 24) |
                             (static_cast<uint32_t>(ev.data[1]) << 16) |
                             (static_cast<uint32_t>(ev.data[2]) << 8) |
                             static_cast<uint32_t>(ev.data[3]);
        if (req >= 150000000U && req <= 960000000U) {
          rnodeFreqHz_ = req;
          if (rnodeOnline_) {
            const uint16_t pre = rn::computePreambleSymbols(rnodeBwHz_, rnodeSf_, rnodeCr_);
            radio_->applyRNodeRfConfig(rnodeFreqHz_, rnodeBwHz_, rnodeSf_, rnodeCr_,
                                       static_cast<int8_t>(rnodeTxPower_), pre, true);
          }
        }
        const uint32_t reportHz = (rnodeFreqHz_ != 0U) ? rnodeFreqHz_ : radio_->exactFreqHz();
        sendOut(rn::encodeU32BeCmd(rn::kCmdFrequency, reportHz, out, sizeof(out)));
      }
      break;

    case rn::kCmdBandwidth:
      if (ev.len >= 4U) {
        const uint32_t req = (static_cast<uint32_t>(ev.data[0]) << 24) |
                             (static_cast<uint32_t>(ev.data[1]) << 16) |
                             (static_cast<uint32_t>(ev.data[2]) << 8) |
                             static_cast<uint32_t>(ev.data[3]);
        if (req > 0U) {
          rnodeBwHz_ = rn::snapBandwidthHz(req);
          if (rnodeOnline_) {
            const uint16_t pre = rn::computePreambleSymbols(rnodeBwHz_, rnodeSf_, rnodeCr_);
            radio_->applyRNodeRfConfig(rnodeFreqHz_, rnodeBwHz_, rnodeSf_, rnodeCr_,
                                       static_cast<int8_t>(rnodeTxPower_), pre, true);
          }
        }
        const uint32_t reportBw = (rnodeBwHz_ != 0U) ? rnodeBwHz_ : radio_->config().bwHz;
        sendOut(rn::encodeU32BeCmd(rn::kCmdBandwidth, reportBw, out, sizeof(out)));
      }
      break;

    case rn::kCmdTxPower: {
      const uint8_t req = ev.data[0];
      if (req != 0xFFU) {
        const int8_t maxPwr = radio_->maxTxPowerDbm();
        int8_t pwr = static_cast<int8_t>(req);
        if (pwr < 0) pwr = 0;
        if (pwr > maxPwr) pwr = maxPwr;
        rnodeTxPower_ = static_cast<uint8_t>(pwr);
        if (rnodeOnline_) {
          const uint16_t pre = rn::computePreambleSymbols(rnodeBwHz_, rnodeSf_, rnodeCr_);
          radio_->applyRNodeRfConfig(rnodeFreqHz_, rnodeBwHz_, rnodeSf_, rnodeCr_,
                                     static_cast<int8_t>(rnodeTxPower_), pre, true);
        }
      }
      const uint8_t reportPwr = (rnodeTxPower_ != 0xFFU)
                                    ? rnodeTxPower_
                                    : static_cast<uint8_t>(radio_->config().txPowerDbm < 0
                                                               ? 0
                                                               : radio_->config().txPowerDbm);
      sendOut(rn::encodeSingleByteCmd(rn::kCmdTxPower, reportPwr, out, sizeof(out)));
      break;
    }

    case rn::kCmdSf: {
      const uint8_t req = ev.data[0];
      if (req != 0xFFU) {
        rnodeSf_ = (req < 5U) ? 5U : ((req > 12U) ? 12U : req);
        if (rnodeOnline_) {
          const uint16_t pre = rn::computePreambleSymbols(rnodeBwHz_, rnodeSf_, rnodeCr_);
          radio_->applyRNodeRfConfig(rnodeFreqHz_, rnodeBwHz_, rnodeSf_, rnodeCr_,
                                     static_cast<int8_t>(rnodeTxPower_), pre, true);
        }
      }
      const uint8_t reportSf = (rnodeSf_ != 0U) ? rnodeSf_ : radio_->config().sf;
      sendOut(rn::encodeSingleByteCmd(rn::kCmdSf, reportSf, out, sizeof(out)));
      break;
    }

    case rn::kCmdCr: {
      const uint8_t req = ev.data[0];
      if (req != 0xFFU) {
        rnodeCr_ = (req < 5U) ? 5U : ((req > 8U) ? 8U : req);
        if (rnodeOnline_) {
          const uint16_t pre = rn::computePreambleSymbols(rnodeBwHz_, rnodeSf_, rnodeCr_);
          radio_->applyRNodeRfConfig(rnodeFreqHz_, rnodeBwHz_, rnodeSf_, rnodeCr_,
                                     static_cast<int8_t>(rnodeTxPower_), pre, true);
        }
      }
      sendOut(rn::encodeSingleByteCmd(rn::kCmdCr, rnodeCr_, out, sizeof(out)));
      break;
    }

    case rn::kCmdStAlock:
      if (ev.len >= 2U) {
        rnodeStAlock_ = (static_cast<uint16_t>(ev.data[0]) << 8) | static_cast<uint16_t>(ev.data[1]);
        sendOut(rn::encodeU16BeCmd(rn::kCmdStAlock, rnodeStAlock_, out, sizeof(out)));
      }
      break;

    case rn::kCmdLtAlock:
      if (ev.len >= 2U) {
        rnodeLtAlock_ = (static_cast<uint16_t>(ev.data[0]) << 8) | static_cast<uint16_t>(ev.data[1]);
        sendOut(rn::encodeU16BeCmd(rn::kCmdLtAlock, rnodeLtAlock_, out, sizeof(out)));
      }
      break;

    case rn::kCmdPromisc:
      rnodePromisc_ = (ev.data[0] == 0x01U);
      sendOut(rn::encodeSingleByteCmd(rn::kCmdPromisc, rnodePromisc_ ? 0x01U : 0x00U, out,
                                      sizeof(out)));
      break;

    case rn::kCmdRadioLock: {
      const bool locked = (rnodeFreqHz_ == 0U || rnodeBwHz_ == 0U || rnodeSf_ == 0U ||
                           rnodeTxPower_ == 0xFFU);
      sendOut(rn::encodeSingleByteCmd(rn::kCmdRadioLock, locked ? 0x01U : 0x00U, out, sizeof(out)));
      break;
    }

    case rn::kCmdRadioState: {
      const uint8_t req = ev.data[0];
      if (req == rn::kRadioStateOff) {
        rnodeOnline_ = false;
        rnodeTxStage_ = 0U;
        rnodeReassembler_.reset();
        if (radio_->config().profile == core::RadioProfile::Reticulum) {
          radio_->setEnabled(false);
        }
        sendOut(rn::encodeSingleByteCmd(rn::kCmdRadioState, rn::kRadioStateOff, out, sizeof(out)));
        ++revision_;
      } else if (req == rn::kRadioStateOn) {
        const bool locked = (rnodeFreqHz_ == 0U || rnodeBwHz_ == 0U || rnodeSf_ == 0U ||
                             rnodeTxPower_ == 0xFFU);
        if (locked) {
          rnodeOnline_ = false;
          sendOut(
              rn::encodeSingleByteCmd(rn::kCmdRadioState, rn::kRadioStateOff, out, sizeof(out)));
        } else {
          if (!rnodeHadSession_) {
            rnodePrevProfile_ = radio_->config().profile;
            rnodePrevEnabled_ = radio_->metrics().enabled;
            rnodeHadSession_ = true;
          }
          const uint16_t pre = rn::computePreambleSymbols(rnodeBwHz_, rnodeSf_, rnodeCr_);
          const auto err = radio_->applyRNodeRfConfig(
              rnodeFreqHz_, rnodeBwHz_, rnodeSf_, rnodeCr_, static_cast<int8_t>(rnodeTxPower_),
              pre, true);
          rnodeOnline_ = (err == core::Error::Ok);
          rnodeReassembler_.reset();
          if (!rnodeOnline_) {
            sendOut(rn::encodeSingleByteCmd(rn::kCmdError, rn::kErrInitRadio, out, sizeof(out)));
          }
          sendOut(rn::encodeSingleByteCmd(rn::kCmdRadioState,
                                          rnodeOnline_ ? rn::kRadioStateOn : rn::kRadioStateOff,
                                          out, sizeof(out)));
          if (rnodeOnline_) {
            sendOut(rn::encodeReady(true, out, sizeof(out)));
            sendRNodeBattery(tr);
            rnodeLastBatMs_ = millis();
            if (!rnodeSerialActive_) {
              Serial.printf("[RNODE] Online: %lu Hz BW=%lu SF%u CR4/%u %ddBm pre=%u\n",
                            static_cast<unsigned long>(rnodeFreqHz_),
                            static_cast<unsigned long>(rnodeBwHz_),
                            static_cast<unsigned>(rnodeSf_), static_cast<unsigned>(rnodeCr_),
                            static_cast<int>(rnodeTxPower_), static_cast<unsigned>(pre));
            }
          }
          ++revision_;
        }
      } else {
        sendOut(rn::encodeSingleByteCmd(rn::kCmdRadioState,
                                        rnodeOnline_ ? rn::kRadioStateOn : rn::kRadioStateOff, out,
                                        sizeof(out)));
      }
      break;
    }

    case rn::kCmdReady:
      sendOut(rn::encodeReady(rnodeTxCount_ < kRNodeTxQueueCap, out, sizeof(out)));
      break;

    case rn::kCmdStatRx:
      sendOut(rn::encodeU32BeCmd(rn::kCmdStatRx, rnodeRxPkts_, out, sizeof(out)));
      break;

    case rn::kCmdStatTx:
      sendOut(rn::encodeU32BeCmd(rn::kCmdStatTx, rnodeTxPkts_, out, sizeof(out)));
      break;

    case rn::kCmdStatRssi:
      sendOut(rn::encodeStatRssi(radio_->metrics().lastRssiDbm, out, sizeof(out)));
      break;

    case rn::kCmdRandom:
      sendOut(rn::encodeSingleByteCmd(rn::kCmdRandom, static_cast<uint8_t>(esp_random() & 0xFFU),
                                      out, sizeof(out)));
      break;

    case rn::kCmdLeave:
      if (tr == RNodeTransport::Serial) {
        rnodeSerialActive_ = false;
        rnodeSerialDecoder_.reset();
      }
      restoreAfterRNodeSession();
      ++revision_;
      break;

    case rn::kCmdFbExt:
      sendOut(rn::encodeSingleByteCmd(rn::kCmdFbExt, 0xFFU, out, sizeof(out)));
      break;

    case rn::kCmdData:
      if (!rnodeOnline_) {
        sendOut(rn::encodeSingleByteCmd(rn::kCmdError, rn::kErrTxFailed, out, sizeof(out)));
        break;
      }
      if (ev.len > rn::kMtu) break;
      if (rnodeTxCount_ >= kRNodeTxQueueCap) {
        sendOut(rn::encodeSingleByteCmd(rn::kCmdError, rn::kErrQueueFull, out, sizeof(out)));
        break;
      }
      {
        RNodeTxSlot& slot = rnodeTxQueue_[rnodeTxTail_];
        slot.len = static_cast<uint16_t>(ev.len);
        std::memcpy(slot.data, ev.data, ev.len);
        rnodeTxTail_ = (rnodeTxTail_ + 1U) % kRNodeTxQueueCap;
        ++rnodeTxCount_;
        pumpRNodeTx();
      }
      break;

    default:
      break;
  }
}

// ============================================================================
// Opt-in Reticulum TCP Hub Client (HDLC TCPClientInterface, OFF by default)
// Connects over Wi-Fi to public Reticulum hubs (e.g. rmap.world:4242, rns.beleth.net:4242)
// or a local rnsd instance. Strictly isolated from LoRa RF (never floods TCP -> LoRa).
// ============================================================================

void CompanionBridge::loadRnsHubConfigFromNvs() {
  rnsHubCfg_ = RnsHubConfig{};
  Preferences prefs;
  if (!prefs.begin("lilyos", true)) return;
  RnsHubConfig raw{};
  if (prefs.isKey("rns_tcp_v1") &&
      prefs.getBytes("rns_tcp_v1", &raw, sizeof(raw)) == sizeof(raw) && raw.version == 2U) {
    rnsHubCfg_ = raw;
    rnsHubCfg_.host[sizeof(rnsHubCfg_.host) - 1U] = '\0';
    if (rnsHubCfg_.host[0] == '\0') {
      snprintf(rnsHubCfg_.host, sizeof(rnsHubCfg_.host), "rmap.world");
    }
    if (rnsHubCfg_.port == 0U) rnsHubCfg_.port = 4242U;
  }
  prefs.end();
  snprintf(rnsHubActiveHost_, sizeof(rnsHubActiveHost_), "%s", rnsHubCfg_.host);
  rnsHubFailStreak_ = 0U;
  rnsHubBackoffMs_ = 5000U;
  snprintf(rnsHubStatus_, sizeof(rnsHubStatus_), "%s", rnsHubCfg_.enabled ? "Waiting Wi-Fi" : "Off");
}

void CompanionBridge::saveRnsHubConfigToNvs() const {
  Preferences prefs;
  if (!prefs.begin("lilyos", false)) return;
  prefs.putBytes("rns_tcp_v1", &rnsHubCfg_, sizeof(rnsHubCfg_));
  prefs.end();
}

core::Error CompanionBridge::setRnsHubConfig(const RnsHubConfig& cfg, bool saveToNvs) {
  RnsHubConfig clean = cfg;
  clean.version = 2U;
  clean.host[sizeof(clean.host) - 1U] = '\0';
  if (clean.host[0] == '\0') {
    snprintf(clean.host, sizeof(clean.host), "rmap.world");
  }
  if (clean.port == 0U) clean.port = 4242U;

  const bool reconnectNeeded =
      (clean.enabled != rnsHubCfg_.enabled) || (clean.port != rnsHubCfg_.port) ||
      (std::strcmp(clean.host, rnsHubCfg_.host) != 0);
  rnsHubCfg_ = clean;
  if (saveToNvs) {
    saveRnsHubConfigToNvs();
  }
  if (reconnectNeeded) {
    if (rnsHubClient_) rnsHubClient_.stop();
    rnsHubConn_ = false;
    rnsHubDecoder_.reset();
    snprintf(rnsHubActiveHost_, sizeof(rnsHubActiveHost_), "%s", rnsHubCfg_.host);
    rnsHubBackoffMs_ = 5000U;
    rnsHubFailStreak_ = 0U;
    rnsHubConnectedAtMs_ = 0U;
    rnsHubNextConnectMs_ = 0U;
    rnsHubAutoAnnounceAtMs_ = 0U;
    snprintf(rnsHubStatus_, sizeof(rnsHubStatus_), "%s",
             rnsHubCfg_.enabled ? "Connecting..." : "Off");
  }
  if (!rnsHubCfg_.enabled && mesh_ != nullptr) {
    mesh_->clearTransientReticulumTcpPeers();
  }
  ++revision_;
  return core::Error::Ok;
}

bool CompanionBridge::onMeshRnsTcpTx(const uint8_t* raw, size_t len, void* ctx) {
  auto* self = static_cast<CompanionBridge*>(ctx);
  return (self != nullptr) ? self->sendRnsHubPacket(raw, len) : false;
}

bool CompanionBridge::sendRnsHubPacket(const uint8_t* raw, size_t len) {
  if (!rnsHubConn_ || !rnsHubClient_ || !rnsHubClient_.connected()) return false;
  if (raw == nullptr || len == 0U || len > core::reticulum::kMtu) return false;
  const size_t encLen =
      core::reticulum::hdlcEncodeFrame(raw, len, rnodeWireScratch_, sizeof(rnodeWireScratch_));
  if (encLen == 0U) return false;
  const size_t wrote = rnsHubClient_.write(rnodeWireScratch_, encLen);
  if (wrote != encLen) {
    rnsHubClient_.stop();
    rnsHubConn_ = false;
    const uint32_t curMs = millis();
    const bool healthy =
        (rnsHubConnectedAtMs_ != 0U && static_cast<int32_t>(curMs - rnsHubConnectedAtMs_) >= 15000);
    rnsHubFailStreak_ = healthy ? 1U : static_cast<uint8_t>(rnsHubFailStreak_ + 1U);
    bool didRotate = false;
    const char* nextHost = core::reticulum::selectRnsHubHostAfterFailure(
        rnsHubCfg_.host, rnsHubCfg_.port, rnsHubActiveHost_, rnsHubFailStreak_, didRotate);
    if (didRotate) {
      snprintf(rnsHubActiveHost_, sizeof(rnsHubActiveHost_), "%s", nextHost);
      rnsHubFailStreak_ = 0U;
      rnsHubBackoffMs_ = 5000U;
      rnsHubNextConnectMs_ = curMs + 2000U;
      snprintf(rnsHubStatus_, sizeof(rnsHubStatus_), "Failover · retrying");
    } else {
      rnsHubNextConnectMs_ = curMs + rnsHubBackoffMs_;
      rnsHubBackoffMs_ = core::reticulum::nextRnsHubBackoffMs(rnsHubBackoffMs_, healthy);
      snprintf(rnsHubStatus_, sizeof(rnsHubStatus_), "Write err · retrying");
    }
    ++revision_;
    return false;
  }
  ++rnsHubTxPkts_;
  return true;
}

void CompanionBridge::tickRnsHub(uint32_t /*nowMs*/) {
  const uint32_t curMs = millis();
  const bool netReady = (wifi_ != nullptr && wifi_->hasConsoleNetwork());
  if (!rnsHubCfg_.enabled || !netReady) {
    if (rnsHubConn_ || rnsHubClient_) {
      rnsHubClient_.stop();
      rnsHubConn_ = false;
      rnsHubDecoder_.reset();
      rnsHubAutoAnnounceAtMs_ = 0U;
      ++revision_;
    }
    const char* wantStatus = rnsHubCfg_.enabled ? "Waiting Wi-Fi" : "Off";
    if (std::strcmp(rnsHubStatus_, wantStatus) != 0) {
      snprintf(rnsHubStatus_, sizeof(rnsHubStatus_), "%s", wantStatus);
    }
    return;
  }

  if (rnsHubActiveHost_[0] == '\0') {
    snprintf(rnsHubActiveHost_, sizeof(rnsHubActiveHost_), "%s", rnsHubCfg_.host);
  }

  if (!rnsHubConn_) {
    if (rnsHubNextConnectMs_ != 0U && static_cast<int32_t>(curMs - rnsHubNextConnectMs_) < 0) {
      return;
    }
    rnsHubClient_.stop();
    if (rnsHubClient_.connect(rnsHubActiveHost_, rnsHubCfg_.port, 1500)) {
      rnsHubClient_.setNoDelay(true);
      rnsHubDecoder_.reset();
      rnsHubConn_ = true;
      rnsHubConnectedAtMs_ = curMs;
      rnsHubAutoAnnounceAtMs_ = curMs + 1500U;
      const bool onFailover = (std::strcmp(rnsHubActiveHost_, rnsHubCfg_.host) != 0);
      snprintf(rnsHubStatus_, sizeof(rnsHubStatus_), "%s",
               onFailover ? "Connected (failover)" : "Connected");
      ++revision_;
      Serial.printf("[RNS TCP] Connected to %s:%u%s\n", rnsHubActiveHost_,
                    static_cast<unsigned>(rnsHubCfg_.port), onFailover ? " (failover)" : "");
      if (mesh_ != nullptr) {
        mesh_->sendReticulumTunnelSynthesizeOverTcp();
      }
    } else {
      rnsHubClient_.stop();
      ++rnsHubFailStreak_;
      bool didRotate = false;
      const char* nextHost = core::reticulum::selectRnsHubHostAfterFailure(
          rnsHubCfg_.host, rnsHubCfg_.port, rnsHubActiveHost_, rnsHubFailStreak_, didRotate);
      if (didRotate) {
        snprintf(rnsHubActiveHost_, sizeof(rnsHubActiveHost_), "%s", nextHost);
        rnsHubFailStreak_ = 0U;
        rnsHubBackoffMs_ = 5000U;
        rnsHubNextConnectMs_ = curMs + 2000U;
        snprintf(rnsHubStatus_, sizeof(rnsHubStatus_), "Failover · retrying");
        Serial.printf("[RNS TCP] Hub unreachable — failing over to %s:%u\n", rnsHubActiveHost_,
                      static_cast<unsigned>(rnsHubCfg_.port));
      } else {
        rnsHubNextConnectMs_ = curMs + rnsHubBackoffMs_;
        rnsHubBackoffMs_ = core::reticulum::nextRnsHubBackoffMs(rnsHubBackoffMs_, false);
        snprintf(rnsHubStatus_, sizeof(rnsHubStatus_), "Connect failed · retrying");
      }
      ++revision_;
    }
    return;
  }

  if (!rnsHubClient_.connected()) {
    rnsHubClient_.stop();
    rnsHubConn_ = false;
    rnsHubDecoder_.reset();
    rnsHubAutoAnnounceAtMs_ = 0U;
    const bool healthy =
        (rnsHubConnectedAtMs_ != 0U && static_cast<int32_t>(curMs - rnsHubConnectedAtMs_) >= 15000);
    if (healthy) {
      rnsHubFailStreak_ = 0U;
      rnsHubBackoffMs_ = 5000U;
      rnsHubNextConnectMs_ = curMs + 5000U;
      snprintf(rnsHubStatus_, sizeof(rnsHubStatus_), "Disconnected · retrying");
    } else {
      ++rnsHubFailStreak_;
      bool didRotate = false;
      const char* nextHost = core::reticulum::selectRnsHubHostAfterFailure(
          rnsHubCfg_.host, rnsHubCfg_.port, rnsHubActiveHost_, rnsHubFailStreak_, didRotate);
      if (didRotate) {
        snprintf(rnsHubActiveHost_, sizeof(rnsHubActiveHost_), "%s", nextHost);
        rnsHubFailStreak_ = 0U;
        rnsHubBackoffMs_ = 5000U;
        rnsHubNextConnectMs_ = curMs + 2000U;
        snprintf(rnsHubStatus_, sizeof(rnsHubStatus_), "Failover · retrying");
        Serial.printf("[RNS TCP] Rapid hub drop — failing over to %s:%u\n", rnsHubActiveHost_,
                      static_cast<unsigned>(rnsHubCfg_.port));
      } else {
        rnsHubNextConnectMs_ = curMs + rnsHubBackoffMs_;
        rnsHubBackoffMs_ = core::reticulum::nextRnsHubBackoffMs(rnsHubBackoffMs_, false);
        snprintf(rnsHubStatus_, sizeof(rnsHubStatus_), "Disconnected · retrying");
      }
    }
    ++revision_;
    Serial.println("[RNS TCP] Hub disconnected");
    return;
  }

  // Only reset backoff & fail streak once the TCP session has stayed healthy for >= 15s
  if (rnsHubConnectedAtMs_ != 0U && (rnsHubFailStreak_ > 0U || rnsHubBackoffMs_ > 5000U) &&
      static_cast<int32_t>(curMs - rnsHubConnectedAtMs_) >= 15000) {
    rnsHubFailStreak_ = 0U;
    rnsHubBackoffMs_ = 5000U;
  }

  if (rnsHubAutoAnnounceAtMs_ != 0U &&
      static_cast<int32_t>(curMs - rnsHubAutoAnnounceAtMs_) >= 0) {
    rnsHubAutoAnnounceAtMs_ = 0U;
    if (mesh_ != nullptr) {
      mesh_->sendReticulumAnnounceOverTcp();
      Serial.println("[RNS TCP] Sent initial LXMF announce to hub");
    }
  }

  // Bounded non-blocking RX budget per tick so a busy global testnet never stutters UI or LoRa
  size_t byteBudget = 1024;
  size_t frameBudget = 6;
  while (rnsHubClient_.available() > 0 && byteBudget-- > 0 && frameBudget > 0) {
    const int b = rnsHubClient_.read();
    if (b < 0) break;
    if (rnsHubDecoder_.feedByte(static_cast<uint8_t>(b))) {
      ++rnsHubRxPkts_;
      --frameBudget;
      if (mesh_ != nullptr) {
        mesh_->handleReticulumTcpPacket(rnsHubDecoder_.frame(), rnsHubDecoder_.frameLen());
      }
    }
  }
}

}  // namespace lily::conn
