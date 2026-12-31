#include "lily/conn/wifi_service.hpp"

#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <esp_wifi.h>

namespace lily::conn {

namespace {

constexpr const char* kNvsNs = "lilyos";
constexpr const char* kNvsWifiKey = "wifi_v1";
constexpr const char* kNvsWifiPsKey = "wifi_ps_v1";
constexpr uint32_t kConnectTimeoutMs = 15000U;
constexpr time_t kValidEpochFloor = 1700000000;  // Nov 2023+

}  // namespace

core::Error WifiService::init(bsp::Bsp& bsp, bool autoStart) {
  if (initialized_) return core::Error::Ok;
  bsp_ = &bsp;
  loadConfigFromNvs();

  WiFi.onEvent([](WiFiEvent_t ev, WiFiEventInfo_t info) {
    if (ev == ARDUINO_EVENT_WIFI_STA_CONNECTED) {
      const uint8_t* b = info.wifi_sta_connected.bssid;
      Serial.printf("[WIFI EV] STA_CONNECTED ch=%u bssid=%02X:%02X:%02X:%02X:%02X:%02X\n",
                    static_cast<unsigned>(info.wifi_sta_connected.channel),
                    b[0], b[1], b[2], b[3], b[4], b[5]);
    } else if (ev == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
      Serial.printf("[WIFI EV] STA_DISCONNECTED reason=%u\n",
                    static_cast<unsigned>(info.wifi_sta_disconnected.reason));
    } else if (ev == ARDUINO_EVENT_WIFI_STA_GOT_IP) {
      const IPAddress ip(info.got_ip.ip_info.ip.addr);
      Serial.printf("[WIFI EV] GOT_IP %u.%u.%u.%u\n", ip[0], ip[1], ip[2], ip[3]);
    }
  });

  WiFi.persistent(false);
  WiFi.mode(WIFI_OFF);
  enabled_ = false;
  state_ = WifiState::Off;
  setStatus("Off · saves battery");

  initialized_ = true;
  if (autoStart && config_.autoConnect && config_.savedCount > 0) {
    setEnabled(true, false);
    connect(config_.saved[0].ssid, config_.saved[0].password);
  }
  ++revision_;
  return core::Error::Ok;
}

void WifiService::setHostname(const char* hostname) {
  if (hostname == nullptr || hostname[0] == '\0') return;
  snprintf(hostname_, sizeof(hostname_), "%.23s", hostname);
  WiFi.setHostname(hostname_);
}

void WifiService::loadConfigFromNvs() {
  Preferences prefs;
  if (!prefs.begin(kNvsNs, false)) {
    config_ = core::conn::defaultWifiConfig();
    return;
  }
  core::conn::WifiConfig raw{};
  if (prefs.isKey(kNvsWifiKey) &&
      prefs.getBytes(kNvsWifiKey, &raw, sizeof(raw)) == sizeof(raw)) {
    config_ = core::conn::sanitizeWifiConfig(raw);
  } else {
    config_ = core::conn::defaultWifiConfig();
    prefs.putBytes(kNvsWifiKey, &config_, sizeof(config_));
  }
  powerSavePref_ = prefs.getBool(kNvsWifiPsKey, false);
  prefs.end();
}

void WifiService::saveConfigToNvs() const {
  Preferences prefs;
  if (!prefs.begin(kNvsNs, false)) return;
  prefs.putBytes(kNvsWifiKey, &config_, sizeof(config_));
  prefs.end();
}

void WifiService::setStatus(const char* msg) {
  snprintf(statusText_, sizeof(statusText_), "%s", msg != nullptr ? msg : "");
}

core::Error WifiService::setEnabled(bool enabled, bool startInitialScan) {
  if (!initialized_) return core::Error::NotInitialized;
  if (enabled == enabled_) return core::Error::Ok;

  if (enabled) {
    WiFi.setHostname(hostname_);
    WiFi.mode(softApActive_ ? WIFI_AP_STA : WIFI_STA);
    WiFi.setSleep(false);
    powerSaveActive_ = false;
    WiFi.setTxPower(WIFI_POWER_19_5dBm);
    esp_wifi_set_bandwidth(WIFI_IF_STA, WIFI_BW20);
    WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
    WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);
    WiFi.setMinSecurity(WIFI_AUTH_WPA_PSK);
    WiFi.setAutoReconnect(true);
    enabled_ = true;
    userDisconnected_ = false;
    nextReconnectMs_ = 0;
    state_ = WifiState::Idle;
    connectedSsid_[0] = '\0';
    std::strcpy(ipStr_, "0.0.0.0");
    rssiDbm_ = -100;
    if (startInitialScan) {
      setStatus("Scanning nearby networks...");
      autoConnectAfterScan_ = config_.autoConnect && (config_.savedCount > 0);
      startScan();
    } else {
      setStatus("Ready");
      autoConnectAfterScan_ = false;
    }
    ++revision_;
    return core::Error::Ok;
  }

