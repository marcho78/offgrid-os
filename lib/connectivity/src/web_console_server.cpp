#include "lily/conn/web_console_server.hpp"

#include <Arduino.h>
#include <ESPmDNS.h>
#include <Preferences.h>
#include <SD.h>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <esp_heap_caps.h>
#include <esp_random.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include "lily/conn/web_console_assets.hpp"
#include "lily/core/radio_regions.hpp"

namespace lily::conn {

namespace {

constexpr const char* kNvsNs = "lilyos";
constexpr const char* kNvsWebKey = "web_v1";

struct JsonWriter {
  char* buf;
  size_t cap;
  size_t pos;

  void append(const char* s) {
    if (s == nullptr || pos + 1 >= cap) return;
    while (*s != '\0' && pos + 1 < cap) {
      buf[pos++] = *s++;
    }
    buf[pos] = '\0';
  }

  void appendf(const char* fmt, ...) {
    if (pos + 1 >= cap) return;
    va_list ap;
    va_start(ap, fmt);
    const int n = vsnprintf(buf + pos, cap - pos, fmt, ap);
    va_end(ap);
    if (n > 0) {
      const size_t avail = cap - pos - 1;
      pos += (static_cast<size_t>(n) < avail) ? static_cast<size_t>(n) : avail;
      buf[pos] = '\0';
    }
  }

