#include <Arduino.h>
#include <Preferences.h>
#include <cstdio>
#include <cstring>
#include <esp_heap_caps.h>
#include <esp_ota_ops.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include "lily/bsp/bsp.hpp"
#include "lily/bsp/pins.hpp"
#include "lily/conn/agent_service.hpp"
#include "lily/conn/ble_service.hpp"
#include "lily/conn/companion_bridge.hpp"
#include "lily/conn/mqtt_service.hpp"
#include "lily/conn/web_console_server.hpp"
#include "lily/conn/wifi_service.hpp"
#include "lily/core/input_processors.hpp"
#include "lily/core/version.hpp"
#if defined(LILYOS_HAS_GPS)
#include "lily/gps/gps_service.hpp"
#endif
#include "lily/mesh/mesh_service.hpp"
#include "lily/mesh/secure_note_service.hpp"
#include "lily/radio/radio_service.hpp"

SET_LOOP_TASK_STACK_SIZE(12 * 1024);

namespace {

template <typename T>
T* allocService() {
  void* mem = heap_caps_malloc(sizeof(T), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (mem == nullptr) {
    mem = heap_caps_malloc(sizeof(T), MALLOC_CAP_8BIT);
  }
  if (mem == nullptr) {
    return nullptr;
  }
  return new (mem) T();
}

lily::bsp::Bsp gBsp;
lily::bsp::BspDiagReport gDiag{};
lily::radio::RadioService gRadio;
lily::mesh::MeshService* gMesh = nullptr;
lily::mesh::SecureNoteService* gSecNotes = nullptr;
#if defined(LILYOS_HAS_GPS)
lily::gps::GpsService* gGps = nullptr;
#endif
lily::conn::WifiService* gWifi = nullptr;
lily::conn::BleService* gBle = nullptr;
lily::conn::CompanionBridge* gCompanion = nullptr;
lily::conn::MqttService* gMqtt = nullptr;
lily::conn::AgentService* gAgent = nullptr;
lily::conn::WebConsoleServer* gWebConsole = nullptr;

// OLED UI & PRG button state
constexpr uint8_t kOledPageCount = 4;
uint8_t gOledPage = 0;
uint32_t gLastOledDrawMs = 0;
bool gOledDirty = true;
lily::core::BacklightTimer gDisplayTimer{};
uint16_t gLastDisplayTimeoutSec = 30;
uint32_t gSleepChangedAtMs = 0;

// PRG button (GPIO 0, active LOW) debounce, short/double/triple/long press
bool gBtnPrev = false;
uint32_t gBtnDownMs = 0;
bool gBtnLongFired = false;
uint8_t gBtnClickCount = 0;
uint32_t gBtnLastReleaseMs = 0;
bool gPreferBleMode = false;
bool gBootHotspotOnce = false;

void formatHeltecApSsid(char* out, size_t cap) {
  const char* nm = gBsp.settings().nodeName;
  if (nm != nullptr && nm[0] != '\0') {
    snprintf(out, cap, "OffGrid-%.18s", nm);
  } else {
    snprintf(out, cap, "OffGrid-Heltec");
  }
}

#if defined(LILYOS_COMPACT_RAM)
void saveHotspotOncePref(bool wantAp) {
  Preferences prefs;
  if (prefs.begin("lilyos", false)) {
    prefs.putBool("heltec_ap", wantAp);
    prefs.end();
  }
}
#endif

bool consumeHotspotOncePref() {
  Preferences prefs;
  bool val = false;
  if (prefs.begin("lilyos", false)) {
    val = prefs.getBool("heltec_ap", false);
    if (val) {
      prefs.putBool("heltec_ap", false);
    }
    prefs.end();
  }
  return val;
}

void saveBlePref(bool preferBle) {
  gPreferBleMode = preferBle;
  Preferences prefs;
  if (prefs.begin("lilyos", false)) {
    prefs.putBool("heltec_ble", preferBle);
    prefs.end();
  }
}

bool loadBlePref() {
  Preferences prefs;
  bool val = false;
  if (prefs.begin("lilyos", true)) {
    val = prefs.getBool("heltec_ble", false);
    prefs.end();
  }
  return val;
}

void syncBleProfileToRadio() {
  if (gBle == nullptr) return;
  lily::conn::BleProfile want = lily::conn::BleProfile::Meshtastic;
  if (gRadio.config().profile == lily::core::RadioProfile::MeshCore) {
    want = lily::conn::BleProfile::MeshCore;
  } else if (gRadio.config().profile == lily::core::RadioProfile::Reticulum) {
    want = lily::conn::BleProfile::RNode;
  }
  if (gBle->profile() != want) {
    gBle->setProfile(want);
  }
}

#if defined(LILYOS_COMPACT_RAM)
void shutdownWifiForBle() {
  if (gWebConsole != nullptr) {
    // Tick once after turning Wi-Fi off so WebServer/mDNS close sockets cleanly
  }
  if (gWifi != nullptr) {
    if (gWifi->isSoftApActive()) gWifi->setSoftApEnabled(false);
    if (gWifi->isEnabled()) gWifi->setEnabled(false);
  }
  if (gWebConsole != nullptr) gWebConsole->tick(millis());
  if (gCompanion != nullptr) gCompanion->tick(millis());
  delay(60);
}
#endif

void drawBootSplash(const char* stageText);

void switchToBleMode(bool persist) {
  if (gBle == nullptr) return;
#if defined(LILYOS_COMPACT_RAM)
  // Zero-PSRAM Heltec V3: Wi-Fi and BLE are mutually exclusive to protect internal DRAM.
  if (persist) {
    saveBlePref(true);
    drawBootSplash("Switching to BLE..");
    Serial.println("[BLE] Saved BLE mode -> clean reboot for full DRAM & radio");
    Serial.flush();
    delay(120);
    ESP.restart();
  }
  shutdownWifiForBle();
#else
  // PSRAM-equipped Heltec V4: Wi-Fi and BLE run simultaneously without stopping Wi-Fi!
  if (persist) {
    saveBlePref(true);
  }
#endif
  syncBleProfileToRadio();
  const auto err = gBle->setEnabled(true);
  Serial.printf("[BLE] Mode ON -> %s (%s, name=%s, freeDRAM=%lu KB)\n",
                lily::core::errorToString(err), gBle->statusText(), gBle->advertisedName(),
                static_cast<unsigned long>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024UL));
  gOledDirty = true;
}

void switchToWifiMode(bool persist) {
#if defined(LILYOS_COMPACT_RAM)
  if (persist) {
    saveBlePref(false);
    drawBootSplash("Switching to Wi-Fi");
    Serial.println("[WIFI] Saved Wi-Fi mode -> clean reboot for full DRAM & radio");
    Serial.flush();
    delay(120);
    ESP.restart();
  }
  if (gBle != nullptr && gBle->isEnabled()) {
    gBle->setEnabled(false);
    delay(60);
  }
#else
  if (persist) {
    saveBlePref(false);
    if (gBle != nullptr && gBle->isEnabled()) {
      gBle->setEnabled(false);
    }
  }
#endif
  if (gWifi != nullptr) {
    if (gWifi->config().savedCount > 0 && gWifi->config().saved[0].ssid[0] != '\0') {
      if (!gWifi->config().autoConnect) {
        gWifi->setAutoConnect(true);
      }
      gWifi->setEnabled(true, false);
      gWifi->connect(gWifi->config().saved[0].ssid, gWifi->config().saved[0].password);
      Serial.printf("[WIFI] Mode ON -> connecting to saved '%s' (freeDRAM=%lu KB)\n",
                    gWifi->config().saved[0].ssid,
                    static_cast<unsigned long>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024UL));
    } else {
      char apSsid[32]{};
      formatHeltecApSsid(apSsid, sizeof(apSsid));
      gWifi->setSoftApEnabled(true, apSsid);
      Serial.printf("[WIFI] Mode ON -> SoftAP '%s' fallback (no saved Wi-Fi, freeDRAM=%lu KB)\n",
                    apSsid,
                    static_cast<unsigned long>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024UL));
    }
  }
  gOledDirty = true;
}