  esp_wifi_scan_stop();
  WiFi.scanDelete();
  WiFi.disconnect(true, false);
  WiFi.mode(softApActive_ ? WIFI_AP : WIFI_OFF);
  enabled_ = false;
  scanning_ = false;
  powerSaveActive_ = false;
  pendingConnect_ = false;
  autoConnectAfterScan_ = false;
  userDisconnected_ = false;
  nextReconnectMs_ = 0;
  state_ = WifiState::Off;
  apCount_ = 0;
  connectedSsid_[0] = '\0';
  std::strcpy(ipStr_, "0.0.0.0");
  rssiDbm_ = -100;
  ntpRequested_ = false;
  setStatus("Off · saves battery");
  ++revision_;
  return core::Error::Ok;
}

core::Error WifiService::startScan() {
  if (!initialized_) return core::Error::NotInitialized;
  if (!enabled_) {
    const auto err = setEnabled(true);
    if (err != core::Error::Ok) return err;
  }
  if (scanning_) return core::Error::Ok;

  setPowerSave(false);
  WiFi.scanDelete();
  const int16_t res = WiFi.scanNetworks(/*async=*/true, /*show_hidden=*/false);
  if (res == WIFI_SCAN_FAILED) {
    setStatus("Scan failed");
    ++revision_;
    return core::Error::HardwareFault;
  }
  scanning_ = true;
  if (state_ != WifiState::Connected && state_ != WifiState::Connecting) {
    state_ = WifiState::Scanning;
    setStatus("Scanning 2.4 GHz...");
  }
  ++revision_;
  return core::Error::Ok;
}

core::Error WifiService::connect(const char* ssid, const char* password) {
  if (!initialized_) return core::Error::NotInitialized;
  if (ssid == nullptr || ssid[0] == '\0') return core::Error::InvalidArg;
  if (!enabled_) {
    setEnabled(true, false);
  }

  snprintf(pendingSsid_, sizeof(pendingSsid_), "%s", ssid);
  snprintf(pendingPass_, sizeof(pendingPass_), "%s", password != nullptr ? password : "");

  if (scanning_) {
    esp_wifi_scan_stop();
    WiFi.scanDelete();
    scanning_ = false;
  }
  WiFi.setHostname(hostname_);
  setPowerSave(false);
  WiFi.disconnect(false, false);
  if (pendingPass_[0] != '\0') {
    WiFi.begin(pendingSsid_, pendingPass_);
  } else {
    WiFi.begin(pendingSsid_);
  }

  pendingConnect_ = true;
  userDisconnected_ = false;
  autoConnectAfterScan_ = false;
  nextReconnectMs_ = 0;
  connectStartMs_ = millis();
  state_ = WifiState::Connecting;
  ntpRequested_ = false;
  char msg[48];
  snprintf(msg, sizeof(msg), "Connecting to %.28s...", pendingSsid_);
  setStatus(msg);
  ++revision_;
  return core::Error::Ok;
}

void WifiService::disconnect() {
  if (!enabled_) return;
  setPowerSave(false);
  WiFi.disconnect(false, false);
  pendingConnect_ = false;
  autoConnectAfterScan_ = false;
  userDisconnected_ = true;
  nextReconnectMs_ = 0;
  connectedSsid_[0] = '\0';
  std::strcpy(ipStr_, "0.0.0.0");
  rssiDbm_ = -100;
  ntpRequested_ = false;
  state_ = WifiState::Idle;
  setStatus("Disconnected");
  ++revision_;
}

