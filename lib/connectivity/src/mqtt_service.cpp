#include "lily/conn/mqtt_service.hpp"

#include <Arduino.h>
#include <Preferences.h>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <esp_crt_bundle.h>
#include <sys/select.h>

namespace lily::conn {

namespace {

constexpr const char* kNvsNs = "lilyos";
constexpr const char* kNvsMqttKey = "mqtt_v1";
constexpr uint16_t kKeepAliveSec = 60U;
constexpr uint32_t kPingIntervalMs = 45000U;
constexpr uint32_t kDeadLinkTimeoutMs = 75000U;
constexpr uint32_t kConnAckTimeoutMs = 8000U;
constexpr uint32_t kMaxPacketsPerTick = 4U;

uint32_t fnvUpdate(uint32_t h, const char* s) {
  if (s == nullptr) return h;
  while (*s != '\0') {
    h ^= static_cast<uint8_t>(*s++);
    h *= 16777619U;
  }
  return h;
}

}  // namespace

core::Error MqttService::init(bsp::Bsp& bsp, mesh::MeshService& mesh, WifiService& wifi) {
  bsp_ = &bsp;
  mesh_ = &mesh;
  wifi_ = &wifi;
  loadConfigFromNvs();
  metrics_ = MqttMetrics{};
  parser_.reset();
  nextReconnectMs_ = millis() + 3000U;
  reconnectBackoffMs_ = 5000U;
  initialized_ = true;
  ++revision_;
  return core::Error::Ok;
}

void MqttService::loadConfigFromNvs() {
  config_ = core::mqtt::defaultMqttConfig();
  Preferences prefs;
  if (!prefs.begin(kNvsNs, true)) return;
  core::mqtt::MqttConfig raw{};
  if (prefs.isKey(kNvsMqttKey) &&
      prefs.getBytesLength(kNvsMqttKey) == sizeof(core::mqtt::MqttConfig)) {
    prefs.getBytes(kNvsMqttKey, &raw, sizeof(raw));
    config_ = core::mqtt::sanitizeMqttConfig(raw);
  }
  prefs.end();
}

void MqttService::saveConfigToNvs() const {
  Preferences prefs;
  if (!prefs.begin(kNvsNs, false)) return;
  prefs.putBytes(kNvsMqttKey, &config_, sizeof(config_));
  prefs.end();
}

core::Error MqttService::saveConfig(const core::mqtt::MqttConfig& cfg, bool reconnect) {
  config_ = core::mqtt::sanitizeMqttConfig(cfg);
  saveConfigToNvs();
  ++revision_;
  if (!config_.enabled) {
    disconnect();
    return core::Error::Ok;
  }
  if (reconnect) {
    reconnectNow();
  }
  return core::Error::Ok;
}

void MqttService::closeTransport() {
  if (usingTls_) {
    if (tlsClient_ != nullptr) {
      esp_tls_conn_destroy(tlsClient_);
      tlsClient_ = nullptr;
    }
    usingTls_ = false;
  }
  if (tcpClient_.connected()) {
    tcpClient_.stop();
  }
}

void MqttService::disconnect() {
  if (metrics_.connected && transportConnected()) {
    const size_t n = core::mqtt::encodeDisconnect(txBuf_, sizeof(txBuf_));
    if (n > 0U) {
      transportWriteAll(txBuf_, n);
    }
  }
  closeTransport();
  parser_.reset();
  const bool wasActive = metrics_.connected || metrics_.connecting;
  metrics_.connected = false;
  metrics_.connecting = false;
  metrics_.subCount = 0;
  metrics_.subSummary[0] = '\0';
  lastSubFingerprint_ = 0;
  if (wasActive) {
    ++revision_;
  }
}

void MqttService::reconnectNow() {
  disconnect();
  metrics_.lastError[0] = '\0';
  reconnectBackoffMs_ = 5000U;
  nextReconnectMs_ = millis();
  ++revision_;
}

bool MqttService::transportConnected() {
  if (usingTls_) {
    return tlsClient_ != nullptr;
  }
  return tcpClient_.connected();
}

int MqttService::transportReadAvailable(uint8_t* dst, size_t maxLen) {
  if (dst == nullptr || maxLen == 0U) return 0;
  if (!usingTls_) {
    const int avail = tcpClient_.available();
    if (avail <= 0) return 0;
    const size_t want = (static_cast<size_t>(avail) < maxLen) ? static_cast<size_t>(avail) : maxLen;
    return tcpClient_.read(dst, want);
  }
  if (tlsClient_ == nullptr) return -1;
  if (esp_tls_get_bytes_avail(tlsClient_) == 0) {
    int fd = -1;
    if (esp_tls_get_conn_sockfd(tlsClient_, &fd) != ESP_OK || fd < 0) return -1;
    fd_set rfds;
    FD_ZERO(&rfds);
    FD_SET(fd, &rfds);
    timeval tv{0, 0};
    const int sel = select(fd + 1, &rfds, nullptr, nullptr, &tv);
    if (sel <= 0) return 0;
  }
  const ssize_t r = esp_tls_conn_read(tlsClient_, dst, maxLen);
  if (r == ESP_TLS_ERR_SSL_WANT_READ || r == ESP_TLS_ERR_SSL_WANT_WRITE) return 0;
  if (r <= 0) return -1;
  return static_cast<int>(r);
}

bool MqttService::transportWriteAll(const uint8_t* data, size_t len) {
  if (data == nullptr || len == 0U) return false;
  if (!usingTls_) {
    if (!tcpClient_.connected()) return false;
    return tcpClient_.write(data, len) == len;
  }
  if (tlsClient_ == nullptr) return false;
  size_t off = 0;
  uint32_t spins = 0;
  while (off < len && spins < 32U) {
    const ssize_t w = esp_tls_conn_write(tlsClient_, data + off, len - off);
    if (w > 0) {
      off += static_cast<size_t>(w);
    } else if (w == ESP_TLS_ERR_SSL_WANT_READ || w == ESP_TLS_ERR_SSL_WANT_WRITE) {
      ++spins;
      delay(2);
    } else {
      return false;
    }
  }
  return off == len;
}

uint32_t MqttService::computeChannelFingerprint() const {
  if (mesh_ == nullptr) return 0U;
  uint32_t h = 2166136261U;
  h = fnvUpdate(h, config_.rootTopic);
  h ^= config_.subscribeEnabled ? 1U : 0U;
  h *= 16777619U;
  const size_t n = mesh_->channelCount();
  for (size_t i = 0; i < n; ++i) {
    const auto* ch = mesh_->channelAt(i);
    if (ch == nullptr || ch->protocol != core::MeshProtocol::Meshtastic || ch->name[0] == '\0') {
      continue;
    }
    h = fnvUpdate(h, ch->name);
    h ^= ch->hashByte;
    h *= 16777619U;
  }
  return h;
}

void MqttService::subscribeJoinedChannels() {
  if (!metrics_.connected || mesh_ == nullptr) return;
  metrics_.subCount = 0;
  metrics_.subSummary[0] = '\0';
  lastSubFingerprint_ = computeChannelFingerprint();
  lastMeshRev_ = mesh_->revision();

  if (!config_.subscribeEnabled) {
    snprintf(metrics_.subSummary, sizeof(metrics_.subSummary), "Receive disabled (uplink-only)");
    ++revision_;
    return;
  }

  auto appendSummary = [&](const char* name) {
    const size_t cur = std::strlen(metrics_.subSummary);
    const size_t rem = sizeof(metrics_.subSummary) - cur;
    if (rem <= 2U) return;
    snprintf(metrics_.subSummary + cur, rem, "%s%s", cur > 0U ? ", " : "", name);
  };

  auto doSub = [&](const char* chName) {
    char topic[112]{};
    core::mqtt::formatSubscribeTopic(config_.rootTopic, chName, topic, sizeof(topic));
    if (nextPacketId_ == 0U) nextPacketId_ = 1U;
    const size_t n = core::mqtt::encodeSubscribe(nextPacketId_++, topic, 0U, txBuf_, sizeof(txBuf_));
    if (n > 0U && transportWriteAll(txBuf_, n)) {
      ++metrics_.subCount;
      appendSummary(chName);
      Serial.printf("[MQTT] SUB %s\n", topic);
    }
  };

  // Subscribe to every joined Meshtastic channel (dedup identical names)
  const size_t nCh = mesh_->channelCount();
  const char* seenNames[12]{};
  size_t seenCount = 0;
  for (size_t i = 0; i < nCh && seenCount < 12U; ++i) {
    const auto* ch = mesh_->channelAt(i);
    if (ch == nullptr || ch->protocol != core::MeshProtocol::Meshtastic || ch->name[0] == '\0') {
      continue;
    }
    bool dup = false;
    for (size_t j = 0; j < seenCount; ++j) {
      if (std::strcmp(seenNames[j], ch->name) == 0) {
        dup = true;
        break;
      }
    }
    if (dup) continue;
    seenNames[seenCount++] = ch->name;
    doSub(ch->name);
  }
  doSub("PKI");
  ++revision_;
}

void MqttService::startConnect(uint32_t nowMs) {
  closeTransport();
  parser_.reset();
  metrics_.connected = false;
  metrics_.connecting = false;

  if (config_.host[0] == '\0') {
    snprintf(metrics_.lastError, sizeof(metrics_.lastError), "No broker host configured");
    nextReconnectMs_ = nowMs + 30000U;
    ++revision_;
    return;
  }

  bool ok = false;
  if (config_.tlsEnabled) {
    esp_tls_cfg_t tcfg{};
    tcfg.crt_bundle_attach = esp_crt_bundle_attach;
    tcfg.timeout_ms = 4000;
    tlsClient_ = esp_tls_init();
    if (tlsClient_ != nullptr) {
      const int res = esp_tls_conn_new_sync(config_.host, static_cast<int>(std::strlen(config_.host)),
                                            config_.port, &tcfg, tlsClient_);
      if (res == 1) {
        usingTls_ = true;
        ok = true;
      } else {
        esp_tls_conn_destroy(tlsClient_);
        tlsClient_ = nullptr;
      }
    }
  } else {
    usingTls_ = false;
    ok = tcpClient_.connect(config_.host, config_.port, 3500);
    if (ok) {
      tcpClient_.setNoDelay(true);
    }
  }

  if (!ok) {
    snprintf(metrics_.lastError, sizeof(metrics_.lastError), "Connect failed (%s:%u)", config_.host,
             static_cast<unsigned>(config_.port));
    Serial.printf("[MQTT] %s\n", metrics_.lastError);
    nextReconnectMs_ = nowMs + reconnectBackoffMs_;
    if (reconnectBackoffMs_ < 30000U) {
      reconnectBackoffMs_ = (reconnectBackoffMs_ * 2U > 30000U) ? 30000U : (reconnectBackoffMs_ * 2U);
    }
    ++revision_;
    return;
  }

  char clientId[28]{};
  const uint32_t nodeId = (mesh_ != nullptr) ? mesh_->identity().meshtasticNodeId : 0x12345678U;
  snprintf(clientId, sizeof(clientId), "offgrid-%08lx", static_cast<unsigned long>(nodeId));
  const size_t cLen = core::mqtt::encodeConnect(clientId, config_.username, config_.password,
                                                kKeepAliveSec, txBuf_, sizeof(txBuf_));
  if (cLen == 0U || !transportWriteAll(txBuf_, cLen)) {
    closeTransport();
    snprintf(metrics_.lastError, sizeof(metrics_.lastError), "CONNECT write failed");
    nextReconnectMs_ = nowMs + reconnectBackoffMs_;
    ++revision_;
    return;
  }

  metrics_.connecting = true;
  metrics_.lastError[0] = '\0';
  connectStartedMs_ = nowMs;
  lastActivityMs_ = nowMs;
  lastPingMs_ = nowMs;
  Serial.printf("[MQTT] Connecting %s:%u (%s)...\n", config_.host,
                static_cast<unsigned>(config_.port), config_.tlsEnabled ? "TLS" : "TCP");
  ++revision_;
}

void MqttService::handleIncomingPacket(const core::mqtt::ParsedMqttPacket& pkt, uint32_t nowMs) {
  lastActivityMs_ = nowMs;
  if (pkt.type == core::mqtt::PacketType::ConnAck) {
    metrics_.connecting = false;
    if (pkt.connAckCode == 0U) {
      metrics_.connected = true;
      metrics_.lastError[0] = '\0';
      reconnectBackoffMs_ = 5000U;
      lastPingMs_ = nowMs;
      Serial.printf("[MQTT] Connected to %s:%u!\n", config_.host,
                    static_cast<unsigned>(config_.port));
      subscribeJoinedChannels();
    } else {
      snprintf(metrics_.lastError, sizeof(metrics_.lastError), "Broker rejected (code %u)",
               static_cast<unsigned>(pkt.connAckCode));
      Serial.printf("[MQTT] %s\n", metrics_.lastError);
      closeTransport();
      nextReconnectMs_ = nowMs + 15000U;
      ++revision_;
    }
    return;
  }

  if (pkt.type == core::mqtt::PacketType::Publish) {
    ++metrics_.rxPackets;
    if (pkt.qos == 1U && pkt.packetId != 0U) {
      const size_t ackLen = core::mqtt::encodePubAck(pkt.packetId, txBuf_, sizeof(txBuf_));
      if (ackLen > 0U) {
        transportWriteAll(txBuf_, ackLen);
      }
    }
    if (!config_.subscribeEnabled || mesh_ == nullptr) return;
    if (pkt.payload == nullptr || pkt.payloadLen == 0U) return;

    if (core::mqtt::parseServiceEnvelope(pkt.payload, pkt.payloadLen, envScratch_)) {
      if (mesh_->handleMeshtasticMqttRx(envScratch_)) {
        ++metrics_.rxDecoded;
        const time_t t = time(nullptr);
        if (t > 1700000000L) {
          metrics_.lastRxEpochSec = static_cast<uint32_t>(t);
        }
      }
    }
  }
}

bool MqttService::publishMeshtasticWire(const char* channelId,
                                        const uint8_t* wire,
                                        size_t wireLen,
                                        bool isOwnPacket) {
  if (!initialized_ || !config_.enabled || !metrics_.connected || !transportConnected()) {
    return false;
  }
  if (isOwnPacket && !config_.uplinkEnabled) return false;
  if (!isOwnPacket && !config_.gatewayUplink) return false;
  if (wire == nullptr || wireLen <= core::meshtastic::kHeaderSize || mesh_ == nullptr) return false;

  char gwId[16]{};
  snprintf(gwId, sizeof(gwId), "!%08lx",
           static_cast<unsigned long>(mesh_->identity().meshtasticNodeId));
  const char* chName = (channelId != nullptr && channelId[0] != '\0') ? channelId : "LongTurbo";

  const size_t envLen = core::mqtt::encodeServiceEnvelopeFromLoRaWire(
      wire, wireLen, chName, gwId, envBuf_, sizeof(envBuf_));
  if (envLen == 0U) {
    ++metrics_.txDropped;
    return false;
  }

  char topic[120]{};
  core::mqtt::formatPublishTopic(config_.rootTopic, chName, gwId, topic, sizeof(topic));
  const size_t pubLen =
      core::mqtt::encodePublish(topic, envBuf_, envLen, false, txBuf_, sizeof(txBuf_));
  if (pubLen == 0U || !transportWriteAll(txBuf_, pubLen)) {
    ++metrics_.txDropped;
    return false;
  }
  ++metrics_.txPackets;
  Serial.printf("[MQTT] PUB %s (%u B, own=%d)\n", topic, static_cast<unsigned>(envLen),
                isOwnPacket ? 1 : 0);
  return true;
}

void MqttService::tick(uint32_t nowMs) {
  if (!initialized_) return;

  if (!config_.enabled || wifi_ == nullptr || !wifi_->isConnected()) {
    if (metrics_.connected || metrics_.connecting || transportConnected()) {
      disconnect();
    }
    return;
  }

  if (!metrics_.connected && !metrics_.connecting) {
    if (static_cast<int32_t>(nowMs - nextReconnectMs_) >= 0) {
      startConnect(nowMs);
    }
    return;
  }

  if (!transportConnected()) {
    snprintf(metrics_.lastError, sizeof(metrics_.lastError), "Connection closed by broker");
    closeTransport();
    metrics_.connected = false;
    metrics_.connecting = false;
    nextReconnectMs_ = nowMs + reconnectBackoffMs_;
    ++revision_;
    return;
  }

  if (metrics_.connecting && (nowMs - connectStartedMs_) >= kConnAckTimeoutMs) {
    snprintf(metrics_.lastError, sizeof(metrics_.lastError), "CONNACK timeout");
    closeTransport();
    metrics_.connecting = false;
    nextReconnectMs_ = nowMs + reconnectBackoffMs_;
    ++revision_;
    return;
  }

  // Drain incoming bytes (bounded per tick so UI / LoRa / Web Console stay responsive)
  uint32_t handledPackets = 0;
  while (handledPackets < kMaxPacketsPerTick) {
    const int n = transportReadAvailable(readChunk_, sizeof(readChunk_));
    if (n < 0) {
      snprintf(metrics_.lastError, sizeof(metrics_.lastError), "Socket read error");
      closeTransport();
      metrics_.connected = false;
      metrics_.connecting = false;
      nextReconnectMs_ = nowMs + reconnectBackoffMs_;
      ++revision_;
      return;
    }
    if (n == 0) break;
    for (int i = 0; i < n; ++i) {
      if (parser_.feedByte(readChunk_[i], pktScratch_)) {
        handleIncomingPacket(pktScratch_, nowMs);
        ++handledPackets;
        if (!metrics_.connected && !metrics_.connecting) return;
      }
    }
    if (n < static_cast<int>(sizeof(readChunk_))) break;
  }

  if (!metrics_.connected) return;

  // Keep subscriptions in sync if user added/removed/renamed a Meshtastic channel
  if (mesh_ != nullptr && mesh_->revision() != lastMeshRev_) {
    lastMeshRev_ = mesh_->revision();
    const uint32_t fp = computeChannelFingerprint();
    if (fp != lastSubFingerprint_) {
      reconnectNow();
      return;
    }
  }

  // Keep-alive PINGREQ & dead-link detection
  if ((nowMs - lastActivityMs_) >= kDeadLinkTimeoutMs) {
    snprintf(metrics_.lastError, sizeof(metrics_.lastError), "Keep-alive timeout");
    closeTransport();
    metrics_.connected = false;
    nextReconnectMs_ = nowMs + 5000U;
    ++revision_;
    return;
  }
  if ((nowMs - lastPingMs_) >= kPingIntervalMs) {
    lastPingMs_ = nowMs;
    const size_t pLen = core::mqtt::encodePingReq(txBuf_, sizeof(txBuf_));
    if (pLen > 0U && !transportWriteAll(txBuf_, pLen)) {
      closeTransport();
      metrics_.connected = false;
      nextReconnectMs_ = nowMs + 5000U;
      ++revision_;
    }
  }
}

}  // namespace lily::conn
