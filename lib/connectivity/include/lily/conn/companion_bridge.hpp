#pragma once

#include <WiFi.h>
#include <cstddef>
#include <cstdint>
#include "lily/bsp/bsp.hpp"
#include "lily/conn/ble_service.hpp"
#include "lily/conn/wifi_service.hpp"
#include "lily/core/companion_protocol.hpp"
#include "lily/core/mesh_types.hpp"
#include "lily/core/result.hpp"
#if !defined(LILYOS_HEADLESS)
#include "lily/gps/gps_service.hpp"
#else
namespace lily::gps {
class GpsService;
}
#endif
#include "lily/mesh/mesh_service.hpp"
#include "lily/radio/radio_service.hpp"

namespace lily::conn {

// Bridges external companion apps (meshGO!, MeshCore app, Meshtastic app, and custom apps)
// to LilyOS over BOTH:
//   - Bluetooth LE GATT (MeshCore NUS 6E400001 or Meshtastic 6BA1B218)
//   - Wi-Fi TCP servers (Meshtastic :4403 AND MeshCore :5000 simultaneously when Wi-Fi connected)
//
// Designed to be allocated in PSRAM via placement new so internal DRAM cost is zero.
class CompanionBridge {
 public:
#if defined(LILYOS_COMPACT_RAM)
  static constexpr size_t kMcMsgQueueCap = 8;
#else
  static constexpr size_t kMcMsgQueueCap = 16;
#endif

  core::Error init(bsp::Bsp& bsp,
                   radio::RadioService& radio,
                   mesh::MeshService& mesh,
                   gps::GpsService* gps,
                   WifiService& wifi,
                   BleService& ble);
#if !defined(LILYOS_HEADLESS)
  core::Error init(bsp::Bsp& bsp,
                   radio::RadioService& radio,
                   mesh::MeshService& mesh,
                   gps::GpsService& gps,
                   WifiService& wifi,
                   BleService& ble) {
    return init(bsp, radio, mesh, &gps, wifi, ble);
  }
#endif

  void tick(uint32_t nowMs);

  // Called from main.cpp whenever RF messages, ACKs, peers, or raw LoRa frames arrive
  void onIncomingMeshMessage(const core::MeshMessage& msg);
  void onMeshtasticRoutingAck(uint32_t requestId, uint32_t errorReason, uint32_t fromNode);
  void onMeshtasticPeerUpdated(const core::MeshPeer& peer);
  void onRawRadioPacket(const radio::RadioPacket& pkt);

  bool tcpServerActive() const { return tcpActive_; }
  bool mcTcpConnected() const { return mcTcpConn_; }
  bool mtTcpConnected() const { return mtTcpConn_; }
  bool bleCompanionConnected() const;

  const char* mcTcpPeerIp() const { return mcPeerIp_; }
  const char* mtTcpPeerIp() const { return mtPeerIp_; }

  uint32_t rxCmdCount() const { return rxCmdCount_; }
  uint32_t txRespCount() const { return txRespCount_; }
  uint32_t revision() const { return revision_; }

 private:
  struct QueuedMcMsg {
    bool isChannel = true;
    uint8_t chSlot = 0;
    uint8_t pubKey6[6]{};
    uint8_t pathLen = 0;
    float snrDb = 0.0f;
    uint32_t timestampSec = 0;
    char text[204]{};
  };

  void startTcpServers();
  void stopTcpServers();
  void pollTcpClients();
  void pollBleInbound();

  // MeshCore protocol (BLE NUS + TCP :5000)
  void handleMeshCoreFrame(const uint8_t* data, size_t len, bool viaTcp);
  void sendMeshCoreResp(const uint8_t* payload, size_t len, bool viaTcp);
  void sendMeshCorePush(const uint8_t* payload, size_t len);
  const core::MeshChannel* findMeshCoreChannelBySlot(uint8_t slot) const;
  uint8_t findMeshCoreSlotByChannelId(uint8_t channelId) const;