bool WifiService::forgetNetwork(const char* ssid) {
  if (ssid == nullptr || ssid[0] == '\0') return false;
  const bool wasCurrent = (std::strcmp(connectedSsid_, ssid) == 0);
  const bool removed = core::conn::forgetSavedNetwork(config_, ssid);
  if (removed) {
    saveConfigToNvs();
    refreshSavedFlags();
  }
  if (wasCurrent) {
    disconnect();
  }
  ++revision_;
  return removed;
}

void WifiService::setAutoConnect(bool autoConnect) {
  if (config_.autoConnect == autoConnect) return;
  config_.autoConnect = autoConnect;
  saveConfigToNvs();
  ++revision_;
}

void WifiService::setPowerSavePref(bool enabled) {
  if (powerSavePref_ == enabled) return;
  powerSavePref_ = enabled;
  Preferences prefs;
  if (prefs.begin(kNvsNs, false)) {
    prefs.putBool(kNvsWifiPsKey, powerSavePref_);
    prefs.end();
  }
  if (!powerSavePref_) {
    setPowerSave(false);
  }
  ++revision_;
  Serial.printf("[WIFI] Power-save preference -> %s\n", powerSavePref_ ? "ON (opt-in)" : "OFF (always responsive)");
}

core::Error WifiService::setSoftApEnabled(bool enabled, const char* ssid, const char* pass) {
  if (!initialized_) return core::Error::NotInitialized;
  if (enabled == softApActive_ && (ssid == nullptr || ssid[0] == '\0')) {
    return core::Error::Ok;
  }

  if (enabled) {
    if (ssid != nullptr && ssid[0] != '\0') {
      snprintf(softApSsid_, sizeof(softApSsid_), "%s", ssid);
    } else if (bsp_ != nullptr && bsp_->settings().nodeName[0] != '\0') {
      snprintf(softApSsid_, sizeof(softApSsid_), "OffGrid-%.16s", bsp_->settings().nodeName);
    } else {
      snprintf(softApSsid_, sizeof(softApSsid_), "OffGrid-OS");
    }

    WiFi.mode(enabled_ ? WIFI_AP_STA : WIFI_AP);
    WiFi.setSleep(false);
    powerSaveActive_ = false;
    const bool ok = (pass != nullptr && std::strlen(pass) >= 8)
                        ? WiFi.softAP(softApSsid_, pass, 6, 0, 4)
                        : WiFi.softAP(softApSsid_, nullptr, 6, 0, 4);
    if (!ok) {
      if (!enabled_) WiFi.mode(WIFI_OFF);
      return core::Error::HardwareFault;
    }
    softApActive_ = true;
    snprintf(softApIp_, sizeof(softApIp_), "%s", WiFi.softAPIP().toString().c_str());
    ++revision_;
    Serial.printf("[WIFI] SoftAP ON: SSID=%s IP=%s\n", softApSsid_, softApIp_);
    return core::Error::Ok;
  }

  WiFi.softAPdisconnect(true);
  softApActive_ = false;
  WiFi.mode(enabled_ ? WIFI_STA : WIFI_OFF);
  ++revision_;
  Serial.println("[WIFI] SoftAP OFF");
  return core::Error::Ok;
}

uint8_t WifiService::softApClients() const {
  return softApActive_ ? static_cast<uint8_t>(WiFi.softAPgetStationNum()) : 0U;
}

void WifiService::syncNtpNow() {
  if (state_ != WifiState::Connected) return;
  configTime(0, 0, "pool.ntp.org", "time.nist.gov", "time.google.com");
  ntpRequested_ = true;
  ++revision_;
}

void WifiService::setPowerSave(bool enable) {
  if (!initialized_) return;
  // Modem sleep is opt-in (default OFF -> WIFI_PS_NONE) so inbound Web Console,
  // Wavefinch LAN, and TCP companion connections never suffer AP beacon stalls.
  const bool target = enable && powerSavePref_ && enabled_ && !softApActive_ && !scanning_ &&
                      (state_ == WifiState::Connected);
  if (target == powerSaveActive_) {
    return;
  }
  const esp_err_t err = esp_wifi_set_ps(target ? WIFI_PS_MIN_MODEM : WIFI_PS_NONE);
  if (err == ESP_OK) {
    powerSaveActive_ = target;
    Serial.printf("[WIFI] Modem sleep %s\n", target ? "ON (MIN_MODEM)" : "OFF (FULL)");
  }
}