void switchToHotspotMode() {
#if defined(LILYOS_COMPACT_RAM)
  if (gBle != nullptr && gBle->isEnabled()) {
    saveHotspotOncePref(true);
    drawBootSplash("Starting AP...");
    Serial.println("[AP] Requested field Hotspot AP from BLE -> clean reboot");
    Serial.flush();
    delay(120);
    ESP.restart();
  }
#endif
  if (gWifi != nullptr) {
    char apSsid[32]{};
    formatHeltecApSsid(apSsid, sizeof(apSsid));
    gWifi->setSoftApEnabled(true, apSsid);
    Serial.printf("[AP] Field Hotspot ON -> '%s' http://%s (freeDRAM=%lu KB)\n", apSsid,
                  gWifi->softApIp(),
                  static_cast<unsigned long>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024UL));
    gOledPage = 2;
    gOledDirty = true;
  }
}

void switchRadioProfile(lily::core::RadioProfile target) {
  const auto prev = gRadio.config().profile;
  if (prev == target) {
    char msg[24];
    snprintf(msg, sizeof(msg), "Already %.13s", lily::core::profileName(target));
    drawBootSplash(msg);
    delay(450);
    gOledPage = 0;
    gOledDirty = true;
    return;
  }
  if (gCompanion != nullptr && target != lily::core::RadioProfile::Reticulum) {
    gCompanion->resetRNodeSession();
  }
  char label[24];
  snprintf(label, sizeof(label), "Radio -> %.12s", lily::core::profileName(target));
  drawBootSplash(label);
  gRadio.switchProfile(target);
  if (gMesh != nullptr) {
    gMesh->syncDefaultMeshtasticChannel();
  }
  syncBleProfileToRadio();
  Serial.printf("[RADIO] Switched profile -> %s (%lu.%03lu MHz SF%u)\n",
                lily::core::profileName(gRadio.config().profile),
                static_cast<unsigned long>(gRadio.config().freqKhz / 1000U),
                static_cast<unsigned long>(gRadio.config().freqKhz % 1000U),
                static_cast<unsigned>(gRadio.config().sf));
  if (gBle != nullptr && gBle->isEnabled()) {
    // Clean reboot refreshes BLE GATT UUID & advertised name cleanly for iOS/Android
    Serial.println("[BLE] Rebooting to advertise updated radio BLE profile...");
    Serial.flush();
    delay(250);
    ESP.restart();
  }
  delay(600);
  gOledPage = 0;
  gOledDirty = true;
}

void toggleRadioProfile() {
  const auto next = (gRadio.config().profile == lily::core::RadioProfile::MeshCore)
                        ? lily::core::RadioProfile::Meshtastic
                        : lily::core::RadioProfile::MeshCore;
  switchRadioProfile(next);
}

// Subtle RX/TX LED blink on GPIO 35
uint32_t gLedOffAtMs = 0;

// Last received message preview for OLED Page 1
char gLastMsgFrom[22] = "";
char gLastMsgBody[68] = "";
float gLastMsgRssi = -120.0f;
float gLastMsgSnr = 0.0f;
bool gHasLastMsg = false;

// OTA auto-validation + periodic battery sync
bool gOtaPendingVerify = false;
bool gOtaConfirmed = false;
uint32_t gBootMs = 0;
uint32_t gLastBatMs = 0;
char gSerialLine[128]{};
size_t gSerialPos = 0;

void pulseLed(uint32_t ms) {
  if (lily::bsp::pins::kUserLed < 0) return;
  digitalWrite(lily::bsp::pins::kUserLed, HIGH);
  gLedOffAtMs = millis() + ms;
}

void sleepOled(uint32_t nowMs) {
  if (gBsp.display().isSleeping()) return;
  gSleepChangedAtMs = nowMs;
  gBsp.display().setSleep(true);
  Serial.println("[OLED] Sleep ON (LoRa & Wi-Fi running)");
}

void wakeOled(uint32_t nowMs) {
  gDisplayTimer.onActivity(nowMs);
  if (!gBsp.display().isSleeping()) return;
  gSleepChangedAtMs = nowMs;
  gBsp.display().setSleep(false);
  gOledDirty = true;
  Serial.println("[OLED] Awake");
}

void drawBootSplash(const char* stageText) {
  auto& d = gBsp.display();
  if (!d.isInitialized()) return;
  d.clear();
  d.fillRect(0, 0, 128, 13, true);
  d.drawText(6, 3, "OFF GRID OS", false, 1);
  char verBuf[16];
  snprintf(verBuf, sizeof(verBuf), "v%s", lily::core::kOsVersion);
  d.drawText(86, 3, verBuf, false, 1);
#if defined(LILYOS_TARGET_HELTEC_V4)
  d.drawText(8, 22, "Heltec LoRa32 V4", true, 1);
#else
  d.drawText(8, 22, "Heltec LoRa32 V3", true, 1);
#endif
  d.drawText(8, 34, "Devsec AI", true, 1);
  d.drawHLine(0, 47, 128, true);
  d.drawText(4, 52, stageText != nullptr ? stageText : "Starting...", true, 1);
  d.flush();
}

