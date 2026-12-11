#include <Arduino.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include "lily/audio/audio_screens.hpp"
#include "lily/audio/audio_service.hpp"
#include "lily/bsp/bsp.hpp"
#include "lily/bsp/usb_sd_transfer.hpp"
#include "lily/core/radio_regions.hpp"
#include "lily/gps/gps_screens.hpp"
#include "lily/gps/gps_service.hpp"
#include "lily/mesh/mesh_screens.hpp"
#include "lily/mesh/mesh_service.hpp"
#include "lily/radio/radio_screens.hpp"
#include "lily/radio/radio_service.hpp"
#include "lily/ui/home_screen.hpp"
#include "lily/ui/lvgl_bridge.hpp"
#include "lily/ui/screen.hpp"

// Deep LVGL 9.6 flex/scroll trees (e.g. RadioConfigScreen) + LovyanGFX DMA + newlib float snprintf
// need more than the default 8 KB Arduino loopTask stack.
SET_LOOP_TASK_STACK_SIZE(16 * 1024);

namespace {

lily::bsp::Bsp gBsp;
lily::bsp::BspDiagReport gDiag{};
lily::bsp::UsbSdTransfer gUsbTransfer;
lily::radio::RadioService gRadio;
lily::mesh::MeshService* gMesh = nullptr;
lily::gps::GpsService* gGps = nullptr;
lily::audio::AudioService* gAudio = nullptr;
lily::ui::LvglBridge gBridge;
lily::ui::ScreenManager gShell;

uint32_t gBootMs = 0;
uint32_t gLastBatMs = 0;
uint32_t gLastGpsSyncMs = 0;
bool gPrintedDelayedBanner = false;
bool gHadGpsLockChime = false;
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

void onMeshIncoming(const lily::core::MeshMessage& msg, void*) {
  if (gMesh != nullptr) {
    const uint16_t unread = gMesh->totalUnreadCount();
    gShell.state().unreadMessages = static_cast<uint8_t>(unread > 255U ? 255U : unread);
  }
  if (gAudio != nullptr && !msg.outgoing) {
    gAudio->playMessageAlert(msg.isChannel, false);
  }
  char pill[24];
  snprintf(pill, sizeof(pill), "MSG · %.14s", msg.senderName);
  gShell.setTransientLivePill(lily::ui::LivePillMode::Message, pill, 4500);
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
  Serial.printf("[RADIO RX] len=%u rssi=%.1f dBm snr=%.1f dB crcErr=%d\n", pkt.len,
                static_cast<double>(pkt.rssiDbm), static_cast<double>(pkt.snrDb),
                pkt.crcError ? 1 : 0);
  if (gMesh != nullptr) {
    gMesh->handleRxPacket(pkt);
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
  Serial.printf("[RADIO TX] ok=%d airtime=%lu ms totalTx=%lu\n", ok ? 1 : 0,
                static_cast<unsigned long>(airtimeMs),
                static_cast<unsigned long>(gRadio.metrics().txCount));
  if (gMesh != nullptr) {
    gMesh->handleTxDone(airtimeMs, ok);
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
  Serial.printf("[AUDIO] silent=%d\n", silent ? 1 : 0);
}

void onQuickVolumeChange(uint8_t pct, void*) {
  if (gAudio != nullptr) {
    gAudio->setVolumePct(pct);
    if (pct > 0 && gShell.state().silent) {
      gShell.state().silent = false;
      gAudio->setSilent(false);
    }
  }
}

void onShellKeyPressed(uint8_t, void*) {
  if (gAudio != nullptr) {
    gAudio->playKeyClick();
  }
}

bool provideLocalHour(uint8_t& outHour, void*) {
  if (gGps == nullptr) return false;
  const auto& snap = gGps->snapshot();
  if (!snap.hasTime) return false;
  int32_t mins = static_cast<int32_t>(snap.utcHour) * 60 + static_cast<int32_t>(snap.utcMin) +
                 static_cast<int32_t>(gGps->config().tzOffsetMinutes);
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
  if (gGps->formatDisplayClock(clk) && std::strcmp(st.clockStr, clk) != 0) {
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

void logBootTelemetry() {
  const auto& rc = gRadio.config();
  const auto& rm = gRadio.metrics();
  const uint32_t stackFreeBytes =
      static_cast<uint32_t>(uxTaskGetStackHighWaterMark(nullptr)) * sizeof(StackType_t);
  Serial.println("========================================");
  Serial.println("LilyOS 0.6.0 (audio-input) Boot Telemetry");
  Serial.println("========================================");
  Serial.printf("Reset:    %s | LoopStackMinFree: %lu B (of 16384 B)\n",
                resetReasonName(esp_reset_reason()),
                static_cast<unsigned long>(stackFreeBytes));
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
  Serial.println("[LilyOS] Shell + SX1262 + Mesh + GNSS + Audio engines ready");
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
  st.signalBars = lily::radio::RadioService::rssiToSignalBars(rm.instantRssiDbm, rm.enabled);

  st.gpsDetected = gDiag.gps.detected;
  st.gpsBaud = gDiag.gps.baudRate;
  st.gpsOn = (gGps != nullptr) ? gGps->config().enabled : gDiag.gps.detected;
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

  gMesh = new lily::mesh::MeshService();
  if (gMesh != nullptr) {
    gMesh->init(gBsp, gRadio);
    gMesh->setIncomingCallback(onMeshIncoming, nullptr);
  }

  gGps = new lily::gps::GpsService();
  if (gGps != nullptr) {
    gGps->init(gBsp, gDiag.gps.baudRate, gDiag.gps.detected);
    gGps->setBroadcastCallback(onGpsBroadcast, nullptr);
    if (gMesh != nullptr) {
      gMesh->setPositionProvider(lily::gps::GpsService::provideMeshPosition, gGps);
    }
  }

  gAudio = new lily::audio::AudioService();
  if (gAudio != nullptr) {
    gAudio->init(gBsp);
    gAudio->setLocalHourProvider(provideLocalHour, nullptr);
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

  lily::ui::ShellHooks hooks{};
  hooks.onLoraEnabledChanged = onQuickLoraToggle;
  hooks.onListenOnlyChanged = onQuickListenOnlyToggle;
  hooks.onGpsEnabledChanged = onQuickGpsToggle;
  hooks.onSilentChanged = onQuickSilentToggle;
  hooks.onVolumeChanged = onQuickVolumeChange;
  hooks.onKeyPressed = onShellKeyPressed;
  gShell.setHooks(hooks);

  syncStateFromHardware();
  gUsbTransfer.init(gBsp, queryUsbGps, nullptr);
  gShell.init(gBsp, gBridge);

  gBridge.tick(millis());
  logBootTelemetry();
}

void loop() {
  const uint32_t now = millis();

  if (!gPrintedDelayedBanner && (now - gBootMs) >= 2500U) {
    gPrintedDelayedBanner = true;
    logBootTelemetry();
  }

  while (Serial.available() > 0) {
    const int c = Serial.read();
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
    }
  }

  gRadio.tick(now);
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
  gBridge.tick(now);
  gShell.tick(now);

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
    gShell.state().loraOn = gRadio.metrics().enabled;
    gShell.state().signalBars = lily::radio::RadioService::rssiToSignalBars(
        gRadio.metrics().rxCount > 0 ? gRadio.metrics().lastRssiDbm
                                     : gRadio.metrics().instantRssiDbm,
        gRadio.metrics().enabled);
    gShell.refreshStatusBar();
  }

  delay(5);
}