  void appendQuoted(const char* s) {
    append("\"");
    if (pos + 2 < cap) {
      const size_t n = core::web::jsonEscape(s ? s : "", buf + pos, cap - pos - 1);
      pos += n;
      buf[pos] = '\0';
    }
    append("\"");
  }
};

void bytesToHex(const uint8_t* src, size_t len, char* dst, size_t dstCap) {
  static const char kHex[] = "0123456789abcdef";
  size_t w = 0;
  for (size_t i = 0; i < len && w + 2 < dstCap; ++i) {
    dst[w++] = kHex[(src[i] >> 4) & 0x0FU];
    dst[w++] = kHex[src[i] & 0x0FU];
  }
  dst[w] = '\0';
}

}  // namespace

core::Error WebConsoleServer::init(bsp::Bsp& bsp,
                                   radio::RadioService& radio,
                                   mesh::MeshService& mesh,
                                   gps::GpsService& gps,
                                   audio::AudioService& audio,
                                   WifiService& wifi,
                                   BleService& ble,
                                   CompanionBridge& companion,
                                   const WebConsoleHooks& hooks) {
  if (initialized_) return core::Error::Ok;
  bsp_ = &bsp;
  radio_ = &radio;
  mesh_ = &mesh;
  gps_ = &gps;
  audio_ = &audio;
  wifi_ = &wifi;
  ble_ = &ble;
  companion_ = &companion;
  hooks_ = hooks;

  loadConfigFromNvs();
  rotateSessionToken();
  initialized_ = true;
  ++revision_;
  return core::Error::Ok;
}

void WebConsoleServer::loadConfigFromNvs() {
  Preferences prefs;
  if (!prefs.begin(kNvsNs, false)) {
    config_ = core::web::defaultWebConsoleConfig();
    return;
  }
  core::web::WebConsoleConfig raw{};
  if (prefs.isKey(kNvsWebKey) &&
      prefs.getBytes(kNvsWebKey, &raw, sizeof(raw)) == sizeof(raw)) {
    config_ = core::web::sanitizeWebConsoleConfig(raw);
  } else {
    config_ = core::web::defaultWebConsoleConfig();
    prefs.putBytes(kNvsWebKey, &config_, sizeof(config_));
  }
  prefs.end();
}

void WebConsoleServer::saveConfigToNvs() const {
  Preferences prefs;
  if (!prefs.begin(kNvsNs, false)) return;
  prefs.putBytes(kNvsWebKey, &config_, sizeof(config_));
  prefs.end();
}

void WebConsoleServer::rotateSessionToken() {
  uint8_t rnd[16]{};
  esp_fill_random(rnd, sizeof(rnd));
  bytesToHex(rnd, sizeof(rnd), sessionToken_, sizeof(sessionToken_));
}

core::Error WebConsoleServer::applyConfig(const core::web::WebConsoleConfig& cfg, bool saveToNvs) {
  const bool hostChanged = (std::strcmp(config_.hostname, cfg.hostname) != 0);
  const bool pinChanged =
      (config_.pinEnabled != cfg.pinEnabled) || (std::strcmp(config_.pin, cfg.pin) != 0);
  config_ = core::web::sanitizeWebConsoleConfig(cfg);
  if (saveToNvs) {
    saveConfigToNvs();
  }
  if (pinChanged) {
    rotateSessionToken();
  }
  if (!config_.enabled && running_) {
    stopServer();
  } else if (running_ && hostChanged) {
    MDNS.end();
    mdnsActive_ = MDNS.begin(config_.hostname);
    if (mdnsActive_) {
      MDNS.addService("http", "tcp", 80);
    }
  }
  if (!config_.mirrorEnabled) {
    releaseMirrorResources();
  }
  ++revision_;
  return core::Error::Ok;
}

core::Error WebConsoleServer::setEnabled(bool enabled) {
  if (config_.enabled == enabled) return core::Error::Ok;
  auto next = config_;
  next.enabled = enabled;
  return applyConfig(next, true);
}

core::Error WebConsoleServer::setPinEnabled(bool enabled) {
  if (config_.pinEnabled == enabled) return core::Error::Ok;
  auto next = config_;
  next.pinEnabled = enabled;
  return applyConfig(next, true);
}

core::Error WebConsoleServer::setMirrorEnabled(bool enabled) {
  if (config_.mirrorEnabled == enabled) return core::Error::Ok;
  auto next = config_;
  next.mirrorEnabled = enabled;
  return applyConfig(next, true);
}

void WebConsoleServer::releaseMirrorResources() {
  mirrorSessionActive_ = false;
  if (hooks_.lvgl != nullptr) {
    hooks_.lvgl->setMirrorCaptureEnabled(false);
  }
  if (mirrorEncBuf_ != nullptr) {
    heap_caps_free(mirrorEncBuf_);
    mirrorEncBuf_ = nullptr;
  }
}

void WebConsoleServer::formatUrl(char* out, size_t outCap) const {
  if (out == nullptr || outCap == 0) return;
  if (wifi_ != nullptr && wifi_->hasConsoleNetwork()) {
    snprintf(out, outCap, "http://%s/", wifi_->activeConsoleIp());
  } else {
    snprintf(out, outCap, "http://%s.local/", config_.hostname);
  }
}

void WebConsoleServer::formatMdnsUrl(char* out, size_t outCap) const {
  if (out == nullptr || outCap == 0) return;
  snprintf(out, outCap, "http://%s.local/", config_.hostname);
}

void WebConsoleServer::registerRoutes() {
  if (routesRegistered_) return;

  static const char* kCollectHeaders[] = {"Cookie", "X-OffGrid-Token"};
  server_.collectHeaders(kCollectHeaders, 2);

  server_.on("/", HTTP_GET, [this]() { handleRoot(); });
  server_.on("/index.html", HTTP_GET, [this]() { handleRoot(); });
  server_.on("/manifest.webmanifest", HTTP_GET, [this]() { handleManifest(); });
  server_.on("/icon.svg", HTTP_GET, [this]() { handleIcon(); });

  server_.on("/api/v1/auth/status", HTTP_GET, [this]() { handleAuthStatus(); });
  server_.on("/api/v1/auth/login", HTTP_POST, [this]() { handleAuthLogin(); });
  server_.on("/api/v1/auth/logout", HTTP_POST, [this]() { handleAuthLogout(); });

  server_.on("/api/v1/status", HTTP_GET, [this]() { handleStatus(); });
  server_.on("/api/v1/radio/meta", HTTP_GET, [this]() { handleRadioMeta(); });
  server_.on("/api/v1/radio/packets", HTTP_GET, [this]() { handleRadioPackets(); });
  server_.on("/api/v1/radio/switch", HTTP_POST, [this]() { handleRadioSwitch(); });
  server_.on("/api/v1/radio/config", HTTP_POST, [this]() { handleRadioConfig(); });
  server_.on("/api/v1/radio/ping", HTTP_POST, [this]() { handleRadioPing(); });

  server_.on("/api/v1/settings/device", HTTP_POST, [this]() { handleDeviceSettings(); });
  server_.on("/api/v1/settings/audio", HTTP_POST, [this]() { handleAudioSettings(); });
  server_.on("/api/v1/settings/gps", HTTP_POST, [this]() { handleGpsSettings(); });

  server_.on("/api/v1/connectivity/wifi/scan", HTTP_GET, [this]() { handleWifiScan(); });
  server_.on("/api/v1/connectivity/wifi", HTTP_POST, [this]() { handleWifiAction(); });
  server_.on("/api/v1/connectivity/ble", HTTP_POST, [this]() { handleBleAction(); });
  server_.on("/api/v1/web/config", HTTP_POST, [this]() { handleWebConfig(); });
  server_.on("/api/v1/system/action", HTTP_POST, [this]() { handleSystemAction(); });
  server_.on("/api/v1/mirror/frame", HTTP_GET, [this]() { handleMirrorFrame(); });
  server_.on("/api/v1/mirror/input", HTTP_POST, [this]() { handleMirrorInput(); });

  server_.on("/api/v1/mesh/state", HTTP_GET, [this]() { handleMeshState(); });
  server_.on("/api/v1/mesh/send", HTTP_POST, [this]() { handleMeshSend(); });
  server_.on("/api/v1/mesh/read", HTTP_POST, [this]() { handleMeshRead(); });
  server_.on("/api/v1/mesh/channels", HTTP_POST, [this]() { handleMeshChannels(); });

  server_.on("/api/v1/map/meta", HTTP_GET, [this]() { handleMapMeta(); });
  server_.on("/api/v1/map/tile", HTTP_GET, [this]() { handleMapTile(); });
  server_.on("/api/v1/map/broadcast", HTTP_POST, [this]() { handleMapBroadcast(); });

  server_.onNotFound([this]() {
    if (server_.uri().startsWith("/api/")) {
      sendErrJson(404, "NOT_FOUND", "Unknown API route");
    } else {
      handleRoot();
    }
  });

  routesRegistered_ = true;
}

void WebConsoleServer::startServer() {
  if (running_) return;
  registerRoutes();
  server_.begin();
  running_ = true;

  MDNS.end();
  mdnsActive_ = MDNS.begin(config_.hostname);
  if (mdnsActive_) {
    MDNS.addService("http", "tcp", 80);
  }
  ++revision_;
  Serial.printf("[WEB] Off Grid OS Console ready: http://%s/ & http://%s.local/ (mDNS=%d pin=%d)\n",
                wifi_ ? wifi_->activeConsoleIp() : "0.0.0.0", config_.hostname,
                mdnsActive_ ? 1 : 0, config_.pinEnabled ? 1 : 0);
}

void WebConsoleServer::stopServer() {
  if (!running_) return;
  releaseMirrorResources();
  if (mdnsActive_) {
    MDNS.end();
    mdnsActive_ = false;
  }
  server_.stop();
  running_ = false;
  ++revision_;
  Serial.println("[WEB] Off Grid OS Console stopped");
}

void WebConsoleServer::tick(uint32_t nowMs) {
  if (!initialized_) return;

  if (pendingReboot_ && static_cast<int32_t>(nowMs - rebootAtMs_) >= 0) {
    pendingReboot_ = false;
    Serial.println("[WEB] Rebooting T-Deck Plus...");
    delay(40);
    ESP.restart();
  }

  const bool shouldRun = config_.enabled && (wifi_ != nullptr && wifi_->hasConsoleNetwork());
  if (shouldRun && !running_) {
    startServer();
  } else if (!shouldRun && running_) {
    stopServer();
  }

  if (running_) {
    server_.handleClient();
  }

  // Auto-release 300 KB PSRAM mirror buffers if no browser polled in 20 seconds
  if (mirrorSessionActive_ && (nowMs - lastMirrorActivityMs_) >= 20000U) {
    releaseMirrorResources();
  }
}

bool WebConsoleServer::isAuthenticated() {
  if (!config_.pinEnabled) return true;
  if (server_.hasHeader("X-OffGrid-Token")) {
    const String hdr = server_.header("X-OffGrid-Token");
    if (core::web::verifyConstantTime(hdr.c_str(), sessionToken_)) {
      return true;
    }
  }
  if (server_.hasHeader("Cookie")) {
    const String ck = server_.header("Cookie");
    char tok[48]{};
    if (core::web::extractCookieToken(ck.c_str(), tok, sizeof(tok)) &&
        core::web::verifyConstantTime(tok, sessionToken_)) {
      return true;
    }
  }
  return false;
}

bool WebConsoleServer::requireAuth() {
  if (isAuthenticated()) return true;
  sendErrJson(401, "UNAUTHORIZED", "PIN required");
  return false;
}

void WebConsoleServer::sendJson(int code, const char* body) {
  server_.sendHeader("Cache-Control", "no-store");
  server_.send(code, "application/json", body);
}

void WebConsoleServer::sendOkJson() {
  sendJson(200, "{\"ok\":true}");
}

void WebConsoleServer::sendErrJson(int code, const char* errCode, const char* msg) {
  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  j.append("{\"error\":{\"code\":");
  j.appendQuoted(errCode);
  j.append(",\"message\":");
  j.appendQuoted(msg);
  j.append("}}");
  sendJson(code, jsonBuf_);
}

// ============================================================================
// Static PWA Assets (zero-copy Flash streaming)
// ============================================================================

void WebConsoleServer::handleRoot() {
  ++reqCount_;
  server_.sendHeader("Content-Encoding", "gzip");
  server_.sendHeader("Cache-Control", "no-cache");
  server_.send_P(200, "text/html; charset=utf-8",
                 reinterpret_cast<const char*>(kWebConsoleHtmlGz), kWebConsoleHtmlGz_len);
}

void WebConsoleServer::handleManifest() {
  ++reqCount_;
  server_.sendHeader("Cache-Control", "max-age=3600");
  server_.send(200, "application/manifest+json", kWebConsoleManifestJson);
}

void WebConsoleServer::handleIcon() {
  ++reqCount_;
  server_.sendHeader("Cache-Control", "max-age=86400");
  server_.send(200, "image/svg+xml", kWebConsoleIconSvg);
}

// ============================================================================
// Auth Routes
// ============================================================================

void WebConsoleServer::handleAuthStatus() {
  ++reqCount_;
  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  j.appendf("{\"pinRequired\":%s,\"authenticated\":%s,\"hostname\":",
            config_.pinEnabled ? "true" : "false", isAuthenticated() ? "true" : "false");
  j.appendQuoted(config_.hostname);
  j.append(",\"deviceName\":");
  j.appendQuoted(bsp_ ? bsp_->settings().nodeName : "OffGrid");
  j.append("}");
  sendJson(200, jsonBuf_);
}

void WebConsoleServer::handleAuthLogin() {
  ++reqCount_;
  if (!config_.pinEnabled) {
    sendOkJson();
    return;
  }
  const String body = server_.arg("plain");
  char pinIn[16]{};
  if (!core::web::jsonGetString(body.c_str(), body.length(), "pin", pinIn, sizeof(pinIn)) ||
      !core::web::verifyConstantTime(pinIn, config_.pin)) {
    sendErrJson(401, "INVALID_PIN", "Incorrect console PIN");
    return;
  }
  char cookie[96];
  snprintf(cookie, sizeof(cookie), "offgrid_sid=%s; Path=/; HttpOnly; SameSite=Strict",
           sessionToken_);
  server_.sendHeader("Set-Cookie", cookie);
  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  j.append("{\"ok\":true,\"token\":");
  j.appendQuoted(sessionToken_);
  j.append("}");
  sendJson(200, jsonBuf_);
}

void WebConsoleServer::handleAuthLogout() {
  ++reqCount_;
  rotateSessionToken();
  server_.sendHeader("Set-Cookie", "offgrid_sid=; Path=/; Max-Age=0; HttpOnly; SameSite=Strict");
  sendOkJson();
}

// ============================================================================
// Full Live Telemetry & Settings Snapshot
// ============================================================================

void WebConsoleServer::handleStatus() {
  ++reqCount_;
  if (!requireAuth()) return;

  const auto& st = bsp_->settings();
  const auto bat = bsp_->power().readBattery();
  const auto& rc = radio_->config();
  const auto& rm = radio_->metrics();
  const auto& gc = gps_->config();
  const auto& gs = gps_->snapshot();
  const auto& ac = audio_->config();
  const auto& id = mesh_->identity();

  const uint32_t freeIntKb =
      static_cast<uint32_t>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024UL);
  const uint32_t freePsramKb =
      static_cast<uint32_t>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024UL);
  const uint32_t stackFreeB = static_cast<uint32_t>(uxTaskGetStackHighWaterMark(nullptr));

  char mtIdStr[16];
  snprintf(mtIdStr, sizeof(mtIdStr), "!%08lx", static_cast<unsigned long>(id.meshtasticNodeId));
  char edHex[68]{};
  bytesToHex(id.ed25519Pub, 32, edHex, sizeof(edHex));
  char xHex[68]{};
  bytesToHex(id.x25519Pub, 32, xHex, sizeof(xHex));

  if (lastStorageStatMs_ == 0 || (millis() - lastStorageStatMs_) >= 15000U) {
    cachedStorage_ = bsp_->storage().stats();
    lastStorageStatMs_ = millis();
  }
  const uint32_t lfsFreeKb =
      cachedStorage_.littlefsMounted &&
              cachedStorage_.littlefsTotalBytes >= cachedStorage_.littlefsUsedBytes
          ? static_cast<uint32_t>(
                (cachedStorage_.littlefsTotalBytes - cachedStorage_.littlefsUsedBytes) / 1024ULL)
          : 0U;
  const uint32_t sdFreeMb =
      cachedStorage_.sdMounted ? static_cast<uint32_t>(cachedStorage_.sdFreeBytes() / (1024ULL * 1024ULL))
                               : 0U;

  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  j.append("{\"device\":{");
  j.append("\"version\":\"0.8.0\",\"brand\":\"Off Grid OS\",\"author\":\"Devsec AI\",\"nodeName\":");
  j.appendQuoted(st.nodeName);
  j.appendf(",\"uptimeSec\":%lu,\"freeInternalKb\":%lu,\"freePsramKb\":%lu,\"stackMinFreeB\":%lu",
            static_cast<unsigned long>(millis() / 1000UL), static_cast<unsigned long>(freeIntKb),
            static_cast<unsigned long>(freePsramKb), static_cast<unsigned long>(stackFreeB));
  j.appendf(",\"littlefsFreeKb\":%lu,\"sdReady\":%s,\"sdFreeMb\":%lu",
            static_cast<unsigned long>(lfsFreeKb),
            cachedStorage_.sdMounted ? "true" : "false",
            static_cast<unsigned long>(sdFreeMb));
  j.appendf(",\"battery\":{\"pct\":%u,\"volts\":%.2f,\"charging\":%s}",
            static_cast<unsigned>(bat.percent), static_cast<double>(bat.millivolts) / 1000.0,
            bat.chargingGuess ? "true" : "false");
  j.append("},\"radio\":{");
  j.appendf("\"enabled\":%s,\"listenOnly\":%s,\"profile\":%u,\"profileName\":",
            rm.enabled ? "true" : "false", rm.listenOnly ? "true" : "false",
            static_cast<unsigned>(rc.profile));
  j.appendQuoted(core::profileName(rc.profile));
  j.appendf(",\"region\":%u,\"regionName\":", static_cast<unsigned>(rc.region));
  j.appendQuoted(core::regionInfo(rc.region).code);
  j.appendf(",\"preset\":%u,\"presetName\":", static_cast<unsigned>(rc.preset));
  j.appendQuoted(core::presetInfo(rc.preset).shortName);
  j.appendf(",\"freqKhz\":%lu,\"bwHz\":%lu,\"sf\":%u,\"crDenom\":%u,\"txPowerDbm\":%d,"
            "\"preambleLen\":%u,\"syncWord\":%u,\"channelSlot\":%u,"
            "\"crcEnabled\":%s,\"invertIq\":%s,\"boostedRxGain\":%s,\"powerSaveRx\":%s,"
            "\"rxCount\":%lu,\"txCount\":%lu,\"crcErrCount\":%lu,"
            "\"instantRssiDbm\":%.1f,\"lastRssiDbm\":%.1f,\"lastSnrDb\":%.1f,\"rssiHistory\":[",
            static_cast<unsigned long>(rc.freqKhz), static_cast<unsigned long>(rc.bwHz),
            static_cast<unsigned>(rc.sf), static_cast<unsigned>(rc.crDenom),
            static_cast<int>(rc.txPowerDbm), static_cast<unsigned>(rc.preambleLen),
            static_cast<unsigned>(rc.syncWord), static_cast<unsigned>(rc.channelSlot),
            rc.crcEnabled ? "true" : "false", rc.invertIq ? "true" : "false",
            rc.boostedRxGain ? "true" : "false", rc.powerSaveRx ? "true" : "false",
            static_cast<unsigned long>(rm.rxCount), static_cast<unsigned long>(rm.txCount),
            static_cast<unsigned long>(rm.crcErrCount), static_cast<double>(rm.instantRssiDbm),
            static_cast<double>(rm.lastRssiDbm), static_cast<double>(rm.lastSnrDb));
  int8_t hist[48]{};
  const size_t hn = radio_->copyRssiHistory(hist, 48);
  for (size_t i = 0; i < hn; ++i) {
    j.appendf("%s%d", i ? "," : "", static_cast<int>(hist[i]));
  }
  j.append("],\"savedProfiles\":[");
  for (size_t i = 0; i < 3; ++i) {
    const auto& sp = radio_->savedProfileConfig(static_cast<core::RadioProfile>(i));
    j.appendf("%s{\"profile\":%u,\"region\":%u,\"preset\":%u,\"freqKhz\":%lu,\"bwHz\":%lu,"
              "\"sf\":%u,\"crDenom\":%u,\"txPowerDbm\":%d,\"preambleLen\":%u,\"syncWord\":%u,"
              "\"channelSlot\":%u}",
              i ? "," : "", static_cast<unsigned>(sp.profile), static_cast<unsigned>(sp.region),
              static_cast<unsigned>(sp.preset), static_cast<unsigned long>(sp.freqKhz),
              static_cast<unsigned long>(sp.bwHz), static_cast<unsigned>(sp.sf),
              static_cast<unsigned>(sp.crDenom), static_cast<int>(sp.txPowerDbm),
              static_cast<unsigned>(sp.preambleLen), static_cast<unsigned>(sp.syncWord),
              static_cast<unsigned>(sp.channelSlot));
  }
  j.append("]},\"mesh\":{");
  j.append("\"meshtasticId\":");
  j.appendQuoted(mtIdStr);
  j.append(",\"ed25519PubHex\":");
  j.appendQuoted(edHex);
  j.append(",\"x25519PubHex\":");
  j.appendQuoted(xHex);
  j.appendf(",\"channelCount\":%u,\"peerCount\":%u,\"msgCount\":%u,\"unread\":%u,"
            "\"revision\":%lu,\"activeProtocol\":%u},",
            static_cast<unsigned>(mesh_->channelCount()), static_cast<unsigned>(mesh_->peerCount()),
            static_cast<unsigned>(mesh_->messageCount()),
            static_cast<unsigned>(mesh_->totalUnreadCount()),
            static_cast<unsigned long>(mesh_->revision()),
            static_cast<unsigned>(mesh_->activeProtocol()));

  j.append("\"gps\":{");
  j.appendf("\"detected\":%s,\"enabled\":%s,\"chip\":", gps_->isDetected() ? "true" : "false",
            gc.enabled ? "true" : "false");
  j.appendQuoted(gps_->chipName());
  j.appendf(",\"hasFix\":%s,\"fixMode\":%u,\"lat\":%.6f,\"lon\":%.6f,\"altM\":%.1f,"
            "\"satsUsed\":%u,\"satsInView\":%u,\"config\":{\"enabled\":%s,"
            "\"constellationMask\":%u,\"powerMode\":%u,\"updateRateSec\":%u,"
            "\"broadcastPosition\":%s,\"broadcastIntervalMin\":%u,\"preciseLocation\":%s,"
            "\"coordFormat\":%u,\"imperialUnits\":%s,\"syncClockFromGps\":%s,"
            "\"tzOffsetMinutes\":%d}},",
            gs.hasFix ? "true" : "false", static_cast<unsigned>(gs.fixMode),
            static_cast<double>(gs.latE7) / 1e7, static_cast<double>(gs.lonE7) / 1e7,
            static_cast<double>(gs.altitudeM), static_cast<unsigned>(gs.satsUsed),
            static_cast<unsigned>(gs.satCount), gc.enabled ? "true" : "false",
            static_cast<unsigned>(gc.constellationMask), static_cast<unsigned>(gc.powerMode),
            static_cast<unsigned>(gc.updateRateSec), gc.broadcastPosition ? "true" : "false",
            static_cast<unsigned>(gc.broadcastIntervalMin), gc.preciseLocation ? "true" : "false",
            static_cast<unsigned>(gc.coordFormat), gc.imperialUnits ? "true" : "false",
            gc.syncClockFromGps ? "true" : "false", static_cast<int>(gc.tzOffsetMinutes));

  j.append("\"audio\":{");
  j.appendf("\"speakerReady\":%s,\"micDetected\":%s,\"volumePct\":%u,\"silent\":%s,"
            "\"keyClicks\":%s,\"quietHours\":%s,\"config\":{\"msgTone\":%u,\"channelTone\":%u,"
            "\"quietStartHour\":%u,\"quietEndHour\":%u,\"keyRepeat\":%u,\"symbolLock\":%s}},",
            audio_->speakerReady() ? "true" : "false", audio_->micDetected() ? "true" : "false",
            static_cast<unsigned>(st.volumePct), audio_->isSilent() ? "true" : "false",
            st.keyClicks ? "true" : "false", st.quietHours ? "true" : "false",
            static_cast<unsigned>(ac.msgTone), static_cast<unsigned>(ac.channelTone),
            static_cast<unsigned>(ac.quietStartHour), static_cast<unsigned>(ac.quietEndHour),
            static_cast<unsigned>(ac.keyRepeat), ac.symbolLock ? "true" : "false");

  j.append("\"connectivity\":{\"wifi\":{");
  j.appendf("\"enabled\":%s,\"connected\":%s,\"ssid\":", wifi_->isEnabled() ? "true" : "false",
            wifi_->isConnected() ? "true" : "false");
  j.appendQuoted(wifi_->connectedSsid());
  j.append(",\"ip\":");
  j.appendQuoted(wifi_->ipAddress());
  j.appendf(",\"rssi\":%d,\"autoConnect\":%s,\"ntpSynced\":%s,\"status\":",
            static_cast<int>(wifi_->rssiDbm()), wifi_->config().autoConnect ? "true" : "false",
            wifi_->ntpSynced() ? "true" : "false");
  j.appendQuoted(wifi_->statusText());
  j.appendf(",\"softApActive\":%s,\"softApSsid\":", wifi_->isSoftApActive() ? "true" : "false");
  j.appendQuoted(wifi_->softApSsid());
  j.append(",\"softApIp\":");
  j.appendQuoted(wifi_->softApIp());
  j.appendf(",\"softApClients\":%u,\"savedSsids\":[", static_cast<unsigned>(wifi_->softApClients()));
  for (size_t i = 0; i < wifi_->config().savedCount; ++i) {
    if (i > 0) j.append(",");
    j.appendQuoted(wifi_->config().saved[i].ssid);
  }
  j.append("]},\"ble\":{");
  j.appendf("\"enabled\":%s,\"profile\":%u,\"profileName\":", ble_->isEnabled() ? "true" : "false",
            static_cast<unsigned>(ble_->profile()));
  j.appendQuoted(bleProfileName(ble_->profile()));
  j.append(",\"name\":");
  j.appendQuoted(ble_->advertisedName());
  j.appendf(",\"connected\":%s,\"bonds\":%u,\"status\":",
            ble_->isClientConnected() ? "true" : "false",
            static_cast<unsigned>(ble_->bondedCount()));
  j.appendQuoted(ble_->statusText());
  j.append("},\"companion\":{");
  j.appendf("\"tcpActive\":%s,\"mcTcpConn\":%s,\"mtTcpConn\":%s,\"rxCmds\":%lu,\"txResps\":%lu},",
            companion_->tcpServerActive() ? "true" : "false",
            companion_->mcTcpConnected() ? "true" : "false",
            companion_->mtTcpConnected() ? "true" : "false",
            static_cast<unsigned long>(companion_->rxCmdCount()),
            static_cast<unsigned long>(companion_->txRespCount()));
  j.append("\"web\":{");
  j.appendf("\"enabled\":%s,\"pinEnabled\":%s,\"mirrorEnabled\":%s,\"mirrorActive\":%s,\"hostname\":",
            config_.enabled ? "true" : "false", config_.pinEnabled ? "true" : "false",
            config_.mirrorEnabled ? "true" : "false", mirrorSessionActive_ ? "true" : "false");
  j.appendQuoted(config_.hostname);
  j.appendf(",\"apPassSet\":%s}},", config_.apPass[0] != '\0' ? "true" : "false");

  j.append("\"settings\":{");
  j.appendf("\"displayBrightnessPct\":%u,\"displayTimeoutSec\":%u,\"kbBrightnessPct\":%u,"
            "\"kbTimeoutSec\":%u,\"kbAutoCap\":%s,\"kbDoubleSpacePeriod\":%s,"
            "\"trackballSpeed\":%u,\"trackballAccel\":%s,\"trackballHoldMs\":%u,"
            "\"volumePct\":%u,\"keyClicks\":%s,\"quietHours\":%s,\"nodeName\":",
            static_cast<unsigned>(st.displayBrightnessPct),
            static_cast<unsigned>(st.displayTimeoutSec), static_cast<unsigned>(st.kbBrightnessPct),
            static_cast<unsigned>(st.kbTimeoutSec), st.kbAutoCap ? "true" : "false",
            st.kbDoubleSpacePeriod ? "true" : "false", static_cast<unsigned>(st.trackballSpeed),
            st.trackballAccel ? "true" : "false", static_cast<unsigned>(st.trackballHoldMs),
            static_cast<unsigned>(st.volumePct), st.keyClicks ? "true" : "false",
            st.quietHours ? "true" : "false");
  j.appendQuoted(st.nodeName);
  j.append("}}");

  sendJson(200, jsonBuf_);
}