  // Meshtastic protocol (BLE 6BA1B218 + TCP :4403)
  void handleMeshtasticToRadio(const uint8_t* data, size_t len, bool viaTcp);
  void handleMeshtasticAdmin(const core::companion::meshtastic::ToRadioParsed& pkt, bool viaTcp);
  void sendMeshtasticFromRadio(const uint8_t* payload, size_t len, bool viaTcp);
  void sendMeshtasticBroadcast(const uint8_t* payload, size_t len);
  void sendMeshtasticLoRaConfig(bool viaTcp);
  void sendMeshtasticAllChannels(bool viaTcp);
  void snapshotMeshtasticSlots(mesh::MeshtasticSlotSpec out[8]) const;
  core::RadioConfig getMeshtasticRadioConfig() const;
  void applyAdminLoRaSpec(const core::companion::meshtastic::AdminLoRaSpec& spec,
                          core::RadioConfig& cfg) const;
  void commitPendingMeshtasticEdits(bool pushUpdates, bool viaTcp);
  const core::MeshChannel* findMeshtasticChannelBySlot(uint8_t slot) const;
  uint8_t findMeshtasticSlotByChannelId(uint8_t channelId) const;
  uint32_t nextMtSeq() { return ++mtSeqId_; }

  uint32_t currentEpochSec() const;

  bsp::Bsp* bsp_ = nullptr;
  radio::RadioService* radio_ = nullptr;
  mesh::MeshService* mesh_ = nullptr;
  gps::GpsService* gps_ = nullptr;
  WifiService* wifi_ = nullptr;
  BleService* ble_ = nullptr;
  bool initialized_ = false;

  // Wi-Fi TCP companion servers
  WiFiServer mcTcpServer_{core::companion::meshcore::kTcpPort};
  WiFiClient mcTcpClient_{};
  WiFiServer mtTcpServer_{core::companion::meshtastic::kTcpPort};
  WiFiClient mtTcpClient_{};
  bool tcpActive_ = false;
  bool mcTcpConn_ = false;
  bool mtTcpConn_ = false;
  char mcPeerIp_[20] = "";
  char mtPeerIp_[20] = "";

  // Stream framers (live in PSRAM as class members)
  core::companion::meshcore::MeshCoreTcpFramer mcFramer_{};
  core::companion::meshtastic::MeshtasticTcpFramer mtFramer_{};

  // MeshCore incoming message FIFO for CMD_SYNC_NEXT_MESSAGE
  QueuedMcMsg mcMsgQueue_[kMcMsgQueueCap]{};
  size_t mcMsgHead_ = 0;
  size_t mcMsgTail_ = 0;
  size_t mcMsgCount_ = 0;

  uint8_t mcAppVer_ = 3;
  uint8_t mcPathHashMode_ = 0;
  uint8_t mcClientRepeat_ = 0;
  uint32_t mcBlePin_ = 0;
  uint8_t mcManualAddContacts_ = 0;
  uint8_t mcTelemetryModes_ = 0;
  uint8_t mcAdvLocPolicy_ = 1;
  uint8_t mcMultiAcks_ = 0;
  uint32_t mcRxDelayMs_ = 0;
  uint32_t mcAirtimeFactorMs_ = 0;
  uint8_t mcAutoaddConfig_ = 0x1E;
  uint8_t mcAutoaddMaxHops_ = 0;
  char mcDefaultScopeName_[32]{};
  uint8_t mcDefaultScopeKey_[16]{};
  int32_t mcManualLatE6_ = 0;
  int32_t mcManualLonE6_ = 0;
  bool mcHasManualPos_ = false;
  uint32_t mtSeqId_ = 1;
  uint32_t mtLastHeartbeatMs_ = 0;
  uint32_t syncedEpochBase_ = 0;
  uint32_t syncedEpochAtMs_ = 0;
  uint8_t mtSessionPasskey_[8]{};
  bool mtEditActive_ = false;
  bool mtEditHasChannels_ = false;
  bool mtEditHasLora_ = false;
  bool mtEditHasOkToMqtt_ = false;
  bool mtPendingOkToMqtt_ = true;
  bool mtEditViaTcp_ = true;
  uint32_t mtEditStartedMs_ = 0;
  mesh::MeshtasticSlotSpec mtEditSlots_[8]{};
  core::RadioConfig mtPendingLoraCfg_{};

  // Off-stack scratch buffers (live in PSRAM)
  uint8_t rxScratch_[512]{};
  uint8_t txScratch_[512]{};
  uint8_t wrapScratch_[520]{};
  uint8_t mtAdminRespScratch_[224]{};
  core::companion::meshtastic::ToRadioParsed mtParsedScratch_{};
  core::companion::meshtastic::AdminParsed mtAdminScratch_{};

  uint32_t rxCmdCount_ = 0;
  uint32_t txRespCount_ = 0;
  uint32_t revision_ = 1;
};

}  // namespace lily::conn