void drawOledPage() {
  auto& d = gBsp.display();
  if (!d.isInitialized() || d.isSleeping()) return;

  d.clear();
  const auto& st = gBsp.settings();
  const auto& rc = gRadio.config();
  const auto& rm = gRadio.metrics();
  const auto bat = gBsp.power().readBattery();

  // Top inverted header bar (11px tall)
  d.fillRect(0, 0, 128, 11, true);
  char hdrLeft[16];
  char hdrRight[12];
  if (gOledPage == 0) {
    const bool repOn = (gMesh != nullptr && gMesh->repeaterConfig().enabled);
    const bool aiOn = (gAgent != nullptr && gAgent->config().enabled);
    snprintf(hdrLeft, sizeof(hdrLeft), "%.11s", st.nodeName[0] ? st.nodeName : "OffGrid");
    if (aiOn) {
      snprintf(hdrRight, sizeof(hdrRight), "%s %u%%", repOn ? "AI+R" : "AI",
               static_cast<unsigned>(bat.percent));
    } else {
      const char* tag = "RL";
      if (repOn) tag = "RPT";
      else if (rc.profile == lily::core::RadioProfile::MeshCore) tag = "MC";
      else if (rc.profile == lily::core::RadioProfile::Meshtastic) tag = "MT";
      else if (rc.profile == lily::core::RadioProfile::Reticulum) tag = "RNS";
      snprintf(hdrRight, sizeof(hdrRight), "%s %u%%", tag, static_cast<unsigned>(bat.percent));
    }
  } else if (gOledPage == 1) {
    snprintf(hdrLeft, sizeof(hdrLeft), "LAST MSG");
    snprintf(hdrRight, sizeof(hdrRight), "U:%u 2/4",
             static_cast<unsigned>(gMesh ? gMesh->totalUnreadCount() : 0));
  } else if (gOledPage == 2) {
    snprintf(hdrLeft, sizeof(hdrLeft), "NETWORK");
    snprintf(hdrRight, sizeof(hdrRight), "3/4");
  } else {
    snprintf(hdrLeft, sizeof(hdrLeft), "SYSTEM");
    snprintf(hdrRight, sizeof(hdrRight), "4/4");
  }
  d.drawText(2, 2, hdrLeft, false, 1);
  const int16_t rx = static_cast<int16_t>(126 - static_cast<int16_t>(std::strlen(hdrRight) * 6));
  d.drawText(rx > 68 ? rx : 68, 2, hdrRight, false, 1);

  char line[28];
  if (gOledPage == 0) {
    // Page 0: Overview (Radio + RX/TX + IP + Mesh counts)
    snprintf(line, sizeof(line), "%lu.%03luMHz SF%u",
             static_cast<unsigned long>(rc.freqKhz / 1000U),
             static_cast<unsigned long>(rc.freqKhz % 1000U),
             static_cast<unsigned>(rc.sf));
    d.drawText(2, 15, line, true, 1);

    snprintf(line, sizeof(line), "RX:%lu TX:%lu %.0fdB",
             static_cast<unsigned long>(rm.rxCount), static_cast<unsigned long>(rm.txCount),
             static_cast<double>(rm.rxCount > 0 ? rm.lastRssiDbm : rm.instantRssiDbm));
    d.drawText(2, 27, line, true, 1);

    if (gBle != nullptr && gBle->isEnabled()) {
      snprintf(line, sizeof(line), "BLE:%.17s",
               gBle->isClientConnected() ? "Connected" : gBle->advertisedName());
    } else if (gWifi != nullptr && gWifi->isConnected()) {
      snprintf(line, sizeof(line), "IP:%s", gWifi->ipAddress());
    } else if (gWifi != nullptr && gWifi->isSoftApActive()) {
      snprintf(line, sizeof(line), "AP:%s", gWifi->softApIp());
    } else {
      snprintf(line, sizeof(line), "WiFi: %.15s", gWifi ? gWifi->statusText() : "Off");
    }
    d.drawText(2, 39, line, true, 1);

    const bool repOn = (gMesh != nullptr && gMesh->repeaterConfig().enabled);
    if (repOn) {
      const auto& rs = gMesh->repeaterStats();
      snprintf(line, sizeof(line), "RPT:%lu D:%lu %u%%",
               static_cast<unsigned long>(rs.relayedFlood + rs.relayedDirect),
               static_cast<unsigned long>(rs.droppedDup), static_cast<unsigned>(rs.dutyPct));
    } else {
      const bool aiOn = (gAgent != nullptr && gAgent->config().enabled);
      snprintf(line, sizeof(line), "P:%u M:%u U:%u%s",
               static_cast<unsigned>(gMesh ? gMesh->peerCount() : 0),
               static_cast<unsigned>(gMesh ? gMesh->messageCount() : 0),
               static_cast<unsigned>(gMesh ? gMesh->totalUnreadCount() : 0),
               aiOn ? " AI" : "");
    }
    d.drawText(2, 52, line, true, 1);
  } else if (gOledPage == 1) {
    // Page 1: Last received message
    if (!gHasLastMsg) {
      d.drawText(2, 22, "No messages yet", true, 1);
      d.drawText(2, 36, "Open Web Console /chat", true, 1);
      d.drawText(2, 48, "to send & join rooms", true, 1);
    } else {
      snprintf(line, sizeof(line), "%.21s", gLastMsgFrom);
      d.drawText(2, 14, line, true, 1);
      d.drawHLine(0, 23, 128, true);

      // Wrap message across 3 rows (21 chars each)
      const size_t blen = std::strlen(gLastMsgBody);
      for (size_t row = 0; row < 3; ++row) {
        const size_t off = row * 21;
        if (off >= blen) break;
        char slice[22]{};
        std::strncpy(slice, gLastMsgBody + off, 21);
        d.drawText(2, static_cast<int16_t>(26 + row * 10), slice, true, 1);
      }
      snprintf(line, sizeof(line), "%.0fdBm SNR:%.1f", static_cast<double>(gLastMsgRssi),
               static_cast<double>(gLastMsgSnr));
      d.drawText(2, 56, line, true, 1);
    }
  } else if (gOledPage == 2) {
    // Page 2: Web Console / Bluetooth Network info
    const bool bleOn = (gBle != nullptr && gBle->isEnabled());
    const bool staOn = (gWifi != nullptr && gWifi->isConnected());
    const bool apOn = (gWifi != nullptr && gWifi->isSoftApActive());
    if (staOn) {
      snprintf(line, sizeof(line), "STA: %.16s", gWifi->connectedSsid());
      d.drawText(2, 15, line, true, 1);
      snprintf(line, sizeof(line), "http://%s", gWifi->ipAddress());
      d.drawText(2, 27, line, true, 1);
      if (bleOn) {
        snprintf(line, sizeof(line), "BLE: %.16s", gBle->advertisedName());
      } else {
        snprintf(line, sizeof(line), "RSSI:%ddBm PS:%s", static_cast<int>(gWifi->rssiDbm()),
                 gWifi->isPowerSaveActive() ? "ON" : "NO");
      }
      d.drawText(2, 39, line, true, 1);
      const bool mqConn = (gMqtt != nullptr && gMqtt->metrics().connected);
      snprintf(line, sizeof(line), "TCP:5000/4403 MQ:%s", mqConn ? "ON" : "OFF");
      d.drawText(2, 52, line, true, 1);
    } else if (bleOn) {
      snprintf(line, sizeof(line), "BLE: %.16s", gBle->advertisedName());
      d.drawText(2, 15, line, true, 1);
      if (apOn) {
        snprintf(line, sizeof(line), "AP: %s", gWifi->softApIp());
      } else {
        snprintf(line, sizeof(line), "State: %.14s", gBle->statusText());
      }
      d.drawText(2, 27, line, true, 1);
      snprintf(line, sizeof(line), "MAC:%.17s", gBle->localAddress());
      d.drawText(2, 39, line, true, 1);
      snprintf(line, sizeof(line), "2x:%s 3x:%s",
               apOn ? "BT-" : "WiFi",
               rc.profile == lily::core::RadioProfile::MeshCore ? "Meshtastic" : "MeshCore");
      d.drawText(2, 52, line, true, 1);
    } else if (apOn) {
      snprintf(line, sizeof(line), "AP: %.17s", gWifi->softApSsid());
      d.drawText(2, 15, line, true, 1);
      snprintf(line, sizeof(line), "http://%s", gWifi->softApIp());
      d.drawText(2, 27, line, true, 1);
      snprintf(line, sizeof(line), "Clients: %u", static_cast<unsigned>(gWifi->softApClients()));
      d.drawText(2, 39, line, true, 1);
      snprintf(line, sizeof(line), "2x:BLE  3x:%s",
               rc.profile == lily::core::RadioProfile::MeshCore ? "Meshtastic" : "MeshCore");
      d.drawText(2, 52, line, true, 1);
    } else if (gWifi != nullptr && gWifi->isEnabled()) {
      snprintf(line, sizeof(line), "Wi-Fi: %.14s", gWifi->statusText());
      d.drawText(2, 15, line, true, 1);
      if (gWifi->config().savedCount > 0) {
        snprintf(line, sizeof(line), "SSID: %.15s", gWifi->config().saved[0].ssid);
        d.drawText(2, 29, line, true, 1);
      }
      snprintf(line, sizeof(line), "2x:BLE  3x:%s",
               rc.profile == lily::core::RadioProfile::MeshCore ? "Meshtastic" : "MeshCore");
      d.drawText(2, 52, line, true, 1);
    } else {
      d.drawText(2, 18, "Wi-Fi & BLE Off", true, 1);
      d.drawText(2, 34, "2xPRG -> Toggle BLE", true, 1);
    }
  } else {
    // Page 3: System & Diagnostics
    snprintf(line, sizeof(line), "Off Grid OS v%s", lily::core::kOsVersion);
    d.drawText(2, 14, line, true, 1);

    snprintf(line, sizeof(line), "Bat:%.2fV %u%%%s",
             static_cast<double>(bat.millivolts) / 1000.0, static_cast<unsigned>(bat.percent),
             bat.chargingGuess ? "+" : "");
    d.drawText(2, 26, line, true, 1);

    const uint32_t freeKb =
        static_cast<uint32_t>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024UL);
    const esp_partition_t* rp = esp_ota_get_running_partition();
    snprintf(line, sizeof(line), "RAM:%luK %.4s", static_cast<unsigned long>(freeKb),
             rp ? rp->label : "app0");
    d.drawText(2, 38, line, true, 1);

    snprintf(line, sizeof(line), "2:%s 3:%s 4:AP",
             (gBle != nullptr && gBle->isEnabled()) ? "WF" : "BT",
             rc.profile == lily::core::RadioProfile::MeshCore ? "MT" : "MC");
    d.drawText(2, 52, line, true, 1);
  }

  d.flush();
  gLastOledDrawMs = millis();
  gOledDirty = false;
}