// ============================================================================
// Radio Metadata, Packet Log, 1-Tap Switcher & Full Config
// ============================================================================

void WebConsoleServer::handleRadioMeta() {
  ++reqCount_;
  if (!requireAuth()) return;

  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  j.append("{\"regions\":[");
  for (size_t i = 0; i < core::regionCount(); ++i) {
    const auto& r = core::regionInfo(static_cast<core::RegionId>(i));
    j.appendf("%s{\"id\":%u,\"code\":", i ? "," : "", static_cast<unsigned>(r.id));
    j.appendQuoted(r.code);
    j.append(",\"label\":");
    j.appendQuoted(r.label);
    j.appendf(",\"startKhz\":%lu,\"endKhz\":%lu,\"maxPwr\":%d}",
              static_cast<unsigned long>(r.freqStartKhz), static_cast<unsigned long>(r.freqEndKhz),
              static_cast<int>(r.maxPowerDbm));
  }
  j.append("],\"presets\":[");
  for (size_t i = 0; i < core::presetCount(); ++i) {
    const auto& p = core::presetInfo(static_cast<core::ModemPresetId>(i));
    uint32_t defFreq = p.fixedFreqKhz;
    if (!p.hasFixedRegionFreq && p.profile == core::RadioProfile::Meshtastic) {
      defFreq = core::computeMeshtasticSlotFreqKhz(core::RegionId::US, p.bwHz, 0,
                                                   p.presetChannelName);
    }
    j.appendf("%s{\"id\":%u,\"profile\":%u,\"name\":", i ? "," : "", static_cast<unsigned>(p.id),
              static_cast<unsigned>(p.profile));
    j.appendQuoted(p.shortName);
    j.appendf(",\"sf\":%u,\"bwHz\":%lu,\"crDenom\":%u,\"preambleLen\":%u,\"syncWord\":%u,"
              "\"defaultFreqKhz\":%lu,\"fixedRegion\":%d}",
              static_cast<unsigned>(p.sf), static_cast<unsigned long>(p.bwHz),
              static_cast<unsigned>(p.crDenom), static_cast<unsigned>(p.preambleLen),
              static_cast<unsigned>(p.syncWord), static_cast<unsigned long>(defFreq),
              p.hasFixedRegionFreq ? static_cast<int>(p.fixedRegion) : -1);
  }
  j.append("]}");
  sendJson(200, jsonBuf_);
}

void WebConsoleServer::handleRadioPackets() {
  ++reqCount_;
  if (!requireAuth()) return;

  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  j.append("{\"packets\":[");
  const size_t n = radio_->packetLogCount();
  for (size_t i = 0; i < n; ++i) {
    const auto* p = radio_->packetLogAt(i);
    if (p == nullptr) continue;
    char hex[68]{};
    const size_t hexBytes = p->len < 32 ? p->len : 32;
    bytesToHex(p->data, hexBytes, hex, sizeof(hex));
    j.appendf("%s{\"tx\":%s,\"crcErr\":%s,\"len\":%u,\"rssi\":%.1f,\"snr\":%.1f,\"tsMs\":%lu,\"hex\":",
              i ? "," : "", p->isTx ? "true" : "false", p->crcError ? "true" : "false",
              static_cast<unsigned>(p->len), static_cast<double>(p->rssiDbm),
              static_cast<double>(p->snrDb), static_cast<unsigned long>(p->timestampMs));
    j.appendQuoted(hex);
    j.append("}");
  }
  j.append("]}");
  sendJson(200, jsonBuf_);
}

void WebConsoleServer::handleRadioSwitch() {
  ++reqCount_;
  if (!requireAuth()) return;
  const String body = server_.arg("plain");
  int64_t prof = 0;
  if (!core::web::jsonGetInt(body.c_str(), body.length(), "profile", prof) || prof < 0 ||
      prof > 2) {
    sendErrJson(422, "VALIDATION_ERROR", "profile must be 0 (Meshtastic), 1 (MeshCore), or 2 (Raw)");
    return;
  }
  if (hooks_.onRadioProfileSwitched != nullptr) {
    hooks_.onRadioProfileSwitched(static_cast<uint8_t>(prof), hooks_.ctx);
  } else {
    radio_->switchProfile(static_cast<core::RadioProfile>(prof));
    mesh_->syncDefaultMeshtasticChannel();
  }
  const auto& rc = radio_->config();
  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  j.appendf("{\"ok\":true,\"profile\":%u,\"profileName\":", static_cast<unsigned>(rc.profile));
  j.appendQuoted(core::profileName(rc.profile));
  j.appendf(",\"freqKhz\":%lu}", static_cast<unsigned long>(rc.freqKhz));
  sendJson(200, jsonBuf_);
}

