#include <Arduino.h>
#include <Preferences.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <esp_app_format.h>
#include <esp_heap_caps.h>
#include <esp_ota_ops.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <new>
#include "lily/audio/audio_screens.hpp"
#include "lily/audio/audio_service.hpp"
#include "lily/bsp/bsp.hpp"
#include "lily/bsp/usb_sd_transfer.hpp"
#include "lily/conn/agent_service.hpp"
#include "lily/conn/ble_service.hpp"
#include "lily/conn/companion_bridge.hpp"
#include "lily/conn/conn_screens.hpp"
#include "lily/conn/map_download_service.hpp"
#include "lily/conn/mqtt_service.hpp"
#include "lily/conn/web_console_server.hpp"
#include "lily/conn/wifi_service.hpp"
#include "lily/core/radio_regions.hpp"
#include "lily/core/version.hpp"
#include "lily/gps/gps_screens.hpp"
#include "lily/gps/gps_service.hpp"
#include "lily/lua/lua_app_manager.hpp"
#include "lily/lua/lua_runtime.hpp"
#include "lily/lua/lua_screens.hpp"
#include "lily/mesh/mesh_screens.hpp"
#include "lily/mesh/mesh_service.hpp"
#include "lily/mesh/secure_note_service.hpp"
#include "lily/radio/radio_screens.hpp"
#include "lily/radio/radio_service.hpp"
#include "lily/ui/boot_splash.hpp"
#include "lily/ui/home_screen.hpp"
#include "lily/ui/lvgl_bridge.hpp"
#include "lily/ui/screen.hpp"

// Defer ESP-IDF OTA rollback confirmation until Off Grid OS boots cleanly into loop()
// and runs stably for 8 seconds. If a bad OTA crashes during boot, the bootloader
// automatically rolls back to the previous working slot.
extern "C" bool verifyRollbackLater() { return true; }

// Deep LVGL 9.6 flex/scroll trees (e.g. RadioConfigScreen) + LovyanGFX DMA + newlib float snprintf
// need more than the default 8 KB Arduino loopTask stack.
SET_LOOP_TASK_STACK_SIZE(16 * 1024);