void printDiagReport() {
  const auto bat = gBsp.power().readBattery();
  const auto& rc = gRadio.config();
  const auto& rm = gRadio.metrics();
  const esp_partition_t* rp = esp_ota_get_running_partition();
  const uint32_t freeKb =
      static_cast<uint32_t>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024UL);
  const uint32_t stackB =
      static_cast<uint32_t>(uxTaskGetStackHighWaterMark(nullptr)) * sizeof(StackType_t);

  Serial.println("========================================");
  Serial.printf("%s (%s) Boot Telemetry\n", lily::core::kOsTitleVersion, lily::core::kBoardName);
  Serial.println("========================================");
  Serial.printf("Slot:     %s | Flash: %lu MB | PSRAM: %s (%lu KB)\n",
                rp ? rp->label : "app0",
                static_cast<unsigned long>(gDiag.flashBytes / (1024UL * 1024UL)),
                gDiag.psramOk ? "OK" : "NONE",
                static_cast<unsigned long>(gDiag.psramBytes / 1024UL));
  Serial.printf("Memory:   DRAM free=%lu KB | LoopStackMinFree=%lu B\n",
                static_cast<unsigned long>(freeKb), static_cast<unsigned long>(stackB));
  Serial.printf("OLED:     %s (128x64 SSD1306) | Sleeping=%d\n",
                gDiag.displayOk ? "OK" : "NOT FOUND", gBsp.display().isSleeping() ? 1 : 0);
  Serial.printf("Battery:  %.2f V (%u%%, charging=%d)\n",
                static_cast<double>(bat.millivolts) / 1000.0, static_cast<unsigned>(bat.percent),
                bat.chargingGuess ? 1 : 0);
  Serial.printf("Storage:  LittleFS=%s (%lu KB free)\n",
                gDiag.storage.littlefsMounted ? "OK" : "FAIL",
                static_cast<unsigned long>(
                    gDiag.storage.littlefsTotalBytes >= gDiag.storage.littlefsUsedBytes
                        ? (gDiag.storage.littlefsTotalBytes - gDiag.storage.littlefsUsedBytes) / 1024ULL
                        : 0ULL));
  Serial.printf("SX1262:   init=%s %s %lu.%03lu MHz SF%u BW%lu CR4/%u %ddBm (max %ddBm, FEM=%s) 0x8B5=%s(0x%02X)\n",
                rm.initialized ? "OK" : "FAIL", lily::core::profileName(rc.profile),
                static_cast<unsigned long>(rc.freqKhz / 1000U),
                static_cast<unsigned long>(rc.freqKhz % 1000U), static_cast<unsigned>(rc.sf),
                static_cast<unsigned long>(rc.bwHz / 1000U), static_cast<unsigned>(rc.crDenom),
                static_cast<int>(rc.txPowerDbm), static_cast<int>(gRadio.maxTxPowerDbm()),
                gRadio.femName(), rm.rxPatchApplied ? "OK" : "NO",
                static_cast<unsigned>(rm.reg08B5));
