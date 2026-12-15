#pragma once

#include <WiFi.h>
#include <cstddef>
#include <cstdint>
#include <esp_tls.h>
#include "lily/bsp/bsp.hpp"
#include "lily/conn/wifi_service.hpp"
#include "lily/core/mqtt_protocol.hpp"
#include "lily/core/result.hpp"
#include "lily/mesh/mesh_service.hpp"

namespace lily::conn {

struct MqttMetrics {
  bool connected = false;
  bool connecting = false;
  uint32_t rxPackets = 0;
  uint32_t rxDecoded = 0;
  uint32_t txPackets = 0;
  uint32_t txDropped = 0;
  uint8_t subCount = 0;
  uint32_t lastRxEpochSec = 0;
  char lastError[48] = "";
  char subSummary[96] = "";
};

class MqttService {
 public:
  core::Error init(bsp::Bsp& bsp, mesh::MeshService& mesh, WifiService& wifi);
  void tick(uint32_t nowMs);

  const core::mqtt::MqttConfig& config() const { return config_; }
  const MqttMetrics& metrics() const { return metrics_; }
  uint32_t revision() const { return revision_; }

  core::Error saveConfig(const core::mqtt::MqttConfig& cfg, bool reconnectNow = true);
  void disconnect();
  void reconnectNow();

  // Publish an encrypted Meshtastic LoRa wire frame wrapped in a ServiceEnvelope.
  // - isOwnPacket == true: published when config_.uplinkEnabled is true.
  // - isOwnPacket == false: published ONLY when config_.gatewayUplink is true.
  bool publishMeshtasticWire(const char* channelId,
                             const uint8_t* wire,
                             size_t wireLen,
                             bool isOwnPacket);

 private:
  void loadConfigFromNvs();
  void saveConfigToNvs() const;

  void closeTransport();
  bool transportConnected();
  int transportReadAvailable(uint8_t* dst, size_t maxLen);
  bool transportWriteAll(const uint8_t* data, size_t len);

  void startConnect(uint32_t nowMs);
  void subscribeJoinedChannels();
  uint32_t computeChannelFingerprint() const;
  void handleIncomingPacket(const core::mqtt::ParsedMqttPacket& pkt, uint32_t nowMs);

  bsp::Bsp* bsp_ = nullptr;
  mesh::MeshService* mesh_ = nullptr;
  WifiService* wifi_ = nullptr;
  bool initialized_ = false;

  core::mqtt::MqttConfig config_ = core::mqtt::defaultMqttConfig();
  MqttMetrics metrics_{};
  uint32_t revision_ = 1;

  WiFiClient tcpClient_{};
  esp_tls_t* tlsClient_ = nullptr;
  bool usingTls_ = false;

  uint32_t connectStartedMs_ = 0;
  uint32_t nextReconnectMs_ = 0;
  uint32_t reconnectBackoffMs_ = 5000U;
  uint32_t lastActivityMs_ = 0;
  uint32_t lastPingMs_ = 0;
  uint16_t nextPacketId_ = 1;
  uint32_t lastMeshRev_ = 0;
  uint32_t lastSubFingerprint_ = 0;

  // Off-stack PSRAM scratch buffers
  core::mqtt::MqttStreamParser parser_{};
  core::mqtt::ParsedMqttPacket pktScratch_{};
  core::mqtt::ServiceEnvelopeParsed envScratch_{};
  uint8_t readChunk_[256]{};
  uint8_t envBuf_[384]{};
  uint8_t txBuf_[640]{};
};

}  // namespace lily::conn