void WebConsoleServer::handleRadioConfig() {
  ++reqCount_;
  if (!requireAuth()) return;
  const String body = server_.arg("plain");
  const char* s = body.c_str();
  const size_t n = body.length();

  core::RadioConfig cfg = radio_->config();
  int64_t iv = 0;
  bool bv = false;

  if (core::web::jsonGetInt(s, n, "profile", iv) && iv >= 0 && iv <= 2) {
    cfg.profile = static_cast<core::RadioProfile>(iv);
  }
  if (core::web::jsonGetInt(s, n, "region", iv) && iv >= 0 &&
      static_cast<size_t>(iv) < core::regionCount()) {
    cfg.region = static_cast<core::RegionId>(iv);
  }
  if (core::web::jsonGetInt(s, n, "preset", iv) && iv >= 0 &&
      static_cast<size_t>(iv) < core::presetCount()) {
    cfg.preset = static_cast<core::ModemPresetId>(iv);
  }
  if (core::web::jsonGetInt(s, n, "freqKhz", iv) && iv >= 150000 && iv <= 960000) {
    cfg.freqKhz = static_cast<uint32_t>(iv);
  }
  if (core::web::jsonGetInt(s, n, "bwHz", iv) && iv > 0) {
    cfg.bwHz = static_cast<uint32_t>(iv);
  }
  if (core::web::jsonGetInt(s, n, "sf", iv) && iv >= 5 && iv <= 12) {
    cfg.sf = static_cast<uint8_t>(iv);
  }
  if (core::web::jsonGetInt(s, n, "crDenom", iv) && iv >= 5 && iv <= 8) {
    cfg.crDenom = static_cast<uint8_t>(iv);
  }
  if (core::web::jsonGetInt(s, n, "txPowerDbm", iv) && iv >= -9 && iv <= 22) {
    cfg.txPowerDbm = static_cast<int8_t>(iv);
  }
  if (core::web::jsonGetInt(s, n, "preambleLen", iv) && iv >= 4 && iv <= 64) {
    cfg.preambleLen = static_cast<uint16_t>(iv);
  }
  if (core::web::jsonGetInt(s, n, "syncWord", iv) && iv >= 0 && iv <= 255) {
    cfg.syncWord = static_cast<uint8_t>(iv);
  }
  if (core::web::jsonGetInt(s, n, "channelSlot", iv) && iv >= 0 && iv <= 104) {
    cfg.channelSlot = static_cast<uint16_t>(iv);
  }
  if (core::web::jsonGetBool(s, n, "crcEnabled", bv)) cfg.crcEnabled = bv;
  if (core::web::jsonGetBool(s, n, "invertIq", bv)) cfg.invertIq = bv;
  if (core::web::jsonGetBool(s, n, "boostedRxGain", bv)) cfg.boostedRxGain = bv;
  if (core::web::jsonGetBool(s, n, "powerSaveRx", bv)) cfg.powerSaveRx = bv;

  cfg.preset = core::detectMatchingPreset(cfg);
  const auto err = radio_->applyConfig(cfg, true);
  if (core::web::jsonGetBool(s, n, "enabled", bv)) {
    radio_->setEnabled(bv);
  }
  if (core::web::jsonGetBool(s, n, "listenOnly", bv)) {
    radio_->setListenOnly(bv);
  }
  mesh_->syncDefaultMeshtasticChannel();
  if (hooks_.onRadioConfigUpdated != nullptr) {
    hooks_.onRadioConfigUpdated(hooks_.ctx);
  }

  if (err != core::Error::Ok) {
    sendErrJson(500, "RADIO_FAULT", "SX1262 configuration error");
    return;
  }
  sendOkJson();
}

void WebConsoleServer::handleRadioPing() {
  ++reqCount_;
  if (!requireAuth()) return;
  const String body = server_.arg("plain");
  char kind[16] = "announce";
  core::web::jsonGetString(body.c_str(), body.length(), "kind", kind, sizeof(kind));

  core::Error err = core::Error::Ok;
  if (std::strcmp(kind, "ping") == 0) {
    err = radio_->sendTestPing(bsp_->settings().nodeName);
  } else {
    err = mesh_->sendAnnounce();
  }
  if (err == core::Error::Blocked) {
    sendErrJson(409, "LISTEN_ONLY", "Radio is in Listen-Only mode");
    return;
  }
  if (err != core::Error::Ok) {
    sendErrJson(500, "TX_FAILED", core::errorToString(err));
    return;
  }
  sendOkJson();
}

// ============================================================================
// All Device, Audio & GPS Settings Routes
// ============================================================================

void WebConsoleServer::handleDeviceSettings() {
  ++reqCount_;
  if (!requireAuth()) return;
  const String body = server_.arg("plain");
  const char* s = body.c_str();
  const size_t n = body.length();

  auto cfg = bsp_->settings();
  int64_t iv = 0;
  bool bv = false;
  char nameBuf[core::kNodeNameMaxLen]{};

  if (core::web::jsonGetString(s, n, "nodeName", nameBuf, sizeof(nameBuf))) {
    snprintf(cfg.nodeName, sizeof(cfg.nodeName), "%s", nameBuf);
  }
  if (core::web::jsonGetInt(s, n, "displayBrightnessPct", iv)) {
    cfg.displayBrightnessPct = static_cast<uint8_t>(iv < 10 ? 10 : (iv > 100 ? 100 : iv));
  }
  if (core::web::jsonGetInt(s, n, "displayTimeoutSec", iv)) {
    cfg.displayTimeoutSec = static_cast<uint16_t>(iv < 0 ? 0 : (iv > 600 ? 600 : iv));
  }
  if (core::web::jsonGetInt(s, n, "kbBrightnessPct", iv)) {
    cfg.kbBrightnessPct = static_cast<uint8_t>(iv < 0 ? 0 : (iv > 100 ? 100 : iv));
  }
  if (core::web::jsonGetInt(s, n, "kbTimeoutSec", iv)) {
    cfg.kbTimeoutSec = static_cast<uint16_t>(iv < 0 ? 0 : (iv > 120 ? 120 : iv));
  }
  if (core::web::jsonGetBool(s, n, "kbAutoCap", bv)) cfg.kbAutoCap = bv;
  if (core::web::jsonGetBool(s, n, "kbDoubleSpacePeriod", bv)) cfg.kbDoubleSpacePeriod = bv;
  if (core::web::jsonGetInt(s, n, "trackballSpeed", iv)) {
    cfg.trackballSpeed = static_cast<uint8_t>(iv < 1 ? 1 : (iv > 5 ? 5 : iv));
  }
  if (core::web::jsonGetBool(s, n, "trackballAccel", bv)) cfg.trackballAccel = bv;
  if (core::web::jsonGetInt(s, n, "trackballHoldMs", iv)) {
    cfg.trackballHoldMs = static_cast<uint16_t>(iv < 250 ? 250 : (iv > 1500 ? 1500 : iv));
  }

  cfg = core::sanitizeSettings(cfg);
  bsp_->settings() = cfg;
  bsp_->settingsStore().save(cfg);
  bsp_->display().setBrightness(cfg.displayBrightnessPct);
  bsp_->keyboard().setBacklight(cfg.kbBrightnessPct);
  bsp_->keyboard().setBacklightTimeout(cfg.kbTimeoutSec);
  bsp_->trackball().configure(cfg.trackballSpeed, cfg.trackballAccel, cfg.trackballHoldMs);
  if (ble_ != nullptr) {
    ble_->refreshDeviceName();
  }
  if (hooks_.onDeviceSettingsUpdated != nullptr) {
    hooks_.onDeviceSettingsUpdated(hooks_.ctx);
  }
  sendOkJson();
}

void WebConsoleServer::handleAudioSettings() {
  ++reqCount_;
  if (!requireAuth()) return;
  const String body = server_.arg("plain");
  const char* s = body.c_str();
  const size_t n = body.length();

  int64_t iv = 0;
  bool bv = false;
  bool settingsDirty = false;
  bool audioCfgDirty = false;

  auto st = bsp_->settings();
  auto ac = audio_->config();

  if (core::web::jsonGetInt(s, n, "volumePct", iv)) {
    const uint8_t pct = static_cast<uint8_t>(iv < 0 ? 0 : (iv > 100 ? 100 : iv));
    st.volumePct = pct;
    audio_->setVolumePct(pct);
    settingsDirty = true;
  }
  if (core::web::jsonGetBool(s, n, "silent", bv)) {
    audio_->setSilent(bv);
  }
  if (core::web::jsonGetBool(s, n, "keyClicks", bv)) {
    st.keyClicks = bv;
    settingsDirty = true;
  }
  if (core::web::jsonGetBool(s, n, "quietHours", bv)) {
    st.quietHours = bv;
    settingsDirty = true;
  }
  if (core::web::jsonGetInt(s, n, "msgTone", iv) && iv >= 0 && iv <= 4) {
    ac.msgTone = static_cast<core::audio::MessageTone>(iv);
    audioCfgDirty = true;
  }
  if (core::web::jsonGetInt(s, n, "channelTone", iv) && iv >= 0 && iv <= 4) {
    ac.channelTone = static_cast<core::audio::ChannelTone>(iv);
    audioCfgDirty = true;
  }
  if (core::web::jsonGetInt(s, n, "quietStartHour", iv) && iv >= 0 && iv <= 23) {
    ac.quietStartHour = static_cast<uint8_t>(iv);
    audioCfgDirty = true;
  }
  if (core::web::jsonGetInt(s, n, "quietEndHour", iv) && iv >= 0 && iv <= 23) {
    ac.quietEndHour = static_cast<uint8_t>(iv);
    audioCfgDirty = true;
  }
  if (core::web::jsonGetInt(s, n, "keyRepeat", iv) && iv >= 0 && iv <= 3) {
    ac.keyRepeat = static_cast<core::audio::KeyRepeatPreset>(iv);
    audioCfgDirty = true;
  }
  if (core::web::jsonGetBool(s, n, "symbolLock", bv)) {
    ac.symbolLock = bv;
    audioCfgDirty = true;
  }
  if (settingsDirty) {
    bsp_->settings() = core::sanitizeSettings(st);
    bsp_->settingsStore().save(bsp_->settings());
  }
  if (audioCfgDirty) {
    audio_->applyConfig(ac, true);
  }
  if (core::web::jsonGetBool(s, n, "testTone", bv) && bv) {
    audio_->playSystemSound(core::audio::SystemSound::TestTone, true);
  }
  if (hooks_.onDeviceSettingsUpdated != nullptr) {
    hooks_.onDeviceSettingsUpdated(hooks_.ctx);
  }
  sendOkJson();
}