#if defined(LILYOS_HAS_GPS)
  if (gGps != nullptr) {
    const auto& gs = gGps->snapshot();
    Serial.printf("GPS:      detected=%s chip=%s baud=%lu fix=%s sats=%u/%u\n",
                  gGps->isDetected() ? "YES" : "NO", gGps->chipName(),
                  static_cast<unsigned long>(gGps->baudRate()), gs.hasFix ? "YES" : "NO",
                  static_cast<unsigned>(gs.satsUsed), static_cast<unsigned>(gs.satCount));
  }
#endif
  Serial.printf("Radio:    rx=%lu tx=%lu crcErr=%lu rssi=%.1f dBm\n",
                static_cast<unsigned long>(rm.rxCount), static_cast<unsigned long>(rm.txCount),
                static_cast<unsigned long>(rm.crcErrCount),
                static_cast<double>(rm.instantRssiDbm));
  if (gMesh != nullptr) {
    Serial.printf("Mesh:     id=!%08lx ch=%u peers=%u msgs=%u unread=%u\n",
                  static_cast<unsigned long>(gMesh->identity().meshtasticNodeId),
                  static_cast<unsigned>(gMesh->channelCount()),
                  static_cast<unsigned>(gMesh->peerCount()),
                  static_cast<unsigned>(gMesh->messageCount()),
                  static_cast<unsigned>(gMesh->totalUnreadCount()));
    const auto& rcRep = gMesh->repeaterConfig();
    const auto& rsRep = gMesh->repeaterStats();
    Serial.printf("Repeater: %s (flood=%lu direct=%lu dup=%lu duty=%u%% adv=%lu)\n",
                  rcRep.enabled ? "ON" : "OFF", static_cast<unsigned long>(rsRep.relayedFlood),
                  static_cast<unsigned long>(rsRep.relayedDirect),
                  static_cast<unsigned long>(rsRep.droppedDup),
                  static_cast<unsigned>(rsRep.dutyPct),
                  static_cast<unsigned long>(rsRep.advertsSent));
  }
  if (gWifi != nullptr) {
    Serial.printf("Wi-Fi:    %s (%s) IP=%s AP=%s(%s) saved=%u ac=%u PS=%d\n",
                  gWifi->isConnected() ? "CONN" : gWifi->statusText(), gWifi->connectedSsid(),
                  gWifi->ipAddress(), gWifi->isSoftApActive() ? "ON" : "OFF", gWifi->softApIp(),
                  static_cast<unsigned>(gWifi->config().savedCount),
                  gWifi->config().autoConnect ? 1U : 0U,
                  gWifi->isPowerSaveActive() ? 1 : 0);
  }
  if (gBle != nullptr) {
    Serial.printf("BLE:      %s name=%s mac=%s (%s)\n", gBle->isEnabled() ? "ON" : "OFF",
                  gBle->advertisedName(), gBle->localAddress(), gBle->statusText());
  }
  Serial.println("Serial cmds: d=diag, b=ble, wf=wifi, mc=meshcore, mt=meshtastic, rep=repeater, w <ssid> <pass>, ap=hotspot, p=ping, r=reboot");
  Serial.println("========================================");
}

#if defined(LILYOS_HAS_GPS)
lily::core::Error onGpsBroadcast(int32_t latE7,
                                 int32_t lonE7,
                                 int32_t altMeters,
                                 uint32_t epochSec,
                                 void*) {
  if (gMesh == nullptr) return lily::core::Error::NotInitialized;
  const auto err = gMesh->sendPosition(latE7, lonE7, altMeters, epochSec);
  Serial.printf("[GPS TX] latE7=%ld lonE7=%ld alt=%ldm -> %s\n", static_cast<long>(latE7),
                static_cast<long>(lonE7), static_cast<long>(altMeters),
                lily::core::errorToString(err));
  return err;
}
#endif

void onRadioRx(const lily::radio::RadioPacket& pkt, void*) {
  pulseLed(35);
  if (gCompanion != nullptr) {
    gCompanion->onRawRadioPacket(pkt);
  }
  if (gRadio.config().profile == lily::core::RadioProfile::Reticulum &&
      gCompanion != nullptr && gCompanion->rnodeOnline()) {
    gOledDirty = true;
    return;
  }
  if (gMesh != nullptr) {
    gMesh->handleRxPacket(pkt);
  }
  if (gSecNotes != nullptr &&
      gRadio.config().profile == lily::core::RadioProfile::RawLoRa && !pkt.crcError) {
    gSecNotes->handleWireFrame(lily::mesh::SecureTransport::RawLoRa, 0, pkt.data, pkt.len,
                               pkt.rssiDbm, pkt.snrDb, 0);
  }
  gOledDirty = true;
}

void onRadioTx(uint32_t airtimeMs, bool ok, void*) {
  pulseLed(50);
  if (gCompanion != nullptr) {
    gCompanion->onRadioTxDone(airtimeMs, ok);
  }
  if (gMesh != nullptr) {
    gMesh->handleTxDone(airtimeMs, ok);
  }
  if (gSecNotes != nullptr) {
    gSecNotes->handleTxDone(airtimeMs, ok);
  }
  gOledDirty = true;
}

void onIncomingMeshMessage(const lily::core::MeshMessage& msg, void*) {
  if (msg.outgoing) return;
  snprintf(gLastMsgFrom, sizeof(gLastMsgFrom), "%.21s",
           msg.senderName[0] ? msg.senderName : "Mesh Peer");
  snprintf(gLastMsgBody, sizeof(gLastMsgBody), "%.67s", msg.text);
  gLastMsgRssi = msg.rssiDbm;
  gLastMsgSnr = msg.snrDb;
  gHasLastMsg = true;
  gOledDirty = true;

  if (gCompanion != nullptr) {
    gCompanion->onIncomingMeshMessage(msg);
  }
  if (gAgent != nullptr && !msg.viaMqtt) {
    gAgent->onIncomingMessage(msg);
  }
}

