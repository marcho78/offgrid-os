#pragma once

#include <BLE.h>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <freertos/FreeRTOS.h>
#include "lily/bsp/bsp.hpp"
#include "lily/core/connectivity_types.hpp"
#include "lily/core/result.hpp"

namespace lily::conn {

enum class BleProfile : uint8_t {
  MeshCore = 0,    // Default: MeshCore Companion BLE NUS (6E400001) for meshGO! & MeshCore app
  Meshtastic = 1,  // Meshtastic Companion BLE GATT (6BA1B218) for Meshtastic app
  Keyboard = 2,    // Opt-in BLE HID Wireless Keyboard (0x1812)
  RNode = 3,       // Reticulum RNode BLE NUS (6E400001, "RNode XXXX") for Sideband & RNS
};

inline const char* bleProfileName(BleProfile p) {
  switch (p) {
    case BleProfile::MeshCore:
      return "MeshCore";
    case BleProfile::Meshtastic:
      return "Meshtastic";
    case BleProfile::Keyboard:
      return "Keyboard";
    case BleProfile::RNode:
      return "RNode";
  }
  return "MeshCore";
}

struct BleScanEntry {
  char name[28]{};
  char addr[18]{};
  int8_t rssi = -100;
  bool hasName = false;
  bool connectable = true;
};

struct BlePacketSlot {
  uint16_t len = 0;
  uint8_t data[256]{};
};

class BleService {
 public:
  static constexpr size_t kMaxDevices = 16;
#if defined(LILYOS_COMPACT_RAM)
  static constexpr size_t kRxQueueCap = 8;
  static constexpr size_t kTxQueueCap = 48;
#else
  static constexpr size_t kRxQueueCap = 16;
  static constexpr size_t kTxQueueCap = 128;  // PSRAM-backed (~32 KB) so WantConfig fits 100 peers
#endif

  core::Error init(bsp::Bsp& bsp, uint32_t meshtasticNodeId);
  void tick(uint32_t nowMs);

  core::Error setEnabled(bool enabled);
  bool isEnabled() const { return enabled_; }

  core::Error setProfile(BleProfile profile);
  BleProfile profile() const { return profile_; }
  void refreshDeviceName();

  core::Error startScan(uint32_t durationMs = 5000);
  void stopScan();
  bool isScanning() const { return scanning_.load(); }

  bool isClientConnected() const { return enabled_ && clientConnected_.load(); }
  bool isHidConnected() const {
    return enabled_ && profile_ == BleProfile::Keyboard && clientConnected_.load();
  }
  size_t bondedCount() const { return enabled_ ? bondedCount_.load() : 0U; }
  core::Error disconnectClient();
  core::Error clearBonds();

  // Companion BLE queues (called from CompanionBridge on loopTask)
  bool popInboundPacket(uint8_t* outBuf, size_t maxLen, size_t& outLen);
  bool enqueueMeshCoreTx(const uint8_t* data, size_t len);
  bool enqueueRNodeTx(const uint8_t* data, size_t len);
  bool enqueueMeshtasticFromRadio(const uint8_t* data, size_t len);
  void clearTxQueue();
  void clearCompanionQueues();

  // Non-blocking HID report dispatch (only active when profile == Keyboard)
  bool sendAsciiKey(uint8_t ascii);
  bool sendTrackballAction(core::TrackballAction action);

  size_t copyScanDevices(BleScanEntry* out, size_t maxCount) const;
  const char* localAddress() const { return localAddr_; }
  const char* advertisedName() const { return devName_; }
  const char* peerAddress() const { return peerAddr_; }
  const char* statusText() const { return statusText_; }
  const char* hidEchoText() const { return echoBuf_; }
  uint32_t sentKeyCount() const { return sentKeyCount_; }
  void clearEcho();

  uint32_t revision() const { return revision_.load(); }

 private:
  void ensureQueuesAllocated();
  void buildDeviceName();
  bool setupProfileGatt();
  void refreshBondedCount();
  void flushPendingKeyUp();
  void appendEcho(uint8_t ascii);
  void upsertScanResult(const BLEAdvertisedDevice& dev);
  void setStatus(const char* msg);
  bool pushRxLocked(const uint8_t* data, size_t len);
  bool popTxLocked(uint8_t* outBuf, size_t maxLen, size_t& outLen);

  bsp::Bsp* bsp_ = nullptr;
  uint32_t meshtasticNodeId_ = 0;
  bool initialized_ = false;
  bool enabled_ = false;
  BleProfile profile_ = BleProfile::MeshCore;

  // Profile GATT handles
  BLECharacteristic hidInputReport_{};
  BLECharacteristic mcTxChar_{};
  BLECharacteristic mcRxChar_{};
  BLECharacteristic mtToRadioChar_{};
  BLECharacteristic mtFromRadioChar_{};
  BLECharacteristic mtFromNumChar_{};
  uint32_t mtFromNumCounter_ = 0;
  uint32_t lastMtNotifyMs_ = 0;
  std::atomic<bool> mtFromNumDirty_{false};
  uint32_t lastMcNotifyMs_ = 0;

  bool keyDownPending_ = false;
  uint32_t keyUpAtMs_ = 0;

  std::atomic<bool> scanning_{false};
  std::atomic<bool> clientConnected_{false};
  std::atomic<size_t> bondedCount_{0};
  std::atomic<uint32_t> revision_{1};

  mutable portMUX_TYPE mux_ = portMUX_INITIALIZER_UNLOCKED;
  BleScanEntry devices_[kMaxDevices]{};
  size_t deviceCount_ = 0;

  // PSRAM-allocated companion packet queues (zero internal DRAM cost)
  BlePacketSlot* rxQueue_ = nullptr;
  size_t rxHead_ = 0;
  size_t rxTail_ = 0;
  size_t rxCount_ = 0;

  BlePacketSlot* txQueue_ = nullptr;
  size_t txHead_ = 0;
  size_t txTail_ = 0;
  size_t txCount_ = 0;

  char devName_[28] = "MeshCore-TDK";
  char localAddr_[20] = "--:--:--:--:--:--";
  char peerAddr_[20] = "";
  char statusText_[48] = "Off · saves battery";
  char echoBuf_[48] = "";
  uint32_t sentKeyCount_ = 0;
};

}  // namespace lily::conn
