#include <Arduino.h>
#include <cstdio>
#include <cstring>
#include <esp_heap_caps.h>
#include "lily/bsp/bsp.hpp"
#include "lily/ui/home_screen.hpp"
#include "lily/ui/lvgl_bridge.hpp"
#include "lily/ui/screen.hpp"

namespace {

lily::bsp::Bsp gBsp;
lily::bsp::BspDiagReport gDiag{};
lily::ui::LvglBridge gBridge;
lily::ui::ScreenManager gShell;

uint32_t gBootMs = 0;
uint32_t gLastBatMs = 0;
bool gPrintedDelayedBanner = false;

void logBootTelemetry() {
  Serial.println("========================================");
  Serial.println("LilyOS 0.2.0 (ui-kit) Boot Telemetry");
  Serial.println("========================================");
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
  Serial.printf("Keyboard: %s (bl=%u%%) | Battery: %u mV (%u%% chg=%s)\n",
                gDiag.keyboardOk ? "OK" : "FAIL", gBsp.keyboard().configuredBacklightPct(),
                gDiag.battery.millivolts, gDiag.battery.percent,
                gDiag.battery.chargingGuess ? "yes" : "no");
  Serial.printf("Storage:  LittleFS=%s (%llu KB) | SD=%s (%llu MB free, /apps=%s)\n",
                gDiag.storage.littlefsMounted ? "OK" : "FAIL",
                static_cast<unsigned long long>(gDiag.storage.littlefsTotalBytes / 1024ULL),
                gDiag.storage.sdMounted ? "OK" : "NO_CARD",
                static_cast<unsigned long long>(gDiag.storage.sdFreeBytes() / (1024ULL * 1024ULL)),
                gDiag.storage.sdHasAppsDir ? "yes" : "no");
  Serial.printf("Radios:   SX1262=%s (0x%04X) | GPS=%s (%lu baud)\n",
                gDiag.sx1262.responsive ? "OK" : "FAIL", gDiag.sx1262.syncWordReg,
                gDiag.gps.detected ? "OK" : "NO_NMEA",
                static_cast<unsigned long>(gDiag.gps.baudRate));
  Serial.println("[LilyOS] Shell mounted on Home (320x240 LVGL 9)");
  Serial.println("========================================");
}

void syncStateFromDiag() {
  auto& st = gShell.state();
  st.batteryPct = gDiag.battery.percent;
  st.batteryCharging = gDiag.battery.chargingGuess;
  st.sdMounted = gDiag.storage.sdMounted;
  st.sdFreeMb = static_cast<uint32_t>(gDiag.storage.sdFreeBytes() / (1024ULL * 1024ULL));
  st.flashMb = static_cast<uint32_t>(gDiag.flashBytes / (1024UL * 1024UL));
  st.psramMb = static_cast<uint32_t>(gDiag.psramBytes / (1024UL * 1024UL));
  st.sx1262Ok = gDiag.sx1262.responsive;
  st.gpsDetected = gDiag.gps.detected;
  st.gpsBaud = gDiag.gps.baudRate;
  st.gpsOn = gDiag.gps.detected;
  st.loraOn = gDiag.sx1262.responsive;

  // Quick check if boot GPS probe captured an active RMC sentence ($GNRMC,hhmmss.ss,A,...)
  if (gDiag.gps.detected && std::strncmp(gDiag.gps.sampleSentence + 3, "RMC,", 4) == 0) {
    const char* p = gDiag.gps.sampleSentence + 7;
    if (p[0] >= '0' && p[0] <= '2' && p[1] >= '0' && p[1] <= '9' && p[2] >= '0' && p[2] <= '5' &&
        p[3] >= '0' && p[3] <= '9') {
      snprintf(st.clockStr, sizeof(st.clockStr), "%c%c:%c%c", p[0], p[1], p[2], p[3]);
    }
    const char* comma = std::strchr(p, ',');
    if (comma != nullptr && comma[1] == 'A') {
      st.gpsFix = true;
      st.gpsSats = 8;
    }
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

  const auto bridgeErr = gBridge.init(gBsp);
  if (bridgeErr != lily::core::Error::Ok) {
    Serial.printf("[E] LvglBridge init failed: %s\n", lily::core::errorToString(bridgeErr));
    return;
  }

  lily::ui::registerBuiltinScreens(gShell);
  syncStateFromDiag();
  gShell.init(gBsp, gBridge);

  // Render first frame immediately so screen wakes crisp on Home
  gBridge.tick(millis());
  logBootTelemetry();
}

void loop() {
  const uint32_t now = millis();

  if (!gPrintedDelayedBanner && (now - gBootMs) >= 2500U) {
    gPrintedDelayedBanner = true;
    logBootTelemetry();
  }

  gBridge.tick(now);
  gShell.tick(now);

  if ((now - gLastBatMs) >= 3000U) {
    gLastBatMs = now;
    gDiag.battery = gBsp.power().readBattery();
    gShell.state().batteryPct = gDiag.battery.percent;
    gShell.state().batteryCharging = gDiag.battery.chargingGuess;
    gShell.refreshStatusBar();
  }

  delay(5);
}