void onMeshRawData(lily::core::MeshProtocol proto,
                   uint32_t fromNode,
                   const uint8_t* data,
                   size_t len,
                   float rssiDbm,
                   float snrDb,
                   uint8_t hops,
                   void*) {
  if (gSecNotes == nullptr) return;
  const auto tr = (proto == lily::core::MeshProtocol::Meshtastic)
                      ? lily::mesh::SecureTransport::Meshtastic
                      : lily::mesh::SecureTransport::MeshCore;
  gSecNotes->handleWireFrame(tr, fromNode, data, len, rssiDbm, snrDb, hops);
}

void onMeshRoutingAck(uint32_t reqId, uint32_t errReason, uint32_t fromNode, void*) {
  if (gCompanion != nullptr) {
    gCompanion->onMeshtasticRoutingAck(reqId, errReason, fromNode);
  }
}

void onMeshPeerUpdated(const lily::core::MeshPeer& peer, void*) {
  if (gCompanion != nullptr) {
    gCompanion->onMeshtasticPeerUpdated(peer);
  }
}

void onMeshMqttUplink(const char* channelId,
                      const uint8_t* wirePacket,
                      size_t wireLen,
                      bool isOwnPacket,
                      void*) {
  if (gMqtt != nullptr) {
    gMqtt->publishMeshtasticWire(channelId, wirePacket, wireLen, isOwnPacket);
  }
}

void handleSerialLine(const char* line) {
  if (line == nullptr || line[0] == '\0') return;
  if (std::strcmp(line, "d") == 0) {
    printDiagReport();
  } else if (std::strcmp(line, "p") == 0) {
    const auto err = gRadio.sendTestPing(gBsp.settings().nodeName);
    Serial.printf("[RADIO] Ping -> %s\n", lily::core::errorToString(err));
  } else if (std::strcmp(line, "b") == 0) {
    switchToBleMode(true);
  } else if (std::strcmp(line, "wf") == 0) {
    switchToWifiMode(true);
  } else if (std::strcmp(line, "mc") == 0) {
    switchRadioProfile(lily::core::RadioProfile::MeshCore);
  } else if (std::strcmp(line, "mt") == 0) {
    switchRadioProfile(lily::core::RadioProfile::Meshtastic);
  } else if (std::strcmp(line, "rns") == 0) {
    switchRadioProfile(lily::core::RadioProfile::Reticulum);
  } else if (std::strcmp(line, "rep") == 0 && gMesh != nullptr) {
    auto cfg = gMesh->repeaterConfig();
    cfg.enabled = !cfg.enabled;
    gMesh->setRepeaterConfig(cfg, true);
    Serial.printf("[REPEATER] Toggled -> %s\n", cfg.enabled ? "ON" : "OFF");
    gOledDirty = true;
  } else if (std::strcmp(line, "ap") == 0 && gWifi != nullptr) {
    if (gBle != nullptr && gBle->isEnabled()) gBle->setEnabled(false);
    saveBlePref(false);
    const bool next = !gWifi->isSoftApActive();
    gWifi->setSoftApEnabled(next);
    gOledDirty = true;
  } else if (std::strcmp(line, "r") == 0) {
    Serial.println("[SYS] Rebooting...");
    delay(100);
    ESP.restart();
  } else if (std::strncmp(line, "w ", 2) == 0 && gWifi != nullptr) {
    saveBlePref(false);
    const char* args = line + 2;
    const char* sp = std::strchr(args, ' ');
    char ssid[33]{};
    char pass[65]{};
    if (sp != nullptr) {
      const size_t slen = static_cast<size_t>(sp - args);
      std::strncpy(ssid, args, slen < 32 ? slen : 32);
      snprintf(pass, sizeof(pass), "%.64s", sp + 1);
    } else {
      snprintf(ssid, sizeof(ssid), "%.32s", args);
    }
    if (ssid[0] != '\0') {
      if (gBle != nullptr && gBle->isEnabled()) gBle->setEnabled(false);
      gWifi->setEnabled(true, false);
      gWifi->connect(ssid, pass);
      Serial.printf("[WIFI] Connecting to '%s'...\n", ssid);
      gOledDirty = true;
    }
  }
}

void pollSerialCommands() {
  while (Serial.available() > 0) {
    const int ch = Serial.read();
    if (ch < 0) break;
    if (gCompanion != nullptr && gRadio.config().profile == lily::core::RadioProfile::Reticulum &&
        (gCompanion->rnodeSerialActive() || static_cast<uint8_t>(ch) == lily::core::rnode::kFend)) {
      gCompanion->feedRNodeSerialByte(static_cast<uint8_t>(ch));
      continue;
    }
    if (ch == '\r' || ch == '\n') {
      if (gSerialPos > 0) {
        gSerialLine[gSerialPos] = '\0';
        handleSerialLine(gSerialLine);
        gSerialPos = 0;
      }
    } else if (ch >= 0x20 && ch <= 0x7E && gSerialPos + 1 < sizeof(gSerialLine)) {
      gSerialLine[gSerialPos++] = static_cast<char>(ch);
    }
  }
}

void pollUserButton(uint32_t nowMs) {
  const bool down = (digitalRead(lily::bsp::pins::kUserBtn) == LOW);
  constexpr int32_t kSleepDebounceMs = 350;
  constexpr uint32_t kMultiClickWindowMs = 420U;
  const bool debounceOk =
      static_cast<int32_t>(nowMs - gSleepChangedAtMs) >= kSleepDebounceMs;

  if (down && !gBtnPrev) {
    gBtnDownMs = nowMs;
    gBtnLongFired = false;
  } else if (down && gBtnPrev && !gBtnLongFired) {
    if ((nowMs - gBtnDownMs) >= 800U && debounceOk) {
      gBtnLongFired = true;
      gBtnClickCount = 0;
      if (gBsp.display().isSleeping()) {
        wakeOled(nowMs);
      } else {
        sleepOled(nowMs);
      }
    }
  } else if (!down && gBtnPrev) {
    if (!gBtnLongFired && (nowMs - gBtnDownMs) >= 30U && debounceOk) {
      if (gBsp.display().isSleeping()) {
        gBtnClickCount = 0;
        wakeOled(nowMs);
      } else {
        ++gBtnClickCount;
        gBtnLastReleaseMs = nowMs;
        if (gBtnClickCount >= 4U) {
          // Quad press PRG: instant Field Hotspot AP (OffGrid-<Name> @ 192.168.4.1)
          gBtnClickCount = 0;
          gDisplayTimer.onActivity(nowMs);
          switchToHotspotMode();
        }
      }
    }
  }

  if (gBtnClickCount > 0U && !down && (nowMs - gBtnLastReleaseMs) > kMultiClickWindowMs) {
    const uint8_t clicks = gBtnClickCount;
    gBtnClickCount = 0;
    gDisplayTimer.onActivity(nowMs);
    if (clicks == 1U) {
      gOledPage = static_cast<uint8_t>((gOledPage + 1U) % kOledPageCount);
      gOledDirty = true;
    } else if (clicks == 2U) {
      // Double press PRG: toggle Bluetooth <-> Wi-Fi mode right on the Heltec
      if (gBle != nullptr && gBle->isEnabled()) {
        drawBootSplash("Switching to Wi-Fi");
        switchToWifiMode(true);
      } else {
        drawBootSplash("Switching to BLE..");
        switchToBleMode(true);
      }
      gOledPage = 2;
      gOledDirty = true;
    } else if (clicks == 3U) {
      // Triple press PRG: toggle MeshCore <-> Meshtastic radio (and BLE profile)
      toggleRadioProfile();
    }
  }
  gBtnPrev = down;
}

}  // namespace