namespace {

lily::bsp::Bsp gBsp;
lily::bsp::BspDiagReport gDiag{};
lily::bsp::UsbSdTransfer gUsbTransfer;
lily::radio::RadioService gRadio;
lily::mesh::MeshService* gMesh = nullptr;
lily::mesh::SecureNoteService* gSecNotes = nullptr;
lily::gps::GpsService* gGps = nullptr;
lily::audio::AudioService* gAudio = nullptr;
lily::conn::WifiService* gWifi = nullptr;
lily::conn::BleService* gBle = nullptr;
lily::conn::CompanionBridge* gCompanion = nullptr;
lily::conn::MqttService* gMqtt = nullptr;
lily::conn::WebConsoleServer* gWebConsole = nullptr;
lily::conn::AgentService* gAgent = nullptr;
lily::conn::MapDownloadService* gMapDl = nullptr;
lily::lua::LuaAppManager* gLuaMgr = nullptr;
lily::lua::LuaRuntime* gLuaRt = nullptr;
lily::ui::LvglBridge gBridge;
lily::ui::ScreenManager gShell;
lily::ui::BootSplash gBootSplash;

uint32_t gBootMs = 0;
uint32_t gLastBatMs = 0;
uint32_t gLastGpsSyncMs = 0;
uint32_t gLastWifiRev = 0;
uint32_t gLastBleRev = 0;
bool gPrintedDelayedBanner = false;
bool gOtaBootConfirmed = false;
bool gOtaBootPendingVerify = false;
bool gHadGpsLockChime = false;
lily::core::RadioProfile gLastSyncedRadioProfile = lily::core::RadioProfile::Meshtastic;
lily::core::ScreenId gLastLoggedScreen = lily::core::ScreenId::Home;
uint32_t gLastLoggedStackMinBytes = 0xFFFFFFFFU;

const char* resetReasonName(esp_reset_reason_t r) {
  switch (r) {
    case ESP_RST_POWERON:
      return "POWERON";
    case ESP_RST_EXT:
      return "EXT";
    case ESP_RST_SW:
      return "SW";
    case ESP_RST_PANIC:
      return "PANIC";
    case ESP_RST_INT_WDT:
      return "INT_WDT";
    case ESP_RST_TASK_WDT:
      return "TASK_WDT";
    case ESP_RST_WDT:
      return "WDT";
    case ESP_RST_DEEPSLEEP:
      return "DEEPSLEEP";
    case ESP_RST_BROWNOUT:
      return "BROWNOUT";
    case ESP_RST_USB:
      return "USB";
    case ESP_RST_JTAG:
      return "JTAG";
    default:
      return "OTHER";
  }
}

template <typename T>
T* allocInPsram() {
  void* mem = heap_caps_malloc(sizeof(T), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (mem == nullptr) {
    return new T();
  }
  return new (mem) T();
}

void onMeshIncoming(const lily::core::MeshMessage& msg, void*) {
  if (gMesh != nullptr) {
    const uint16_t unread = gMesh->totalUnreadCount();
    gShell.state().unreadMessages = static_cast<uint8_t>(unread > 255U ? 255U : unread);
  }
  if (gAudio != nullptr && !msg.outgoing) {
    gAudio->playMessageAlert(msg.isChannel, false);
  }
  if (gCompanion != nullptr && !msg.outgoing) {
    gCompanion->onIncomingMeshMessage(msg);
  }
  if (gLuaRt != nullptr && gLuaRt->isRunning()) {
    gLuaRt->dispatchMeshMsg(msg);
  }
  const bool blockAgentForMqtt =
      msg.viaMqtt && msg.protocol != lily::core::MeshProtocol::Reticulum;
  if (gAgent != nullptr && !msg.outgoing && !blockAgentForMqtt) {
    gAgent->onIncomingMessage(msg);
  }
  char pill[24];
  const char* pillTag =
      (msg.viaMqtt && msg.protocol == lily::core::MeshProtocol::Reticulum)
          ? "RNS"
          : (msg.viaMqtt ? "MQTT" : "MSG");
  snprintf(pill, sizeof(pill), "%s · %.14s", pillTag, msg.senderName);
  gShell.setTransientLivePill(lily::ui::LivePillMode::Message, pill, 4500);
}

void onSecureNoteIncoming(const lily::mesh::SecureVaultEntry& entry, void*) {
  if (gAudio != nullptr && !entry.outgoing) {
    gAudio->playMessageAlert(false, false);
  }
  char pill[24];
  snprintf(pill, sizeof(pill), "NOTE · %s",
           entry.isSealedDrop() ? "Sealed drop" : "Encrypted");
  gShell.setTransientLivePill(lily::ui::LivePillMode::Message, pill, 5000);
  gShell.showToast(entry.isBurnAfterRead() ? "New Burn-After-Read note!" : "New Secure Note!",
                   lily::ui::ToastTone::Info, 2600);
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
  const auto tr = (proto == lily::core::MeshProtocol::MeshCore)
                      ? lily::mesh::SecureTransport::MeshCore
                      : lily::mesh::SecureTransport::Meshtastic;
  gSecNotes->handleWireFrame(tr, fromNode, data, len, rssiDbm, snrDb, hops);
}

void onMeshRoutingAck(uint32_t requestId, uint32_t errorReason, uint32_t fromNode, void*) {
  if (gCompanion != nullptr) {
    gCompanion->onMeshtasticRoutingAck(requestId, errorReason, fromNode);
  }
}

void onMeshPeerUpdated(const lily::core::MeshPeer& peer, void*) {
  if (gCompanion != nullptr) {
    gCompanion->onMeshtasticPeerUpdated(peer);
  }
}

void onRadioRx(const lily::radio::RadioPacket& pkt, void*) {
  char pill[24];
  const int rssiInt = static_cast<int>(std::lround(pkt.rssiDbm));
  if (pkt.crcError) {
    snprintf(pill, sizeof(pill), "RX · CRC err");
  } else if (rssiInt < 0) {
    snprintf(pill, sizeof(pill), "RX · −%d dBm", -rssiInt);
  } else {
    snprintf(pill, sizeof(pill), "RX · %d dBm", rssiInt);
  }
  gShell.state().signalBars =
      lily::radio::RadioService::rssiToSignalBars(pkt.rssiDbm, gRadio.metrics().enabled);
  gShell.setTransientLivePill(lily::ui::LivePillMode::Rx, pill, 4000);
  const bool rnodeSerial = (gCompanion != nullptr && gCompanion->rnodeSerialActive());
  if (!rnodeSerial) {
    Serial.printf("[RADIO RX] len=%u rssi=%.1f dBm snr=%.1f dB crcErr=%d\n", pkt.len,
                  static_cast<double>(pkt.rssiDbm), static_cast<double>(pkt.snrDb),
                  pkt.crcError ? 1 : 0);
  }
  if (gCompanion != nullptr) {
    gCompanion->onRawRadioPacket(pkt);
  }
  if (gRadio.config().profile == lily::core::RadioProfile::Reticulum &&
      gCompanion != nullptr && gCompanion->rnodeOnline()) {
    if (gLuaRt != nullptr && gLuaRt->isRunning()) {
      gLuaRt->dispatchRadioRx(pkt);
    }
    return;
  }
  if (gSecNotes != nullptr && !pkt.crcError &&
      lily::core::secnote::isSecureNoteWireFrame(pkt.data, pkt.len)) {
    gSecNotes->handleWireFrame(lily::mesh::SecureTransport::RawLoRa, 0U, pkt.data, pkt.len,
                               pkt.rssiDbm, pkt.snrDb, 0U);
  } else if (gMesh != nullptr) {
    gMesh->handleRxPacket(pkt);
  }
  if (gLuaRt != nullptr && gLuaRt->isRunning()) {
    gLuaRt->dispatchRadioRx(pkt);
  }
}

void onRadioTxDone(uint32_t airtimeMs, bool ok, void*) {
  char pill[24];
  if (ok) {
    snprintf(pill, sizeof(pill), "TX · %lu ms", static_cast<unsigned long>(airtimeMs));
    gShell.setTransientLivePill(lily::ui::LivePillMode::Tx, pill, 2800);
    gShell.showToast("LoRa packet sent", lily::ui::ToastTone::Success, 1600);
    if (gAudio != nullptr) {
      gAudio->playSystemSound(lily::core::audio::SystemSound::TxBlip, false);
    }
  } else {
    gShell.clearTransientLivePill();
    gShell.showToast("LoRa TX timeout", lily::ui::ToastTone::Alert, 2200);
  }
  const bool rnodeSerial = (gCompanion != nullptr && gCompanion->rnodeSerialActive());
  if (!rnodeSerial) {
    Serial.printf("[RADIO TX] ok=%d airtime=%lu ms totalTx=%lu\n", ok ? 1 : 0,
                  static_cast<unsigned long>(airtimeMs),
                  static_cast<unsigned long>(gRadio.metrics().txCount));
  }
  if (gCompanion != nullptr) {
    gCompanion->onRadioTxDone(airtimeMs, ok);
  }
  if (gMesh != nullptr) {
    gMesh->handleTxDone(airtimeMs, ok);
  }
  if (gSecNotes != nullptr) {
    gSecNotes->handleTxDone(airtimeMs, ok);
  }
}

void onQuickLoraToggle(bool on, void*) {
  const auto err = gRadio.setEnabled(on);
  gShell.state().loraOn = gRadio.metrics().enabled;
  gShell.refreshStatusBar();
  Serial.printf("[RADIO] setEnabled(%d) -> %s\n", on ? 1 : 0, lily::core::errorToString(err));
}

void onQuickListenOnlyToggle(bool listenOnly, void*) {
  gRadio.setListenOnly(listenOnly);
  gShell.state().listenOnly = listenOnly;
  gShell.refreshStatusBar();
  Serial.printf("[RADIO] listenOnly=%d\n", listenOnly ? 1 : 0);
}

void onQuickRadioProfileSwitch(uint8_t profileIdx, void*) {
  lily::core::RadioProfile target = lily::core::RadioProfile::Meshtastic;
  if (profileIdx == 1U) target = lily::core::RadioProfile::MeshCore;
  else if (profileIdx == 2U) target = lily::core::RadioProfile::RawLoRa;
  else if (profileIdx == 3U) target = lily::core::RadioProfile::Reticulum;
  if (gCompanion != nullptr && target != lily::core::RadioProfile::Reticulum) {
    gCompanion->resetRNodeSession();
  }
  const auto err = gRadio.switchProfile(target);
  if (gMesh != nullptr) {
    gMesh->syncDefaultMeshtasticChannel();
  }
  const auto& rc = gRadio.config();
  auto& st = gShell.state();
  st.loraProfile = static_cast<uint8_t>(rc.profile);
  st.loraFreqKhz = rc.freqKhz;
  st.loraSf = rc.sf;
  st.loraOn = gRadio.metrics().enabled;

  // Keep BLE companion profile synced when not in Keyboard HID mode
  if (gBle != nullptr && gBle->profile() != lily::conn::BleProfile::Keyboard) {
    lily::conn::BleProfile bleProf = lily::conn::BleProfile::Meshtastic;
    if (rc.profile == lily::core::RadioProfile::MeshCore) {
      bleProf = lily::conn::BleProfile::MeshCore;
    } else if (rc.profile == lily::core::RadioProfile::Reticulum) {
      bleProf = lily::conn::BleProfile::RNode;
    }
    gBle->setProfile(bleProf);
    snprintf(st.bleLabel, sizeof(st.bleLabel), "%s", lily::conn::bleProfileName(gBle->profile()));
  }
  gShell.refreshStatusBar();

  char toast[48];
  snprintf(toast, sizeof(toast), "%s · %lu.%03lu MHz", lily::core::profileName(rc.profile),
           static_cast<unsigned long>(rc.freqKhz / 1000U),
           static_cast<unsigned long>(rc.freqKhz % 1000U));
  gShell.showToast(toast,
                   err == lily::core::Error::Ok ? lily::ui::ToastTone::Success
                                                : lily::ui::ToastTone::Warn,
                   2000);
  Serial.printf("[RADIO] Switched profile -> %s %lu.%03lu MHz SF%u BW%lu sync=0x%02X (%s)\n",
                lily::core::profileName(rc.profile),
                static_cast<unsigned long>(rc.freqKhz / 1000U),
                static_cast<unsigned long>(rc.freqKhz % 1000U), rc.sf,
                static_cast<unsigned long>(rc.bwHz / 1000U), rc.syncWord,
                lily::core::errorToString(err));
}

void onQuickGpsToggle(bool on, void*) {
  if (gGps == nullptr) return;
  const auto err = gGps->setEnabled(on);
  gShell.state().gpsOn = gGps->config().enabled;
  if (!on) {
    gShell.state().gpsFix = false;
    gShell.state().gpsSats = 0;
  }
  gShell.refreshStatusBar();
  Serial.printf("[GPS] setEnabled(%d) -> %s\n", on ? 1 : 0, lily::core::errorToString(err));
}

void onQuickSilentToggle(bool silent, void*) {
  if (gAudio != nullptr) {
    gAudio->setSilent(silent);
  }
  gShell.state().silent = (gAudio != nullptr) ? gAudio->isSilent() : silent;
  gShell.refreshStatusBar();
  Serial.printf("[AUDIO] silent=%d\n", gShell.state().silent ? 1 : 0);
}

void onQuickVolumeChange(uint8_t pct, void*) {
  if (gAudio != nullptr) {
    gAudio->setVolumePct(pct);
    if (pct > 0 && gShell.state().silent) {
      gShell.state().silent = false;
      gAudio->setSilent(false);
      gShell.refreshStatusBar();
    }
  }
}

void onShellKeyPressed(uint8_t, void*) {
  if (gBootSplash.isActive()) {
    gBootSplash.dismissEarly(millis());
  }
  if (gAudio != nullptr) {
    gAudio->playKeyClick();
  }
}

void onQuickWifiToggle(bool on, void*) {
  if (gWifi == nullptr) return;
  if (on && gBle != nullptr && gBle->isEnabled()) {
    gBle->setEnabled(false);
    gShell.state().bluetoothOn = false;
    gShell.state().bleConnected = false;
    gShell.state().bleHidActive = false;
    gShell.state().bleHidConnected = false;
    gShell.showToast("Paused Bluetooth for Wi-Fi", lily::ui::ToastTone::Info, 1800);
  }
  const auto err = gWifi->setEnabled(on);
  gShell.state().wifiOn = gWifi->isEnabled();
  if (!gWifi->isEnabled()) {
    gShell.state().wifiConnected = false;
    gShell.state().wifiSsid[0] = '\0';
  }
  gShell.refreshStatusBar();
  Serial.printf("[WIFI] setEnabled(%d) -> %s\n", on ? 1 : 0, lily::core::errorToString(err));
}

void onQuickBluetoothToggle(bool on, void*) {
  if (gBle == nullptr) return;
  if (on && gWifi != nullptr && gWifi->isEnabled()) {
    gWifi->setEnabled(false);
    gShell.state().wifiOn = false;
    gShell.state().wifiConnected = false;
    gShell.state().wifiSsid[0] = '\0';
    gShell.showToast("Paused Wi-Fi for Bluetooth", lily::ui::ToastTone::Info, 1800);
  }
  const auto err = gBle->setEnabled(on);
  if (err == lily::core::Error::OutOfMemory) {
    gShell.showToast("Not enough free RAM for BLE", lily::ui::ToastTone::Warn, 2200);
  }
  gShell.state().bluetoothOn = gBle->isEnabled();
  gShell.state().bleConnected = gBle->isClientConnected();
  gShell.state().bleHidActive =
      gBle->isEnabled() && gBle->profile() == lily::conn::BleProfile::Keyboard;
  gShell.state().bleHidConnected = gBle->isHidConnected();
  snprintf(gShell.state().bleLabel, sizeof(gShell.state().bleLabel), "%s",
           lily::conn::bleProfileName(gBle->profile()));
  gShell.refreshStatusBar();
  Serial.printf("[BLE] setEnabled(%d) profile=%s name=%s -> %s\n", on ? 1 : 0,
                lily::conn::bleProfileName(gBle->profile()), gBle->advertisedName(),
                lily::core::errorToString(err));
}

void onQuickAgentToggle(bool on, void*) {
  if (gAgent == nullptr) return;
  gAgent->setEnabled(on);
  gShell.state().agentModeOn = gAgent->config().enabled;
  gShell.refreshStatusBar();
  gShell.showToast(on ? "Agent Mode ARMED" : "Agent Mode OFF",
                   on ? lily::ui::ToastTone::Success : lily::ui::ToastTone::Info, 1800);
  Serial.printf("[AGENT] Mode -> %s\n", on ? "ON" : "OFF");
}

void onAgentReplied(const lily::conn::AgentLogEntry& entry, void*) {
  char pill[24];
  snprintf(pill, sizeof(pill), "AI · %.14s", entry.senderName[0] ? entry.senderName : "Mesh");
  gShell.setTransientLivePill(lily::ui::LivePillMode::Tx, pill, 3800);
}

bool provideLocalHour(uint8_t& outHour, void*) {
  const int16_t tzMin = (gGps != nullptr) ? gGps->config().tzOffsetMinutes : -480;
  uint8_t utcH = 0;
  uint8_t utcM = 0;
  uint8_t utcS = 0;
  bool haveTime = false;
  if (gGps != nullptr && gGps->snapshot().hasTime) {
    utcH = gGps->snapshot().utcHour;
    utcM = gGps->snapshot().utcMin;
    haveTime = true;
  } else if (gWifi != nullptr && gWifi->getUtcTime(utcH, utcM, utcS)) {
    haveTime = true;
  }
  if (!haveTime) return false;
  int32_t mins = static_cast<int32_t>(utcH) * 60 + static_cast<int32_t>(utcM) +
                 static_cast<int32_t>(tzMin);
  mins %= 1440;
  if (mins < 0) mins += 1440;
  outHour = static_cast<uint8_t>(mins / 60);
  return true;
}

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

size_t provideMapNodes(lily::gps::MapNodePin* out, size_t maxCount, void*) {
  if (gMesh == nullptr || out == nullptr || maxCount == 0) return 0;
  size_t written = 0;
  const size_t total = gMesh->peerCount();
  for (size_t i = 0; i < total && written < maxCount; ++i) {
    const auto* p = gMesh->peerAt(i);
    if (p == nullptr || !p->hasPosition || (p->latE7 == 0 && p->lonE7 == 0)) continue;
    auto& pin = out[written++];
    pin.latE7 = p->latE7;
    pin.lonE7 = p->lonE7;
    pin.role = p->nodeRole;
    pin.rssiDbm = p->lastRssiDbm;
    if (p->shortName[0] != '\0') {
      snprintf(pin.label, sizeof(pin.label), "%s", p->shortName);
    } else if (p->longName[0] != '\0') {
      snprintf(pin.label, sizeof(pin.label), "%.6s", p->longName);
    } else {
      snprintf(pin.label, sizeof(pin.label), "%04X", static_cast<unsigned>(p->nodeId & 0xFFFFU));
    }
    snprintf(pin.fullName, sizeof(pin.fullName), "%s",
             p->longName[0] != '\0' ? p->longName : pin.label);
  }
  return written;
}

void syncGpsToShell(bool allowBarRefresh) {
  if (gGps == nullptr) return;
  auto& st = gShell.state();
  const auto& cfg = gGps->config();
  const auto& snap = gGps->snapshot();
  const bool nextOn = cfg.enabled;
  const bool nextFix = cfg.enabled && snap.hasFix;
  const uint8_t nextSats = nextFix ? snap.satsUsed : snap.satCount;

  bool changed = (st.gpsOn != nextOn) || (st.gpsFix != nextFix) || (st.gpsSats != nextSats) ||
                 (st.gpsDetected != gGps->isDetected());
  st.gpsOn = nextOn;
  st.gpsFix = nextFix;
  st.gpsSats = nextSats;
  st.gpsDetected = gGps->isDetected();
  st.gpsBaud = gGps->baudRate();

  char clk[8]{};
  const bool gotClock = gGps->formatDisplayClock(clk) ||
                        (gWifi != nullptr && gWifi->formatLocalClock(cfg.tzOffsetMinutes, clk));
  if (gotClock && std::strcmp(st.clockStr, clk) != 0) {
    std::strncpy(st.clockStr, clk, sizeof(st.clockStr) - 1);
    st.clockStr[sizeof(st.clockStr) - 1] = '\0';
    changed = true;
  }

  if (nextFix && !gHadGpsLockChime) {
    gHadGpsLockChime = true;
    if (allowBarRefresh && gAudio != nullptr) {
      gAudio->playSystemSound(lily::core::audio::SystemSound::GpsLock, false);
    }
  }

  if (changed && allowBarRefresh) {
    gShell.refreshStatusBar();
  }
}

lily::bsp::UsbGpsInfo queryUsbGps(void*) {
  lily::bsp::UsbGpsInfo info{};
  if (gGps != nullptr && gGps->snapshot().hasFix) {
    info.hasFix = true;
    info.latE7 = gGps->snapshot().latE7;
    info.lonE7 = gGps->snapshot().lonE7;
  }
  return info;
}

const char* otaStateName(esp_ota_img_states_t s) {
  switch (s) {
    case ESP_OTA_IMG_NEW:
      return "NEW";
    case ESP_OTA_IMG_PENDING_VERIFY:
      return "PENDING_VERIFY";
    case ESP_OTA_IMG_VALID:
      return "VALID";
    case ESP_OTA_IMG_INVALID:
      return "INVALID";
    case ESP_OTA_IMG_ABORTED:
      return "ABORTED";
    default:
      return "UNDEFINED";
  }
}

void recordRunningOtaSlotMeta() {
  const esp_partition_t* run = esp_ota_get_running_partition();
  if (run == nullptr) return;
  esp_ota_img_states_t st = ESP_OTA_IMG_UNDEFINED;
  if (esp_ota_get_state_partition(run, &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY) {
    gOtaBootPendingVerify = true;
    Serial.printf("[OTA] Running %s (v%s) in PENDING_VERIFY — waiting for health gate\n",
                  run->label, lily::core::kOsVersion);
  }
  const char* key = (run->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_1) ? "slot1" : "slot0";
  Preferences prefs;
  if (!prefs.begin(lily::core::kOtaNvsNamespace, false)) return;

  lily::core::OtaSlotMeta cur{};
  const bool hadCur =
      prefs.isKey(key) && prefs.getBytes(key, &cur, sizeof(cur)) == sizeof(cur) &&
      cur.magic == lily::core::kOtaSlotMetaMagic;

  const bool sameBuild = hadCur && std::strcmp(cur.version, lily::core::kOsVersion) == 0 &&
                         std::strcmp(cur.buildDate, lily::core::kOsBuildDate) == 0 &&
                         std::strcmp(cur.buildTime, lily::core::kOsBuildTime) == 0;
  if (!sameBuild) {
    lily::core::OtaSlotMeta next{};
    next.magic = lily::core::kOtaSlotMetaMagic;
    snprintf(next.version, sizeof(next.version), "%.19s", lily::core::kOsVersion);
    snprintf(next.buildDate, sizeof(next.buildDate), "%.15s", lily::core::kOsBuildDate);
    snprintf(next.buildTime, sizeof(next.buildTime), "%.11s", lily::core::kOsBuildTime);
    // Preserve SHA-256 pre-recorded by OTA flasher when transitioning out of "Pending boot"
    if (hadCur && std::strcmp(cur.version, "Pending boot") == 0 && cur.sha256[0] != '\0') {
      snprintf(next.sha256, sizeof(next.sha256), "%.64s", cur.sha256);
    }
    prefs.putBytes(key, &next, sizeof(next));
  }
  prefs.end();
}

void confirmOtaBootIfPending(uint32_t nowMs) {
  if (gOtaBootConfirmed || !gOtaBootPendingVerify) return;
  const uint32_t elapsed = nowMs - gBootMs;
  if (elapsed < 8000U) return;  // Minimum 8s soak before confirming any new OTA image

  const size_t freeDram = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  const bool coreHealthy = gDiag.displayOk && gDiag.storage.littlefsMounted &&
                           gRadio.metrics().initialized && (freeDram >= 60U * 1024U);

  // If Wi-Fi is enabled, require Wi-Fi (STA or SoftAP) + Web Console HTTP server to come up
  // before confirming VALID so a broken Wi-Fi stack can never lock the user out of wireless OTA.
  bool connHealthy = true;
  if (gWifi != nullptr && gWifi->isEnabled()) {
    const bool netUp = gWifi->hasConsoleNetwork();
    const bool webUp =
        (gWebConsole == nullptr) || !gWebConsole->config().enabled || gWebConsole->isRunning();
    connHealthy = netUp && webUp;
  }

  const esp_partition_t* run = esp_ota_get_running_partition();
  if (coreHealthy && connHealthy) {
    gOtaBootConfirmed = true;
    gOtaBootPendingVerify = false;
    const esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
    Serial.printf(
        "[OTA] Health gate PASSED (slot=%s v%s DRAM=%luKB wifi=%d web=%d) -> VALID (err=%d)\n",
        run ? run->label : "?", lily::core::kOsVersion,
        static_cast<unsigned long>(freeDram / 1024UL),
        (gWifi && gWifi->hasConsoleNetwork()) ? 1 : 0,
        (gWebConsole && gWebConsole->isRunning()) ? 1 : 0, static_cast<int>(err));
    return;
  }

  // Fail-safe: if health gate still hasn't passed after 45s, auto-rollback to previous slot!
  if (elapsed >= 45000U) {
    gOtaBootConfirmed = true;
    gOtaBootPendingVerify = false;
    Serial.printf(
        "[OTA] HEALTH GATE TIMEOUT (45s, core=%d conn=%d DRAM=%luKB) — auto-rolling back!\n",
        coreHealthy ? 1 : 0, connHealthy ? 1 : 0, static_cast<unsigned long>(freeDram / 1024UL));
    if (gMesh != nullptr) gMesh->flushPersistence();
    if (gSecNotes != nullptr) gSecNotes->flushPersistence();
    delay(150);
    esp_ota_mark_app_invalid_rollback_and_reboot();
  }
}

void logBootTelemetry() {
  const auto& rc = gRadio.config();
  const auto& rm = gRadio.metrics();
  const uint32_t stackFreeBytes =
      static_cast<uint32_t>(uxTaskGetStackHighWaterMark(nullptr)) * sizeof(StackType_t);
  const esp_partition_t* runPart = esp_ota_get_running_partition();
  esp_ota_img_states_t runOtaState = ESP_OTA_IMG_UNDEFINED;
  if (runPart != nullptr) {
    esp_ota_get_state_partition(runPart, &runOtaState);
  }
  Serial.println("========================================");
  Serial.printf("%s (by %s · %s) Boot Telemetry\n", lily::core::kOsTitleVersion,
                lily::core::kOsAuthor, lily::core::kOsHandle);
  Serial.println("========================================");
  Serial.printf("Reset:    %s | OTA: %s (%s) | LoopStackMinFree: %lu B (of 16384 B)\n",
                resetReasonName(esp_reset_reason()), runPart ? runPart->label : "?",
                otaStateName(runOtaState), static_cast<unsigned long>(stackFreeBytes));
  Serial.printf("Flash:    %lu MB | PSRAM: %s (%lu MB)\n",
                static_cast<unsigned long>(gDiag.flashBytes / (1024UL * 1024UL)),
                gDiag.psramOk ? "OK" : "FAIL",
                static_cast<unsigned long>(gDiag.psramBytes / (1024UL * 1024UL)));
  Serial.printf("HeapFree: internal=%lu KB | PSRAM=%lu KB\n",
                static_cast<unsigned long>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024UL),
                static_cast<unsigned long>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024UL));
  Serial.printf("Display:  %s (%ux%u @ %u%%) | Touch: %s (0x%02X)\n",
                gDiag.displayOk ? "OK" : "FAIL", gBsp.display().width(), gBsp.display().height(),
                gBsp.settings().displayBrightnessPct, gDiag.touchOk ? "OK" : "FAIL",
                gBsp.touch().address());
  Serial.printf("Storage:  LittleFS=%s (%llu KB) | SD=%s (%llu MB free, /apps=%s)\n",
                gDiag.storage.littlefsMounted ? "OK" : "FAIL",
                static_cast<unsigned long long>(gDiag.storage.littlefsTotalBytes / 1024ULL),
                gDiag.storage.sdMounted ? "OK" : "NO_CARD",
                static_cast<unsigned long long>(gDiag.storage.sdFreeBytes() / (1024ULL * 1024ULL)),
                gDiag.storage.sdHasAppsDir ? "yes" : "no");
  const auto hwDiag = gRadio.readHardwareDiag();
  Serial.printf("SX1262:   init=%s (drv=%d) %s/%s %lu.%03lu MHz SF%u BW%lu CR4/%u sync=0x%02X pwr=%ddBm\n",
                rm.initialized ? "OK" : "FAIL", static_cast<int>(rm.lastDriverCode),
                lily::core::profileName(rc.profile), lily::core::regionInfo(rc.region).code,
                static_cast<unsigned long>(rc.freqKhz / 1000U),
                static_cast<unsigned long>(rc.freqKhz % 1000U), rc.sf,
                static_cast<unsigned long>(rc.bwHz / 1000U), rc.crDenom, rc.syncWord,
                static_cast<int>(rc.txPowerDbm));
  Serial.printf("SX1262HW: mode=%u(stat=0x%02X) devErr=0x%04X irq=0x%04lX dio1=%u busy=%u rssi=%.1f dBm rx=%lu crcErr=%lu tx=%lu\n",
                hwDiag.chipMode, hwDiag.statusByte, hwDiag.deviceErrors,
                static_cast<unsigned long>(hwDiag.irqFlags), hwDiag.dio1Level, hwDiag.busyLevel,
                static_cast<double>(hwDiag.rssiInstDbm), static_cast<unsigned long>(rm.rxCount),
                static_cast<unsigned long>(rm.crcErrCount), static_cast<unsigned long>(rm.txCount));
  if (gMesh != nullptr) {
    const auto* defCh = gMesh->findChannelById(0);
    Serial.printf("Mesh:     id=!%08lx ch0=%s(0x%02X) channels=%u peers=%u msgs=%u\n",
                  static_cast<unsigned long>(gMesh->identity().meshtasticNodeId),
                  defCh ? defCh->name : "none", defCh ? defCh->hashByte : 0U,
                  static_cast<unsigned>(gMesh->channelCount()),
                  static_cast<unsigned>(gMesh->peerCount()),
                  static_cast<unsigned>(gMesh->messageCount()));
  }
  if (gGps != nullptr) {
    const auto& gcfg = gGps->config();
    const auto& gsnap = gGps->snapshot();
    Serial.printf("GPS:      %s (%lu baud) det=%d en=%d fix=%uD sats=%u/%u nmea=%lu utc=%02u:%02u:%02u\n",
                  gGps->chipName(), static_cast<unsigned long>(gGps->baudRate()),
                  gGps->isDetected() ? 1 : 0, gcfg.enabled ? 1 : 0,
                  static_cast<unsigned>(gsnap.fixMode), static_cast<unsigned>(gsnap.satsUsed),
                  static_cast<unsigned>(gsnap.satCount),
                  static_cast<unsigned long>(gsnap.sentenceCount),
                  static_cast<unsigned>(gsnap.utcHour), static_cast<unsigned>(gsnap.utcMin),
                  static_cast<unsigned>(gsnap.utcSec));
  } else {
    Serial.printf("GPS:      %s (%lu baud)\n", gDiag.gps.detected ? "OK" : "NO_NMEA",
                  static_cast<unsigned long>(gDiag.gps.baudRate));
  }
  if (gAudio != nullptr) {
    Serial.printf("Audio:    MAX98357A=%s | ES7210=%s | vol=%u%% silent=%d clicks=%d\n",
                  gAudio->speakerReady() ? "OK" : "FAIL",
                  gAudio->micDetected() ? "OK" : "NONE",
                  static_cast<unsigned>(gBsp.settings().volumePct),
                  gAudio->isSilent() ? 1 : 0,
                  gBsp.settings().keyClicks ? 1 : 0);
  }
  if (gWifi != nullptr && gBle != nullptr) {
    Serial.printf("Conn:     Wi-Fi=%s(%s) | BLE=%s/%s(bonds=%u, %s)\n",
                  gWifi->isEnabled() ? (gWifi->isConnected() ? "CONN" : "ON") : "OFF",
                  gWifi->isConnected() ? gWifi->ipAddress() : gWifi->statusText(),
                  gBle->isEnabled() ? (gBle->isClientConnected() ? "CONN" : "ON") : "OFF",
                  lily::conn::bleProfileName(gBle->profile()),
                  static_cast<unsigned>(gBle->bondedCount()), gBle->statusText());
  }
  if (gCompanion != nullptr) {
    Serial.printf("Api:      TCP=%s (mc5000=%d mt4403=%d) | BLE_comp=%d | rx=%lu tx=%lu\n",
                  gCompanion->tcpServerActive() ? "LISTEN" : "OFF",
                  gCompanion->mcTcpConnected() ? 1 : 0, gCompanion->mtTcpConnected() ? 1 : 0,
                  gCompanion->bleCompanionConnected() ? 1 : 0,
                  static_cast<unsigned long>(gCompanion->rxCmdCount()),
                  static_cast<unsigned long>(gCompanion->txRespCount()));
  }
  if (gWebConsole != nullptr) {
    char wUrl[48]{};
    gWebConsole->formatUrl(wUrl, sizeof(wUrl));
    Serial.printf("Web:      %s (%s | http://%s.local/ | pin=%d | reqs=%lu)\n",
                  gWebConsole->isRunning() ? "LIVE" : "OFF", wUrl,
                  gWebConsole->config().hostname, gWebConsole->config().pinEnabled ? 1 : 0,
                  static_cast<unsigned long>(gWebConsole->requestCount()));
  }
  Serial.println("[Off Grid OS] Shell + SX1262 + Mesh + GNSS + Audio + Wi-Fi/BLE + Web + Lua ready");
  Serial.println("========================================");
}

void syncStateFromHardware() {
  auto& st = gShell.state();
  const auto& rc = gRadio.config();
  const auto& rm = gRadio.metrics();

  st.batteryPct = gDiag.battery.percent;
  st.batteryCharging = gDiag.battery.chargingGuess;
  st.sdMounted = gDiag.storage.sdMounted;
  st.sdFreeMb = static_cast<uint32_t>(gDiag.storage.sdFreeBytes() / (1024ULL * 1024ULL));
  st.flashMb = static_cast<uint32_t>(gDiag.flashBytes / (1024UL * 1024UL));
  st.psramMb = static_cast<uint32_t>(gDiag.psramBytes / (1024UL * 1024UL));
  st.sx1262Ok = rm.initialized;
  st.loraOn = rm.enabled;
  st.listenOnly = rm.listenOnly;
  st.loraFreqKhz = rc.freqKhz;
  st.loraSf = rc.sf;
  st.loraProfile = static_cast<uint8_t>(rc.profile);
  st.signalBars = lily::radio::RadioService::rssiToSignalBars(rm.instantRssiDbm, rm.enabled);

  st.gpsDetected = gDiag.gps.detected;
  st.gpsBaud = gDiag.gps.baudRate;
  st.gpsOn = (gGps != nullptr) ? gGps->config().enabled : gDiag.gps.detected;
  st.silent = (gAudio != nullptr) && gAudio->isSilent();
  st.wifiOn = (gWifi != nullptr) && gWifi->isEnabled();
  st.bluetoothOn = (gBle != nullptr) && gBle->isEnabled();
  if (gGps != nullptr) {
    syncGpsToShell(false);
  }
}

}  // namespace