void WifiService::refreshSavedFlags() {
  for (size_t i = 0; i < apCount_; ++i) {
    aps_[i].saved = (core::conn::findSavedPassword(config_, aps_[i].ssid) != nullptr);
  }
}

void WifiService::ingestScanResults(int16_t foundCount) {
  apCount_ = 0;
  if (foundCount > 0) {
    for (int16_t i = 0; i < foundCount; ++i) {
      const String s = WiFi.SSID(i);
      if (s.length() == 0) continue;
      char clean[core::conn::kSsidMaxLen]{};
      snprintf(clean, sizeof(clean), "%s", s.c_str());

      const int32_t rssiRaw = WiFi.RSSI(i);
      const int8_t rssi = static_cast<int8_t>(rssiRaw < -120 ? -120 : (rssiRaw > 0 ? 0 : rssiRaw));
      const uint8_t ch = static_cast<uint8_t>(WiFi.channel(i));
      const bool enc = (WiFi.encryptionType(i) != WIFI_AUTH_OPEN);

      // Deduplicate by SSID, keeping strongest RSSI
      bool updated = false;
      for (size_t j = 0; j < apCount_; ++j) {
        if (std::strcmp(aps_[j].ssid, clean) == 0) {
          if (rssi > aps_[j].rssi) {
            aps_[j].rssi = rssi;
            aps_[j].channel = ch;
            aps_[j].encrypted = enc;
          }
          updated = true;
          break;
        }
      }
      if (!updated && apCount_ < kMaxScanAps) {
        auto& e = aps_[apCount_++];
        std::strcpy(e.ssid, clean);
        e.rssi = rssi;
        e.channel = ch;
        e.encrypted = enc;
        e.saved = (core::conn::findSavedPassword(config_, clean) != nullptr);
      }
    }

    // Sort strongest RSSI first
    std::sort(aps_, aps_ + apCount_,
              [](const WifiApEntry& a, const WifiApEntry& b) { return a.rssi > b.rssi; });
    for (size_t i = 0; i < apCount_ && i < 8U; ++i) {
      Serial.printf("[WIFI SCAN] #%u %s ch=%u rssi=%d saved=%d\n", static_cast<unsigned>(i),
                    aps_[i].ssid, static_cast<unsigned>(aps_[i].channel),
                    static_cast<int>(aps_[i].rssi), aps_[i].saved ? 1 : 0);
    }
  }
  WiFi.scanDelete();
  scanning_ = false;
  if (state_ == WifiState::Scanning) {
    state_ = WifiState::Idle;
    char msg[40];
    snprintf(msg, sizeof(msg), "Found %u network%s", static_cast<unsigned>(apCount_),
             apCount_ == 1 ? "" : "s");
    setStatus(msg);
  }
  ++revision_;

  if (autoConnectAfterScan_ && state_ == WifiState::Idle) {
    autoConnectAfterScan_ = false;
    bool matched = false;
    for (size_t i = 0; i < apCount_; ++i) {
      const char* pass = core::conn::findSavedPassword(config_, aps_[i].ssid);
      if (pass != nullptr) {
        connect(aps_[i].ssid, pass);
        matched = true;
        break;
      }
    }
    // Fallback to most-recent saved network (handles hidden SSIDs & brief beacon misses)
    if (!matched && config_.savedCount > 0 && config_.saved[0].ssid[0] != '\0') {
      connect(config_.saved[0].ssid, config_.saved[0].password);
    }
  }
}

