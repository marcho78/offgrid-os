#include "lily/conn/ble_service.hpp"

#include <Arduino.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <esp_heap_caps.h>
#include <hid/HIDTypes.h>

namespace lily::conn {

namespace {

constexpr uint8_t kHidReportIdKeyboard = 0x01;
constexpr uint32_t kKeyHoldMs = 18;
constexpr uint32_t kMcNotifyIntervalMs = 14;
constexpr uint32_t kMtFromNumIntervalMs = 35;

// MeshCore Nordic UART Service (NUS) UUIDs
constexpr const char* kMeshCoreSvcUuid = "6E400001-B5A3-F393-E0A9-E50E24DCCA9E";
constexpr const char* kMeshCoreRxUuid = "6E400002-B5A3-F393-E0A9-E50E24DCCA9E";
constexpr const char* kMeshCoreTxUuid = "6E400003-B5A3-F393-E0A9-E50E24DCCA9E";

// Meshtastic Official BLE GATT UUIDs
constexpr const char* kMeshtasticSvcUuid = "6BA1B218-15A8-461F-9FA8-5DCAE273EAFD";
constexpr const char* kMeshtasticToRadioUuid = "F75C76D2-129E-4DAD-A1DD-7866124401E7";
constexpr const char* kMeshtasticFromRadioUuid = "2C55E69E-4993-11ED-B878-0242AC120002";
constexpr const char* kMeshtasticFromNumUuid = "ED9DA18C-A800-4F66-A670-AA7547E34453";

// Standard USB HID Boot Keyboard Report Descriptor (opt-in Keyboard profile only)
// clang-format off
const uint8_t kKeyboardReportMap[] = {
    USAGE_PAGE(1),      0x01,
    USAGE(1),           0x06,
    COLLECTION(1),      0x01,
    REPORT_ID(1),       kHidReportIdKeyboard,
    USAGE_PAGE(1),      0x07,
    USAGE_MINIMUM(1),   0xE0,
    USAGE_MAXIMUM(1),   0xE7,
    LOGICAL_MINIMUM(1), 0x00,
    LOGICAL_MAXIMUM(1), 0x01,
    REPORT_SIZE(1),     0x01,
    REPORT_COUNT(1),    0x08,
    HIDINPUT(1),        0x02,
    REPORT_COUNT(1),    0x01,
    REPORT_SIZE(1),     0x08,
    HIDINPUT(1),        0x01,
    REPORT_COUNT(1),    0x06,
    REPORT_SIZE(1),     0x08,
    LOGICAL_MINIMUM(1), 0x00,
    LOGICAL_MAXIMUM(1), 0x65,
    USAGE_MINIMUM(1),   0x00,
    USAGE_MAXIMUM(1),   0x65,
    HIDINPUT(1),        0x00,
    END_COLLECTION(0),
};
// clang-format on

}  // namespace

core::Error BleService::init(bsp::Bsp& bsp, uint32_t meshtasticNodeId) {
  if (initialized_) return core::Error::Ok;
  bsp_ = &bsp;
  meshtasticNodeId_ = meshtasticNodeId;
  enabled_ = false;
  profile_ = BleProfile::MeshCore;  // Default to MeshCore companion (for meshGO! / MeshCore app)
  buildDeviceName();
  setStatus("Off · saves battery");
  initialized_ = true;
  ++revision_;
  return core::Error::Ok;
}

void BleService::ensureQueuesAllocated() {
  if (rxQueue_ == nullptr) {
    void* p = heap_caps_calloc(kRxQueueCap, sizeof(BlePacketSlot),
                               MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (p == nullptr) p = std::calloc(kRxQueueCap, sizeof(BlePacketSlot));
    rxQueue_ = static_cast<BlePacketSlot*>(p);
  }
  if (txQueue_ == nullptr) {
    void* p = heap_caps_calloc(kTxQueueCap, sizeof(BlePacketSlot),
                               MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (p == nullptr) p = std::calloc(kTxQueueCap, sizeof(BlePacketSlot));
    txQueue_ = static_cast<BlePacketSlot*>(p);
  }
}

void BleService::buildDeviceName() {
  const char* node = (bsp_ != nullptr && bsp_->settings().nodeName[0] != '\0')
                         ? bsp_->settings().nodeName
                         : "TDK";
  switch (profile_) {
    case BleProfile::MeshCore:
      snprintf(devName_, sizeof(devName_), "MeshCore-%.14s", node);
      break;
    case BleProfile::Meshtastic:
      snprintf(devName_, sizeof(devName_), "Meshtastic_%04X",
               static_cast<unsigned>(meshtasticNodeId_ & 0xFFFFU));
      break;
    case BleProfile::Keyboard:
      snprintf(devName_, sizeof(devName_), "OffGrid-KB");
      break;
    case BleProfile::RNode:
      // Official Reticulum RNodeInterface & Sideband scan for prefix "RNode "
      snprintf(devName_, sizeof(devName_), "RNode %04X",
               static_cast<unsigned>(meshtasticNodeId_ & 0xFFFFU));
      break;
  }
}

void BleService::setStatus(const char* msg) {
  snprintf(statusText_, sizeof(statusText_), "%s", msg != nullptr ? msg : "");
}

void BleService::clearTxQueue() {
  taskENTER_CRITICAL(&mux_);
  txHead_ = txTail_ = txCount_ = 0;
  taskEXIT_CRITICAL(&mux_);
  mtFromNumDirty_.store(false);
}

void BleService::clearCompanionQueues() {
  taskENTER_CRITICAL(&mux_);
  rxHead_ = rxTail_ = rxCount_ = 0;
  txHead_ = txTail_ = txCount_ = 0;
  taskEXIT_CRITICAL(&mux_);
  mtFromNumDirty_.store(false);
}

bool BleService::pushRxLocked(const uint8_t* data, size_t len) {
  if (rxQueue_ == nullptr || data == nullptr || len == 0 || len > sizeof(BlePacketSlot::data)) {
    return false;
  }
  if (rxCount_ >= kRxQueueCap) {
    // Drop oldest to avoid deadlock
    rxHead_ = (rxHead_ + 1U) % kRxQueueCap;
    --rxCount_;
  }
  auto& slot = rxQueue_[rxTail_];
  slot.len = static_cast<uint16_t>(len);
  std::memcpy(slot.data, data, len);
  rxTail_ = (rxTail_ + 1U) % kRxQueueCap;
  ++rxCount_;
  return true;
}

bool BleService::popInboundPacket(uint8_t* outBuf, size_t maxLen, size_t& outLen) {
  outLen = 0;
  if (rxQueue_ == nullptr || outBuf == nullptr || maxLen == 0) return false;
  bool ok = false;
  taskENTER_CRITICAL(&mux_);
  if (rxCount_ > 0) {
    const auto& slot = rxQueue_[rxHead_];
    const size_t n = slot.len < maxLen ? slot.len : maxLen;
    std::memcpy(outBuf, slot.data, n);
    outLen = n;
    rxHead_ = (rxHead_ + 1U) % kRxQueueCap;
    --rxCount_;
    ok = true;
  }
  taskEXIT_CRITICAL(&mux_);
  return ok;
}

bool BleService::popTxLocked(uint8_t* outBuf, size_t maxLen, size_t& outLen) {
  outLen = 0;
  if (txQueue_ == nullptr || txCount_ == 0) return false;
  const auto& slot = txQueue_[txHead_];
  const size_t n = slot.len < maxLen ? slot.len : maxLen;
  std::memcpy(outBuf, slot.data, n);
  outLen = n;
  txHead_ = (txHead_ + 1U) % kTxQueueCap;
  --txCount_;
  return true;
}

bool BleService::enqueueMeshCoreTx(const uint8_t* data, size_t len) {
  if (!enabled_ || profile_ != BleProfile::MeshCore || !clientConnected_.load()) return false;
  ensureQueuesAllocated();
  if (txQueue_ == nullptr || data == nullptr || len == 0 || len > sizeof(BlePacketSlot::data)) {
    return false;
  }
  bool ok = false;
  taskENTER_CRITICAL(&mux_);
  if (txCount_ < kTxQueueCap) {
    auto& slot = txQueue_[txTail_];
    slot.len = static_cast<uint16_t>(len);
    std::memcpy(slot.data, data, len);
    txTail_ = (txTail_ + 1U) % kTxQueueCap;
    ++txCount_;
    ok = true;
  }
  taskEXIT_CRITICAL(&mux_);
  return ok;
}

bool BleService::enqueueRNodeTx(const uint8_t* data, size_t len) {
  if (!enabled_ || profile_ != BleProfile::RNode || !clientConnected_.load()) return false;
  ensureQueuesAllocated();
  if (txQueue_ == nullptr || data == nullptr || len == 0) return false;

  // Chunk KISS stream cleanly into <=180B notifications so Android/Linux MTU never truncates.
  constexpr size_t kChunkMax = 180U;
  size_t off = 0U;
  while (off < len) {
    const size_t chunk = ((len - off) > kChunkMax) ? kChunkMax : (len - off);
    bool pushed = false;
    taskENTER_CRITICAL(&mux_);
    if (txCount_ < kTxQueueCap) {
      auto& slot = txQueue_[txTail_];
      slot.len = static_cast<uint16_t>(chunk);
      std::memcpy(slot.data, data + off, chunk);
      txTail_ = (txTail_ + 1U) % kTxQueueCap;
      ++txCount_;
      pushed = true;
    }
    taskEXIT_CRITICAL(&mux_);
    if (!pushed) return false;
    off += chunk;
  }
  return true;
}

bool BleService::enqueueMeshtasticFromRadio(const uint8_t* data, size_t len) {
  if (!enabled_ || profile_ != BleProfile::Meshtastic || !clientConnected_.load()) return false;
  ensureQueuesAllocated();
  if (txQueue_ == nullptr || data == nullptr || len == 0 || len > sizeof(BlePacketSlot::data)) {
    return false;
  }
  bool pushed = false;
  taskENTER_CRITICAL(&mux_);
  if (txCount_ < kTxQueueCap) {
    auto& slot = txQueue_[txTail_];
    slot.len = static_cast<uint16_t>(len);
    std::memcpy(slot.data, data, len);
    txTail_ = (txTail_ + 1U) % kTxQueueCap;
    ++txCount_;
    pushed = true;
  }
  taskEXIT_CRITICAL(&mux_);

  if (pushed) {
    // Coalesce FromNum notifications in tick() so WantConfig bursts never flood NimBLE mbufs
    mtFromNumDirty_.store(true);
  } else {
    Serial.printf("[BLE MT] TX queue full (cap=%u), dropped %u B\n",
                  static_cast<unsigned>(kTxQueueCap), static_cast<unsigned>(len));
  }
  return pushed;
}

core::Error BleService::setEnabled(bool enabled) {
  if (!initialized_) return core::Error::NotInitialized;
  if (enabled == enabled_) return core::Error::Ok;

  if (!enabled) {
    flushPendingKeyUp();
    enabled_ = false;
    stopScan();
    if (BLE.isInitialized()) {
      BLEAdvertising adv = BLE.getAdvertising();
      if (adv && adv.isAdvertising()) adv.stop();
      BLE.end(false);
    }
    clientConnected_.store(false);
    scanning_.store(false);
    bondedCount_.store(0);
    hidInputReport_ = BLECharacteristic();
    mcTxChar_ = BLECharacteristic();
    mcRxChar_ = BLECharacteristic();
    mtToRadioChar_ = BLECharacteristic();
    mtFromRadioChar_ = BLECharacteristic();
    mtFromNumChar_ = BLECharacteristic();
    clearCompanionQueues();
    peerAddr_[0] = '\0';
    setStatus("Off · saves battery");
    ++revision_;
    return core::Error::Ok;
  }

  const size_t freeInt = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  const size_t maxBlk = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
#if defined(LILYOS_COMPACT_RAM)
  constexpr size_t kMinBleFreeBytes = 72000U;
  constexpr size_t kMinBleMaxBlkBytes = 28672U;
#else
  constexpr size_t kMinBleFreeBytes = 96000U;
  constexpr size_t kMinBleMaxBlkBytes = 32768U;
#endif
  if (freeInt < kMinBleFreeBytes || maxBlk < kMinBleMaxBlkBytes) {
    Serial.printf("[BLE] Refused: freeInt=%lu maxBlk=%lu (need %lu/%lu)\n",
                  static_cast<unsigned long>(freeInt), static_cast<unsigned long>(maxBlk),
                  static_cast<unsigned long>(kMinBleFreeBytes),
                  static_cast<unsigned long>(kMinBleMaxBlkBytes));
    setStatus("Low RAM · turn off Wi-Fi first");
    ++revision_;
    return core::Error::OutOfMemory;
  }

  ensureQueuesAllocated();
  clearCompanionQueues();
  buildDeviceName();

  Serial.printf("[BLE] Starting '%s' (freeInt=%lu maxBlk=%lu)...\n", devName_,
                static_cast<unsigned long>(freeInt), static_cast<unsigned long>(maxBlk));
  const BTStatus st = BLE.begin(devName_);
  if (!st) {
    char msg[48];
    snprintf(msg, sizeof(msg), "BLE init failed (%s)", st.toString());
    setStatus(msg);
    ++revision_;
    return core::Error::HardwareFault;
  }

  BLE.setMTU(512);
  // Give each BLE profile a distinct deterministic BLE address so iOS/Android never
  // serve a stale cached GATT table when switching between MeshCore, Meshtastic, RNode, or HID.
  if (profile_ == BleProfile::Meshtastic || profile_ == BleProfile::Keyboard ||
      profile_ == BleProfile::RNode) {
    const BTAddress pubAddr = BLE.getAddress();
    uint8_t rnd[6]{};
    std::memcpy(rnd, pubAddr.data(), 6);
    if (profile_ == BleProfile::Meshtastic) {
      rnd[0] ^= 0x5AU;
    } else if (profile_ == BleProfile::RNode) {
      rnd[0] ^= 0x3CU;
    } else {
      rnd[0] ^= 0xA5U;
    }
    rnd[5] = static_cast<uint8_t>((rnd[5] & 0x3FU) | 0xC0U);  // Static Random Address bits (11)
    if (BLE.setOwnAddress(BTAddress(rnd, BTAddress::Random)) == BTStatus::OK) {
      BLE.setOwnAddressType(BTAddress::Random);
    }
  } else {
    BLE.setOwnAddressType(BTAddress::Public);
  }
  snprintf(localAddr_, sizeof(localAddr_), "%s", BLE.getAddress().toString().c_str());
  enabled_ = true;
  clientConnected_.store(false);

  if (!setupProfileGatt()) {
    setStatus("BLE GATT setup failed");
  }
  refreshBondedCount();
  ++revision_;
  return core::Error::Ok;
}

core::Error BleService::setProfile(BleProfile profile) {
  if (profile_ == profile) return core::Error::Ok;
  profile_ = profile;
  buildDeviceName();
  if (!enabled_) {
    ++revision_;
    return core::Error::Ok;
  }
  // Cleanly restart BLE with the newly selected GATT service & advertised name
  setEnabled(false);
  return setEnabled(true);
}

void BleService::refreshDeviceName() {
  buildDeviceName();
  if (enabled_ && !clientConnected_.load()) {
    setEnabled(false);
    setEnabled(true);
  } else {
    ++revision_;
  }
}

bool BleService::setupProfileGatt() {
  if (!enabled_ || !BLE.isInitialized()) return false;

  BLEServer server = BLE.createServer();
  server.onConnect([this](BLEServer, const BLEConnInfo& conn) {
    snprintf(peerAddr_, sizeof(peerAddr_), "%s", conn.getAddress().toString().c_str());
    clientConnected_.store(true);
    char msg[48];
    snprintf(msg, sizeof(msg), "%s client connected", bleProfileName(profile_));
    setStatus(msg);
    Serial.printf("[BLE] Connected: %s (%s)\n", peerAddr_, bleProfileName(profile_));
    refreshBondedCount();
    ++revision_;
  });
  server.onDisconnect([this](BLEServer, const BLEConnInfo&, uint8_t reason) {
    Serial.printf("[BLE] Disconnected: %s (reason=0x%02X)\n", peerAddr_,
                  static_cast<unsigned>(reason));
    clientConnected_.store(false);
    keyDownPending_ = false;
    peerAddr_[0] = '\0';
    clearCompanionQueues();
    if (enabled_) {
      refreshBondedCount();
      BLE.startAdvertising();
      char msg[48];
      snprintf(msg, sizeof(msg), "Discoverable as %s", devName_);
      setStatus(msg);
    }
    ++revision_;
  });

  BLEAdvertising adv = BLE.getAdvertising();
  adv.reset();
  adv.setName(devName_);
  adv.setScanResponse(true);

  if (profile_ == BleProfile::MeshCore || profile_ == BleProfile::RNode) {
    if (profile_ == BleProfile::RNode) {
      // Allow standard Android/Linux Bluetooth pairing + bonding so Sideband & RNodeInterface
      // (which checks device_bonded()) pair seamlessly while keeping NUS open for direct links.
      BLESecurity sec = BLE.getSecurity();
      sec.setAuthenticationMode(true, false, true);
    }

    BLEService svc = server.createService(BLEUUID(kMeshCoreSvcUuid));
    mcRxChar_ = svc.createCharacteristic(BLEUUID(kMeshCoreRxUuid),
                                         BLEProperty::Write | BLEProperty::WriteNR,
                                         BLEPermission::WriteOpen);
    mcRxChar_.onWrite([this](BLECharacteristic& chr, const BLEConnInfo&) {
      size_t len = 0;
      const uint8_t* p = chr.getValue(&len);
      if (p != nullptr && len > 0) {
        taskENTER_CRITICAL(&mux_);
        pushRxLocked(p, len);
        taskEXIT_CRITICAL(&mux_);
      }
    });

    mcTxChar_ = svc.createCharacteristic(BLEUUID(kMeshCoreTxUuid),
                                         BLEProperty::Read | BLEProperty::Notify,
                                         BLEPermission::ReadOpen);
    server.start();

    // Primary ADV_IND (<=31B): Flags (3B) + 128-bit NUS UUID (18B) + Short Name (<=10B)
    // Scan Response: Complete Local Name ("MeshCore-<Node>" or "RNode XXXX")
    BLEAdvertisementData advData;
    advData.setFlags(BLEAdvFlag::GeneralDisc | BLEAdvFlag::BrEdrNotSupported);
    advData.addServiceUUID(BLEUUID(kMeshCoreSvcUuid));
    advData.setName(profile_ == BleProfile::RNode ? "RNode" : "MeshCore", false);
    adv.setAdvertisementData(advData);

    BLEAdvertisementData scanRsp;
    scanRsp.setName(devName_, true);
    adv.setScanResponseData(scanRsp);
    adv.start();
  } else if (profile_ == BleProfile::Meshtastic) {
    BLEService svc = server.createService(BLEUUID(kMeshtasticSvcUuid));

    mtToRadioChar_ = svc.createCharacteristic(BLEUUID(kMeshtasticToRadioUuid),
                                              BLEProperty::Write | BLEProperty::WriteNR,
                                              BLEPermission::WriteOpen);
    mtToRadioChar_.onWrite([this](BLECharacteristic& chr, const BLEConnInfo&) {
      size_t len = 0;
      const uint8_t* p = chr.getValue(&len);
      if (p != nullptr && len > 0) {
        taskENTER_CRITICAL(&mux_);
        pushRxLocked(p, len);
        taskEXIT_CRITICAL(&mux_);
      }
    });

    mtFromRadioChar_ = svc.createCharacteristic(BLEUUID(kMeshtasticFromRadioUuid),
                                                BLEProperty::Read, BLEPermission::ReadOpen);
    mtFromRadioChar_.onRead([this](BLECharacteristic& chr, const BLEConnInfo&) {
      uint8_t pkt[256]{};
      size_t len = 0;
      taskENTER_CRITICAL(&mux_);
      const bool has = popTxLocked(pkt, sizeof(pkt), len);
      taskEXIT_CRITICAL(&mux_);
      if (has && len > 0) {
        chr.setValue(pkt, len);
      } else {
        const uint8_t empty = 0;
        chr.setValue(&empty, 0);
      }
    });

    mtFromNumChar_ = svc.createCharacteristic(BLEUUID(kMeshtasticFromNumUuid),
                                              BLEProperty::Read | BLEProperty::Notify,
                                              BLEPermission::ReadOpen);
    mtFromNumCounter_ = 0;
    uint8_t zero4[4]{};
    mtFromNumChar_.setValue(zero4, 4);
    mtFromNumChar_.onSubscribe([this](BLECharacteristic&, const BLEConnInfo&, uint16_t subVal) {
      Serial.printf("[BLE MT] FromNum subscribe=0x%04X\n", static_cast<unsigned>(subVal));
      if (subVal != 0U) {
        size_t pending = 0;
        taskENTER_CRITICAL(&mux_);
        pending = txCount_;
        taskEXIT_CRITICAL(&mux_);
        if (pending > 0U) {
          mtFromNumDirty_.store(true);
        }
      }
    });

    server.start();

    // Primary ADV_IND (31B exact): Flags (3B) + 128-bit Meshtastic UUID (18B) + Short Name (10B)
    // Scan Response: Complete Local Name "Meshtastic_XXXX"
    BLEAdvertisementData advData;
    advData.setFlags(BLEAdvFlag::GeneralDisc | BLEAdvFlag::BrEdrNotSupported);
    advData.addServiceUUID(BLEUUID(kMeshtasticSvcUuid));
    advData.setName("Meshtast", false);
    adv.setAdvertisementData(advData);

    BLEAdvertisementData scanRsp;
    scanRsp.setName(devName_, true);
    adv.setScanResponseData(scanRsp);
    adv.start();
  } else {
    // Opt-in BLE HID Wireless Keyboard
    BLESecurity sec = BLE.getSecurity();
    sec.setAuthenticationMode(true, false, true);

    BLEHIDDevice hid(server);
    hid.manufacturer("Devsec AI");
    hid.pnp(0x02, 0x05AC, 0x820A, 0x0210);
    hid.hidInfo(0x00, 0x01);
    hid.reportMap(kKeyboardReportMap, sizeof(kKeyboardReportMap));
    const uint8_t bat = (bsp_ != nullptr) ? bsp_->power().readBattery().percent : 100U;
    hid.setBatteryLevel(bat);
    hidInputReport_ = hid.inputReport(kHidReportIdKeyboard);
    server.start();

    adv.setAppearance(BLE_APPEARANCE_HID_KEYBOARD);
    adv.start();
  }

  char msg[48];
  snprintf(msg, sizeof(msg), "Discoverable as %s", devName_);
  setStatus(msg);
  return true;
}

void BleService::upsertScanResult(const BLEAdvertisedDevice& dev) {
  const String addrStr = dev.getAddress().toString();
  if (addrStr.length() == 0) return;

  char addr[18]{};
  snprintf(addr, sizeof(addr), "%s", addrStr.c_str());

  char name[28]{};
  const bool hasName = dev.haveName() && dev.getName().length() > 0;
  if (hasName) {
    snprintf(name, sizeof(name), "%s", dev.getName().c_str());
  }

  const int rssiRaw = dev.getRSSI();
  const int8_t rssi = static_cast<int8_t>(rssiRaw < -120 ? -120 : (rssiRaw > 0 ? 0 : rssiRaw));

  taskENTER_CRITICAL(&mux_);
  bool found = false;
  for (size_t i = 0; i < deviceCount_; ++i) {
    if (std::strcmp(devices_[i].addr, addr) == 0) {
      devices_[i].rssi = rssi;
      if (hasName && !devices_[i].hasName) {
        std::strcpy(devices_[i].name, name);
        devices_[i].hasName = true;
      }
      found = true;
      break;
    }
  }
  if (!found) {
    if (deviceCount_ < kMaxDevices) {
      auto& e = devices_[deviceCount_++];
      std::strcpy(e.addr, addr);
      std::strcpy(e.name, hasName ? name : "");
      e.hasName = hasName;
      e.rssi = rssi;
      e.connectable = true;
    } else {
      size_t victim = kMaxDevices;
      int8_t worstRssi = 0;
      for (size_t i = 0; i < deviceCount_; ++i) {
        if ((!devices_[i].hasName || hasName) &&
            (victim == kMaxDevices || devices_[i].rssi < worstRssi)) {
          worstRssi = devices_[i].rssi;
          victim = i;
        }
      }
      if (victim < kMaxDevices && (hasName || rssi > worstRssi)) {
        auto& e = devices_[victim];
        std::strcpy(e.addr, addr);
        std::strcpy(e.name, hasName ? name : "");
        e.hasName = hasName;
        e.rssi = rssi;
        e.connectable = true;
      }
    }
  }
  taskEXIT_CRITICAL(&mux_);
  ++revision_;
}

core::Error BleService::startScan(uint32_t durationMs) {
  if (!initialized_) return core::Error::NotInitialized;
  if (!enabled_) {
    const auto err = setEnabled(true);
    if (err != core::Error::Ok) return err;
  }
  if (scanning_.load()) return core::Error::Ok;

  BLEScan scan = BLE.getScan();
  if (!scan) return core::Error::HardwareFault;

  taskENTER_CRITICAL(&mux_);
  deviceCount_ = 0;
  taskEXIT_CRITICAL(&mux_);

  scan.setActiveScan(true);
  scan.setInterval(100);
  scan.setWindow(80);
  scan.setFilterDuplicates(false);
  scan.onResult([this](const BLEAdvertisedDevice& dev) { upsertScanResult(dev); });
  scan.onComplete([this](BLEScan::Results&) {
    scanning_.store(false);
    ++revision_;
  });

  const BTStatus st = scan.start(durationMs, false);
  if (!st) {
    setStatus("BLE scan failed");
    ++revision_;
    return core::Error::HardwareFault;
  }
  scanning_.store(true);
  ++revision_;
  return core::Error::Ok;
}

void BleService::stopScan() {
  if (!BLE.isInitialized()) return;
  BLEScan scan = BLE.getScan();
  if (scan && scan.isScanning()) {
    scan.stop();
  }
  scanning_.store(false);
}

void BleService::refreshBondedCount() {
  if (!enabled_ || !BLE.isInitialized()) {
    bondedCount_.store(0);
    return;
  }
  BLESecurity sec = BLE.getSecurity();
  bondedCount_.store(sec ? sec.getBondedDevices().size() : 0U);
}

core::Error BleService::disconnectClient() {
  if (!enabled_ || !BLE.isInitialized()) return core::Error::NotInitialized;
  BLEServer server = BLE.createServer();
  if (server) {
    const auto conns = server.getConnections();
    for (const auto& c : conns) {
      server.disconnect(c.getHandle());
    }
  }
  clientConnected_.store(false);
  keyDownPending_ = false;
  peerAddr_[0] = '\0';
  clearCompanionQueues();
  BLEAdvertising adv = BLE.getAdvertising();
  if (adv && !adv.isAdvertising()) {
    adv.start();
  }
  char msg[48];
  snprintf(msg, sizeof(msg), "Discoverable as %s", devName_);
  setStatus(msg);
  ++revision_;
  return core::Error::Ok;
}

core::Error BleService::clearBonds() {
  if (!enabled_ || !BLE.isInitialized()) return core::Error::NotInitialized;
  // 1. Disconnect any active client first so NimBLE cleanly drops the link and resumes advertising
  BLEServer server = BLE.createServer();
  if (server) {
    const auto conns = server.getConnections();
    for (const auto& c : conns) {
      server.disconnect(c.getHandle());
    }
  }
  clientConnected_.store(false);
  keyDownPending_ = false;
  peerAddr_[0] = '\0';
  clearCompanionQueues();

  // 2. Delete all stored NimBLE bonds from NVS
  BLESecurity sec = BLE.getSecurity();
  if (!sec) return core::Error::HardwareFault;
  const BTStatus st = sec.deleteAllBonds();
  refreshBondedCount();
  Serial.printf("[BLE] clearBonds -> %s (bonds left=%u)\n", st.toString(),
                static_cast<unsigned>(bondedCount_.load()));

  // 3. Ensure advertising is active immediately so device is discoverable again
  BLEAdvertising adv = BLE.getAdvertising();
  if (adv && !adv.isAdvertising()) {
    adv.start();
  }
  char msg[48];
  snprintf(msg, sizeof(msg), "Discoverable as %s", devName_);
  setStatus(msg);
  ++revision_;
  return st ? core::Error::Ok : core::Error::HardwareFault;
}

void BleService::flushPendingKeyUp() {
  if (!keyDownPending_) return;
  keyDownPending_ = false;
  if (isHidConnected() && hidInputReport_) {
    uint8_t zero[8]{};
    hidInputReport_.setValue(zero, sizeof(zero));
    hidInputReport_.notify();
  }
}

void BleService::appendEcho(uint8_t ascii) {
  size_t len = std::strlen(echoBuf_);
  if (ascii == '\b' || ascii == 0x7F) {
    if (len > 0) echoBuf_[len - 1] = '\0';
    return;
  }
  char c = ' ';
  if (ascii == '\r' || ascii == '\n') {
    c = ' ';
  } else if (ascii >= 0x20 && ascii <= 0x7E) {
    c = static_cast<char>(ascii);
  } else {
    return;
  }
  if (len + 1 >= sizeof(echoBuf_)) {
    std::memmove(echoBuf_, echoBuf_ + 1, sizeof(echoBuf_) - 2);
    len = sizeof(echoBuf_) - 2;
  }
  echoBuf_[len] = c;
  echoBuf_[len + 1] = '\0';
}

void BleService::clearEcho() {
  echoBuf_[0] = '\0';
  sentKeyCount_ = 0;
  ++revision_;
}

bool BleService::sendAsciiKey(uint8_t ascii) {
  if (!isHidConnected() || !hidInputReport_) return false;
  const auto hid = core::conn::asciiToHidReport(ascii);
  if (!hid.valid) return false;

  flushPendingKeyUp();
  uint8_t report[8]{};
  report[0] = hid.modifiers;
  report[2] = hid.keycode;
  hidInputReport_.setValue(report, sizeof(report));
  hidInputReport_.notify();

  keyDownPending_ = true;
  keyUpAtMs_ = millis() + kKeyHoldMs;
  ++sentKeyCount_;
  appendEcho(ascii);
  ++revision_;
  return true;
}

bool BleService::sendTrackballAction(core::TrackballAction action) {
  if (!isHidConnected() || !hidInputReport_) return false;
  const auto hid = core::conn::trackballToHidReport(action);
  if (!hid.valid) return false;

  flushPendingKeyUp();
  uint8_t report[8]{};
  report[0] = hid.modifiers;
  report[2] = hid.keycode;
  hidInputReport_.setValue(report, sizeof(report));
  hidInputReport_.notify();

  keyDownPending_ = true;
  keyUpAtMs_ = millis() + kKeyHoldMs;
  ++sentKeyCount_;
  ++revision_;
  return true;
}

size_t BleService::copyScanDevices(BleScanEntry* out, size_t maxCount) const {
  if (out == nullptr || maxCount == 0) return 0;
  size_t n = 0;
  taskENTER_CRITICAL(&mux_);
  n = deviceCount_ < maxCount ? deviceCount_ : maxCount;
  for (size_t i = 0; i < n; ++i) {
    out[i] = devices_[i];
  }
  taskEXIT_CRITICAL(&mux_);
  std::sort(out, out + n, [](const BleScanEntry& a, const BleScanEntry& b) {
    if (a.hasName != b.hasName) return a.hasName;
    return a.rssi > b.rssi;
  });
  return n;
}

void BleService::tick(uint32_t nowMs) {
  if (!initialized_ || !enabled_) return;

  if (keyDownPending_ && static_cast<int32_t>(nowMs - keyUpAtMs_) >= 0) {
    flushPendingKeyUp();
  }

  // Keep bonded count synced while a client is connected (in case pairing completes mid-session)
  static uint32_t lastBondPollMs = 0;
  if (clientConnected_.load() && (nowMs - lastBondPollMs) >= 1000U) {
    lastBondPollMs = nowMs;
    const size_t prev = bondedCount_.load();
    refreshBondedCount();
    if (bondedCount_.load() != prev) {
      ++revision_;
    }
  }

  // Coalesce Meshtastic FromNum notifications so WantConfig bursts never flood NimBLE mbufs
  if (profile_ == BleProfile::Meshtastic && clientConnected_.load() && mtFromNumChar_ &&
      mtFromNumDirty_.load() && (nowMs - lastMtNotifyMs_) >= kMtFromNumIntervalMs) {
    mtFromNumDirty_.store(false);
    ++mtFromNumCounter_;
    uint8_t le[4] = {
        static_cast<uint8_t>(mtFromNumCounter_ & 0xFFU),
        static_cast<uint8_t>((mtFromNumCounter_ >> 8) & 0xFFU),
        static_cast<uint8_t>((mtFromNumCounter_ >> 16) & 0xFFU),
        static_cast<uint8_t>((mtFromNumCounter_ >> 24) & 0xFFU),
    };
    mtFromNumChar_.setValue(le, 4);
    mtFromNumChar_.notify(le, 4);
    lastMtNotifyMs_ = nowMs;
  }

  // Pace outbound NUS TX notifications (MeshCore & RNode) cleanly so bursts never drop
  if ((profile_ == BleProfile::MeshCore || profile_ == BleProfile::RNode) &&
      clientConnected_.load() && mcTxChar_ && (nowMs - lastMcNotifyMs_) >= kMcNotifyIntervalMs) {
    uint8_t pkt[256]{};
    size_t len = 0;
    taskENTER_CRITICAL(&mux_);
    const bool has = popTxLocked(pkt, sizeof(pkt), len);
    taskEXIT_CRITICAL(&mux_);
    if (has && len > 0) {
      mcTxChar_.setValue(pkt, len);
      mcTxChar_.notify(pkt, len);
      lastMcNotifyMs_ = nowMs;
    }
  }
}

}  // namespace lily::conn