void setup() {
  Serial.begin(115200);
  gBootMs = millis();

  gDiag = gBsp.init();
  if (gDiag.storage.sdMounted && !gDiag.storage.sdHasAppsDir) {
    gBsp.storage().ensureAppsDir();
    gDiag.storage = gBsp.storage().stats();
  }

  gRadio.init(gBsp);
  gRadio.setRxCallback(onRadioRx, nullptr);
  gRadio.setTxCallback(onRadioTxDone, nullptr);

  gMesh = allocInPsram<lily::mesh::MeshService>();
  if (gMesh != nullptr) {
    gMesh->init(gBsp, gRadio);
    gMesh->setIncomingCallback(onMeshIncoming, nullptr);
    gMesh->setRawDataCallback(onMeshRawData, nullptr);
    gMesh->setRoutingAckCallback(onMeshRoutingAck, nullptr);
    gMesh->setPeerUpdatedCallback(onMeshPeerUpdated, nullptr);
  }

  gSecNotes = allocInPsram<lily::mesh::SecureNoteService>();
  if (gSecNotes != nullptr && gMesh != nullptr) {
    gSecNotes->init(gBsp, gRadio, *gMesh);
    gSecNotes->setIncomingCallback(onSecureNoteIncoming, nullptr);
  }

  gGps = allocInPsram<lily::gps::GpsService>();
  if (gGps != nullptr) {
    gGps->init(gBsp, gDiag.gps.baudRate, gDiag.gps.detected);
    gGps->setBroadcastCallback(onGpsBroadcast, nullptr);
    if (gMesh != nullptr) {
      gMesh->setPositionProvider(lily::gps::GpsService::provideMeshPosition, gGps);
    }
  }

  gAudio = allocInPsram<lily::audio::AudioService>();
  if (gAudio != nullptr) {
    gAudio->init(gBsp);
    gAudio->setLocalHourProvider(provideLocalHour, nullptr);
  }

  gWifi = allocInPsram<lily::conn::WifiService>();
  if (gWifi != nullptr) {
    gWifi->init(gBsp);
  }

  gBle = new lily::conn::BleService();
  if (gBle != nullptr) {
    gBle->init(gBsp, gMesh != nullptr ? gMesh->identity().meshtasticNodeId : 0U);
  }

  gCompanion = allocInPsram<lily::conn::CompanionBridge>();
  if (gCompanion != nullptr && gMesh != nullptr && gGps != nullptr && gWifi != nullptr &&
      gBle != nullptr) {
    gCompanion->init(gBsp, gRadio, *gMesh, *gGps, *gWifi, *gBle);
  }

  gMqtt = allocInPsram<lily::conn::MqttService>();
  if (gMqtt != nullptr && gMesh != nullptr && gWifi != nullptr) {
    gMqtt->init(gBsp, *gMesh, *gWifi);
    gMesh->setMqttUplinkCallback(
        [](const char* chId, const uint8_t* wire, size_t len, bool isOwn, void*) {
          if (gMqtt != nullptr) {
            gMqtt->publishMeshtasticWire(chId, wire, len, isOwn);
          }
        },
        nullptr);
  }

  gMapDl = allocInPsram<lily::conn::MapDownloadService>();
  if (gMapDl != nullptr && gWifi != nullptr) {
    gMapDl->init(gBsp, *gWifi);
  }

  gAgent = allocInPsram<lily::conn::AgentService>();
  if (gAgent != nullptr && gMesh != nullptr && gWifi != nullptr) {
    gAgent->setTimezoneProvider(
        [](void*) -> int16_t { return gGps != nullptr ? gGps->config().tzOffsetMinutes : -480; },
        nullptr);
    gAgent->init(gBsp, gRadio, *gMesh, *gWifi);
    gAgent->setReplyCallback(onAgentReplied, nullptr);
    gShell.state().agentModeOn = gAgent->config().enabled;
  }

  gLuaMgr = allocInPsram<lily::lua::LuaAppManager>();
  if (gLuaMgr != nullptr) {
    gLuaMgr->init(gBsp);
  }

  gLuaRt = allocInPsram<lily::lua::LuaRuntime>();
  if (gLuaRt != nullptr) {
    lily::lua::LuaServices lsvc{};
    lsvc.bsp = &gBsp;
    lsvc.shell = &gShell;
    lsvc.radio = &gRadio;
    lsvc.mesh = gMesh;
    lsvc.gps = gGps;
    lsvc.audio = gAudio;
    lsvc.manager = gLuaMgr;
    gLuaRt->init(lsvc);
  }

  gWebConsole = allocInPsram<lily::conn::WebConsoleServer>();
  if (gWebConsole != nullptr && gMesh != nullptr && gGps != nullptr && gAudio != nullptr &&
      gWifi != nullptr && gBle != nullptr && gCompanion != nullptr) {
    lily::conn::WebConsoleHooks wh{};
    wh.onRadioProfileSwitched = onQuickRadioProfileSwitch;
    wh.onRadioConfigUpdated = [](void*) {
      const auto& rc = gRadio.config();
      gShell.state().loraProfile = static_cast<uint8_t>(rc.profile);
      gShell.state().loraFreqKhz = rc.freqKhz;
      gShell.state().loraSf = rc.sf;
      gShell.state().loraOn = gRadio.metrics().enabled;
      gShell.state().listenOnly = gRadio.metrics().listenOnly;
      gShell.refreshStatusBar();
    };
    wh.onDeviceSettingsUpdated = [](void*) {
      if (gAudio != nullptr) gShell.state().silent = gAudio->isSilent();
      if (gGps != nullptr) gShell.state().gpsOn = gGps->config().enabled;
      gShell.refreshStatusBar();
    };
    wh.onThemeUpdated = [](void*) { gShell.requestThemeReload(); };
    wh.onReplayBoot = [](void*) { gBootSplash.start(millis(), 2400U); };
    wh.onGoHome = [](void*) { gShell.goHome(); };
    wh.lvgl = &gBridge;
    wh.secNotes = gSecNotes;
    wh.agent = gAgent;
    wh.mqtt = gMqtt;
    wh.onAgentStateUpdated = [](void*) {
      if (gAgent != nullptr) {
        gShell.state().agentModeOn = gAgent->config().enabled;
        gShell.refreshStatusBar();
      }
    };
    wh.onWifiBeforeEnable = [](void*) {
      if (gBle != nullptr && gBle->isEnabled()) {
        gBle->setEnabled(false);
      }
    };
    wh.onBleBeforeEnable = [](void*) {
      if (gWifi != nullptr && gWifi->isEnabled()) {
        gWifi->setEnabled(false);
      }
      if (gWifi != nullptr && gWifi->isSoftApActive()) {
        gWifi->setSoftApEnabled(false);
      }
    };
    wh.onLuaListJson = [](char* out, size_t cap, void*) -> size_t {
      if (out == nullptr || cap < 64 || gLuaMgr == nullptr) return 0;
      size_t pos = 0;
      auto ap = [&](const char* s) {
        while (s && *s && pos + 1 < cap) out[pos++] = *s++;
        out[pos] = '\0';
      };
      auto apq = [&](const char* s) {
        ap("\"");
        if (pos + 2 < cap) {
          pos += lily::core::web::jsonEscape(s ? s : "", out + pos, cap - pos - 1);
          out[pos] = '\0';
        }
        ap("\"");
      };
      const bool running = (gLuaRt != nullptr && gLuaRt->isRunning());
      const bool hasFault = (gLuaRt != nullptr && gLuaRt->hasFault());
      char tmp[160];
      snprintf(tmp, sizeof(tmp), "{\"running\":%s,\"hasFault\":%s,\"hasMissingStarters\":%s,"
               "\"luaUsedB\":%lu,\"luaLimitB\":%lu,\"activeSlug\":",
               running ? "true" : "false", hasFault ? "true" : "false",
               gLuaMgr->hasMissingStarterApps() ? "true" : "false",
               static_cast<unsigned long>(gLuaRt ? gLuaRt->luaUsedBytes() : 0U),
               static_cast<unsigned long>(gLuaRt ? gLuaRt->luaLimitBytes() : 0U));
      ap(tmp);
      apq((running || hasFault) && gLuaRt ? gLuaRt->activeApp().slug : "");
      ap(",\"fault\":");
      apq(hasFault && gLuaRt ? gLuaRt->faultMessage() : "");
      ap(",\"apps\":[");
      const size_t n = gLuaMgr->appCount();
      for (size_t i = 0; i < n; ++i) {
        const auto* a = gLuaMgr->appAt(i);
        if (a == nullptr) continue;
        char perms[64]{};
        lily::core::lua::formatPermissionsSummary(a->permissions, perms, sizeof(perms));
        if (i > 0) ap(",");
        ap("{\"slug\":");
        apq(a->slug);
        ap(",\"name\":");
        apq(a->name);
        ap(",\"version\":");
        apq(a->version);
        ap(",\"author\":");
        apq(a->author);
        ap(",\"description\":");
        apq(a->description);
        ap(",\"category\":");
        apq(a->category);
        ap(",\"entry\":");
        apq(a->entry);
        ap(",\"perms\":");
        apq(perms);
        snprintf(tmp, sizeof(tmp), ",\"storage\":\"%s\"}", a->fromLittleFs ? "lfs" : "sd");
        ap(tmp);
      }
      ap("],\"logs\":[");
      if (gLuaRt != nullptr) {
        const size_t lc = gLuaRt->logCount();
        for (size_t i = 0; i < lc; ++i) {
          if (i > 0) ap(",");
          apq(gLuaRt->logLineAt(i));
        }
      }
      ap("]}");
      return pos;
    };
    wh.onLuaLaunch = [](const char* slug, void*) -> bool {
      if (gLuaMgr == nullptr || slug == nullptr) return false;
      gLuaMgr->rescan();
      if (gLuaMgr->findBySlug(slug) == nullptr) return false;
      gShell.closeAllOverlays();
      if (gShell.currentScreenId() == lily::core::ScreenId::LuaAppRunner) {
        gShell.pop();
      }
      gLuaMgr->selectAppToLaunch(slug);
      return gShell.push(lily::core::ScreenId::LuaAppRunner) == lily::core::Error::Ok;
    };
    wh.onLuaStop = [](void*) {
      if (gLuaRt != nullptr) gLuaRt->stopApp();
      if (gShell.currentScreenId() == lily::core::ScreenId::LuaAppRunner) {
        gShell.pop();
      }
    };
    wh.onLuaUninstall = [](const char* slug, void*) -> bool {
      if (gLuaMgr == nullptr || slug == nullptr) return false;
      if (gLuaRt != nullptr && gLuaRt->isRunning() &&
          std::strcmp(gLuaRt->activeApp().slug, slug) == 0) {
        gLuaRt->stopApp();
        if (gShell.currentScreenId() == lily::core::ScreenId::LuaAppRunner) gShell.pop();
      }
      return gLuaMgr->uninstallApp(slug) == lily::core::Error::Ok;
    };
    wh.onLuaInstallStarters = [](bool overwrite, void*) -> size_t {
      return gLuaMgr ? gLuaMgr->installStarterApps(overwrite) : 0U;
    };
    wh.onLuaRescan = [](void*) {
      if (gLuaMgr != nullptr) gLuaMgr->rescan();
    };
    gWebConsole->init(gBsp, gRadio, *gMesh, *gGps, *gAudio, *gWifi, *gBle, *gCompanion, wh);
  }

  const auto bridgeErr = gBridge.init(gBsp);
  if (bridgeErr != lily::core::Error::Ok) {
    Serial.printf("[E] LvglBridge init failed: %s\n", lily::core::errorToString(bridgeErr));
    return;
  }

  lily::ui::registerBuiltinScreens(gShell);
  lily::radio::registerRadioScreens(gShell, gRadio);
  if (gMesh != nullptr) {
    lily::mesh::registerMeshScreens(gShell, *gMesh, gRadio);
  }
  if (gGps != nullptr) {
    lily::gps::registerGpsScreens(gShell, *gGps, provideMapNodes, nullptr);
  }
  if (gAudio != nullptr) {
    lily::audio::registerAudioInputScreens(gShell, *gAudio);
  }
  if (gWifi != nullptr && gBle != nullptr && gCompanion != nullptr) {
    lily::conn::registerConnectivityScreens(gShell, *gWifi, *gBle, *gCompanion);
  }
  if (gWifi != nullptr && gMapDl != nullptr && gGps != nullptr) {
    lily::conn::registerMapDownloaderScreen(gShell, *gWifi, *gMapDl, *gGps);
  }
  if (gAudio != nullptr) {
    lily::conn::registerFilesAndNotesScreens(gShell, *gAudio, gMesh, gSecNotes);
  }
  if (gMesh != nullptr && gGps != nullptr && gAudio != nullptr && gWifi != nullptr &&
      gBle != nullptr && gCompanion != nullptr) {
    lily::conn::registerSystemSettingsScreens(gShell, gRadio, *gMesh, *gGps, *gAudio, *gWifi,
                                              *gBle, *gCompanion, gWebConsole);
  }
  if (gLuaMgr != nullptr && gLuaRt != nullptr) {
    lily::lua::registerLuaAppScreens(gShell, *gLuaMgr, *gLuaRt);
  }

  lily::ui::ShellHooks hooks{};
  hooks.onLoraEnabledChanged = onQuickLoraToggle;
  hooks.onListenOnlyChanged = onQuickListenOnlyToggle;
  hooks.onRadioProfileSwitched = onQuickRadioProfileSwitch;
  hooks.onGpsEnabledChanged = onQuickGpsToggle;
  hooks.onSilentChanged = onQuickSilentToggle;
  hooks.onVolumeChanged = onQuickVolumeChange;
  hooks.onKeyPressed = onShellKeyPressed;
  hooks.onWifiEnabledChanged = onQuickWifiToggle;
  hooks.onBluetoothEnabledChanged = onQuickBluetoothToggle;
  hooks.onAgentModeChanged = onQuickAgentToggle;
  if (gLuaMgr != nullptr) {
    hooks.onQueryLuaApps = lily::lua::queryLuaAppsForSearch;
    hooks.onLaunchLuaApp = lily::lua::launchLuaAppFromSearch;
    hooks.luaCtx = gLuaMgr;
  }
  gShell.setHooks(hooks);

  syncStateFromHardware();
  gLastSyncedRadioProfile = gRadio.config().profile;
  gUsbTransfer.init(gBsp, queryUsbGps, nullptr);
  gShell.init(gBsp, gBridge);
  gBootSplash.start(millis(), 2400U);

  gBridge.tick(millis());
  recordRunningOtaSlotMeta();
  logBootTelemetry();
}