void WebConsoleServer::handleGpsSettings() {
  ++reqCount_;
  if (!requireAuth()) return;
  const String body = server_.arg("plain");
  const char* s = body.c_str();
  const size_t n = body.length();

  auto gc = gps_->config();
  int64_t iv = 0;
  bool bv = false;
  bool dirty = false;

  if (core::web::jsonGetBool(s, n, "enabled", bv)) {
    gc.enabled = bv;
    dirty = true;
  }
  if (core::web::jsonGetInt(s, n, "constellationMask", iv) && iv >= 1 && iv <= 15) {
    gc.constellationMask = static_cast<uint8_t>(iv);
    dirty = true;
  }
  if (core::web::jsonGetInt(s, n, "powerMode", iv) && iv >= 0 && iv <= 2) {
    gc.powerMode = static_cast<core::GpsPowerMode>(iv);
    dirty = true;
  }
  if (core::web::jsonGetInt(s, n, "updateRateSec", iv)) {
    gc.updateRateSec = static_cast<uint8_t>(iv);
    dirty = true;
  }
  if (core::web::jsonGetBool(s, n, "broadcastPosition", bv)) {
    gc.broadcastPosition = bv;
    dirty = true;
  }
  if (core::web::jsonGetInt(s, n, "broadcastIntervalMin", iv)) {
    gc.broadcastIntervalMin = static_cast<uint8_t>(iv);
    dirty = true;
  }
  if (core::web::jsonGetBool(s, n, "preciseLocation", bv)) {
    gc.preciseLocation = bv;
    dirty = true;
  }
  if (core::web::jsonGetInt(s, n, "coordFormat", iv) && iv >= 0 && iv <= 2) {
    gc.coordFormat = static_cast<core::CoordFormat>(iv);
    dirty = true;
  }
  if (core::web::jsonGetBool(s, n, "imperialUnits", bv)) {
    gc.imperialUnits = bv;
    dirty = true;
  }
  if (core::web::jsonGetBool(s, n, "syncClockFromGps", bv)) {
    gc.syncClockFromGps = bv;
    dirty = true;
  }
  if (core::web::jsonGetInt(s, n, "tzOffsetMinutes", iv) && iv >= -720 && iv <= 840) {
    gc.tzOffsetMinutes = static_cast<int16_t>(iv);
    dirty = true;
  }
  if (dirty) {
    gps_->applyConfig(gc, true);
  }
  if (core::web::jsonGetBool(s, n, "broadcastNow", bv) && bv) {
    const auto err = gps_->broadcastPositionNow();
    if (err != core::Error::Ok) {
      sendErrJson(409, "NO_GPS_FIX", core::errorToString(err));
      return;
    }
  }
  if (hooks_.onDeviceSettingsUpdated != nullptr) {
    hooks_.onDeviceSettingsUpdated(hooks_.ctx);
  }
  sendOkJson();
}

// ============================================================================
// Connectivity (Wi-Fi, SoftAP, BLE) & Web Security & System Actions
// ============================================================================

void WebConsoleServer::handleWifiScan() {
  ++reqCount_;
  if (!requireAuth()) return;
  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  j.appendf("{\"scanning\":%s,\"aps\":[", wifi_->isScanning() ? "true" : "false");
  const size_t n = wifi_->apCount();
  for (size_t i = 0; i < n; ++i) {
    const auto* ap = wifi_->apAt(i);
    if (ap == nullptr) continue;
    j.appendf("%s{\"ssid\":", i ? "," : "");
    j.appendQuoted(ap->ssid);
    j.appendf(",\"rssi\":%d,\"channel\":%u,\"encrypted\":%s,\"saved\":%s}",
              static_cast<int>(ap->rssi), static_cast<unsigned>(ap->channel),
              ap->encrypted ? "true" : "false", ap->saved ? "true" : "false");
  }
  j.append("]}");
  sendJson(200, jsonBuf_);
}

void WebConsoleServer::handleWifiAction() {
  ++reqCount_;
  if (!requireAuth()) return;
  const String body = server_.arg("plain");
  const char* s = body.c_str();
  const size_t n = body.length();

  char act[24]{};
  if (!core::web::jsonGetString(s, n, "action", act, sizeof(act))) {
    sendErrJson(422, "VALIDATION_ERROR", "Missing action");
    return;
  }
  if (std::strcmp(act, "scan") == 0) {
    if (hooks_.onWifiBeforeEnable != nullptr) hooks_.onWifiBeforeEnable(hooks_.ctx);
    wifi_->startScan();
  } else if (std::strcmp(act, "connect") == 0) {
    char ssid[core::conn::kSsidMaxLen]{};
    char pass[core::conn::kPassMaxLen]{};
    if (!core::web::jsonGetString(s, n, "ssid", ssid, sizeof(ssid)) || ssid[0] == '\0') {
      sendErrJson(422, "VALIDATION_ERROR", "Missing ssid");
      return;
    }
    core::web::jsonGetString(s, n, "password", pass, sizeof(pass));
    if (hooks_.onWifiBeforeEnable != nullptr) hooks_.onWifiBeforeEnable(hooks_.ctx);
    wifi_->connect(ssid, pass);
  } else if (std::strcmp(act, "disconnect") == 0) {
    wifi_->disconnect();
  } else if (std::strcmp(act, "forget") == 0) {
    char ssid[core::conn::kSsidMaxLen]{};
    if (core::web::jsonGetString(s, n, "ssid", ssid, sizeof(ssid))) {
      wifi_->forgetNetwork(ssid);
    }
  } else if (std::strcmp(act, "autoConnect") == 0) {
    bool ac = true;
    if (core::web::jsonGetBool(s, n, "autoConnect", ac)) {
      wifi_->setAutoConnect(ac);
    }
  } else if (std::strcmp(act, "ntpSync") == 0) {
    wifi_->syncNtpNow();
  } else if (std::strcmp(act, "softAp") == 0) {
    bool en = false;
    if (!core::web::jsonGetBool(s, n, "enabled", en)) {
      sendErrJson(422, "VALIDATION_ERROR", "Missing enabled");
      return;
    }
    char pass[core::web::kApPassMaxLen]{};
    const bool hasPass = core::web::jsonGetString(s, n, "pass", pass, sizeof(pass));
    if (en && hooks_.onWifiBeforeEnable != nullptr) hooks_.onWifiBeforeEnable(hooks_.ctx);
    wifi_->setSoftApEnabled(en, nullptr, hasPass ? pass : config_.apPass);
  } else {
    sendErrJson(422, "VALIDATION_ERROR", "Unknown Wi-Fi action");
    return;
  }
  sendOkJson();
}

void WebConsoleServer::handleBleAction() {
  ++reqCount_;
  if (!requireAuth()) return;
  const String body = server_.arg("plain");
  const char* s = body.c_str();
  const size_t n = body.length();

  int64_t iv = 0;
  bool bv = false;
  if (core::web::jsonGetInt(s, n, "profile", iv) && iv >= 0 && iv <= 2) {
    ble_->setProfile(static_cast<BleProfile>(iv));
  }
  if (core::web::jsonGetBool(s, n, "clearBonds", bv) && bv) {
    ble_->clearBonds();
  }
  if (core::web::jsonGetBool(s, n, "enabled", bv)) {
    if (bv && hooks_.onBleBeforeEnable != nullptr) hooks_.onBleBeforeEnable(hooks_.ctx);
    ble_->setEnabled(bv);
  }
  if (hooks_.onDeviceSettingsUpdated != nullptr) {
    hooks_.onDeviceSettingsUpdated(hooks_.ctx);
  }
  sendOkJson();
}

void WebConsoleServer::handleWebConfig() {
  ++reqCount_;
  if (!requireAuth()) return;
  const String body = server_.arg("plain");
  const char* s = body.c_str();
  const size_t n = body.length();

  auto next = config_;
  bool bv = false;
  char strBuf[32]{};

  if (core::web::jsonGetBool(s, n, "pinEnabled", bv)) {
    next.pinEnabled = bv;
  }
  if (core::web::jsonGetBool(s, n, "mirrorEnabled", bv)) {
    next.mirrorEnabled = bv;
  }
  if (core::web::jsonGetString(s, n, "pin", strBuf, sizeof(strBuf))) {
    if (!core::web::isValidPin(strBuf)) {
      sendErrJson(422, "VALIDATION_ERROR", "PIN must be 4 to 6 digits");
      return;
    }
    snprintf(next.pin, sizeof(next.pin), "%.6s", strBuf);
  }
  if (core::web::jsonGetString(s, n, "hostname", strBuf, sizeof(strBuf))) {
    core::web::sanitizeHostname(next.hostname, strBuf);
  }
  if (core::web::jsonGetString(s, n, "apPass", strBuf, sizeof(strBuf))) {
    const size_t plen = std::strlen(strBuf);
    if (plen > 0 && plen < 8) {
      sendErrJson(422, "VALIDATION_ERROR", "Hotspot password must be blank or 8+ characters");
      return;
    }
    snprintf(next.apPass, sizeof(next.apPass), "%.23s", strBuf);
  }

  applyConfig(next, true);
  // Keep current browser session authenticated right after enabling/updating PIN
  char cookie[96];
  snprintf(cookie, sizeof(cookie), "offgrid_sid=%s; Path=/; HttpOnly; SameSite=Strict",
           sessionToken_);
  server_.sendHeader("Set-Cookie", cookie);
  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  j.append("{\"ok\":true,\"token\":");
  j.appendQuoted(sessionToken_);
  j.append("}");
  sendJson(200, jsonBuf_);
}

void WebConsoleServer::handleSystemAction() {
  ++reqCount_;
  if (!requireAuth()) return;
  const String body = server_.arg("plain");
  char act[24]{};
  if (!core::web::jsonGetString(body.c_str(), body.length(), "action", act, sizeof(act))) {
    sendErrJson(422, "VALIDATION_ERROR", "Missing action");
    return;
  }
  if (std::strcmp(act, "replayBoot") == 0) {
    if (hooks_.onReplayBoot != nullptr) hooks_.onReplayBoot(hooks_.ctx);
    sendOkJson();
  } else if (std::strcmp(act, "reboot") == 0) {
    pendingReboot_ = true;
    rebootAtMs_ = millis() + 450U;
    sendOkJson();
  } else {
    sendErrJson(422, "VALIDATION_ERROR", "Unknown system action");
  }
}

// ============================================================================
// Live Screen Mirror (RLE RGB565 Frame Streaming + Remote Mouse/Keyboard)
// ============================================================================

