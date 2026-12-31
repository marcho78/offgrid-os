#pragma once

#include <cstddef>
#include <cstdint>
#include "lily/bsp/bsp.hpp"
#include "lily/core/connectivity_types.hpp"
#include "lily/core/result.hpp"

namespace lily::conn {

enum class WifiState : uint8_t {
  Off = 0,
  Idle,
  Scanning,
  Connecting,
  Connected,
  Failed,
};

struct WifiApEntry {
  char ssid[core::conn::kSsidMaxLen]{};
  int8_t rssi = -100;
  uint8_t channel = 0;
  bool encrypted = true;
  bool saved = false;
};

class WifiService {
 public:
  static constexpr size_t kMaxScanAps = 16;

  core::Error init(bsp::Bsp& bsp, bool autoStart = true);
  void tick(uint32_t nowMs);

  core::Error setEnabled(bool enabled, bool startInitialScan = true);
  void setHostname(const char* hostname);
  bool isEnabled() const { return enabled_; }
  WifiState state() const { return state_; }
  bool isConnected() const { return state_ == WifiState::Connected; }
  bool isScanning() const { return scanning_; }

  // Field SoftAP hotspot mode (e.g. OffGrid-XXXX at 192.168.4.1)
  core::Error setSoftApEnabled(bool enabled, const char* ssid = nullptr, const char* pass = nullptr);
  bool isSoftApActive() const { return softApActive_; }
  const char* softApSsid() const { return softApSsid_; }
  const char* softApIp() const { return softApIp_; }
  uint8_t softApClients() const;
  bool hasConsoleNetwork() const { return isConnected() || softApActive_; }
  const char* activeConsoleIp() const { return isConnected() ? ipStr_ : softApIp_; }

  core::Error startScan();
  core::Error connect(const char* ssid, const char* password);
  void disconnect();
  bool forgetNetwork(const char* ssid);
  void setAutoConnect(bool autoConnect);
  void setPowerSavePref(bool enabled);
  bool powerSavePref() const { return powerSavePref_; }
  void syncNtpNow();
  // Enable/disable STA modem sleep (WIFI_PS_MIN_MODEM); gated by opt-in powerSavePref_ (default OFF).
  void setPowerSave(bool enable);
  bool isPowerSaveActive() const { return powerSaveActive_; }

  const core::conn::WifiConfig& config() const { return config_; }
  size_t apCount() const { return apCount_; }
  const WifiApEntry* apAt(size_t idx) const { return idx < apCount_ ? &aps_[idx] : nullptr; }

  const char* connectedSsid() const { return connectedSsid_; }
  const char* ipAddress() const { return ipStr_; }
  int8_t rssiDbm() const { return rssiDbm_; }
  const char* statusText() const { return statusText_; }

  bool ntpSynced() const { return ntpSynced_; }
  bool getUtcTime(uint8_t& hour, uint8_t& min, uint8_t& sec) const;
  bool formatLocalClock(int16_t tzOffsetMinutes, char out[8]) const;

  uint32_t revision() const { return revision_; }

 private:
  void loadConfigFromNvs();
  void saveConfigToNvs() const;
  void ingestScanResults(int16_t foundCount);
  void refreshSavedFlags();
  void setStatus(const char* msg);

  bsp::Bsp* bsp_ = nullptr;
  core::conn::WifiConfig config_{};
  bool initialized_ = false;
  bool enabled_ = false;
  bool scanning_ = false;
  WifiState state_ = WifiState::Off;

  WifiApEntry aps_[kMaxScanAps]{};
  size_t apCount_ = 0;

  char pendingSsid_[core::conn::kSsidMaxLen]{};
  char pendingPass_[core::conn::kPassMaxLen]{};
  bool pendingConnect_ = false;
  bool autoConnectAfterScan_ = false;
  bool userDisconnected_ = false;
  uint32_t connectStartMs_ = 0;
  uint32_t nextReconnectMs_ = 0;
  uint32_t lastPollMs_ = 0;
  char hostname_[24] = "offgrid";

  char connectedSsid_[core::conn::kSsidMaxLen]{};
  char ipStr_[20] = "0.0.0.0";
  int8_t rssiDbm_ = -100;
  char statusText_[48] = "Off";

  bool ntpRequested_ = false;
  bool ntpSynced_ = false;
  bool powerSavePref_ = false;
  bool powerSaveActive_ = false;
  bool softApActive_ = false;
  char softApSsid_[32] = "OffGrid-OS";
  char softApIp_[20] = "192.168.4.1";
  uint32_t revision_ = 1;
};

}  // namespace lily::conn