void loop() {
  const uint32_t now = millis();
  confirmOtaBootIfPending(now);

  if (!gPrintedDelayedBanner && (now - gBootMs) >= 2500U) {
    gPrintedDelayedBanner = true;
    logBootTelemetry();
  }

  while (Serial.available() > 0) {
    const int c = Serial.read();
    if (c < 0) break;
    // When in Reticulum RNode mode, route KISS serial frames (0xC0...) directly to RNode engine
    if (gCompanion != nullptr && gRadio.config().profile == lily::core::RadioProfile::Reticulum &&
        (gCompanion->rnodeSerialActive() || static_cast<uint8_t>(c) == lily::core::rnode::kFend)) {
      gCompanion->feedRNodeSerialByte(static_cast<uint8_t>(c));
      continue;
    }
    if (c == 0x02) {
      gUsbTransfer.handleCommand();
      break;  // Yield back to LVGL / radio between files so UI stays responsive
    } else if (c == 'd' || c == 'D') {
      logBootTelemetry();
    } else if (c == 't' || c == 'T') {
      if (gAudio != nullptr) {
        gAudio->playSystemSound(lily::core::audio::SystemSound::TestTone, true);
        Serial.println("[AUDIO] Playing test tone");
      }
    } else if (c == 'w' || c == 'W') {
      if (gWifi != nullptr) {
        gWifi->setEnabled(true);
        gWifi->startScan();
        Serial.println("[WIFI] Started scan");
      }
    } else if (c == 'b' || c == 'B') {
      if (gBle != nullptr) {
        if (gWifi != nullptr && gWifi->isEnabled()) gWifi->setEnabled(false);
        const auto err = gBle->setEnabled(true);
        if (err == lily::core::Error::Ok) {
          gBle->startScan(5000);
        }
        Serial.printf("[BLE] %s (%s) + Scan -> %s (heap=%lu KB)\n",
                      lily::conn::bleProfileName(gBle->profile()), gBle->advertisedName(),
                      lily::core::errorToString(err),
                      static_cast<unsigned long>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024UL));
      }
    } else if (c == 'c' || c == 'C' || c == 'm' || c == 'M' || c == 'k' || c == 'K') {
      if (gBle != nullptr) {
        if (gWifi != nullptr && gWifi->isEnabled()) gWifi->setEnabled(false);
        lily::conn::BleProfile target = lily::conn::BleProfile::MeshCore;
        if (c == 'm' || c == 'M') target = lily::conn::BleProfile::Meshtastic;
        else if (c == 'k' || c == 'K') target = lily::conn::BleProfile::Keyboard;
        gBle->setProfile(target);
        const auto err = gBle->setEnabled(true);
        Serial.printf("[BLE] Profile=%s Name=%s -> %s (heap=%lu KB)\n",
                      lily::conn::bleProfileName(gBle->profile()), gBle->advertisedName(),
                      lily::core::errorToString(err),
                      static_cast<unsigned long>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024UL));
      }
    } else if (c == 'g' || c == 'G') {
      if (gMapDl != nullptr) {
        lily::core::conn::MapDownloadPlan p{};
        p.centerLatDeg = 37.7749;
        p.centerLonDeg = -122.4194;
        p.radiusKm = 10;
        p.minZoom = 4;
        p.maxZoom = 10;
        p.style = lily::core::conn::MapStyleId::Topo;
        const auto err = gMapDl->startDownload(p);
        Serial.printf("[MAPDL] Test SF Topo Z4..Z10 -> %s\n", lily::core::errorToString(err));
      }
    } else if (c == 'q' || c == 'Q') {
      if (gMapDl != nullptr) {
        const auto err = gMapDl->startGeocode("Seattle, WA");
        Serial.printf("[MAPGEO] Test geocode 'Seattle, WA' -> %s\n",
                      lily::core::errorToString(err));
      }
    } else if (c == '1') {
      gShell.push(lily::core::ScreenId::FilesApp);
    } else if (c == '2') {
      gShell.push(lily::core::ScreenId::NotesApp);
    } else if (c == '3') {
      gShell.push(lily::core::ScreenId::NodeIdentity);
    } else if (c == '4') {
      gShell.push(lily::core::ScreenId::BatterySettings);
    } else if (c == '5') {
      gShell.push(lily::core::ScreenId::StorageSettings);
    } else if (c == '6') {
      gShell.push(lily::core::ScreenId::AboutSettings);
    } else if (c == '0') {
      gShell.goHome();
    } else if (c == 'z' || c == 'Z') {
      gBootSplash.start(millis(), 2400U);
      Serial.println("[BOOT] Replaying Off Grid OS boot screen");
    } else if (c == 'p' || c == 'P') {
      const uint8_t next = (gRadio.config().profile == lily::core::RadioProfile::MeshCore) ? 0U : 1U;
      onQuickRadioProfileSwitch(next, nullptr);
    } else if (c == 'a' || c == 'A') {
      gShell.push(lily::core::ScreenId::Apps);
    } else if (c == 'l' || c == 'L') {
      if (gLuaMgr != nullptr) {
        const size_t n = gLuaMgr->rescan();
        Serial.printf("[LUA] Discovered %u SD app(s):\n", static_cast<unsigned>(n));
        for (size_t i = 0; i < n; ++i) {
          const auto* a = gLuaMgr->appAt(i);
          if (a != nullptr) {
            Serial.printf("  [%u] %s (%s v%s) perms=0x%02X\n", static_cast<unsigned>(i), a->slug,
                          a->name, a->version, static_cast<unsigned>(a->permissions));
          }
        }
      }
    } else if (c == 'i' || c == 'I') {
      if (gLuaMgr != nullptr) {
        const size_t n = gLuaMgr->installStarterApps(true);
        Serial.printf("[LUA] Installed %u starter app(s), total=%u\n", static_cast<unsigned>(n),
                      static_cast<unsigned>(gLuaMgr->appCount()));
      }
    } else if (c == 'r' || c == 'R') {
      // Launch app index specified by next digit '0'..'9' over serial (e.g. "r0" -> first app)
      if (gLuaMgr != nullptr) {
        uint32_t waitStart = millis();
        while (Serial.available() == 0 && (millis() - waitStart) < 50U) {
          delay(2);
        }
        size_t idx = 0;
        if (Serial.available() > 0) {
          const int d = Serial.read();
          if (d >= '0' && d <= '9') idx = static_cast<size_t>(d - '0');
        }
        const auto* a = gLuaMgr->appAt(idx);
        if (a != nullptr) {
          gLuaMgr->selectAppToLaunch(a->slug);
          gShell.push(lily::core::ScreenId::LuaAppRunner);
          Serial.printf("[LUA] Launching [%u] %s (%s)\n", static_cast<unsigned>(idx), a->slug,
                        a->name);
        } else {
          Serial.printf("[LUA] No app at index %u\n", static_cast<unsigned>(idx));
        }
      }
    } else if (c == 'x' || c == 'X') {
      if (gWifi != nullptr) gWifi->setEnabled(false);
      if (gBle != nullptr) gBle->setEnabled(false);
      Serial.printf("[CONN] Wi-Fi & BLE OFF (heap=%lu KB)\n",
                    static_cast<unsigned long>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024UL));
    }
  }

  gRadio.tick(now);
  if (gWifi != nullptr) {
    gWifi->tick(now);
    const uint32_t wrev = gWifi->revision();
    if (wrev != gLastWifiRev) {
      gLastWifiRev = wrev;
      auto& st = gShell.state();
      st.wifiOn = gWifi->isEnabled();
      st.wifiConnected = gWifi->isConnected();
      snprintf(st.wifiSsid, sizeof(st.wifiSsid), "%s", gWifi->connectedSsid());
      if (gWifi->isConnected()) {
        Serial.printf("[WIFI] Connected SSID=%s IP=%s RSSI=%d dBm NTP=%d\n",
                      gWifi->connectedSsid(), gWifi->ipAddress(),
                      static_cast<int>(gWifi->rssiDbm()), gWifi->ntpSynced() ? 1 : 0);
      } else if (!gWifi->isScanning() && gWifi->apCount() > 0) {
        Serial.printf("[WIFI] Scan done: %u APs (top=%s %d dBm)\n",
                      static_cast<unsigned>(gWifi->apCount()),
                      gWifi->apAt(0)->ssid, static_cast<int>(gWifi->apAt(0)->rssi));
      }
    }
  }
  if (gBle != nullptr) {
    gBle->tick(now);
    const uint32_t brev = gBle->revision();
    if (brev != gLastBleRev) {
      gLastBleRev = brev;
      auto& st = gShell.state();
      st.bluetoothOn = gBle->isEnabled();
      st.bleConnected = gBle->isClientConnected();
      st.bleHidActive =
          gBle->isEnabled() && gBle->profile() == lily::conn::BleProfile::Keyboard;
      st.bleHidConnected = gBle->isHidConnected();
      snprintf(st.bleLabel, sizeof(st.bleLabel), "%s",
               lily::conn::bleProfileName(gBle->profile()));
    }
  }
  if (gCompanion != nullptr) {
    gCompanion->tick(now);
  }
  if (gMqtt != nullptr) {
    gMqtt->tick(now);
  }
  if (gWebConsole != nullptr) {
    gWebConsole->tick(now);
  }
  if (gGps != nullptr) {
    gGps->tick(now);
    if ((now - gLastGpsSyncMs) >= 1000U) {
      gLastGpsSyncMs = now;
      syncGpsToShell(true);
    }
  }
  if (gMesh != nullptr) {
    gMesh->tick(now);
    const uint16_t unread = gMesh->totalUnreadCount();
    const uint8_t clamped = static_cast<uint8_t>(unread > 255U ? 255U : unread);
    if (gShell.state().unreadMessages != clamped) {
      gShell.state().unreadMessages = clamped;
      gShell.refreshStatusBar();
    }
  }
  if (gSecNotes != nullptr) {
    gSecNotes->tick(now);
  }
  if (gAgent != nullptr) {
    gAgent->tick(now);
  }
  gBootSplash.tick(now);
  gBridge.tick(now);
  gShell.tick(now);
  static uint32_t sLastSyncedThemeRev = 0;
  if (gWebConsole != nullptr && lily::ui::Theme::revision() != sLastSyncedThemeRev) {
    sLastSyncedThemeRev = lily::ui::Theme::revision();
    gWebConsole->syncThemeFromNvs();
  }

  if (gWifi != nullptr) {
    const bool clientBusy =
        gBridge.isMirrorCaptureEnabled() ||
        (gWebConsole != nullptr &&
         (gWebConsole->isOtaActive() || gWebConsole->hasRecentClient(now, 120000U))) ||
        (gCompanion != nullptr &&
         (gCompanion->mcTcpConnected() || gCompanion->mtTcpConnected() ||
          gCompanion->rnodeTcpConnected())) ||
        (gMqtt != nullptr && gMqtt->config().enabled) ||
        (gAgent != nullptr && gAgent->isBusy());
    const bool wantWifiPs =
        gWifi->isConnected() && !gWifi->isSoftApActive() && gBridge.isDisplaySleeping() && !clientBusy;
    gWifi->setPowerSave(wantWifiPs);
  }

  const auto curScreen = gShell.currentScreenId();
  const uint32_t stackFreeBytes =
      static_cast<uint32_t>(uxTaskGetStackHighWaterMark(nullptr)) * sizeof(StackType_t);
  if (curScreen != gLastLoggedScreen) {
    gLastLoggedScreen = curScreen;
    Serial.printf("[NAV] screen=%u stackMinFree=%lu B heap=%lu KB\n",
                  static_cast<unsigned>(curScreen), static_cast<unsigned long>(stackFreeBytes),
                  static_cast<unsigned long>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024UL));
  }
  if (stackFreeBytes + 256U <= gLastLoggedStackMinBytes) {
    gLastLoggedStackMinBytes = stackFreeBytes;
    Serial.printf("[STACK] minFree=%lu B (screen=%u)\n",
                  static_cast<unsigned long>(stackFreeBytes), static_cast<unsigned>(curScreen));
  }

  if ((now - gLastBatMs) >= 3000U) {
    gLastBatMs = now;
    gDiag.battery = gBsp.power().readBattery();
    gShell.state().batteryPct = gDiag.battery.percent;
    gShell.state().batteryCharging = gDiag.battery.chargingGuess;
    gShell.state().loraFreqKhz = gRadio.config().freqKhz;
    gShell.state().loraSf = gRadio.config().sf;
    gShell.state().loraProfile = static_cast<uint8_t>(gRadio.config().profile);
    if (gRadio.config().profile != gLastSyncedRadioProfile) {
      gLastSyncedRadioProfile = gRadio.config().profile;
      if (gBle != nullptr && gBle->profile() != lily::conn::BleProfile::Keyboard) {
        lily::conn::BleProfile wantBle = lily::conn::BleProfile::Meshtastic;
        if (gRadio.config().profile == lily::core::RadioProfile::MeshCore) {
          wantBle = lily::conn::BleProfile::MeshCore;
        } else if (gRadio.config().profile == lily::core::RadioProfile::Reticulum) {
          wantBle = lily::conn::BleProfile::RNode;
        }
        if (gBle->profile() != wantBle) {
          gBle->setProfile(wantBle);
          snprintf(gShell.state().bleLabel, sizeof(gShell.state().bleLabel), "%s",
                   lily::conn::bleProfileName(gBle->profile()));
        }
      }
    }
    gShell.state().loraOn = gRadio.metrics().enabled;
    gShell.state().signalBars = lily::radio::RadioService::rssiToSignalBars(
        gRadio.metrics().rxCount > 0 ? gRadio.metrics().lastRssiDbm
                                     : gRadio.metrics().instantRssiDbm,
        gRadio.metrics().enabled);
    gShell.refreshStatusBar();
  }

  delay(5);
}