void WebConsoleServer::handleMirrorFrame() {
  ++reqCount_;
  if (!requireAuth()) return;
  if (!config_.mirrorEnabled || hooks_.lvgl == nullptr) {
    sendErrJson(403, "MIRROR_DISABLED", "Screen mirror is disabled in settings");
    return;
  }

  lastMirrorActivityMs_ = millis();
  if (!hooks_.lvgl->isMirrorCaptureEnabled()) {
    if (!hooks_.lvgl->setMirrorCaptureEnabled(true)) {
      sendErrJson(500, "OUT_OF_MEMORY", "Could not allocate PSRAM mirror buffer");
      return;
    }
    // Pump one LVGL pass immediately so the very first mirrored frame is populated!
    lv_timer_handler();
  }
  mirrorSessionActive_ = true;

  const uint32_t curSeq = hooks_.lvgl->mirrorFrameSeq();
  const bool force = server_.hasArg("force") && server_.arg("force") == "1";
  if (!force && server_.hasArg("seq")) {
    const uint32_t clientSeq = static_cast<uint32_t>(strtoul(server_.arg("seq").c_str(), nullptr, 10));
    if (clientSeq == curSeq) {
      server_.sendHeader("Cache-Control", "no-store");
      server_.sendHeader("X-Frame-Seq", String(curSeq));
      server_.send(204, "application/octet-stream", "");
      return;
    }
  }

  static constexpr uint16_t kW = 320;
  static constexpr uint16_t kH = 240;
  static constexpr size_t kEncCap = 8U + static_cast<size_t>(kW) * kH * 2U;
  if (mirrorEncBuf_ == nullptr) {
    mirrorEncBuf_ = static_cast<uint8_t*>(
        heap_caps_malloc(kEncCap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (mirrorEncBuf_ == nullptr) {
      sendErrJson(500, "OUT_OF_MEMORY", "Could not allocate PSRAM mirror encode buffer");
      return;
    }
  }

  const uint16_t* fb = hooks_.lvgl->mirrorFramebuffer();
  const size_t encLen = core::web::encodeMirrorFrameRgb565(fb, kW, kH, mirrorEncBuf_, kEncCap);
  if (encLen == 0) {
    sendErrJson(500, "ENCODE_ERROR", "Mirror frame encode failed");
    return;
  }

  server_.sendHeader("Cache-Control", "no-store");
  server_.sendHeader("X-Frame-Seq", String(curSeq));
  server_.send_P(200, "application/octet-stream", reinterpret_cast<const char*>(mirrorEncBuf_),
                 encLen);
}

void WebConsoleServer::handleMirrorInput() {
  ++reqCount_;
  if (!requireAuth()) return;
  if (!config_.mirrorEnabled || hooks_.lvgl == nullptr) {
    sendErrJson(403, "MIRROR_DISABLED", "Screen mirror is disabled in settings");
    return;
  }

  lastMirrorActivityMs_ = millis();
  const String body = server_.arg("plain");
  const char* s = body.c_str();
  const size_t n = body.length();

  char type[20]{};
  if (!core::web::jsonGetString(s, n, "type", type, sizeof(type))) {
    sendErrJson(422, "VALIDATION_ERROR", "Missing input type");
    return;
  }

  const uint32_t now = millis();
  if (std::strcmp(type, "touch") == 0) {
    int64_t x = 0, y = 0;
    bool pressed = false;
    if (!core::web::jsonGetInt(s, n, "x", x) || !core::web::jsonGetInt(s, n, "y", y) ||
        !core::web::jsonGetBool(s, n, "pressed", pressed)) {
      sendErrJson(422, "VALIDATION_ERROR", "touch requires x, y, pressed");
      return;
    }
    hooks_.lvgl->injectRemoteTouch(static_cast<int16_t>(x), static_cast<int16_t>(y), pressed, now);
  } else if (std::strcmp(type, "tap") == 0) {
    int64_t x = 0, y = 0;
    if (!core::web::jsonGetInt(s, n, "x", x) || !core::web::jsonGetInt(s, n, "y", y)) {
      sendErrJson(422, "VALIDATION_ERROR", "tap requires x, y");
      return;
    }
    hooks_.lvgl->injectRemoteTap(static_cast<int16_t>(x), static_cast<int16_t>(y), now);
  } else if (std::strcmp(type, "key") == 0) {
    int64_t code = 0;
    if (!core::web::jsonGetInt(s, n, "code", code) || code <= 0 || code > 127) {
      sendErrJson(422, "VALIDATION_ERROR", "key requires ASCII code 1..127");
      return;
    }
    hooks_.lvgl->injectRemoteKey(static_cast<uint8_t>(code), now);
  } else if (std::strcmp(type, "text") == 0) {
    char txt[64]{};
    if (!core::web::jsonGetString(s, n, "text", txt, sizeof(txt))) {
      sendErrJson(422, "VALIDATION_ERROR", "Missing text");
      return;
    }
    for (size_t i = 0; txt[i] != '\0'; ++i) {
      const uint8_t ch = static_cast<uint8_t>(txt[i]);
      if (ch == '\n' || ch == '\r' || ch == '\b' || (ch >= 0x20 && ch <= 0x7E)) {
        hooks_.lvgl->injectRemoteKey(ch, now);
      }
    }
  } else if (std::strcmp(type, "trackball") == 0) {
    char dir[16]{};
    int64_t steps = 1;
    core::web::jsonGetInt(s, n, "steps", steps);
    if (steps < 1) steps = 1;
    if (steps > 4) steps = 4;
    if (!core::web::jsonGetString(s, n, "dir", dir, sizeof(dir))) {
      sendErrJson(422, "VALIDATION_ERROR", "Missing dir");
      return;
    }
    core::TrackballAction act = core::TrackballAction::Click;
    if (std::strcmp(dir, "up") == 0) act = core::TrackballAction::Up;
    else if (std::strcmp(dir, "down") == 0) act = core::TrackballAction::Down;
    else if (std::strcmp(dir, "left") == 0) act = core::TrackballAction::Left;
    else if (std::strcmp(dir, "right") == 0) act = core::TrackballAction::Right;
    else if (std::strcmp(dir, "hold") == 0) act = core::TrackballAction::Hold;
    else if (std::strcmp(dir, "click") == 0) act = core::TrackballAction::Click;
    else {
      sendErrJson(422, "VALIDATION_ERROR", "Invalid trackball dir");
      return;
    }
    hooks_.lvgl->injectRemoteTrackball(act, static_cast<uint8_t>(steps));
  } else if (std::strcmp(type, "quickControls") == 0) {
    hooks_.lvgl->injectStatusBarPullDown();
  } else if (std::strcmp(type, "home") == 0) {
    if (hooks_.onGoHome != nullptr) hooks_.onGoHome(hooks_.ctx);
  } else {
    sendErrJson(422, "VALIDATION_ERROR", "Unknown mirror input type");
    return;
  }

  // Pump LVGL immediately so the next mirror frame reflects the input with ultra-low latency
  hooks_.lvgl->tick(millis());
  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  j.appendf("{\"ok\":true,\"seq\":%lu}", static_cast<unsigned long>(hooks_.lvgl->mirrorFrameSeq()));
  sendJson(200, jsonBuf_);
}

// ============================================================================
// Phase 2: Live Mesh Messages, Channels, Nodes & Off-Grid SD Tile Map
// ============================================================================

namespace {

const char* peerRoleLabel(uint8_t role) {
  switch (role) {
    case 1:
      return "Chat";
    case 2:
      return "Repeater";
    case 3:
      return "Room";
    case 4:
      return "Sensor";
    default:
      return "Node";
  }
}

bool isAllDigitsStr(const char* s) {
  if (s == nullptr || s[0] == '\0') return false;
  for (const char* p = s; *p != '\0'; ++p) {
    if (*p < '0' || *p > '9') return false;
  }
  return true;
}

const char* baseNameOf(const char* path) {
  if (path == nullptr) return "";
  const char* slash = std::strrchr(path, '/');
  return slash ? (slash + 1) : path;
}

void prettyStyleLabel(const char* raw, char* out, size_t cap) {
  if (raw == nullptr || cap == 0) return;
  if (strcasecmp(raw, "osm") == 0) {
    snprintf(out, cap, "OSM");
    return;
  }
  size_t w = 0;
  for (size_t i = 0; raw[i] != '\0' && w + 1 < cap; ++i) {
    char c = raw[i];
    if (c == '_' || c == '-') c = ' ';
    if (w == 0 && c >= 'a' && c <= 'z') c = static_cast<char>(c - ('a' - 'A'));
    out[w++] = c;
  }
  out[w] = '\0';
}

void tileToLatLonCenter(uint8_t z, int32_t tx, int32_t ty, double& outLat, double& outLon) {
  const double n = static_cast<double>(1UL << z);
  outLon = ((static_cast<double>(tx) + 0.5) / n) * 360.0 - 180.0;
  const double rad = std::atan(std::sinh(M_PI * (1.0 - 2.0 * (static_cast<double>(ty) + 0.5) / n)));
  outLat = rad * 180.0 / M_PI;
}

}  // namespace

void WebConsoleServer::handleMeshState() {
  ++reqCount_;
  if (!requireAuth()) return;

  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  j.appendf("{\"activeProtocol\":%u,\"revision\":%lu,\"unread\":%u,\"channels\":[",
            static_cast<unsigned>(mesh_->activeProtocol()),
            static_cast<unsigned long>(mesh_->revision()),
            static_cast<unsigned>(mesh_->totalUnreadCount()));

  const size_t chCount = mesh_->channelCount();
  for (size_t i = 0; i < chCount; ++i) {
    const auto* ch = mesh_->channelAt(i);
    if (ch == nullptr) continue;
    j.appendf("%s{\"id\":%u,\"protocol\":%u,\"name\":", i ? "," : "",
              static_cast<unsigned>(ch->id), static_cast<unsigned>(ch->protocol));
    j.appendQuoted(ch->name);
    j.appendf(",\"hash\":%u,\"isDefault\":%s,\"isHashtag\":%s,\"unread\":%u,"
              "\"lastActivitySec\":%lu,\"lastPreview\":",
              static_cast<unsigned>(ch->hashByte), ch->isDefault ? "true" : "false",
              ch->isHashtag ? "true" : "false", static_cast<unsigned>(ch->unread),
              static_cast<unsigned long>(ch->lastActivitySec));
    j.appendQuoted(ch->lastPreview);
    j.append("}");
  }

  j.append("],\"peers\":[");
  const size_t pCount = mesh_->peerCount();
  for (size_t i = 0; i < pCount; ++i) {
    const auto* p = mesh_->peerAt(i);
    if (p == nullptr) continue;
    char idHex[12];
    snprintf(idHex, sizeof(idHex), "!%08lx", static_cast<unsigned long>(p->nodeId));
    const bool isRepeater = (p->nodeRole == 2U || p->nodeRole == 4U);
    j.appendf("%s{\"protocol\":%u,\"nodeId\":%lu,\"nodeIdHex\":", i ? "," : "",
              static_cast<unsigned>(p->protocol), static_cast<unsigned long>(p->nodeId));
    j.appendQuoted(idHex);
    j.append(",\"shortName\":");
    j.appendQuoted(p->shortName);
    j.append(",\"longName\":");
    j.appendQuoted(p->longName);
    j.appendf(",\"role\":%u,\"roleLabel\":", static_cast<unsigned>(p->nodeRole));
    j.appendQuoted(peerRoleLabel(p->nodeRole));
    j.appendf(",\"isRepeater\":%s,\"rssi\":%.1f,\"snr\":%.1f,\"hops\":%u,"
              "\"lastHeardSec\":%lu,\"hasPosition\":%s,\"lat\":%.6f,\"lon\":%.6f,\"altM\":%ld,"
              "\"unread\":%u,\"lastPreview\":",
              isRepeater ? "true" : "false", static_cast<double>(p->lastRssiDbm),
              static_cast<double>(p->lastSnrDb), static_cast<unsigned>(p->lastHops),
              static_cast<unsigned long>(p->lastHeardSec), p->hasPosition ? "true" : "false",
              static_cast<double>(p->latE7) / 1e7, static_cast<double>(p->lonE7) / 1e7,
              static_cast<long>(p->altMeters), static_cast<unsigned>(p->unread));
    j.appendQuoted(p->lastPreview);
    j.append("}");
  }

  j.append("],\"hints\":[");
  const size_t hCount = mesh_->heardHintCount();
  for (size_t i = 0; i < hCount; ++i) {
    const auto* h = mesh_->heardHintAt(i);
    if (h == nullptr) continue;
    j.appendf("%s{\"protocol\":%u,\"hash\":%u,\"count\":%u,\"rssi\":%.1f,\"lastSeenSec\":%lu,"
              "\"suggestedName\":",
              i ? "," : "", static_cast<unsigned>(h->protocol), static_cast<unsigned>(h->hashByte),
              static_cast<unsigned>(h->packetCount), static_cast<double>(h->lastRssiDbm),
              static_cast<unsigned long>(h->lastSeenSec));
    j.appendQuoted(h->suggestedName);
    j.append("}");
  }

  j.append("],\"messages\":[");
  const size_t mCount = mesh_->messageCount();
  // Keep payload comfortably inside 32 KB PSRAM buffer (all 96 messages typically ~16-22 KB)
  const size_t startIdx = (mCount > 80U) ? (mCount - 80U) : 0U;
  for (size_t i = startIdx; i < mCount; ++i) {
    const auto* m = mesh_->messageAt(i);
    if (m == nullptr) continue;
    j.appendf("%s{\"seqId\":%lu,\"protocol\":%u,\"isChannel\":%s,\"channelId\":%u,"
              "\"peerNodeId\":%lu,\"outgoing\":%s,\"delivered\":%s,\"failed\":%s,\"pki\":%s,"
              "\"ts\":%lu,\"rssi\":%.1f,\"snr\":%.1f,\"hops\":%u,\"sender\":",
              (i > startIdx) ? "," : "", static_cast<unsigned long>(m->seqId),
              static_cast<unsigned>(m->protocol), m->isChannel ? "true" : "false",
              static_cast<unsigned>(m->channelId), static_cast<unsigned long>(m->peerNodeId),
              m->outgoing ? "true" : "false", m->delivered ? "true" : "false",
              m->failed ? "true" : "false", m->pkiEncrypted ? "true" : "false",
              static_cast<unsigned long>(m->timestampSec), static_cast<double>(m->rssiDbm),
              static_cast<double>(m->snrDb), static_cast<unsigned>(m->hops));
    j.appendQuoted(m->senderName);
    j.append(",\"text\":");
    j.appendQuoted(m->text);
    j.append("}");
  }
  j.append("]}");
  sendJson(200, jsonBuf_);
}

void WebConsoleServer::handleMeshSend() {
  ++reqCount_;
  if (!requireAuth()) return;
  const String body = server_.arg("plain");
  const char* s = body.c_str();
  const size_t n = body.length();

  bool isChannel = true;
  core::web::jsonGetBool(s, n, "isChannel", isChannel);
  char text[180]{};
  if (!core::web::jsonGetString(s, n, "text", text, sizeof(text)) || text[0] == '\0') {
    sendErrJson(422, "VALIDATION_ERROR", "Message text cannot be empty");
    return;
  }

  core::Error err = core::Error::InvalidArg;
  if (isChannel) {
    int64_t chId = 0;
    if (!core::web::jsonGetInt(s, n, "channelId", chId) || chId < 0 || chId > 255) {
      sendErrJson(422, "VALIDATION_ERROR", "Missing channelId");
      return;
    }
    err = mesh_->sendChannelMessage(static_cast<uint8_t>(chId), text);
  } else {
    int64_t peerId = 0;
    if (!core::web::jsonGetInt(s, n, "peerNodeId", peerId) || peerId <= 0) {
      sendErrJson(422, "VALIDATION_ERROR", "Missing peerNodeId");
      return;
    }
    err = mesh_->sendDirectMessage(static_cast<uint32_t>(peerId), text);
  }

  if (err == core::Error::Ok) {
    JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
    j.appendf("{\"ok\":true,\"revision\":%lu}", static_cast<unsigned long>(mesh_->revision()));
    sendJson(200, jsonBuf_);
  } else if (err == core::Error::Blocked) {
    sendErrJson(409, "TX_BLOCKED", "Transmit blocked (listen-only or radio off)");
  } else if (err == core::Error::NotFound) {
    sendErrJson(404, "NOT_FOUND", "Channel or peer not found for active protocol");
  } else {
    sendErrJson(409, "TX_FAILED", "Could not transmit message over LoRa");
  }
}

void WebConsoleServer::handleMeshRead() {
  ++reqCount_;
  if (!requireAuth()) return;
  const String body = server_.arg("plain");
  const char* s = body.c_str();
  const size_t n = body.length();

  int64_t proto = static_cast<int64_t>(mesh_->activeProtocol());
  bool isChannel = true;
  int64_t chId = 0;
  int64_t peerId = 0;
  core::web::jsonGetInt(s, n, "protocol", proto);
  core::web::jsonGetBool(s, n, "isChannel", isChannel);
  core::web::jsonGetInt(s, n, "channelId", chId);
  core::web::jsonGetInt(s, n, "peerNodeId", peerId);

  core::ThreadKey key{};
  key.protocol = (proto == 1) ? core::MeshProtocol::MeshCore : core::MeshProtocol::Meshtastic;
  key.isChannel = isChannel;
  key.channelId = static_cast<uint8_t>(chId & 0xFF);
  key.peerNodeId = static_cast<uint32_t>(peerId);
  mesh_->markThreadRead(key);
  sendOkJson();
}

void WebConsoleServer::handleMeshChannels() {
  ++reqCount_;
  if (!requireAuth()) return;
  const String body = server_.arg("plain");
  const char* s = body.c_str();
  const size_t n = body.length();

  char act[20]{};
  if (!core::web::jsonGetString(s, n, "action", act, sizeof(act))) {
    sendErrJson(422, "VALIDATION_ERROR", "Missing action");
    return;
  }

  if (std::strcmp(act, "add") == 0) {
    int64_t proto = static_cast<int64_t>(mesh_->activeProtocol());
    core::web::jsonGetInt(s, n, "protocol", proto);
    char name[32]{};
    char key[96]{};
    bool isHashtag = false;
    core::web::jsonGetString(s, n, "name", name, sizeof(name));
    core::web::jsonGetString(s, n, "key", key, sizeof(key));
    core::web::jsonGetBool(s, n, "isHashtag", isHashtag);
    if (name[0] == '\0') {
      sendErrJson(422, "VALIDATION_ERROR", "Channel name is required");
      return;
    }

    uint8_t outId = 0;
    core::Error err = core::Error::InvalidArg;
    if (proto == 1) {
      if (isHashtag || key[0] == '\0') {
        err = mesh_->addMeshCoreHashtagChannel(name, &outId);
      } else {
        err = mesh_->addMeshCorePskChannel(name, key, &outId);
      }
    } else {
      err = mesh_->addMeshtasticChannel(name, key, &outId);
    }

    if (err == core::Error::Ok) {
      JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
      j.appendf("{\"ok\":true,\"channelId\":%u,\"revision\":%lu}", static_cast<unsigned>(outId),
                static_cast<unsigned long>(mesh_->revision()));
      sendJson(200, jsonBuf_);
    } else if (err == core::Error::OutOfMemory) {
      sendErrJson(409, "CHANNEL_LIMIT", "Maximum 16 channels reached");
    } else {
      sendErrJson(422, "INVALID_CHANNEL", "Invalid channel name or key (use Base64 or Hex PSK)");
    }
  } else if (std::strcmp(act, "remove") == 0) {
    int64_t chId = -1;
    if (!core::web::jsonGetInt(s, n, "channelId", chId) || chId < 0 || chId > 255) {
      sendErrJson(422, "VALIDATION_ERROR", "Missing channelId");
      return;
    }
    const auto err = mesh_->removeChannel(static_cast<uint8_t>(chId));
    if (err == core::Error::Ok) {
      sendOkJson();
    } else if (err == core::Error::Blocked) {
      sendErrJson(409, "DEFAULT_CHANNEL", "Cannot delete default primary channel");
    } else {
      sendErrJson(404, "NOT_FOUND", "Channel not found");
    }
  } else if (std::strcmp(act, "announce") == 0) {
    const auto err = mesh_->sendAnnounce();
    if (err == core::Error::Ok) {
      sendOkJson();
    } else if (err == core::Error::Blocked) {
      sendErrJson(409, "TX_BLOCKED", "Transmit blocked (listen-only or radio off)");
    } else {
      sendErrJson(500, "ANNOUNCE_FAILED", "Could not transmit node announce");
    }
  } else if (std::strcmp(act, "clearHints") == 0) {
    mesh_->clearHeardHints();
    sendOkJson();
  } else {
    sendErrJson(422, "VALIDATION_ERROR", "Unknown channel action");
  }
}

void WebConsoleServer::scanMapStyles(bool force) {
  const uint32_t now = millis();
  if (!force && lastMapScanMs_ != 0 && (now - lastMapScanMs_) < 30000U) {
    return;
  }
  lastMapScanMs_ = now;
  mapStyleCount_ = 0;

  if (bsp_ == nullptr || !bsp_->storage().sdMounted()) return;

  bsp::SpiGuard guard(bsp_->spi(), 250);
  if (!guard.acquired()) return;

  if (!SD.exists("/maps")) return;
  File root = SD.open("/maps");
  if (!root || !root.isDirectory()) {
    if (root) root.close();
    return;
  }

  bool hasDark = false;
  bool hasStreet = false;
  bool hasTopo = false;
  bool hasSat = false;
  bool hasFlat = false;
  char extra[kMaxMapStyles][24]{};
  size_t extraN = 0;

  File entry = root.openNextFile();
  int rootLimit = 32;
  while (entry && rootLimit-- > 0) {
    if (entry.isDirectory()) {
      const char* base = baseNameOf(entry.name());
      if (base[0] != '\0' && base[0] != '.') {
        if (isAllDigitsStr(base)) {
          hasFlat = true;
        } else if (strcasecmp(base, "dark") == 0) {
          hasDark = true;
        } else if (strcasecmp(base, "street") == 0) {
          hasStreet = true;
        } else if (strcasecmp(base, "topo") == 0) {
          hasTopo = true;
        } else if (strcasecmp(base, "sat") == 0) {
          hasSat = true;
        } else if (core::web::isSafeSlug(base) && extraN < kMaxMapStyles) {
          snprintf(extra[extraN++], sizeof(extra[0]), "%.23s", base);
        }
      }
    }
    entry.close();
    entry = root.openNextFile();
  }
  root.close();

  auto inspectZoomAndCenter = [](MapStyleEntry& st) {
    File dir = SD.open(st.basePath);
    if (!dir || !dir.isDirectory()) {
      if (dir) dir.close();
      return;
    }
    uint8_t zooms[20]{};
    size_t zCount = 0;
    File zf = dir.openNextFile();
    int zLim = 24;
    while (zf && zLim-- > 0) {
      if (zf.isDirectory()) {
        const char* zb = baseNameOf(zf.name());
        if (isAllDigitsStr(zb)) {
          const int zv = atoi(zb);
          if (zv >= 0 && zv <= 18 && zCount < 20) {
            zooms[zCount++] = static_cast<uint8_t>(zv);
          }
        }
      }
      zf.close();
      zf = dir.openNextFile();
    }
    dir.close();
    if (zCount == 0) return;

    // Sort small zoom list ascending
    for (size_t i = 0; i < zCount; ++i) {
      for (size_t k = i + 1; k < zCount; ++k) {
        if (zooms[k] < zooms[i]) {
          const uint8_t tmp = zooms[i];
          zooms[i] = zooms[k];
          zooms[k] = tmp;
        }
      }
    }
    st.minZ = zooms[0];
    st.maxZ = zooms[zCount - 1];

    // Pick a middle zoom folder to discover an approximate bounding center fast
    const uint8_t sampleZ = zooms[zCount / 2];
    char zPath[56];
    snprintf(zPath, sizeof(zPath), "%.38s/%u", st.basePath, static_cast<unsigned>(sampleZ));
    File zDir = SD.open(zPath);
    if (!zDir || !zDir.isDirectory()) {
      if (zDir) zDir.close();
      return;
    }
    int32_t xMin = 0x7FFFFFFF, xMax = -1, xSample = -1;
    File xf = zDir.openNextFile();
    int xLim = 48;
    while (xf && xLim-- > 0) {
      if (xf.isDirectory()) {
        const char* xb = baseNameOf(xf.name());
        if (isAllDigitsStr(xb)) {
          const int32_t xv = atoi(xb);
          if (xv < xMin) xMin = xv;
          if (xv > xMax) xMax = xv;
          xSample = xv;
        }
      }
      xf.close();
      xf = zDir.openNextFile();
    }
    zDir.close();
    if (xMax < 0) return;

    const int32_t xPick = (xMin <= xMax) ? (xMin + (xMax - xMin) / 2) : xSample;
    char xPath[72];
    snprintf(xPath, sizeof(xPath), "%.52s/%ld", zPath, static_cast<long>(xPick));
    File xDir = SD.open(xPath);
    if (!xDir || !xDir.isDirectory()) {
      if (xDir) xDir.close();
      snprintf(xPath, sizeof(xPath), "%.52s/%ld", zPath, static_cast<long>(xSample));
      xDir = SD.open(xPath);
      if (!xDir || !xDir.isDirectory()) {
        if (xDir) xDir.close();
        return;
      }
    }
    int32_t yMin = 0x7FFFFFFF, yMax = -1;
    File yf = xDir.openNextFile();
    int yLim = 48;
    while (yf && yLim-- > 0) {
      if (!yf.isDirectory()) {
        const char* yb = baseNameOf(yf.name());
        char numBuf[16]{};
        size_t nl = 0;
        while (yb[nl] >= '0' && yb[nl] <= '9' && nl + 1 < sizeof(numBuf)) {
          numBuf[nl] = yb[nl];
          ++nl;
        }
        if (nl > 0) {
          const int32_t yv = atoi(numBuf);
          if (yv < yMin) yMin = yv;
          if (yv > yMax) yMax = yv;
        }
      }
      yf.close();
      yf = xDir.openNextFile();
    }
    xDir.close();

    if (yMax >= 0) {
      const int32_t yPick = yMin + (yMax - yMin) / 2;
      tileToLatLonCenter(sampleZ, xPick, yPick, st.centerLat, st.centerLon);
      st.hasCenter = true;
    }
  };

  auto addStyle = [&](const char* id, const char* label, const char* base, const char* fb) {
    if (mapStyleCount_ >= kMaxMapStyles) return;
    auto& st = mapStyles_[mapStyleCount_++];
    st = MapStyleEntry{};
    snprintf(st.id, sizeof(st.id), "%.23s", id);
    snprintf(st.label, sizeof(st.label), "%.23s", label);
    snprintf(st.basePath, sizeof(st.basePath), "%.39s", base);
    if (fb != nullptr) {
      snprintf(st.fallbackPath, sizeof(st.fallbackPath), "%.39s", fb);
    }
    inspectZoomAndCenter(st);
  };

  if (hasDark && hasStreet) {
    addStyle("dark", "Dark", "/maps/dark", "/maps/street");
  } else if (hasDark) {
    addStyle("dark", "Dark", "/maps/dark", nullptr);
  } else if (hasStreet) {
    addStyle("dark", "Dark", "/maps/street", nullptr);
  }
  if (hasStreet) addStyle("street", "Street", "/maps/street", nullptr);
  if (hasTopo) addStyle("topo", "Topo", "/maps/topo", nullptr);
  if (hasSat) addStyle("sat", "Satellite", "/maps/sat", nullptr);
  for (size_t i = 0; i < extraN && mapStyleCount_ < kMaxMapStyles; ++i) {
    char lbl[24]{};
    char bp[40]{};
    prettyStyleLabel(extra[i], lbl, sizeof(lbl));
    snprintf(bp, sizeof(bp), "/maps/%.23s", extra[i]);
    addStyle(extra[i], lbl, bp, nullptr);
  }
  if (hasFlat && mapStyleCount_ < kMaxMapStyles) {
    addStyle("tiles", "Tiles", "/maps", nullptr);
  }
}

void WebConsoleServer::handleMapMeta() {
  ++reqCount_;
  if (!requireAuth()) return;
  const bool force = server_.hasArg("rescan") && server_.arg("rescan") == "1";
  scanMapStyles(force);

  const auto& gc = gps_->config();
  const auto& gs = gps_->snapshot();

  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  j.appendf("{\"sdReady\":%s,\"styles\":[",
            (bsp_ && bsp_->storage().sdMounted()) ? "true" : "false");
  for (size_t i = 0; i < mapStyleCount_; ++i) {
    const auto& st = mapStyles_[i];
    j.appendf("%s{\"id\":", i ? "," : "");
    j.appendQuoted(st.id);
    j.append(",\"label\":");
    j.appendQuoted(st.label);
    j.appendf(",\"minZ\":%u,\"maxZ\":%u,\"hasCenter\":%s,\"centerLat\":%.5f,\"centerLon\":%.5f}",
              static_cast<unsigned>(st.minZ), static_cast<unsigned>(st.maxZ),
              st.hasCenter ? "true" : "false", st.centerLat, st.centerLon);
  }

  j.appendf("],\"gps\":{\"enabled\":%s,\"hasFix\":%s,\"fixMode\":%u,\"lat\":%.6f,\"lon\":%.6f,"
            "\"altM\":%.1f,\"accM\":%.1f,\"satsUsed\":%u,\"satCount\":%u},\"track\":[",
            gc.enabled ? "true" : "false", gs.hasFix ? "true" : "false",
            static_cast<unsigned>(gs.fixMode), static_cast<double>(gs.latE7) / 1e7,
            static_cast<double>(gs.lonE7) / 1e7, static_cast<double>(gs.altitudeM),
            static_cast<double>(gs.estimatedAccuracyM()), static_cast<unsigned>(gs.satsUsed),
            static_cast<unsigned>(gs.satCount));

  const size_t tCount = gps_->trackCount();
  for (size_t i = 0; i < tCount; ++i) {
    const auto pt = gps_->trackPointAt(i);
    j.appendf("%s[%.6f,%.6f]", i ? "," : "", static_cast<double>(pt.latE7) / 1e7,
              static_cast<double>(pt.lonE7) / 1e7);
  }

  j.append("],\"peers\":[");
  const size_t pCount = mesh_->peerCount();
  size_t emitted = 0;
  for (size_t i = 0; i < pCount; ++i) {
    const auto* p = mesh_->peerAt(i);
    if (p == nullptr || !p->hasPosition) continue;
    char idHex[12];
    snprintf(idHex, sizeof(idHex), "!%08lx", static_cast<unsigned long>(p->nodeId));
    const bool isRep = (p->nodeRole == 2U || p->nodeRole == 4U);
    j.appendf("%s{\"protocol\":%u,\"nodeId\":%lu,\"nodeIdHex\":", emitted++ ? "," : "",
              static_cast<unsigned>(p->protocol), static_cast<unsigned long>(p->nodeId));
    j.appendQuoted(idHex);
    j.append(",\"shortName\":");
    j.appendQuoted(p->shortName);
    j.append(",\"longName\":");
    j.appendQuoted(p->longName);
    j.appendf(",\"isRepeater\":%s,\"lat\":%.6f,\"lon\":%.6f,\"altM\":%ld,"
              "\"rssi\":%.1f,\"snr\":%.1f,\"hops\":%u,\"lastHeardSec\":%lu}",
              isRep ? "true" : "false", static_cast<double>(p->latE7) / 1e7,
              static_cast<double>(p->lonE7) / 1e7, static_cast<long>(p->altMeters),
              static_cast<double>(p->lastRssiDbm), static_cast<double>(p->lastSnrDb),
              static_cast<unsigned>(p->lastHops), static_cast<unsigned long>(p->lastHeardSec));
  }
  j.append("]}");
  sendJson(200, jsonBuf_);
}

void WebConsoleServer::handleMapTile() {
  ++reqCount_;
  if (!requireAuth()) return;
  if (bsp_ == nullptr || !bsp_->storage().sdMounted()) {
    server_.send(404, "text/plain", "SD card not mounted");
    return;
  }

  const String styleStr = server_.arg("style");
  const String zStr = server_.arg("z");
  const String xStr = server_.arg("x");
  const String yStr = server_.arg("y");
  if (!core::web::isSafeSlug(styleStr.c_str()) || !isAllDigitsStr(zStr.c_str()) ||
      !isAllDigitsStr(xStr.c_str()) || !isAllDigitsStr(yStr.c_str())) {
    sendErrJson(422, "VALIDATION_ERROR", "Invalid tile coordinates");
    return;
  }

  const int z = atoi(zStr.c_str());
  const long x = atol(xStr.c_str());
  const long y = atol(yStr.c_str());
  if (z < 0 || z > 18) {
    sendErrJson(422, "VALIDATION_ERROR", "Zoom out of range");
    return;
  }
  const long maxTile = 1L << z;
  if (x < 0 || x >= maxTile || y < 0 || y >= maxTile) {
    server_.send(404, "text/plain", "Tile out of bounds");
    return;
  }

  char basePath[40]{};
  char fbPath[40]{};
  bool applyDarkOnDirect = false;
  if (strcasecmp(styleStr.c_str(), "tiles") == 0) {
    snprintf(basePath, sizeof(basePath), "/maps");
  } else {
    scanMapStyles(false);
    bool matched = false;
    for (size_t i = 0; i < mapStyleCount_; ++i) {
      if (strcasecmp(mapStyles_[i].id, styleStr.c_str()) == 0) {
        snprintf(basePath, sizeof(basePath), "%.39s", mapStyles_[i].basePath);
        snprintf(fbPath, sizeof(fbPath), "%.39s", mapStyles_[i].fallbackPath);
        if (strcasecmp(mapStyles_[i].id, "dark") == 0 &&
            std::strcmp(mapStyles_[i].basePath, "/maps/street") == 0) {
          applyDarkOnDirect = true;
        }
        matched = true;
        break;
      }
    }
    if (!matched) {
      snprintf(basePath, sizeof(basePath), "/maps/%.23s", styleStr.c_str());
    }
  }

  char pJpg[76], pPng[76], fbJpg[76]{}, fbPng[76]{};
  snprintf(pJpg, sizeof(pJpg), "%.39s/%d/%ld/%ld.jpg", basePath, z, x, y);
  snprintf(pPng, sizeof(pPng), "%.39s/%d/%ld/%ld.png", basePath, z, x, y);
  const bool hasFb = (fbPath[0] != '\0');
  if (hasFb) {
    snprintf(fbJpg, sizeof(fbJpg), "%.39s/%d/%ld/%ld.jpg", fbPath, z, x, y);
    snprintf(fbPng, sizeof(fbPng), "%.39s/%d/%ld/%ld.png", fbPath, z, x, y);
  }

  uint8_t* tileBuf = nullptr;
  size_t tileLen = 0;
  bool isJpg = false;
  bool usedDarkFallback = applyDarkOnDirect;

  auto tryReadLocked = [&](const char* path) -> bool {
    if (!SD.exists(path)) return false;
    File f = SD.open(path, FILE_READ);
    if (!f || f.isDirectory()) {
      if (f) f.close();
      return false;
    }
    const size_t sz = static_cast<size_t>(f.size());
    if (sz == 0 || sz > 163840U) {
      f.close();
      return false;
    }
    tileBuf = static_cast<uint8_t*>(heap_caps_malloc(sz, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (tileBuf == nullptr) {
      f.close();
      return false;
    }
    const size_t got = f.read(tileBuf, sz);
    f.close();
    if (got != sz) {
      heap_caps_free(tileBuf);
      tileBuf = nullptr;
      return false;
    }
    tileLen = sz;
    return true;
  };

  {
    bsp::SpiGuard guard(bsp_->spi(), 200);
    if (guard.acquired()) {
      if (tryReadLocked(pJpg)) {
        isJpg = true;
      } else if (tryReadLocked(pPng)) {
        isJpg = false;
      } else if (hasFb && tryReadLocked(fbJpg)) {
        isJpg = true;
        usedDarkFallback = true;
      } else if (hasFb && tryReadLocked(fbPng)) {
        isJpg = false;
        usedDarkFallback = true;
      }
    }
  }

  if (tileBuf == nullptr || tileLen == 0) {
    server_.sendHeader("Cache-Control", "public, max-age=300");
    server_.send(404, "text/plain", "Tile not found");
    return;
  }

  server_.sendHeader("Cache-Control", "public, max-age=86400");
  if (usedDarkFallback) {
    server_.sendHeader("X-Tile-Fallback", "street-dark");
  }
  server_.send_P(200, isJpg ? "image/jpeg" : "image/png", reinterpret_cast<const char*>(tileBuf),
                 tileLen);
  heap_caps_free(tileBuf);
}

void WebConsoleServer::handleMapBroadcast() {
  ++reqCount_;
  if (!requireAuth()) return;
  const auto err = gps_->broadcastPositionNow();
  if (err == core::Error::Ok) {
    sendOkJson();
  } else if (err == core::Error::NotFound) {
    sendErrJson(409, "NO_GPS_FIX", "Waiting for GPS satellite fix");
  } else if (err == core::Error::Blocked) {
    sendErrJson(409, "TX_BLOCKED", "Transmit blocked (listen-only or radio off)");
  } else {
    sendErrJson(500, "TX_FAILED", "Could not broadcast position");
  }
}

}  // namespace lily::conn