void setup() {
  Serial.begin(115200);
  delay(200);

  if (lily::bsp::pins::kUserLed >= 0) {
    pinMode(lily::bsp::pins::kUserLed, OUTPUT);
    digitalWrite(lily::bsp::pins::kUserLed, LOW);
  }
  pinMode(lily::bsp::pins::kUserBtn, INPUT_PULLUP);

  // Check if booted into a newly OTA-flashed slot awaiting verification
  const esp_partition_t* runPart = esp_ota_get_running_partition();
  if (runPart != nullptr) {
    esp_ota_img_states_t st = ESP_OTA_IMG_UNDEFINED;
    if (esp_ota_get_state_partition(runPart, &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY) {
      gOtaPendingVerify = true;
      Serial.printf("[OTA] Running pending image in %s — validating...\n", runPart->label);
    }
  }

  gDiag = gBsp.init();
  // Default node name on brand-new Heltec V3
  if (std::strcmp(gBsp.settings().nodeName, "LilyOS-Node") == 0) {
    snprintf(gBsp.settings().nodeName, sizeof(gBsp.settings().nodeName), "Heltec-Node");
    gBsp.settingsStore().save(gBsp.settings());
  }

  drawBootSplash("Init SX1262 LoRa...");
  gRadio.setRxCallback(onRadioRx, nullptr);
  gRadio.setTxCallback(onRadioTx, nullptr);
  const auto rErr = gRadio.init(gBsp);
  Serial.printf("[RADIO] init=%s\n", lily::core::errorToString(rErr));

  drawBootSplash("Init Mesh & Notes...");
  gMesh = allocService<lily::mesh::MeshService>();
  if (gMesh != nullptr) {
    gMesh->setIncomingCallback(onIncomingMeshMessage, nullptr);
    gMesh->setRawDataCallback(onMeshRawData, nullptr);
    gMesh->setRoutingAckCallback(onMeshRoutingAck, nullptr);
    gMesh->setPeerUpdatedCallback(onMeshPeerUpdated, nullptr);
    gMesh->setMqttUplinkCallback(onMeshMqttUplink, nullptr);
    gMesh->init(gBsp, gRadio);
  }

  gSecNotes = allocService<lily::mesh::SecureNoteService>();
  if (gSecNotes != nullptr && gMesh != nullptr) {
    gSecNotes->init(gBsp, gRadio, *gMesh);
  }

#if defined(LILYOS_HAS_GPS)
  gGps = allocService<lily::gps::GpsService>();
  if (gGps != nullptr) {
    gGps->init(gBsp, gDiag.gps.baudRate, gDiag.gps.detected);
    gGps->setBroadcastCallback(onGpsBroadcast, nullptr);
    if (gMesh != nullptr) {
      gMesh->setPositionProvider(lily::gps::GpsService::provideMeshPosition, gGps);
    }
  }
#endif

  drawBootSplash("Init Wi-Fi & Web...");
  gWifi = allocService<lily::conn::WifiService>();
  gBle = allocService<lily::conn::BleService>();
  gCompanion = allocService<lily::conn::CompanionBridge>();
  gMqtt = allocService<lily::conn::MqttService>();
  gAgent = allocService<lily::conn::AgentService>();
  gWebConsole = allocService<lily::conn::WebConsoleServer>();

  gPreferBleMode = loadBlePref();
  if (gWifi != nullptr) {
    // Defer auto-start until setup finishes so BLE-boot mode never leaks Wi-Fi driver DRAM
    gWifi->init(gBsp, false);
  }
  if (gBle != nullptr) {
    gBle->init(gBsp, gMesh != nullptr ? gMesh->identity().meshtasticNodeId : 0U);
  }
  if (gCompanion != nullptr && gMesh != nullptr && gWifi != nullptr && gBle != nullptr) {
#if defined(LILYOS_HAS_GPS)
    gCompanion->init(gBsp, gRadio, *gMesh, gGps, *gWifi, *gBle);
#else
    gCompanion->init(gBsp, gRadio, *gMesh, nullptr, *gWifi, *gBle);
#endif
  }
  if (gMqtt != nullptr && gMesh != nullptr && gWifi != nullptr) {
    gMqtt->init(gBsp, *gMesh, *gWifi);
  }
  if (gAgent != nullptr && gMesh != nullptr && gWifi != nullptr) {
    gAgent->init(gBsp, gRadio, *gMesh, *gWifi);
  }
  if (gWebConsole != nullptr && gMesh != nullptr && gWifi != nullptr && gBle != nullptr &&
      gCompanion != nullptr) {
    lily::conn::WebConsoleHooks wh{};
    wh.secNotes = gSecNotes;
    wh.agent = gAgent;
    wh.mqtt = gMqtt;
    wh.onAgentStateUpdated = [](void*) { gOledDirty = true; };
    wh.onRadioProfileSwitched = [](uint8_t idx, void*) {
      const auto p = static_cast<lily::core::RadioProfile>(idx <= 3 ? idx : 0);
      if (gCompanion != nullptr && p != lily::core::RadioProfile::Reticulum) {
        gCompanion->resetRNodeSession();
      }
      gRadio.switchProfile(p);
      if (gMesh != nullptr) gMesh->syncDefaultMeshtasticChannel();
      syncBleProfileToRadio();
      gOledDirty = true;
    };
    wh.onRadioConfigUpdated = [](void*) {
      if (gMesh != nullptr) gMesh->syncDefaultMeshtasticChannel();
      gOledDirty = true;
    };
    wh.onDeviceSettingsUpdated = [](void*) { gOledDirty = true; };
    wh.onReplayBoot = [](void*) {
      drawBootSplash("Off Grid OS Ready");
      delay(800);
      gOledDirty = true;
    };
#if defined(LILYOS_COMPACT_RAM)
    wh.onWifiBeforeEnable = [](void*) {
      saveBlePref(false);
      if (gBle != nullptr && gBle->isEnabled()) gBle->setEnabled(false);
    };
    wh.onBleBeforeEnable = [](void*) {
      switchToBleMode(true);
    };
#endif
#if defined(LILYOS_HAS_GPS)
    gWebConsole->init(gBsp, gRadio, *gMesh, gGps, nullptr, *gWifi, *gBle, *gCompanion, wh);
#else
    gWebConsole->init(gBsp, gRadio, *gMesh, nullptr, nullptr, *gWifi, *gBle, *gCompanion, wh);
#endif
    // Avoid mDNS collision with T-Deck's default "offgrid.local" on first boot
    if (std::strcmp(gWebConsole->config().hostname, "offgrid") == 0) {
      auto wc = gWebConsole->config();
#if defined(LILYOS_TARGET_HELTEC_V4)
      snprintf(wc.hostname, sizeof(wc.hostname), "offgrid-heltec-v4");
#else
      snprintf(wc.hostname, sizeof(wc.hostname), "offgrid-heltec");
#endif
      gWebConsole->applyConfig(wc, true);
    }
  }

  // Restore user's preferred wireless mode (one-shot Field AP vs BLE vs saved Wi-Fi STA)
  gBootHotspotOnce = consumeHotspotOncePref();
  if (gBootHotspotOnce && gWifi != nullptr) {
    switchToHotspotMode();
  } else {
#if defined(LILYOS_COMPACT_RAM)
    if (gPreferBleMode && gBle != nullptr) {
      switchToBleMode(false);
    } else if (gWifi != nullptr) {
      switchToWifiMode(false);
    }
#else
    // Heltec V4 has 2 MB PSRAM: Wi-Fi runs cleanly AND BLE can stay enabled simultaneously!
    if (gWifi != nullptr) {
      switchToWifiMode(false);
    }
    if (gPreferBleMode && gBle != nullptr) {
      switchToBleMode(false);
    }
#endif
  }

  gBootMs = millis();
  gLastDisplayTimeoutSec = gBsp.settings().displayTimeoutSec;
  gDisplayTimer.setTimeoutSec(gLastDisplayTimeoutSec);
  gDisplayTimer.onActivity(gBootMs);
  gSleepChangedAtMs = gBootMs;

  printDiagReport();
  drawOledPage();
}

void loop() {
  const uint32_t now = millis();

  if (gOtaPendingVerify && !gOtaConfirmed && (now - gBootMs) >= 5000U) {
    gOtaConfirmed = true;
    const esp_err_t verr = esp_ota_mark_app_valid_cancel_rollback();
    Serial.printf("[OTA] Image verified & committed (err=%d)\n", static_cast<int>(verr));
  }

  if (gLedOffAtMs != 0 && static_cast<int32_t>(now - gLedOffAtMs) >= 0) {
    gLedOffAtMs = 0;
    if (lily::bsp::pins::kUserLed >= 0) {
      digitalWrite(lily::bsp::pins::kUserLed, LOW);
    }
  }

  pollSerialCommands();
  pollUserButton(now);

  gRadio.tick(now);
#if defined(LILYOS_HAS_GPS)
  if (gGps != nullptr) gGps->tick(now);
#endif
  if (gWifi != nullptr) gWifi->tick(now);
  if (gBle != nullptr) gBle->tick(now);
  if (gCompanion != nullptr) gCompanion->tick(now);
  if (gMqtt != nullptr) gMqtt->tick(now);
  if (gWebConsole != nullptr) gWebConsole->tick(now);
  if (gMesh != nullptr) gMesh->tick(now);
  if (gSecNotes != nullptr) gSecNotes->tick(now);
  if (gAgent != nullptr) gAgent->tick(now);

  // Sync display auto-sleep timeout dynamically
  const uint16_t cfgTimeout = gBsp.settings().displayTimeoutSec;
  if (cfgTimeout != gLastDisplayTimeoutSec) {
    gLastDisplayTimeoutSec = cfgTimeout;
    gDisplayTimer.setTimeoutSec(cfgTimeout);
    gDisplayTimer.onActivity(now);
  }
  if (!gBsp.display().isSleeping() && !gDisplayTimer.isActive(now)) {
    sleepOled(now);
  }

  // Once STA connects to home Wi-Fi, automatically retire the setup SoftAP to free ~30 KB DRAM.
  // If STA fails (e.g. away from home Wi-Fi), bring up OffGrid-Heltec setup AP as a fallback.
  if (gWifi != nullptr && !(gBle != nullptr && gBle->isEnabled())) {
    if (gWifi->isConnected() && gWifi->isSoftApActive() && gWifi->softApClients() == 0) {
      gWifi->setSoftApEnabled(false);
      gOledDirty = true;
    } else if (gWifi->state() == lily::conn::WifiState::Failed && !gWifi->isSoftApActive()) {
      char apSsid[32]{};
      formatHeltecApSsid(apSsid, sizeof(apSsid));
      gWifi->setSoftApEnabled(true, apSsid);
      gOledDirty = true;
    }
  }

  // Engage Wi-Fi modem sleep ONLY when truly idle: OLED asleep AND no active
  // Web Console / Wavefinch client (last 2 min), TCP companion, MQTT, OTA, or AI Agent.
  if (gWifi != nullptr) {
    const bool clientBusy =
        (gWebConsole != nullptr &&
         (gWebConsole->isOtaActive() || gWebConsole->hasRecentClient(now, 120000U))) ||
        (gCompanion != nullptr &&
         (gCompanion->mcTcpConnected() || gCompanion->mtTcpConnected() ||
          gCompanion->rnodeTcpConnected())) ||
        (gMqtt != nullptr && gMqtt->config().enabled) ||
        (gAgent != nullptr && gAgent->isBusy());
    const bool wantWifiPs =
        gWifi->isConnected() && !gWifi->isSoftApActive() && gBsp.display().isSleeping() && !clientBusy;
    gWifi->setPowerSave(wantWifiPs);
  }

  if ((now - gLastBatMs) >= 3000U) {
    gLastBatMs = now;
    gDiag.battery = gBsp.power().readBattery();
    gOledDirty = true;
  }

  if (!gBsp.display().isSleeping() && (gOledDirty || (now - gLastOledDrawMs) >= 1500U)) {
    drawOledPage();
  }

  delay(5);
}