void WifiService::tick(uint32_t nowMs) {
  if (!initialized_ || !enabled_) return;
  if ((nowMs - lastPollMs_) < 250U) return;
  lastPollMs_ = nowMs;

  if (scanning_) {
    const int16_t sc = WiFi.scanComplete();
    if (sc >= 0) {
      ingestScanResults(sc);
    } else if (sc == WIFI_SCAN_FAILED) {
      scanning_ = false;
      if (state_ == WifiState::Scanning) {
        state_ = WifiState::Idle;
        setStatus("Scan failed");
      }
      ++revision_;
    }
  }

  const wl_status_t st = WiFi.status();
  if (st == WL_CONNECTED) {
    if (state_ != WifiState::Connected) {
      state_ = WifiState::Connected;
      pendingConnect_ = false;
      const String ssid = WiFi.SSID();
      snprintf(connectedSsid_, sizeof(connectedSsid_), "%s",
               ssid.length() > 0 ? ssid.c_str() : pendingSsid_);
      const IPAddress ip = WiFi.localIP();
      snprintf(ipStr_, sizeof(ipStr_), "%u.%u.%u.%u", ip[0], ip[1], ip[2], ip[3]);
      rssiDbm_ = static_cast<int8_t>(WiFi.RSSI());

      if (pendingSsid_[0] != '\0' && std::strcmp(connectedSsid_, pendingSsid_) == 0) {
        core::conn::upsertSavedNetwork(config_, pendingSsid_, pendingPass_);
        config_.autoConnect = true;
        saveConfigToNvs();
        refreshSavedFlags();
      }
      setStatus("Connected");
      esp_wifi_set_ps(WIFI_PS_NONE);
      powerSaveActive_ = false;
      if (!ntpRequested_) {
        syncNtpNow();
      }
      ++revision_;
    } else {
      const int8_t curRssi = static_cast<int8_t>(WiFi.RSSI());
      if (std::abs(static_cast<int>(curRssi) - static_cast<int>(rssiDbm_)) >= 4) {
        rssiDbm_ = curRssi;
        ++revision_;
      }
    }

    if (!ntpSynced_) {
      const time_t epoch = std::time(nullptr);
      if (epoch >= kValidEpochFloor) {
        ntpSynced_ = true;
        ++revision_;
      }
    }
  } else if (pendingConnect_) {
    const uint32_t elapsed = nowMs - connectStartMs_;
    if (st == WL_NO_SSID_AVAIL && elapsed >= 6000U) {
      pendingConnect_ = false;
      state_ = WifiState::Failed;
      setStatus("Network not found · retrying...");
      nextReconnectMs_ = nowMs + 12000U;
      ++revision_;
    } else if (st == WL_CONNECT_FAILED && elapsed >= 10000U) {
      pendingConnect_ = false;
      state_ = WifiState::Failed;
      setStatus("Auth/handshake failed · retrying...");
      nextReconnectMs_ = nowMs + 12000U;
      ++revision_;
    } else if (elapsed >= kConnectTimeoutMs) {
      pendingConnect_ = false;
      WiFi.disconnect(false, false);
      state_ = WifiState::Failed;
      setStatus("Connection timed out · retrying...");
      nextReconnectMs_ = nowMs + 12000U;
      ++revision_;
    }
  } else if (state_ == WifiState::Connected) {
    // Lost connection — schedule automatic reconnect so mDNS & Web Console recover cleanly
    state_ = WifiState::Idle;
    connectedSsid_[0] = '\0';
    std::strcpy(ipStr_, "0.0.0.0");
    rssiDbm_ = -100;
    setStatus("Link dropped · retrying...");
    nextReconnectMs_ = nowMs + 5000U;
    ++revision_;
  } else if (config_.autoConnect && !userDisconnected_ && !scanning_ && config_.savedCount > 0 &&
             !(softApActive_ && softApClients() > 0) && nextReconnectMs_ != 0 &&
             static_cast<int32_t>(nowMs - nextReconnectMs_) >= 0) {
    nextReconnectMs_ = 0;
    connect(config_.saved[0].ssid, config_.saved[0].password);
  }
}

bool WifiService::getUtcTime(uint8_t& hour, uint8_t& min, uint8_t& sec) const {
  const time_t epoch = std::time(nullptr);
  if (epoch < kValidEpochFloor) return false;
  struct tm utcTm{};
  gmtime_r(&epoch, &utcTm);
  hour = static_cast<uint8_t>(utcTm.tm_hour);
  min = static_cast<uint8_t>(utcTm.tm_min);
  sec = static_cast<uint8_t>(utcTm.tm_sec);
  return true;
}

bool WifiService::formatLocalClock(int16_t tzOffsetMinutes, char out[8]) const {
  uint8_t h = 0;
  uint8_t m = 0;
  uint8_t s = 0;
  if (!getUtcTime(h, m, s)) return false;
  int32_t mins = static_cast<int32_t>(h) * 60 + static_cast<int32_t>(m) +
                 static_cast<int32_t>(tzOffsetMinutes);
  mins %= 1440;
  if (mins < 0) mins += 1440;
  snprintf(out, 8, "%02ld:%02ld", static_cast<long>(mins / 60), static_cast<long>(mins % 60));
  return true;
}

}  // namespace lily::conn
