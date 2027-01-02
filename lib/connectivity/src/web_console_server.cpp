#include "lily/conn/web_console_server.hpp"

#include <Arduino.h>
#include <ESPmDNS.h>
#include <LittleFS.h>
#include <Preferences.h>
#include <SD.h>
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <esp_app_format.h>
#include <sys/time.h>
#include <esp_heap_caps.h>
#include <esp_image_format.h>
#include <esp_netif.h>
#include <esp_ota_ops.h>
#include <esp_random.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <mdns.h>
#include "lily/conn/web_console_assets.hpp"
#include "lily/core/meshtastic_url.hpp"
#include "lily/core/radio_regions.hpp"
#include "lily/core/version.hpp"

namespace lily::conn {

namespace {

constexpr const char* kNvsNs = "lilyos";
constexpr const char* kNvsWebKey = "web_v1";
constexpr const char* kNvsThemeKey = "theme_v1";
constexpr const char* kWebWallpaperPath = "/ui/wallpaper.jpg";
constexpr const char* kLfsTdeckWallpaperPath = "/ui/bg.rgb565";
constexpr size_t kTdeckWallpaperBytes = 320U * 240U * 2U;  // 153,600 bytes RGB565
constexpr size_t kMaxWebWallpaperBytes = 240U * 1024U;     // 240 KB JPEG/WebP cap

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

struct ChunkedJsonStream {
  WebServer& server;
  char* buf;
  size_t cap;
  size_t pos;

  void begin(int code = 200) {
    pos = 0;
    buf[0] = '\0';
    server.setContentLength(CONTENT_LENGTH_UNKNOWN);
    server.sendHeader("Cache-Control", "no-store");
    server.send(code, "application/json", "");
  }

  void flush() {
    if (pos > 0) {
      server.sendContent(buf, pos);
      pos = 0;
      buf[0] = '\0';
    }
  }

  void ensureSpace(size_t need) {
    if (pos + need + 1 >= cap) {
      flush();
    }
  }

  void append(const char* s) {
    if (s == nullptr) return;
    const size_t n = std::strlen(s);
    if (n == 0) return;
    if (pos + n + 1 >= cap) {
      flush();
    }
    if (n + 1 >= cap) {
      server.sendContent(s, n);
      return;
    }
    std::memcpy(buf + pos, s, n);
    pos += n;
    buf[pos] = '\0';
  }

  void appendf(const char* fmt, ...) {
    ensureSpace(512);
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
    ensureSpace(640);
    append("\"");
    if (pos + 2 < cap) {
      const size_t n = core::web::jsonEscape(s ? s : "", buf + pos, cap - pos - 1);
      pos += n;
      buf[pos] = '\0';
    }
    append("\"");
  }

  void end() {
    flush();
    server.sendContent("", 0);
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

void* allocWorkBuf(size_t bytes) {
  if (bytes == 0) bytes = 1;
  void* p = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (p == nullptr) p = heap_caps_malloc(bytes, MALLOC_CAP_8BIT);
  return p;
}

void* callocWorkBuf(size_t count, size_t elemSize) {
  void* p = heap_caps_calloc(count, elemSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (p == nullptr) p = heap_caps_calloc(count, elemSize, MALLOC_CAP_8BIT);
  return p;
}

}  // namespace

core::Error WebConsoleServer::init(bsp::Bsp& bsp,
                                   radio::RadioService& radio,
                                   mesh::MeshService& mesh,
                                   gps::GpsService* gps,
                                   audio::AudioService* audio,
                                   WifiService& wifi,
                                   BleService& ble,
                                   CompanionBridge& companion,
                                   const WebConsoleHooks& hooks) {
  if (initialized_) return core::Error::Ok;
  bsp_ = &bsp;
  radio_ = &radio;
  mesh_ = &mesh;
  gps_ = gps;
  audio_ = audio;
  wifi_ = &wifi;
  ble_ = &ble;
  companion_ = &companion;
  hooks_ = hooks;

  loadConfigFromNvs();
  loadThemeFromNvs();
  if (wifi_ != nullptr) {
    wifi_->setHostname(config_.hostname);
  }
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

void WebConsoleServer::loadThemeFromNvs() {
  Preferences prefs;
  if (!prefs.begin(kNvsNs, true)) {
    themeCfg_ = core::defaultThemeConfig();
    return;
  }
  core::ThemeConfig raw{};
  if (prefs.isKey(kNvsThemeKey) &&
      prefs.getBytes(kNvsThemeKey, &raw, sizeof(raw)) == sizeof(raw)) {
    themeCfg_ = core::sanitizeThemeConfig(raw);
  } else {
    themeCfg_ = core::defaultThemeConfig();
  }
  prefs.end();
}

void WebConsoleServer::saveThemeToNvs() const {
  Preferences prefs;
  if (!prefs.begin(kNvsNs, false)) return;
  prefs.putBytes(kNvsThemeKey, &themeCfg_, sizeof(themeCfg_));
  prefs.end();
}

void WebConsoleServer::syncThemeFromNvs() {
  loadThemeFromNvs();
  ++themeRev_;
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
    if (wifi_ != nullptr) {
      wifi_->setHostname(config_.hostname);
    }
    startMdns();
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
#if !defined(LILYOS_HEADLESS)
  if (hooks_.lvgl != nullptr) {
    hooks_.lvgl->setMirrorCaptureEnabled(false);
  }
#endif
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
  server_.on("/chat", HTTP_GET, [this]() { handleChatApp(); });
  server_.on("/chat/", HTTP_GET, [this]() { handleChatApp(); });
  server_.on("/chat-manifest.webmanifest", HTTP_GET, [this]() { handleChatManifest(); });
  server_.on("/chat-icon.svg", HTTP_GET, [this]() { handleChatIcon(); });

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
  server_.on("/api/v1/theme/config", HTTP_POST, [this]() { handleThemeConfig(); });
  server_.on("/api/v1/theme/wallpaper", HTTP_GET, [this]() { handleThemeWallpaperGet(); });
  server_.on(
      "/api/v1/theme/wallpaper", HTTP_POST, [this]() { handleThemeWallpaperUploadDone(); },
      [this]() { handleThemeWallpaperUploadData(); });
  server_.on("/api/v1/theme/wallpapers", HTTP_GET, [this]() { handleThemeWallpapersList(); });

  server_.on("/api/v1/connectivity/wifi/scan", HTTP_GET, [this]() { handleWifiScan(); });
  server_.on("/api/v1/connectivity/wifi", HTTP_POST, [this]() { handleWifiAction(); });
  server_.on("/api/v1/connectivity/ble", HTTP_POST, [this]() { handleBleAction(); });
  server_.on("/api/v1/connectivity/mqtt", HTTP_POST, [this]() { handleMqttAction(); });
  server_.on("/api/v1/connectivity/rns_hub", HTTP_POST, [this]() { handleRnsHubAction(); });
  server_.on("/api/v1/web/config", HTTP_POST, [this]() { handleWebConfig(); });
  server_.on("/api/v1/system/action", HTTP_POST, [this]() { handleSystemAction(); });
  server_.on("/api/v1/mirror/frame", HTTP_GET, [this]() { handleMirrorFrame(); });
  server_.on("/api/v1/mirror/input", HTTP_POST, [this]() { handleMirrorInput(); });

  server_.on("/api/v1/mesh/state", HTTP_GET, [this]() { handleMeshState(); });
  server_.on("/api/v1/mesh/send", HTTP_POST, [this]() { handleMeshSend(); });
  server_.on("/api/v1/mesh/read", HTTP_POST, [this]() { handleMeshRead(); });
  server_.on("/api/v1/mesh/pin", HTTP_POST, [this]() { handleMeshPin(); });
  server_.on("/api/v1/mesh/channels", HTTP_POST, [this]() { handleMeshChannels(); });
  server_.on("/api/v1/mesh/mt_url", HTTP_POST, [this]() { handleMeshMtUrl(); });
  server_.on("/api/v1/mesh/trace", HTTP_GET, [this]() { handleMeshTrace(); });
  server_.on("/api/v1/mesh/trace", HTTP_POST, [this]() { handleMeshTrace(); });
  server_.on("/api/v1/mesh/repeater", HTTP_POST, [this]() { handleMeshRepeater(); });

  server_.on("/api/v1/map/meta", HTTP_GET, [this]() { handleMapMeta(); });
  server_.on("/api/v1/map/tile", HTTP_GET, [this]() { handleMapTile(); });
  server_.on("/api/v1/map/broadcast", HTTP_POST, [this]() { handleMapBroadcast(); });

  server_.on("/api/v1/lua/apps", HTTP_GET, [this]() { handleLuaApps(); });
  server_.on("/api/v1/lua/file", HTTP_GET, [this]() { handleLuaFile(); });
  server_.on("/api/v1/lua/save", HTTP_POST, [this]() { handleLuaSave(); });
  server_.on("/api/v1/lua/action", HTTP_POST, [this]() { handleLuaAction(); });

  server_.on("/api/v1/fs/list", HTTP_GET, [this]() { handleFsList(); });
  server_.on("/api/v1/fs/download", HTTP_GET, [this]() { handleFsDownload(); });
  server_.on("/api/v1/fs/write", HTTP_POST, [this]() { handleFsWrite(); });
  server_.on(
      "/api/v1/fs/upload", HTTP_POST, [this]() { handleFsUploadDone(); },
      [this]() { handleFsUploadData(); });
  server_.on("/api/v1/fs/action", HTTP_POST, [this]() { handleFsAction(); });

  server_.on("/api/v1/backup/export", HTTP_GET, [this]() { handleBackupExport(); });
  server_.on("/api/v1/backup/restore", HTTP_POST, [this]() { handleBackupRestore(); });

  server_.on("/api/v1/ota/status", HTTP_GET, [this]() { handleOtaStatus(); });
  server_.on(
      "/api/v1/ota/upload", HTTP_POST, [this]() { handleOtaUploadDone(); },
      [this]() { handleOtaUploadData(); });
  server_.on("/api/v1/ota/sd", HTTP_POST, [this]() { handleOtaFromSd(); });
  server_.on("/api/v1/ota/rollback", HTTP_POST, [this]() { handleOtaRollback(); });
  server_.on("/api/v1/ota/confirm", HTTP_POST, [this]() { handleOtaConfirm(); });

  server_.on("/api/v1/secnotes/list", HTTP_GET, [this]() { handleSecNoteList(); });
  server_.on("/api/v1/secnotes/send", HTTP_POST, [this]() { handleSecNoteSend(); });
  server_.on("/api/v1/secnotes/open", HTTP_POST, [this]() { handleSecNoteOpen(); });
  server_.on("/api/v1/secnotes/burn", HTTP_POST, [this]() { handleSecNoteBurn(); });
  server_.on("/api/v1/secnotes/import", HTTP_POST, [this]() { handleSecNoteImport(); });

  server_.on("/api/v1/agent/state", HTTP_GET, [this]() { handleAgentState(); });
  server_.on("/api/v1/agent/config", HTTP_POST, [this]() { handleAgentConfig(); });
  server_.on("/api/v1/agent/test", HTTP_POST, [this]() { handleAgentTest(); });
  server_.on("/api/v1/agent/test_key", HTTP_POST, [this]() { handleAgentTestKey(); });
  server_.on("/api/v1/agent/summarize", HTTP_POST, [this]() { handleAgentSummarize(); });
  server_.on("/api/v1/agent/log_action", HTTP_POST, [this]() { handleAgentLogAction(); });
  server_.on("/api/v1/agent/log_download", HTTP_GET, [this]() { handleAgentLogDownload(); });
  server_.on("/api/v1/agent/clear_log", HTTP_POST, [this]() { handleAgentClearLog(); });

  server_.onNotFound([this]() {
    if (server_.uri().startsWith("/api/")) {
      sendErrJson(404, "NOT_FOUND", "Unknown API route");
    } else {
      handleRoot();
    }
  });

  routesRegistered_ = true;
}

void WebConsoleServer::startMdns() {
  MDNS.end();
  mdnsActive_ = MDNS.begin(config_.hostname);
  if (mdnsActive_) {
    MDNS.setInstanceName("Off Grid OS");
    MDNS.addService("http", "tcp", 80);
    MDNS.addServiceTxt("http", "tcp", "path", "/");
    // Explicitly enable + announce IPv4 mDNS on STA and AP netifs since startServer()
    // runs after IP_EVENT_STA_GOT_IP has already fired.
    const auto actions = static_cast<mdns_event_actions_t>(
        MDNS_EVENT_ENABLE_IP4 | MDNS_EVENT_ANNOUNCE_IP4);
    if (esp_netif_t* sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF")) {
      mdns_netif_action(sta, actions);
    }
    if (wifi_ != nullptr && wifi_->isSoftApActive()) {
      if (esp_netif_t* ap = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF")) {
        mdns_netif_action(ap, actions);
      }
    }
    lastMdnsAnnounceMs_ = millis();
  }
}

void WebConsoleServer::announceMdns() {
  if (!mdnsActive_) return;
  if (esp_netif_t* sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF")) {
    mdns_netif_action(sta, MDNS_EVENT_ANNOUNCE_IP4);
  }
  if (wifi_ != nullptr && wifi_->isSoftApActive()) {
    if (esp_netif_t* ap = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF")) {
      mdns_netif_action(ap, MDNS_EVENT_ANNOUNCE_IP4);
    }
  }
}

void WebConsoleServer::startServer() {
  if (running_) return;
  registerRoutes();
  server_.begin();
  running_ = true;

  startMdns();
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
    if (mesh_ != nullptr) {
      mesh_->flushPersistence();
    }
    if (hooks_.secNotes != nullptr) {
      hooks_.secNotes->flushPersistence();
    }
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
    if (mdnsActive_ && (nowMs - lastMdnsAnnounceMs_) >= 45000U) {
      lastMdnsAnnounceMs_ = nowMs;
      announceMdns();
    }
  }

  // Auto-release 300 KB PSRAM mirror buffers if no browser polled in 20 seconds.
  // Sample fresh millis() AFTER handleClient() so activity updated inside handleMirrorFrame()
  // can never underflow against the earlier tick() timestamp.
  const uint32_t postNow = millis();
  if (mirrorSessionActive_ &&
      core::web::isMirrorSessionIdle(postNow, lastMirrorActivityMs_, 20000U)) {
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

void WebConsoleServer::noteClientActivity() {
  lastClientActivityMs_ = millis();
  if (lastClientActivityMs_ == 0U) {
    lastClientActivityMs_ = 1U;
  }
  if (wifi_ != nullptr && wifi_->isPowerSaveActive()) {
    wifi_->setPowerSave(false);
  }
}

bool WebConsoleServer::requireAuth() {
  noteClientActivity();
  if (isAuthenticated()) return true;
  sendErrJson(401, "UNAUTHORIZED", "PIN required");
  return false;
}

void WebConsoleServer::sendJson(int code, const char* body) {
  noteClientActivity();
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

void WebConsoleServer::handleChatApp() {
  ++reqCount_;
  server_.sendHeader("Content-Encoding", "gzip");
  server_.sendHeader("Cache-Control", "no-cache");
  server_.send_P(200, "text/html; charset=utf-8", reinterpret_cast<const char*>(kWebChatHtmlGz),
                 kWebChatHtmlGz_len);
}

void WebConsoleServer::handleChatManifest() {
  ++reqCount_;
  server_.sendHeader("Cache-Control", "max-age=3600");
  server_.send(200, "application/manifest+json", kWebChatManifestJson);
}

void WebConsoleServer::handleChatIcon() {
  ++reqCount_;
  server_.sendHeader("Cache-Control", "max-age=86400");
  server_.send(200, "image/svg+xml", kWebChatIconSvg);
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

  const esp_partition_t* runPart = esp_ota_get_running_partition();
  esp_ota_img_states_t runOtaState = ESP_OTA_IMG_UNDEFINED;
  if (runPart != nullptr) {
    esp_ota_get_state_partition(runPart, &runOtaState);
  }

  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  j.append("{\"device\":{");
  j.append("\"version\":");
  j.appendQuoted(core::kOsVersion);
  j.append(",\"brand\":");
  j.appendQuoted(core::kOsName);
  j.append(",\"author\":");
  j.appendQuoted(core::kOsAuthor);
  j.append(",\"boardId\":");
  j.appendQuoted(core::kBoardId);
  j.append(",\"boardName\":");
  j.appendQuoted(core::kBoardName);
#if defined(LILYOS_HAS_GPS)
  const bool runtimeHasGps = core::kHasGps || (gps_ != nullptr && gps_->isDetected());
#else
  const bool runtimeHasGps = core::kHasGps;
#endif
  j.appendf(",\"capabilities\":{\"touchUi\":%s,\"mirror\":%s,\"audio\":%s,\"gps\":%s,"
            "\"sdCard\":%s,\"keyboard\":%s,\"lua\":%s,\"maxTxPowerDbm\":%d}",
            core::kHasTouchUi ? "true" : "false", core::kHasMirror ? "true" : "false",
            core::kHasAudio ? "true" : "false", runtimeHasGps ? "true" : "false",
            core::kHasSdCard ? "true" : "false", core::kHasKeyboard ? "true" : "false",
            core::kHasLua ? "true" : "false", static_cast<int>(radio_->maxTxPowerDbm()));
  j.append(",\"otaSlot\":");
  j.appendQuoted(runPart ? runPart->label : "app0");
  j.appendf(",\"otaPending\":%s,\"nodeName\":",
            (runOtaState == ESP_OTA_IMG_PENDING_VERIFY) ? "true" : "false");
  j.appendQuoted(st.nodeName);
  j.appendf(",\"uptimeSec\":%lu,\"freeInternalKb\":%lu,\"freePsramKb\":%lu,\"stackMinFreeB\":%lu",
            static_cast<unsigned long>(millis() / 1000UL), static_cast<unsigned long>(freeIntKb),
            static_cast<unsigned long>(freePsramKb), static_cast<unsigned long>(stackFreeB));
  j.appendf(",\"littlefsFreeKb\":%lu,\"sdReady\":%s,\"sdFreeMb\":%lu",
            static_cast<unsigned long>(lfsFreeKb),
            cachedStorage_.sdMounted ? "true" : "false",
            static_cast<unsigned long>(sdFreeMb));
#if !defined(LILYOS_HEADLESS)
  const bool dispSleeping =
      (hooks_.lvgl != nullptr) ? hooks_.lvgl->isDisplaySleeping() : bsp_->display().isSleeping();
#else
  const bool dispSleeping = bsp_->display().isSleeping();
#endif
  j.appendf(",\"screenSleeping\":%s", dispSleeping ? "true" : "false");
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
            "\"maxTxPowerDbm\":%d,\"femType\":",
            static_cast<unsigned long>(rc.freqKhz), static_cast<unsigned long>(rc.bwHz),
            static_cast<unsigned>(rc.sf), static_cast<unsigned>(rc.crDenom),
            static_cast<int>(rc.txPowerDbm), static_cast<int>(radio_->maxTxPowerDbm()));
  j.appendQuoted(radio_->femName());
  j.appendf(",\"preambleLen\":%u,\"syncWord\":%u,\"channelSlot\":%u,"
            "\"crcEnabled\":%s,\"invertIq\":%s,\"boostedRxGain\":%s,\"powerSaveRx\":%s,"
            "\"okToMqtt\":%s,\"rxPatchApplied\":%s,\"reg08B5\":%u,\"agcResetCount\":%lu,"
            "\"rxCount\":%lu,\"txCount\":%lu,\"crcErrCount\":%lu,"
            "\"instantRssiDbm\":%.1f,\"lastRssiDbm\":%.1f,\"lastSnrDb\":%.1f,\"rssiHistory\":[",
            static_cast<unsigned>(rc.preambleLen),
            static_cast<unsigned>(rc.syncWord), static_cast<unsigned>(rc.channelSlot),
            rc.crcEnabled ? "true" : "false", rc.invertIq ? "true" : "false",
            rc.boostedRxGain ? "true" : "false", rc.powerSaveRx ? "true" : "false",
            radio_->okToMqtt() ? "true" : "false", rm.rxPatchApplied ? "true" : "false",
            static_cast<unsigned>(rm.reg08B5), static_cast<unsigned long>(rm.agcResetCount),
            static_cast<unsigned long>(rm.rxCount), static_cast<unsigned long>(rm.txCount),
            static_cast<unsigned long>(rm.crcErrCount), static_cast<double>(rm.instantRssiDbm),
            static_cast<double>(rm.lastRssiDbm), static_cast<double>(rm.lastSnrDb));
  int8_t hist[48]{};
  const size_t hn = radio_->copyRssiHistory(hist, 48);
  for (size_t i = 0; i < hn; ++i) {
    j.appendf("%s%d", i ? "," : "", static_cast<int>(hist[i]));
  }
  j.append("],\"savedProfiles\":[");
  for (size_t i = 0; i < 4; ++i) {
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
  char rnsHex[33]{};
  char rnsPubHex[129]{};
  mesh_->formatReticulumDestHex(rnsHex);
  mesh_->formatReticulumPubKeyHex(rnsPubHex);
  j.append("]},\"mesh\":{");
  j.append("\"meshtasticId\":");
  j.appendQuoted(mtIdStr);
  j.append(",\"ed25519PubHex\":");
  j.appendQuoted(edHex);
  j.append(",\"x25519PubHex\":");
  j.appendQuoted(xHex);
  j.append(",\"reticulumHash\":");
  j.appendQuoted(rnsHex);
  j.append(",\"reticulumPubKeyHex\":");
  j.appendQuoted(rnsPubHex);
  j.appendf(",\"reticulumStampReady\":%s,\"reticulumPeerCount\":%u,"
            "\"channelCount\":%u,\"peerCount\":%u,\"msgCount\":%u,\"unread\":%u,"
            "\"revision\":%lu,\"activeProtocol\":%u},",
            mesh_->reticulumStampReady() ? "true" : "false",
            static_cast<unsigned>(mesh_->reticulumPeerCount()),
            static_cast<unsigned>(mesh_->channelCount()), static_cast<unsigned>(mesh_->peerCount()),
            static_cast<unsigned>(mesh_->messageCount()),
            static_cast<unsigned>(mesh_->totalUnreadCount()),
            static_cast<unsigned long>(mesh_->revision()),
            static_cast<unsigned>(mesh_->activeProtocol()));

  j.append("\"gps\":{");
#if defined(LILYOS_HAS_GPS)
  if (gps_ != nullptr) {
    const auto& gc = gps_->config();
    const auto& gs = gps_->snapshot();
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
  } else
#endif
  {
    j.append("\"detected\":false,\"enabled\":false,\"chip\":\"None\",\"hasFix\":false,"
             "\"fixMode\":0,\"lat\":0,\"lon\":0,\"altM\":0,\"satsUsed\":0,\"satsInView\":0,"
             "\"config\":{\"enabled\":false,\"constellationMask\":0,\"powerMode\":0,"
             "\"updateRateSec\":1,\"broadcastPosition\":false,\"broadcastIntervalMin\":15,"
             "\"preciseLocation\":false,\"coordFormat\":0,\"imperialUnits\":false,"
             "\"syncClockFromGps\":false,\"tzOffsetMinutes\":0}},");
  }

  j.append("\"audio\":{");
#if !defined(LILYOS_HEADLESS)
  if (audio_ != nullptr) {
    const auto& ac = audio_->config();
    j.appendf("\"speakerReady\":%s,\"micDetected\":%s,\"volumePct\":%u,\"silent\":%s,"
              "\"keyClicks\":%s,\"quietHours\":%s,\"config\":{\"msgTone\":%u,\"channelTone\":%u,"
              "\"quietStartHour\":%u,\"quietEndHour\":%u,\"keyRepeat\":%u,\"symbolLock\":%s}},",
              audio_->speakerReady() ? "true" : "false", audio_->micDetected() ? "true" : "false",
              static_cast<unsigned>(st.volumePct), audio_->isSilent() ? "true" : "false",
              st.keyClicks ? "true" : "false", st.quietHours ? "true" : "false",
              static_cast<unsigned>(ac.msgTone), static_cast<unsigned>(ac.channelTone),
              static_cast<unsigned>(ac.quietStartHour), static_cast<unsigned>(ac.quietEndHour),
              static_cast<unsigned>(ac.keyRepeat), ac.symbolLock ? "true" : "false");
  } else
#endif
  {
    j.append("\"speakerReady\":false,\"micDetected\":false,\"volumePct\":0,\"silent\":true,"
             "\"keyClicks\":false,\"quietHours\":false,\"config\":{\"msgTone\":0,\"channelTone\":0,"
             "\"quietStartHour\":22,\"quietEndHour\":7,\"keyRepeat\":0,\"symbolLock\":false}},");
  }

  j.append("\"connectivity\":{\"wifi\":{");
  j.appendf("\"enabled\":%s,\"connected\":%s,\"ssid\":", wifi_->isEnabled() ? "true" : "false",
            wifi_->isConnected() ? "true" : "false");
  j.appendQuoted(wifi_->connectedSsid());
  j.append(",\"ip\":");
  j.appendQuoted(wifi_->ipAddress());
  j.appendf(",\"rssi\":%d,\"autoConnect\":%s,\"ntpSynced\":%s,\"powerSave\":%s,\"powerSavePref\":%s,\"status\":",
            static_cast<int>(wifi_->rssiDbm()), wifi_->config().autoConnect ? "true" : "false",
            wifi_->ntpSynced() ? "true" : "false",
            wifi_->isPowerSaveActive() ? "true" : "false",
            wifi_->powerSavePref() ? "true" : "false");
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
  j.appendf("\"tcpActive\":%s,\"mcTcpConn\":%s,\"mtTcpConn\":%s,\"rnodeTcpConn\":%s,"
            "\"rnodeBleConn\":%s,\"rnodeSerialActive\":%s,\"rnodeOnline\":%s,"
            "\"rnodeRx\":%lu,\"rnodeTx\":%lu,\"rnodeFreqHz\":%lu,\"rnodeBwHz\":%lu,"
            "\"rnodeSf\":%u,\"rnodeCr\":%u,\"rxCmds\":%lu,\"txResps\":%lu},",
            companion_->tcpServerActive() ? "true" : "false",
            companion_->mcTcpConnected() ? "true" : "false",
            companion_->mtTcpConnected() ? "true" : "false",
            companion_->rnodeTcpConnected() ? "true" : "false",
            companion_->rnodeBleConnected() ? "true" : "false",
            companion_->rnodeSerialActive() ? "true" : "false",
            companion_->rnodeOnline() ? "true" : "false",
            static_cast<unsigned long>(companion_->rnodeRxCount()),
            static_cast<unsigned long>(companion_->rnodeTxCount()),
            static_cast<unsigned long>(companion_->rnodeFreqHz()),
            static_cast<unsigned long>(companion_->rnodeBwHz()),
            static_cast<unsigned>(companion_->rnodeSf()),
            static_cast<unsigned>(companion_->rnodeCr()),
            static_cast<unsigned long>(companion_->rxCmdCount()),
            static_cast<unsigned long>(companion_->txRespCount()));
  j.append("\"web\":{");
  j.appendf("\"enabled\":%s,\"pinEnabled\":%s,\"mirrorEnabled\":%s,\"mirrorActive\":%s,\"hostname\":",
            config_.enabled ? "true" : "false", config_.pinEnabled ? "true" : "false",
            config_.mirrorEnabled ? "true" : "false", mirrorSessionActive_ ? "true" : "false");
  j.appendQuoted(config_.hostname);
  j.appendf(",\"apPassSet\":%s}", config_.apPass[0] != '\0' ? "true" : "false");
  j.append(",\"mqtt\":{");
  if (hooks_.mqtt != nullptr) {
    const auto& mc = hooks_.mqtt->config();
    const auto& mm = hooks_.mqtt->metrics();
    j.appendf("\"enabled\":%s,\"connected\":%s,\"connecting\":%s,\"tlsEnabled\":%s,"
              "\"subscribeEnabled\":%s,\"uplinkEnabled\":%s,\"gatewayUplink\":%s,"
              "\"port\":%u,\"hasPassword\":%s,\"rxPackets\":%lu,\"rxDecoded\":%lu,"
              "\"txPackets\":%lu,\"txDropped\":%lu,\"subCount\":%u,\"lastRxSec\":%lu,\"host\":",
              mc.enabled ? "true" : "false", mm.connected ? "true" : "false",
              mm.connecting ? "true" : "false", mc.tlsEnabled ? "true" : "false",
              mc.subscribeEnabled ? "true" : "false", mc.uplinkEnabled ? "true" : "false",
              mc.gatewayUplink ? "true" : "false", static_cast<unsigned>(mc.port),
              mc.password[0] != '\0' ? "true" : "false", static_cast<unsigned long>(mm.rxPackets),
              static_cast<unsigned long>(mm.rxDecoded), static_cast<unsigned long>(mm.txPackets),
              static_cast<unsigned long>(mm.txDropped), static_cast<unsigned>(mm.subCount),
              static_cast<unsigned long>(mm.lastRxEpochSec));
    j.appendQuoted(mc.host);
    j.append(",\"username\":");
    j.appendQuoted(mc.username);
    j.append(",\"rootTopic\":");
    j.appendQuoted(mc.rootTopic);
    j.append(",\"subSummary\":");
    j.appendQuoted(mm.subSummary);
    j.append(",\"lastError\":");
    j.appendQuoted(mm.lastError);
  } else {
    j.append("\"enabled\":false,\"connected\":false,\"connecting\":false");
  }
  j.append("},\"rnsHub\":{");
  {
    const auto& rh = companion_->rnsHubConfig();
    const auto& gs = mesh_->rnsGatewayStats();
    j.appendf("\"enabled\":%s,\"connected\":%s,\"gateway\":%s,\"autoAnnounceMin\":%u,\"port\":%u,"
              "\"rxPackets\":%lu,\"txPackets\":%lu,\"gwLoraToTcp\":%lu,\"gwTcpToLora\":%lu,"
              "\"gwPathReqs\":%lu,\"gwPathResps\":%lu,\"gwDroppedRate\":%lu,\"host\":",
              rh.enabled ? "true" : "false", companion_->rnsHubConnected() ? "true" : "false",
              mesh_->rnsGateway() ? "true" : "false",
              static_cast<unsigned>(mesh_->rnsAutoAnnounceMin()), static_cast<unsigned>(rh.port),
              static_cast<unsigned long>(companion_->rnsHubRxCount()),
              static_cast<unsigned long>(companion_->rnsHubTxCount()),
              static_cast<unsigned long>(gs.loraToTcp), static_cast<unsigned long>(gs.tcpToLora),
              static_cast<unsigned long>(gs.pathRequests),
              static_cast<unsigned long>(gs.pathResponses),
              static_cast<unsigned long>(gs.droppedRate));
    j.appendQuoted(rh.host);
    j.append(",\"activeHost\":");
    j.appendQuoted(companion_->rnsHubActiveHost());
    j.append(",\"status\":");
    j.appendQuoted(companion_->rnsHubStatus());
  }
  j.append("}},");

  j.append("\"settings\":{");
  j.appendf("\"displayBrightnessPct\":%u,\"displayTimeoutSec\":%u,\"kbBrightnessPct\":%u,"
            "\"kbTimeoutSec\":%u,\"kbAutoCap\":%s,\"kbDoubleSpacePeriod\":%s,"
            "\"trackballSpeed\":%u,\"trackballAccel\":%s,\"trackballHoldMs\":%u,"
            "\"volumePct\":%u,\"keyClicks\":%s,\"quietHours\":%s,\"showChatHops\":%s,\"nodeName\":",
            static_cast<unsigned>(st.displayBrightnessPct),
            static_cast<unsigned>(st.displayTimeoutSec), static_cast<unsigned>(st.kbBrightnessPct),
            static_cast<unsigned>(st.kbTimeoutSec), st.kbAutoCap ? "true" : "false",
            st.kbDoubleSpacePeriod ? "true" : "false", static_cast<unsigned>(st.trackballSpeed),
            st.trackballAccel ? "true" : "false", static_cast<unsigned>(st.trackballHoldMs),
            static_cast<unsigned>(st.volumePct), st.keyClicks ? "true" : "false",
            st.quietHours ? "true" : "false", st.showChatHops ? "true" : "false");
  j.appendQuoted(st.nodeName);
  j.append("},\"secNotes\":{");
  if (hooks_.secNotes != nullptr) {
    const auto tx = hooks_.secNotes->txProgress();
    const auto rx = hooks_.secNotes->rxProgress();
    j.appendf("\"count\":%u,\"unread\":%u,\"revision\":%lu,\"txActive\":%s,\"rxActive\":%s,"
              "\"transport\":",
              static_cast<unsigned>(hooks_.secNotes->count()),
              static_cast<unsigned>(hooks_.secNotes->unreadCount()),
              static_cast<unsigned long>(hooks_.secNotes->revision()),
              tx.active ? "true" : "false", rx.active ? "true" : "false");
    j.appendQuoted(mesh::secureTransportName(hooks_.secNotes->activeTransport()));
  } else {
    j.append("\"count\":0,\"unread\":0,\"revision\":0,\"txActive\":false,\"rxActive\":false,"
             "\"transport\":\"LoRa\"");
  }
  j.append("},\"agent\":{");
  if (hooks_.agent != nullptr) {
    hooks_.agent->copySnapshot(agentSnapScratch_);
    j.appendf("\"enabled\":%s,\"busy\":%s,\"txActive\":%s,\"hasApiKey\":%s,"
              "\"revision\":%lu,\"replies\":%lu,\"hourlyUsed\":%u,\"hourlyLimit\":%u,\"status\":",
              agentSnapScratch_.enabled ? "true" : "false",
              agentSnapScratch_.busy ? "true" : "false",
              agentSnapScratch_.txActive ? "true" : "false",
              agentSnapScratch_.hasApiKey ? "true" : "false",
              static_cast<unsigned long>(hooks_.agent->revision()),
              static_cast<unsigned long>(agentSnapScratch_.totalReplies),
              static_cast<unsigned>(agentSnapScratch_.hourlyUsed),
              static_cast<unsigned>(agentSnapScratch_.hourlyLimit));
    j.appendQuoted(agentSnapScratch_.statusText);
  } else {
    j.append("\"enabled\":false,\"busy\":false,\"txActive\":false,\"hasApiKey\":false,"
             "\"revision\":0,\"replies\":0,\"hourlyUsed\":0,\"hourlyLimit\":20,\"status\":\"Off\"");
  }
  const auto& repCfg = mesh_->repeaterConfig();
  const auto& repSt = mesh_->repeaterStats();
  j.appendf("},\"repeater\":{\"enabled\":%s,\"mtClientRole\":%s,\"relayMeshCore\":%s,"
            "\"relayMeshtastic\":%s,\"relayReticulum\":%s,\"maxFloodHops\":%u,\"maxDutyCyclePct\":%u,\"loopDetect\":%u,"
            "\"localAdvertIntervalMin\":%u,\"advertIntervalMin\":%u,"
            "\"adminPassSet\":%s,\"guestPassSet\":%s,\"neighbors\":%u,"
            "\"stats\":{\"rxConsidered\":%lu,\"relayedFlood\":%lu,\"relayedDirect\":%lu,"
            "\"droppedDup\":%lu,\"droppedLoop\":%lu,\"droppedMaxHops\":%lu,\"droppedDuty\":%lu,"
            "\"droppedQueue\":%lu,\"advertsSent\":%lu,\"remoteLogins\":%lu,\"remoteRequests\":%lu,"
            "\"dutyPct\":%u}},\"theme\":{",
            repCfg.enabled ? "true" : "false", mesh_->mtClientRebroadcast() ? "true" : "false",
            repCfg.relayMeshCore ? "true" : "false", repCfg.relayMeshtastic ? "true" : "false",
            mesh_->rnsLoRaRelay() ? "true" : "false",
            static_cast<unsigned>(repCfg.maxFloodHops),
            static_cast<unsigned>(repCfg.maxDutyCyclePct),
            static_cast<unsigned>(repCfg.loopDetect),
            static_cast<unsigned>(repCfg.localAdvertIntervalMin),
            static_cast<unsigned>(repCfg.advertIntervalMin),
            repCfg.adminPassword[0] != '\0' ? "true" : "false",
            repCfg.guestPassword[0] != '\0' ? "true" : "false",
            static_cast<unsigned>(mesh_->repeaterNeighborCount()),
            static_cast<unsigned long>(repSt.rxConsidered),
            static_cast<unsigned long>(repSt.relayedFlood),
            static_cast<unsigned long>(repSt.relayedDirect),
            static_cast<unsigned long>(repSt.droppedDup),
            static_cast<unsigned long>(repSt.droppedLoop),
            static_cast<unsigned long>(repSt.droppedMaxHops),
            static_cast<unsigned long>(repSt.droppedDuty),
            static_cast<unsigned long>(repSt.droppedQueue),
            static_cast<unsigned long>(repSt.advertsSent),
            static_cast<unsigned long>(repSt.remoteLogins),
            static_cast<unsigned long>(repSt.remoteRequests), static_cast<unsigned>(repSt.dutyPct));

  char bgHex[8]{}, surfHex[8]{}, accHex[8]{};
  core::formatHexColor(themeCfg_.bgColor, bgHex);
  core::formatHexColor(themeCfg_.surfaceColor, surfHex);
  core::formatHexColor(themeCfg_.accentColor, accHex);
  const bool hasWebWp = bsp_->storage().littlefsMounted() && LittleFS.exists(kWebWallpaperPath);
  bool hasDevWp = bsp_->storage().littlefsMounted() && LittleFS.exists(kLfsTdeckWallpaperPath);
  if (!hasDevWp && core::kHasTouchUi && bsp_->storage().sdMounted() &&
      themeCfg_.wallpaperName[0] != '\0') {
    char sdp[64];
    snprintf(sdp, sizeof(sdp), "/wallpapers/%s.rgb565", themeCfg_.wallpaperName);
    bsp::SpiGuard guard(bsp_->spi(), 150);
    if (guard.acquired()) {
      hasDevWp = SD.exists(sdp);
    }
  }
  j.appendf("\"preset\":%u,\"presetName\":", static_cast<unsigned>(themeCfg_.preset));
  j.appendQuoted(core::themePresetName(themeCfg_.preset));
  j.appendf(",\"lightMode\":%s,\"bgColor\":", themeCfg_.lightMode ? "true" : "false");
  j.appendQuoted(bgHex);
  j.append(",\"surfaceColor\":");
  j.appendQuoted(surfHex);
  j.append(",\"accentColor\":");
  j.appendQuoted(accHex);
  j.appendf(",\"wallpaperEnabled\":%s,\"wallpaperDimPct\":%u,\"wallpaperBlurPx\":%u,"
            "\"cardOpacityPct\":%u,\"hasWebWallpaper\":%s,\"hasDeviceWallpaper\":%s,"
            "\"revision\":%lu,\"wallpaperName\":",
            themeCfg_.wallpaperEnabled ? "true" : "false",
            static_cast<unsigned>(themeCfg_.wallpaperDimPct),
            static_cast<unsigned>(themeCfg_.wallpaperBlurPx),
            static_cast<unsigned>(themeCfg_.cardOpacityPct), hasWebWp ? "true" : "false",
            hasDevWp ? "true" : "false", static_cast<unsigned long>(themeRev_));
  j.appendQuoted(themeCfg_.wallpaperName);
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
    } else if (!p.hasFixedRegionFreq && p.profile == core::RadioProfile::Reticulum) {
      defFreq = 915000U;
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
      prof > 3) {
    sendErrJson(422, "VALIDATION_ERROR",
                "profile must be 0 (Meshtastic), 1 (MeshCore), 2 (Raw), or 3 (Reticulum)");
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

  if (core::web::jsonGetBool(s, n, "resetAgc", bv) && bv && n < 32U) {
    if (!radio_->resetAgcNow()) {
      sendErrJson(409, "RADIO_BUSY", "Radio busy or offline; try again in a moment");
      return;
    }
    sendOkJson();
    return;
  }

  if (core::web::jsonGetInt(s, n, "profile", iv) && iv >= 0 && iv <= 3) {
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
  if (core::web::jsonGetInt(s, n, "txPowerDbm", iv) && iv >= -9 && iv <= radio_->maxTxPowerDbm()) {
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
  if (core::web::jsonGetBool(s, n, "okToMqtt", bv)) radio_->setOkToMqtt(bv);

  cfg.preset = core::detectMatchingPreset(cfg);
  const auto err = radio_->applyConfig(cfg, true);
  if (core::web::jsonGetBool(s, n, "enabled", bv)) {
    radio_->setEnabled(bv);
  }
  if (core::web::jsonGetBool(s, n, "listenOnly", bv)) {
    radio_->setListenOnly(bv);
  }
  if (core::web::jsonGetBool(s, n, "resetAgc", bv) && bv) {
    radio_->resetAgcNow();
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

void WebConsoleServer::handleMeshRepeater() {
  ++reqCount_;
  if (!requireAuth()) return;
  const String body = server_.arg("plain");
  const char* s = body.c_str();
  const size_t n = body.length();

  auto cfg = mesh_->repeaterConfig();
  bool changed = false;
  bool bv = false;
  int64_t iv = 0;

  if (core::web::jsonGetBool(s, n, "enabled", bv)) {
    cfg.enabled = bv;
    changed = true;
  }
  if (core::web::jsonGetBool(s, n, "relayMeshCore", bv)) {
    cfg.relayMeshCore = bv;
    changed = true;
  }
  if (core::web::jsonGetBool(s, n, "relayMeshtastic", bv)) {
    cfg.relayMeshtastic = bv;
    changed = true;
  }
  if (core::web::jsonGetInt(s, n, "maxFloodHops", iv)) {
    if (iv < 1) iv = 1;
    if (iv > 63) iv = 63;
    cfg.maxFloodHops = static_cast<uint8_t>(iv);
    changed = true;
  }
  if (core::web::jsonGetInt(s, n, "maxDutyCyclePct", iv)) {
    if (iv < 1) iv = 1;
    if (iv > 50) iv = 50;
    cfg.maxDutyCyclePct = static_cast<uint8_t>(iv);
    changed = true;
  }
  if (core::web::jsonGetInt(s, n, "loopDetect", iv)) {
    if (iv < 0) iv = 0;
    if (iv > 3) iv = 3;
    cfg.loopDetect = static_cast<uint8_t>(iv);
    changed = true;
  }
  if (core::web::jsonGetInt(s, n, "localAdvertIntervalMin", iv)) {
    if (iv < 0) iv = 0;
    if (iv > 720) iv = 720;
    cfg.localAdvertIntervalMin = static_cast<uint16_t>(iv);
    changed = true;
  }
  if (core::web::jsonGetInt(s, n, "advertIntervalMin", iv)) {
    if (iv < 0) iv = 0;
    if (iv > 720) iv = 720;
    cfg.advertIntervalMin = static_cast<uint16_t>(iv);
    changed = true;
  }
  char passBuf[16]{};
  if (core::web::jsonGetString(s, n, "adminPassword", passBuf, sizeof(passBuf)) &&
      passBuf[0] != '\0') {
    snprintf(cfg.adminPassword, sizeof(cfg.adminPassword), "%s", passBuf);
    changed = true;
  }
  if (core::web::jsonGetString(s, n, "guestPassword", passBuf, sizeof(passBuf))) {
    snprintf(cfg.guestPassword, sizeof(cfg.guestPassword), "%s", passBuf);
    changed = true;
  }
  if (changed) {
    mesh_->setRepeaterConfig(cfg, true);
  }
  if (core::web::jsonGetBool(s, n, "mtClientRole", bv)) {
    mesh_->setMtClientRebroadcast(bv, true);
  }
  if (core::web::jsonGetBool(s, n, "relayReticulum", bv)) {
    mesh_->setRnsLoRaRelay(bv, true);
  }
  if (core::web::jsonGetBool(s, n, "resetStats", bv) && bv) {
    mesh_->resetRepeaterStats();
  }
  if (core::web::jsonGetBool(s, n, "sendLocalAdvert", bv) && bv) {
    mesh_->sendAnnounce(true);
  } else if (core::web::jsonGetBool(s, n, "sendAdvert", bv) && bv) {
    mesh_->sendAnnounce(false);
  }
  if (hooks_.onDeviceSettingsUpdated != nullptr) {
    hooks_.onDeviceSettingsUpdated(hooks_.ctx);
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
  if (core::web::jsonGetBool(s, n, "showChatHops", bv)) cfg.showChatHops = bv;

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
#if defined(LILYOS_HEADLESS)
  sendErrJson(404, "FEATURE_UNAVAILABLE", "Audio hardware not present on this board");
  return;
#else
  if (audio_ == nullptr) {
    sendErrJson(404, "FEATURE_UNAVAILABLE", "Audio hardware not present");
    return;
  }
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
#endif
}

void WebConsoleServer::handleGpsSettings() {
  ++reqCount_;
  if (!requireAuth()) return;
#if !defined(LILYOS_HAS_GPS)
  sendErrJson(404, "FEATURE_UNAVAILABLE", "GPS hardware not present on this board");
  return;
#else
  if (gps_ == nullptr) {
    sendErrJson(404, "FEATURE_UNAVAILABLE", "GPS hardware not present");
    return;
  }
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
#endif
}

// ============================================================================
// Appearance, Custom Color Themes & Background Wallpapers (T-Deck + Web/Chat)
// ============================================================================

void WebConsoleServer::handleThemeConfig() {
  ++reqCount_;
  if (!requireAuth()) return;
  const String body = server_.arg("plain");
  const char* s = body.c_str();
  const size_t n = body.length();

  auto next = themeCfg_;
  bool bv = false;
  int64_t iv = 0;
  char strBuf[40]{};

  if (core::web::jsonGetBool(s, n, "reset", bv) && bv) {
    const bool keepWp = next.wallpaperEnabled;
    char keepName[core::kWallpaperNameMaxLen]{};
    std::memcpy(keepName, next.wallpaperName, sizeof(keepName));
    next = core::defaultThemeConfig();
    next.wallpaperEnabled = keepWp;
    std::memcpy(next.wallpaperName, keepName, sizeof(keepName));
  }

  if (core::web::jsonGetInt(s, n, "preset", iv) && iv >= 0 &&
      iv <= static_cast<int64_t>(core::ThemePresetId::Custom)) {
    const auto pid = static_cast<core::ThemePresetId>(iv);
    if (pid != core::ThemePresetId::Custom) {
      const auto p = core::themeConfigFromPreset(pid);
      next.preset = p.preset;
      next.lightMode = p.lightMode;
      next.bgColor = p.bgColor;
      next.surfaceColor = p.surfaceColor;
      next.accentColor = p.accentColor;
    } else {
      next.preset = core::ThemePresetId::Custom;
    }
  }

  bool customColorSet = false;
  if (core::web::jsonGetString(s, n, "bgColor", strBuf, sizeof(strBuf))) {
    uint32_t rgb = 0;
    if (core::parseHexColor(strBuf, rgb)) {
      next.bgColor = rgb;
      customColorSet = true;
    }
  }
  if (core::web::jsonGetString(s, n, "surfaceColor", strBuf, sizeof(strBuf))) {
    uint32_t rgb = 0;
    if (core::parseHexColor(strBuf, rgb)) {
      next.surfaceColor = rgb;
      customColorSet = true;
    }
  }
  if (core::web::jsonGetString(s, n, "accentColor", strBuf, sizeof(strBuf))) {
    uint32_t rgb = 0;
    if (core::parseHexColor(strBuf, rgb)) {
      next.accentColor = rgb;
      customColorSet = true;
    }
  }
  if (core::web::jsonGetBool(s, n, "lightMode", bv)) {
    next.lightMode = bv;
    customColorSet = true;
  }
  if (customColorSet) {
    next.preset = core::ThemePresetId::Custom;
  }

  if (core::web::jsonGetBool(s, n, "wallpaperEnabled", bv)) next.wallpaperEnabled = bv;
  if (core::web::jsonGetInt(s, n, "wallpaperDimPct", iv)) {
    next.wallpaperDimPct = static_cast<uint8_t>(iv < 0 ? 0 : (iv > 90 ? 90 : iv));
  }
  if (core::web::jsonGetInt(s, n, "wallpaperBlurPx", iv)) {
    next.wallpaperBlurPx = static_cast<uint8_t>(iv < 0 ? 0 : (iv > 20 ? 20 : iv));
  }
  if (core::web::jsonGetInt(s, n, "cardOpacityPct", iv)) {
    next.cardOpacityPct = static_cast<uint8_t>(iv < 55 ? 55 : (iv > 100 ? 100 : iv));
  }
  if (core::web::jsonGetString(s, n, "wallpaperName", strBuf, sizeof(strBuf))) {
    snprintf(next.wallpaperName, sizeof(next.wallpaperName), "%s", strBuf);
  }

  if (core::web::jsonGetString(s, n, "deleteWallpaper", strBuf, sizeof(strBuf)) &&
      strBuf[0] != '\0') {
    char slug[core::kWallpaperNameMaxLen]{};
    core::theme_detail::sanitizeWallpaperName(slug, strBuf);
    if (std::strcmp(slug, "custom") == 0) {
      if (bsp_->storage().littlefsMounted() && LittleFS.exists(kLfsTdeckWallpaperPath)) {
        LittleFS.remove(kLfsTdeckWallpaperPath);
      }
      if (bsp_->storage().sdMounted()) {
        bsp::SpiGuard guard(bsp_->spi(), 300);
        if (guard.acquired() && SD.exists("/wallpapers/custom.rgb565")) {
          SD.remove("/wallpapers/custom.rgb565");
        }
      }
    } else if (slug[0] != '\0' && bsp_->storage().sdMounted()) {
      char sdp[64];
      snprintf(sdp, sizeof(sdp), "/wallpapers/%s.rgb565", slug);
      bsp::SpiGuard guard(bsp_->spi(), 300);
      if (guard.acquired() && SD.exists(sdp)) SD.remove(sdp);
    }
    if (std::strcmp(next.wallpaperName, slug) == 0) {
      next.wallpaperName[0] = '\0';
      next.wallpaperEnabled = false;
    }
  }

  if (core::web::jsonGetBool(s, n, "clearWallpaper", bv) && bv) {
    if (bsp_->storage().littlefsMounted()) {
      if (LittleFS.exists(kWebWallpaperPath)) LittleFS.remove(kWebWallpaperPath);
      if (LittleFS.exists(kLfsTdeckWallpaperPath)) LittleFS.remove(kLfsTdeckWallpaperPath);
    }
    next.wallpaperEnabled = false;
    next.wallpaperName[0] = '\0';
  }

  themeCfg_ = core::sanitizeThemeConfig(next);
  saveThemeToNvs();
  ++themeRev_;
  if (hooks_.onThemeUpdated != nullptr) {
    hooks_.onThemeUpdated(hooks_.ctx);
  }

  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  j.appendf("{\"ok\":true,\"revision\":%lu}", static_cast<unsigned long>(themeRev_));
  sendJson(200, jsonBuf_);
}

void WebConsoleServer::handleThemeWallpaperGet() {
  ++reqCount_;
  if (!bsp_->storage().littlefsMounted() || !LittleFS.exists(kWebWallpaperPath)) {
    server_.send(404, "text/plain", "No wallpaper");
    return;
  }
  File f = LittleFS.open(kWebWallpaperPath, "r");
  if (!f || f.isDirectory()) {
    if (f) f.close();
    server_.send(404, "text/plain", "No wallpaper");
    return;
  }
  server_.sendHeader("Cache-Control", "public, max-age=300");
  server_.streamFile(f, "image/jpeg");
  f.close();
}

void WebConsoleServer::handleThemeWallpapersList() {
  ++reqCount_;
  if (!requireAuth()) return;
  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  const bool hasWeb = bsp_->storage().littlefsMounted() && LittleFS.exists(kWebWallpaperPath);
  const bool hasLfsDev =
      bsp_->storage().littlefsMounted() && LittleFS.exists(kLfsTdeckWallpaperPath);
  j.appendf("{\"hasWebWallpaper\":%s,\"hasLfsDeviceWallpaper\":%s,\"sdMounted\":%s,\"items\":[",
            hasWeb ? "true" : "false", hasLfsDev ? "true" : "false",
            bsp_->storage().sdMounted() ? "true" : "false");

  size_t emitted = 0;
  bool sawCustom = false;
  if (core::kHasTouchUi && bsp_->storage().sdMounted()) {
    bsp::SpiGuard guard(bsp_->spi(), 350);
    if (guard.acquired() && SD.exists("/wallpapers")) {
      File dir = SD.open("/wallpapers");
      if (dir && dir.isDirectory()) {
        File entry = dir.openNextFile();
        int lim = 24;
        while (entry && lim-- > 0) {
          if (!entry.isDirectory() && entry.size() == kTdeckWallpaperBytes) {
            const char* rawNm = entry.name();
            const char* sl = std::strrchr(rawNm, '/');
            const char* nm = (sl != nullptr) ? (sl + 1) : rawNm;
            const size_t nlen = std::strlen(nm);
            if (nlen > 7 && std::strcmp(nm + nlen - 7, ".rgb565") == 0) {
              char slug[32]{};
              const size_t copy = (nlen - 7 < 31) ? (nlen - 7) : 31;
              std::memcpy(slug, nm, copy);
              slug[copy] = '\0';
              if (std::strcmp(slug, "custom") == 0) sawCustom = true;
              j.appendf("%s{\"name\":", emitted++ ? "," : "");
              j.appendQuoted(slug);
              j.append(",\"storage\":\"sd\"}");
            }
          }
          entry.close();
          entry = dir.openNextFile();
        }
      }
      if (dir) dir.close();
    }
  }
  if (hasLfsDev && !sawCustom) {
    j.appendf("%s{\"name\":\"custom\",\"storage\":\"lfs\"}", emitted++ ? "," : "");
  }
  j.append("]}");
  sendJson(200, jsonBuf_);
}

void WebConsoleServer::handleThemeWallpaperUploadData() {
  HTTPUpload& up = server_.upload();
  if (up.status == UPLOAD_FILE_START) {
    if (wifi_ != nullptr) wifi_->setPowerSave(false);
    wpUploadOk_ = false;
    wpUploadToSd_ = false;
    wpUploadIsTdeck_ = false;
    wpUploadBytes_ = 0;
    wpUploadPath_[0] = '\0';
    wpUploadSlug_[0] = '\0';
    wpUploadErr_[0] = '\0';

    if (!isAuthenticated()) {
      snprintf(wpUploadErr_, sizeof(wpUploadErr_), "PIN required");
      return;
    }

    const String kindArg = server_.hasArg("kind") ? server_.arg("kind") : "web";
    wpUploadIsTdeck_ = (kindArg == "tdeck");
    if (wpUploadIsTdeck_) {
      if (!core::kHasTouchUi) {
        snprintf(wpUploadErr_, sizeof(wpUploadErr_), "Device screen wallpaper is T-Deck Plus only");
        return;
      }
      const String nameArg = server_.hasArg("name") ? server_.arg("name") : "custom";
      core::theme_detail::sanitizeWallpaperName(wpUploadSlug_, nameArg.c_str());
      if (wpUploadSlug_[0] == '\0') snprintf(wpUploadSlug_, sizeof(wpUploadSlug_), "custom");

      if (bsp_->storage().sdMounted()) {
        wpUploadToSd_ = true;
        snprintf(wpUploadPath_, sizeof(wpUploadPath_), "/wallpapers/%s.rgb565", wpUploadSlug_);
        bsp::SpiGuard guard(bsp_->spi(), 350);
        if (guard.acquired()) {
          if (!SD.exists("/wallpapers")) SD.mkdir("/wallpapers");
          File f = SD.open(wpUploadPath_, FILE_WRITE);
          if (f) {
            f.close();
            wpUploadOk_ = true;
          } else {
            snprintf(wpUploadErr_, sizeof(wpUploadErr_), "Could not create SD wallpaper file");
          }
        } else {
          snprintf(wpUploadErr_, sizeof(wpUploadErr_), "MicroSD busy");
        }
      } else if (bsp_->storage().littlefsMounted()) {
        wpUploadToSd_ = false;
        snprintf(wpUploadSlug_, sizeof(wpUploadSlug_), "custom");
        snprintf(wpUploadPath_, sizeof(wpUploadPath_), "%s", kLfsTdeckWallpaperPath);
        if (!LittleFS.exists("/ui")) LittleFS.mkdir("/ui");
        File f = LittleFS.open(wpUploadPath_, FILE_WRITE);
        if (f) {
          f.close();
          wpUploadOk_ = true;
        } else {
          snprintf(wpUploadErr_, sizeof(wpUploadErr_), "LittleFS write failed");
        }
      } else {
        snprintf(wpUploadErr_, sizeof(wpUploadErr_), "No storage mounted");
      }
    } else {
      // Web Console + /chat responsive background JPEG (stored in LittleFS on both Heltec & T-Deck)
      if (!bsp_->storage().littlefsMounted()) {
        snprintf(wpUploadErr_, sizeof(wpUploadErr_), "LittleFS not mounted");
        return;
      }
      wpUploadToSd_ = false;
      snprintf(wpUploadPath_, sizeof(wpUploadPath_), "%s", kWebWallpaperPath);
      if (!LittleFS.exists("/ui")) LittleFS.mkdir("/ui");
      File f = LittleFS.open(wpUploadPath_, FILE_WRITE);
      if (f) {
        f.close();
        wpUploadOk_ = true;
      } else {
        snprintf(wpUploadErr_, sizeof(wpUploadErr_), "LittleFS write failed");
      }
    }
  } else if (up.status == UPLOAD_FILE_WRITE) {
    if (!wpUploadOk_ || up.currentSize == 0) return;
    const size_t maxBytes = wpUploadIsTdeck_ ? kTdeckWallpaperBytes : kMaxWebWallpaperBytes;
    if (wpUploadBytes_ + up.currentSize > maxBytes) {
      wpUploadOk_ = false;
      snprintf(wpUploadErr_, sizeof(wpUploadErr_),
               wpUploadIsTdeck_ ? "T-Deck RGB565 must be exactly 153600 bytes"
                                : "Web wallpaper exceeds 240 KB limit");
      return;
    }
    bool wrote = false;
    if (wpUploadToSd_) {
      bsp::SpiGuard guard(bsp_->spi(), 350);
      if (guard.acquired()) {
        File f = SD.open(wpUploadPath_, FILE_APPEND);
        if (f) {
          wrote = (f.write(up.buf, up.currentSize) == up.currentSize);
          f.close();
        }
      }
    } else {
      File f = LittleFS.open(wpUploadPath_, FILE_APPEND);
      if (f) {
        wrote = (f.write(up.buf, up.currentSize) == up.currentSize);
        f.close();
      }
    }
    if (wrote) {
      wpUploadBytes_ += up.currentSize;
    } else {
      wpUploadOk_ = false;
      snprintf(wpUploadErr_, sizeof(wpUploadErr_), "Storage write error");
    }
  } else if (up.status == UPLOAD_FILE_END) {
    if (wpUploadOk_ && wpUploadIsTdeck_ && wpUploadBytes_ != kTdeckWallpaperBytes) {
      wpUploadOk_ = false;
      snprintf(wpUploadErr_, sizeof(wpUploadErr_), "Invalid RGB565 size (%u != 153600)",
               static_cast<unsigned>(wpUploadBytes_));
    }
  }
}

void WebConsoleServer::handleThemeWallpaperUploadDone() {
  ++reqCount_;
  if (!wpUploadOk_) {
    sendErrJson(422, "UPLOAD_FAILED", wpUploadErr_[0] ? wpUploadErr_ : "Wallpaper upload failed");
    return;
  }
  themeCfg_.wallpaperEnabled = true;
  if (wpUploadIsTdeck_ && wpUploadSlug_[0] != '\0') {
    snprintf(themeCfg_.wallpaperName, sizeof(themeCfg_.wallpaperName), "%s", wpUploadSlug_);
  }
  themeCfg_ = core::sanitizeThemeConfig(themeCfg_);
  saveThemeToNvs();
  ++themeRev_;
  if (hooks_.onThemeUpdated != nullptr) {
    hooks_.onThemeUpdated(hooks_.ctx);
  }
  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  j.appendf("{\"ok\":true,\"kind\":\"%s\",\"bytes\":%u,\"revision\":%lu,\"name\":",
            wpUploadIsTdeck_ ? "tdeck" : "web", static_cast<unsigned>(wpUploadBytes_),
            static_cast<unsigned long>(themeRev_));
  j.appendQuoted(wpUploadSlug_);
  j.append("}");
  sendJson(200, jsonBuf_);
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
  } else if (std::strcmp(act, "powerSave") == 0) {
    bool ps = false;
    if (core::web::jsonGetBool(s, n, "enabled", ps)) {
      wifi_->setPowerSavePref(ps);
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
  if (core::web::jsonGetInt(s, n, "profile", iv) && iv >= 0 && iv <= 3) {
    ble_->setProfile(static_cast<BleProfile>(iv));
  }
  if (core::web::jsonGetBool(s, n, "clearBonds", bv) && bv) {
    ble_->clearBonds();
  }
  if (core::web::jsonGetBool(s, n, "enabled", bv)) {
    if (bv && hooks_.onBleBeforeEnable != nullptr) {
      // Reply cleanly before Wi-Fi/SoftAP shut down to make room for BLE
      sendOkJson();
      delay(80);
      hooks_.onBleBeforeEnable(hooks_.ctx);
      ble_->setEnabled(true);
      if (hooks_.onDeviceSettingsUpdated != nullptr) {
        hooks_.onDeviceSettingsUpdated(hooks_.ctx);
      }
      return;
    }
    ble_->setEnabled(bv);
  }
  if (hooks_.onDeviceSettingsUpdated != nullptr) {
    hooks_.onDeviceSettingsUpdated(hooks_.ctx);
  }
  sendOkJson();
}

void WebConsoleServer::handleMqttAction() {
  ++reqCount_;
  if (!requireAuth()) return;
  if (hooks_.mqtt == nullptr) {
    sendErrJson(503, "MQTT_UNAVAILABLE", "MQTT service not initialized");
    return;
  }
  const String body = server_.arg("plain");
  const char* s = body.c_str();
  const size_t n = body.length();

  char action[24]{};
  if (core::web::jsonGetString(s, n, "action", action, sizeof(action))) {
    if (std::strcmp(action, "disconnect") == 0) {
      auto next = hooks_.mqtt->config();
      next.enabled = false;
      hooks_.mqtt->saveConfig(next, false);
      sendOkJson();
      return;
    }
    if (std::strcmp(action, "reconnect") == 0) {
      hooks_.mqtt->reconnectNow();
      sendOkJson();
      return;
    }
  }

  auto next = hooks_.mqtt->config();
  bool bv = false;
  int64_t iv = 0;
  char strBuf[80]{};

  if (core::web::jsonGetBool(s, n, "enabled", bv)) next.enabled = bv;
  if (core::web::jsonGetBool(s, n, "tlsEnabled", bv)) next.tlsEnabled = bv;
  if (core::web::jsonGetBool(s, n, "subscribeEnabled", bv)) next.subscribeEnabled = bv;
  if (core::web::jsonGetBool(s, n, "uplinkEnabled", bv)) next.uplinkEnabled = bv;
  if (core::web::jsonGetBool(s, n, "gatewayUplink", bv)) next.gatewayUplink = bv;
  if (core::web::jsonGetInt(s, n, "port", iv) && iv >= 1 && iv <= 65535) {
    next.port = static_cast<uint16_t>(iv);
  }
  if (core::web::jsonGetString(s, n, "host", strBuf, sizeof(strBuf))) {
    snprintf(next.host, sizeof(next.host), "%.63s", strBuf);
  }
  if (core::web::jsonGetString(s, n, "username", strBuf, sizeof(strBuf))) {
    snprintf(next.username, sizeof(next.username), "%.31s", strBuf);
  }
  if (core::web::jsonGetString(s, n, "password", strBuf, sizeof(strBuf))) {
    // Blank password preserves saved password unless clearPassword=true
    if (strBuf[0] != '\0') {
      snprintf(next.password, sizeof(next.password), "%.31s", strBuf);
    }
  }
  if (core::web::jsonGetBool(s, n, "clearPassword", bv) && bv) {
    next.password[0] = '\0';
  }
  if (core::web::jsonGetString(s, n, "rootTopic", strBuf, sizeof(strBuf))) {
    snprintf(next.rootTopic, sizeof(next.rootTopic), "%.47s", strBuf);
  }

  hooks_.mqtt->saveConfig(next, true);
  sendOkJson();
}

void WebConsoleServer::handleRnsHubAction() {
  ++reqCount_;
  if (!requireAuth()) return;
  if (companion_ == nullptr) {
    sendErrJson(503, "RNS_HUB_UNAVAILABLE", "Companion bridge not initialized");
    return;
  }
  const String body = server_.arg("plain");
  const char* s = body.c_str();
  const size_t n = body.length();

  auto next = companion_->rnsHubConfig();
  bool dirty = false;
  bool bv = false;
  int64_t iv = 0;
  char strBuf[80]{};

  if (core::web::jsonGetBool(s, n, "enabled", bv)) {
    next.enabled = bv;
    dirty = true;
  }
  if (core::web::jsonGetString(s, n, "host", strBuf, sizeof(strBuf))) {
    snprintf(next.host, sizeof(next.host), "%.63s", strBuf);
    dirty = true;
  }
  if (core::web::jsonGetInt(s, n, "port", iv) && iv >= 1 && iv <= 65535) {
    next.port = static_cast<uint16_t>(iv);
    dirty = true;
  }
  if (dirty) {
    companion_->setRnsHubConfig(next, true);
  }
  if (core::web::jsonGetBool(s, n, "gateway", bv) && mesh_ != nullptr) {
    mesh_->setRnsGateway(bv, true);
  }
  if (core::web::jsonGetInt(s, n, "autoAnnounceMin", iv) && iv >= 0 && iv <= 1440 &&
      mesh_ != nullptr) {
    mesh_->setRnsAutoAnnounceMin(static_cast<uint16_t>(iv), true);
  }
  if (core::web::jsonGetBool(s, n, "resetGatewayStats", bv) && bv && mesh_ != nullptr) {
    mesh_->resetRnsGatewayStats();
  }
  if (core::web::jsonGetString(s, n, "requestPath", strBuf, sizeof(strBuf)) &&
      strBuf[0] != '\0' && mesh_ != nullptr) {
    // Strip optional angle brackets / whitespace around a 32-hex Reticulum destination hash
    char cleanHex[40]{};
    size_t cPos = 0;
    for (size_t i = 0; strBuf[i] != '\0' && cPos + 1U < sizeof(cleanHex); ++i) {
      const char ch = strBuf[i];
      if ((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F')) {
        cleanHex[cPos++] = ch;
      }
    }
    cleanHex[cPos] = '\0';
    uint8_t targetDest[core::reticulum::kTruncHashLen]{};
    if (cPos != 32U || core::crypto::hexDecode(cleanHex, targetDest, sizeof(targetDest)) !=
                           core::reticulum::kTruncHashLen) {
      sendErrJson(422, "VALIDATION_ERROR", "Enter a valid 32-character hex Reticulum address");
      return;
    }
    const auto err = mesh_->sendReticulumPathRequest(targetDest);
    if (err != core::Error::Ok) {
      sendErrJson(409, "PATH_REQ_BLOCKED",
                  "Switch to Reticulum (TX enabled) or connect TCP Hub to send a Path Request");
      return;
    }
  }
  if (core::web::jsonGetBool(s, n, "announce", bv) && bv && mesh_ != nullptr) {
    if (!mesh_->sendReticulumAnnounceOverTcp()) {
      sendErrJson(409, "RNS_HUB_OFFLINE", "Reticulum TCP Hub is not connected");
      return;
    }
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
#if !defined(LILYOS_HEADLESS)
    if (hooks_.lvgl != nullptr) hooks_.lvgl->wakeDisplay();
#else
    if (bsp_ != nullptr) bsp_->display().setSleep(false);
#endif
    if (hooks_.onReplayBoot != nullptr) hooks_.onReplayBoot(hooks_.ctx);
    sendOkJson();
  } else if (std::strcmp(act, "sleepScreen") == 0) {
#if !defined(LILYOS_HEADLESS)
    if (hooks_.lvgl != nullptr) {
      hooks_.lvgl->sleepDisplay();
    } else if (bsp_ != nullptr) {
      bsp_->display().setSleep(true);
    }
#else
    if (bsp_ != nullptr) bsp_->display().setSleep(true);
#endif
    sendOkJson();
  } else if (std::strcmp(act, "wakeScreen") == 0) {
#if !defined(LILYOS_HEADLESS)
    if (hooks_.lvgl != nullptr) {
      hooks_.lvgl->wakeDisplay();
    } else if (bsp_ != nullptr) {
      bsp_->display().setSleep(false);
    }
#else
    if (bsp_ != nullptr) bsp_->display().setSleep(false);
#endif
    sendOkJson();
  } else if (std::strcmp(act, "setTime") == 0) {
    int64_t epochSec = 0;
    if (!core::web::jsonGetInt(body.c_str(), body.length(), "epochSec", epochSec) ||
        epochSec < 1700000000LL || epochSec > 4102444800LL) {
      sendErrJson(422, "VALIDATION_ERROR", "Valid epochSec (>= 1700000000) required");
      return;
    }
    struct timeval tv{};
    tv.tv_sec = static_cast<time_t>(epochSec);
    tv.tv_usec = 0;
    settimeofday(&tv, nullptr);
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
#if defined(LILYOS_HEADLESS)
  sendErrJson(404, "FEATURE_UNAVAILABLE", "Screen mirror is not available on this board");
  return;
#else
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
  lastMirrorActivityMs_ = millis();
#endif
}

void WebConsoleServer::handleMirrorInput() {
  ++reqCount_;
  if (!requireAuth()) return;
#if defined(LILYOS_HEADLESS)
  sendErrJson(404, "FEATURE_UNAVAILABLE", "Screen mirror is not available on this board");
  return;
#else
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
#endif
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

  ChunkedJsonStream j{server_, jsonBuf_, sizeof(jsonBuf_), 0};
  j.begin(200);
  j.appendf("{\"activeProtocol\":%u,\"revision\":%lu,\"unread\":%u,\"maxChannels\":%u,\"channels\":[",
            static_cast<unsigned>(mesh_->activeProtocol()),
            static_cast<unsigned long>(mesh_->revision()),
            static_cast<unsigned>(mesh_->totalUnreadCount()),
            static_cast<unsigned>(mesh::MeshService::kMaxChannels));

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
    if (p->protocol == core::MeshProtocol::Reticulum) {
      char rnsPeerHex[33]{};
      if (mesh_->formatReticulumPeerHashHex(p->nodeId, rnsPeerHex)) {
        j.append(",\"rnsHash\":");
        j.appendQuoted(rnsPeerHex);
      }
      j.appendf(",\"viaTcp\":%s", mesh_->isReticulumPeerViaTcp(p->nodeId) ? "true" : "false");
    }
    j.appendf(",\"role\":%u,\"roleLabel\":", static_cast<unsigned>(p->nodeRole));
    j.appendQuoted(peerRoleLabel(p->nodeRole));
    j.appendf(",\"isRepeater\":%s,\"pinned\":%s,\"hasPubKey\":%s,\"rssi\":%.1f,\"snr\":%.1f,\"hops\":%u,"
              "\"lastHeardSec\":%lu,\"hasPosition\":%s,\"lat\":%.6f,\"lon\":%.6f,\"altM\":%ld,"
              "\"unread\":%u,\"lastPreview\":",
              isRepeater ? "true" : "false", p->pinned ? "true" : "false",
              p->hasPubKey ? "true" : "false", static_cast<double>(p->lastRssiDbm),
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
  for (size_t i = 0; i < mCount; ++i) {
    const auto* m = mesh_->messageAt(i);
    if (m == nullptr) continue;
    j.appendf("%s{\"seqId\":%lu,\"packetId\":%lu,\"protocol\":%u,\"isChannel\":%s,\"channelId\":%u,"
              "\"viaMqtt\":%s,\"peerNodeId\":%lu,\"outgoing\":%s,\"delivered\":%s,\"failed\":%s,"
              "\"pki\":%s,\"ts\":%lu,\"rssi\":%.1f,\"snr\":%.1f,\"hops\":%u,\"sender\":",
              (i > 0) ? "," : "", static_cast<unsigned long>(m->seqId),
              static_cast<unsigned long>(m->packetId),
              static_cast<unsigned>(m->protocol), m->isChannel ? "true" : "false",
              static_cast<unsigned>(m->channelId), m->viaMqtt ? "true" : "false",
              static_cast<unsigned long>(m->peerNodeId), m->outgoing ? "true" : "false",
              m->delivered ? "true" : "false", m->failed ? "true" : "false",
              m->pkiEncrypted ? "true" : "false", static_cast<unsigned long>(m->timestampSec),
              static_cast<double>(m->rssiDbm), static_cast<double>(m->snrDb),
              static_cast<unsigned>(m->hops));
    j.appendQuoted(m->senderName);
    j.append(",\"text\":");
    j.appendQuoted(m->text);
    const auto* rt = mesh_->messageRouteAt(i);
    if (rt != nullptr && rt->replyToPacketId != 0U) {
      j.appendf(",\"replyId\":%lu", static_cast<unsigned long>(rt->replyToPacketId));
    }
    if (rt != nullptr && rt->hopHashCount > 0U) {
      j.append(",\"hopPath\":[");
      for (uint8_t hi = 0; hi < rt->hopHashCount; ++hi) {
        j.appendf("%s\"0x%02X\"", (hi > 0U) ? "," : "", static_cast<unsigned>(rt->hopHashes[hi]));
      }
      j.append("]");
    }
    j.append("}");
  }
  j.append("]}");
  j.end();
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

  int64_t replyIdVal = 0;
  uint32_t replyId = 0;
  if (core::web::jsonGetInt(s, n, "replyId", replyIdVal) && replyIdVal > 0 &&
      replyIdVal <= 0xFFFFFFFFLL) {
    replyId = static_cast<uint32_t>(replyIdVal);
  }

  core::Error err = core::Error::InvalidArg;
  if (isChannel) {
    int64_t chId = 0;
    if (!core::web::jsonGetInt(s, n, "channelId", chId) || chId < 0 || chId > 255) {
      sendErrJson(422, "VALIDATION_ERROR", "Missing channelId");
      return;
    }
    err = mesh_->sendChannelMessage(static_cast<uint8_t>(chId), text, 0U, false, replyId);
  } else {
    int64_t peerId = 0;
    if (!core::web::jsonGetInt(s, n, "peerNodeId", peerId) || peerId <= 0) {
      sendErrJson(422, "VALIDATION_ERROR", "Missing peerNodeId");
      return;
    }
    err = mesh_->sendDirectMessage(static_cast<uint32_t>(peerId), text, 0U, true, replyId);
  }

  if (err == core::Error::Ok) {
    if (hooks_.agent != nullptr) {
      hooks_.agent->notifyUserActivity();
    }
    JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
    j.appendf("{\"ok\":true,\"revision\":%lu}", static_cast<unsigned long>(mesh_->revision()));
    sendJson(200, jsonBuf_);
  } else if (err == core::Error::NotInitialized) {
    sendErrJson(409, "RNS_HUB_OFFLINE",
                "Peer is on Reticulum TCP Hub — enable TCP Hub in Network to send");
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
  key.protocol = (proto == 2) ? core::MeshProtocol::Reticulum
                              : ((proto == 1) ? core::MeshProtocol::MeshCore
                                              : core::MeshProtocol::Meshtastic);
  key.isChannel = isChannel;
  key.channelId = static_cast<uint8_t>(chId & 0xFF);
  key.peerNodeId = static_cast<uint32_t>(peerId);
  mesh_->markThreadRead(key);
  sendOkJson();
}

void WebConsoleServer::handleMeshPin() {
  ++reqCount_;
  if (!requireAuth()) return;
  const String body = server_.arg("plain");
  const char* s = body.c_str();
  const size_t n = body.length();

  int64_t proto = static_cast<int64_t>(mesh_->activeProtocol());
  int64_t nodeId = 0;
  bool pinned = true;
  core::web::jsonGetInt(s, n, "protocol", proto);
  if (!core::web::jsonGetInt(s, n, "nodeId", nodeId) || nodeId <= 0) {
    sendErrJson(422, "VALIDATION_ERROR", "Missing nodeId");
    return;
  }
  core::web::jsonGetBool(s, n, "pinned", pinned);
  const auto p = (proto == 2) ? core::MeshProtocol::Reticulum
                              : ((proto == 1) ? core::MeshProtocol::MeshCore
                                              : core::MeshProtocol::Meshtastic);
  if (!mesh_->setPeerPinned(p, static_cast<uint32_t>(nodeId), pinned)) {
    sendErrJson(409, "PIN_FAILED", "Could not update peer pin state");
    return;
  }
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
      char limBuf[48];
      snprintf(limBuf, sizeof(limBuf), "Maximum %u channels reached",
               static_cast<unsigned>(mesh::MeshService::kMaxChannels));
      sendErrJson(409, "CHANNEL_LIMIT", limBuf);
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

void WebConsoleServer::handleMeshMtUrl() {
  ++reqCount_;
  if (!requireAuth()) return;
  const String body = server_.arg("plain");
  const char* s = body.c_str();
  const size_t n = body.length();

  char act[20]{};
  if (!core::web::jsonGetString(s, n, "action", act, sizeof(act))) {
    sendErrJson(422, "VALIDATION_ERROR", "Missing action (export or import)");
    return;
  }

  if (std::strcmp(act, "export") == 0) {
    bool addMode = false;
    core::web::jsonGetBool(s, n, "add", addMode);

    core::MeshChannel mtChs[8]{};
    size_t cnt = 0;
    // Primary channel first (slot 0)
    for (size_t i = 0; i < mesh_->channelCount() && cnt < 8U; ++i) {
      const auto* ch = mesh_->channelAt(i);
      if (ch != nullptr && ch->protocol == core::MeshProtocol::Meshtastic && ch->isDefault) {
        mtChs[cnt++] = *ch;
        break;
      }
    }
    for (size_t i = 0; i < mesh_->channelCount() && cnt < 8U; ++i) {
      const auto* ch = mesh_->channelAt(i);
      if (ch != nullptr && ch->protocol == core::MeshProtocol::Meshtastic && !ch->isDefault) {
        mtChs[cnt++] = *ch;
      }
    }

    const auto& mtRc = (radio_->config().profile == core::RadioProfile::Meshtastic)
                           ? radio_->config()
                           : radio_->savedProfileConfig(core::RadioProfile::Meshtastic);
    char urlBuf[768]{};
    const size_t uLen =
        core::meshtastic::encodeChannelUrl(mtChs, cnt, mtRc, addMode, urlBuf, sizeof(urlBuf));
    if (uLen == 0) {
      sendErrJson(500, "ENCODE_FAILED", "Could not encode Meshtastic channel URL");
      return;
    }

    JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
    j.append("{\"ok\":true,\"url\":");
    j.appendQuoted(urlBuf);
    j.appendf(",\"channelCount\":%u,\"addMode\":%s}", static_cast<unsigned>(cnt),
              addMode ? "true" : "false");
    sendJson(200, jsonBuf_);
    return;
  }

  if (std::strcmp(act, "import") == 0) {
    char urlBuf[768]{};
    if (!core::web::jsonGetString(s, n, "url", urlBuf, sizeof(urlBuf)) || urlBuf[0] == '\0') {
      sendErrJson(422, "VALIDATION_ERROR", "Paste a https://meshtastic.org/e/#... URL");
      return;
    }

    core::meshtastic::ChannelUrlDecoded dec{};
    if (!core::meshtastic::decodeChannelUrl(urlBuf, dec)) {
      sendErrJson(422, "INVALID_URL", "Could not decode Meshtastic channel URL");
      return;
    }

    bool replace = !dec.addMode;
    bool applyLora = true;
    core::web::jsonGetBool(s, n, "replace", replace);
    core::web::jsonGetBool(s, n, "applyLora", applyLora);

    core::RadioConfig mtCfg = (radio_->config().profile == core::RadioProfile::Meshtastic)
                                  ? radio_->config()
                                  : radio_->savedProfileConfig(core::RadioProfile::Meshtastic);
    bool appliedLora = false;
    if (applyLora && dec.hasLora) {
      core::meshtastic::applyUrlLoraToRadioConfig(dec, mtCfg);
      if (radio_->config().profile == core::RadioProfile::Meshtastic) {
        radio_->applyConfig(mtCfg, true);
        if (hooks_.onRadioConfigUpdated != nullptr) {
          hooks_.onRadioConfigUpdated(hooks_.ctx);
        }
      } else {
        radio_->saveProfileConfig(core::RadioProfile::Meshtastic, mtCfg);
      }
      appliedLora = true;
    }

    size_t importedCount = 0;
    if (dec.channelCount > 0U) {
      if (replace && !dec.addMode) {
        mesh::MeshtasticSlotSpec slots[8]{};
        for (size_t i = 0; i < dec.channelCount && i < 8U; ++i) {
          slots[i].role = (i == 0U) ? 1U : 2U;
          snprintf(slots[i].name, sizeof(slots[i].name), "%s", dec.channels[i].name);
          if (dec.channels[i].pskLen > 0U) {
            std::memcpy(slots[i].psk, dec.channels[i].psk, dec.channels[i].pskLen);
            slots[i].pskLen = dec.channels[i].pskLen;
          }
          ++importedCount;
        }
        mesh_->applyMeshtasticChannelTable(slots);
      } else {
        const char* fallbackNm = core::presetInfo(mtCfg.preset).presetChannelName;
        if (fallbackNm == nullptr || fallbackNm[0] == '\0') fallbackNm = "LongFast";
        for (size_t i = 0; i < dec.channelCount && i < 8U; ++i) {
          const char* nm = (dec.channels[i].name[0] != '\0') ? dec.channels[i].name : fallbackNm;
          if (mesh_->addMeshtasticChannelRaw(nm, dec.channels[i].psk, dec.channels[i].pskLen) ==
              core::Error::Ok) {
            ++importedCount;
          }
        }
      }
    }
    mesh_->syncDefaultMeshtasticChannel();

    JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
    j.appendf("{\"ok\":true,\"importedCount\":%u,\"appliedLora\":%s,\"addMode\":%s,"
              "\"freqKhz\":%lu,\"presetName\":",
              static_cast<unsigned>(importedCount), appliedLora ? "true" : "false",
              dec.addMode ? "true" : "false", static_cast<unsigned long>(mtCfg.freqKhz));
    j.appendQuoted(core::presetInfo(mtCfg.preset).shortName);
    j.append("}");
    sendJson(200, jsonBuf_);
    return;
  }

  sendErrJson(422, "VALIDATION_ERROR", "Unknown action (use export or import)");
}

void WebConsoleServer::handleMeshTrace() {
  ++reqCount_;
  if (!requireAuth()) return;

  if (server_.method() == HTTP_POST) {
    const String body = server_.arg("plain");
    const char* s = body.c_str();
    const size_t n = body.length();

    int64_t protoVal = static_cast<int64_t>(mesh_->activeProtocol());
    int64_t nodeVal = 0;
    core::web::jsonGetInt(s, n, "protocol", protoVal);
    if (!core::web::jsonGetInt(s, n, "nodeId", nodeVal) || nodeVal <= 0) {
      sendErrJson(422, "VALIDATION_ERROR", "Missing target nodeId");
      return;
    }
    const auto proto =
        (protoVal == 1) ? core::MeshProtocol::MeshCore : core::MeshProtocol::Meshtastic;
    const auto err = mesh_->sendTraceroute(proto, static_cast<uint32_t>(nodeVal));
    if (err == core::Error::Unsupported) {
      sendErrJson(409, "WRONG_PROTOCOL", "Switch active radio to that network before tracing");
      return;
    }
    if (err == core::Error::Blocked) {
      sendErrJson(409, "TX_BLOCKED", "Transmit blocked (listen-only mode or radio off)");
      return;
    }
    if (err == core::Error::NotFound) {
      sendErrJson(404, "NOT_FOUND", "Peer or public key not found");
      return;
    }
    if (err != core::Error::Ok) {
      sendErrJson(409, "TRACE_FAILED", "Could not transmit traceroute packet");
      return;
    }
  }

  const auto& tr = mesh_->lastTrace();
  const char* stStr = "idle";
  if (tr.status == mesh::TraceStatus::Pending) stStr = "pending";
  else if (tr.status == mesh::TraceStatus::Done) stStr = "done";
  else if (tr.status == mesh::TraceStatus::Timeout) stStr = "timeout";

  char tgtHex[12]{};
  snprintf(tgtHex, sizeof(tgtHex), "!%08lx", static_cast<unsigned long>(tr.targetNodeId));
  const int32_t pendingDelta = static_cast<int32_t>(millis() - tr.startedMs);
  const uint32_t elapsed = (tr.status == mesh::TraceStatus::Pending)
                               ? static_cast<uint32_t>(pendingDelta > 0 ? pendingDelta : 0)
                               : tr.rttMs;

  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  j.append("{\"ok\":true,\"status\":");
  j.appendQuoted(stStr);
  j.appendf(",\"protocol\":%u,\"targetNodeId\":%lu,\"targetNodeIdHex\":",
            static_cast<unsigned>(tr.protocol), static_cast<unsigned long>(tr.targetNodeId));
  j.appendQuoted(tgtHex);
  j.append(",\"targetName\":");
  j.appendQuoted(tr.targetName);
  j.appendf(",\"rttMs\":%lu,\"elapsedMs\":%lu,\"rxSnrDb\":%.2f,\"rxRssiDbm\":%.1f,\"error\":",
            static_cast<unsigned long>(tr.rttMs), static_cast<unsigned long>(elapsed),
            static_cast<double>(tr.rxSnrDb), static_cast<double>(tr.rxRssiDbm));
  j.appendQuoted(tr.error);

  auto emitHopArray = [&](const uint32_t* hops, uint8_t count) {
    j.append("[");
    for (uint8_t i = 0; i < count && i < 8U; ++i) {
      char hHex[16]{};
      char hName[32]{};
      if (tr.protocol == core::MeshProtocol::MeshCore && hops[i] <= 0xFFU) {
        snprintf(hHex, sizeof(hHex), "0x%02X", static_cast<unsigned>(hops[i]));
        snprintf(hName, sizeof(hName), "0x%02X", static_cast<unsigned>(hops[i]));
      } else {
        snprintf(hHex, sizeof(hHex), "!%08lx", static_cast<unsigned long>(hops[i]));
        const auto* p = mesh_->findPeer(tr.protocol, hops[i]);
        if (p != nullptr && p->longName[0] != '\0') {
          snprintf(hName, sizeof(hName), "%s", p->longName);
        } else {
          snprintf(hName, sizeof(hName), "%s", hHex);
        }
      }
      j.appendf("%s{\"nodeId\":%lu,\"nodeIdHex\":", i ? "," : "",
                static_cast<unsigned long>(hops[i]));
      j.appendQuoted(hHex);
      j.append(",\"name\":");
      j.appendQuoted(hName);
      j.append("}");
    }
    j.append("]");
  };

  auto emitSnrArray = [&](const int8_t* snrs, uint8_t count) {
    j.append("[");
    for (uint8_t i = 0; i < count && i < 8U; ++i) {
      if (i > 0) j.append(",");
      if (snrs[i] == -128) {
        j.append("null");
      } else {
        j.appendf("%.2f", static_cast<double>(snrs[i]) / 4.0);
      }
    }
    j.append("]");
  };

  j.append(",\"hopsTowards\":");
  emitHopArray(tr.hopsTowards, tr.hopsTowardsCount);
  j.append(",\"snrTowards\":");
  emitSnrArray(tr.snrTowards, tr.snrTowardsCount);
  j.append(",\"hopsBack\":");
  emitHopArray(tr.hopsBack, tr.hopsBackCount);
  j.append(",\"snrBack\":");
  emitSnrArray(tr.snrBack, tr.snrBackCount);
  j.append("}");
  sendJson(200, jsonBuf_);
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

  ChunkedJsonStream j{server_, jsonBuf_, sizeof(jsonBuf_), 0};
  j.begin(200);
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

#if defined(LILYOS_HAS_GPS)
  if (gps_ != nullptr) {
    const auto& gc = gps_->config();
    const auto& gs = gps_->snapshot();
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
  } else
#endif
  {
    j.append("],\"gps\":{\"enabled\":false,\"hasFix\":false,\"fixMode\":0,\"lat\":0,\"lon\":0,"
             "\"altM\":0,\"accM\":0,\"satsUsed\":0,\"satCount\":0},\"track\":[");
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
    if (p->protocol == core::MeshProtocol::Reticulum) {
      char rnsPeerHex[33]{};
      if (mesh_->formatReticulumPeerHashHex(p->nodeId, rnsPeerHex)) {
        j.append(",\"rnsHash\":");
        j.appendQuoted(rnsPeerHex);
      }
      j.appendf(",\"viaTcp\":%s", mesh_->isReticulumPeerViaTcp(p->nodeId) ? "true" : "false");
    }
    j.appendf(",\"isRepeater\":%s,\"lat\":%.6f,\"lon\":%.6f,\"altM\":%ld,"
              "\"rssi\":%.1f,\"snr\":%.1f,\"hops\":%u,\"lastHeardSec\":%lu}",
              isRep ? "true" : "false", static_cast<double>(p->latE7) / 1e7,
              static_cast<double>(p->lonE7) / 1e7, static_cast<long>(p->altMeters),
              static_cast<double>(p->lastRssiDbm), static_cast<double>(p->lastSnrDb),
              static_cast<unsigned>(p->lastHops), static_cast<unsigned long>(p->lastHeardSec));
  }
  j.append("]}");
  j.end();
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
    tileBuf = static_cast<uint8_t*>(allocWorkBuf(sz));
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
#if !defined(LILYOS_HAS_GPS)
  sendErrJson(404, "FEATURE_UNAVAILABLE", "GPS hardware not present on this board");
  return;
#else
  if (gps_ == nullptr) {
    sendErrJson(404, "FEATURE_UNAVAILABLE", "GPS hardware not present");
    return;
  }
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
#endif
}

// ============================================================================
// Phase 3: Lua App Studio, SD/LittleFS File Manager & Full Config Backup
// ============================================================================

namespace {

bool isStrictLuaSlug(const char* s) {
  if (s == nullptr || s[0] == '\0') return false;
  const char f = s[0];
  if (!((f >= 'a' && f <= 'z') || (f >= '0' && f <= '9'))) return false;
  size_t len = 0;
  for (; s[len] != '\0'; ++len) {
    if (len >= 32) return false;
    const char c = s[len];
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '_')) return false;
  }
  return len > 0;
}

bool isSafeLuaFileName(const char* s) {
  if (s == nullptr || s[0] == '\0') return false;
  size_t len = 0;
  for (; s[len] != '\0'; ++len) {
    if (len >= 32) return false;
    const char c = s[len];
    const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                    (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.';
    if (!ok) return false;
    if (c == '.' && s[len + 1] == '.') return false;
  }
  if (len < 4) return false;
  auto endsCi = [&](const char* suf) -> bool {
    const size_t sl = std::strlen(suf);
    if (len < sl) return false;
    return strcasecmp(s + len - sl, suf) == 0;
  };
  return endsCi(".lua") || endsCi(".json") || endsCi(".txt");
}

bool isSafeUploadLeaf(const char* s) {
  if (s == nullptr || s[0] == '\0' || s[0] == '.') return false;
  size_t len = 0;
  for (; s[len] != '\0'; ++len) {
    if (len >= 64) return false;
    const unsigned char c = static_cast<unsigned char>(s[len]);
    if (c < 0x20 || c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' ||
        c == '<' || c == '>' || c == '|') {
      return false;
    }
    if (c == '.' && s[len + 1] == '.') return false;
  }
  return len > 0;
}

const char* mimeForPath(const char* path) {
  if (path == nullptr) return "application/octet-stream";
  const char* dot = std::strrchr(path, '.');
  if (dot == nullptr) return "application/octet-stream";
  if (strcasecmp(dot, ".txt") == 0 || strcasecmp(dot, ".md") == 0 ||
      strcasecmp(dot, ".lua") == 0 || strcasecmp(dot, ".log") == 0 ||
      strcasecmp(dot, ".csv") == 0) {
    return "text/plain; charset=utf-8";
  }
  if (strcasecmp(dot, ".json") == 0) return "application/json; charset=utf-8";
  if (strcasecmp(dot, ".wav") == 0) return "audio/wav";
  if (strcasecmp(dot, ".png") == 0) return "image/png";
  if (strcasecmp(dot, ".jpg") == 0 || strcasecmp(dot, ".jpeg") == 0) return "image/jpeg";
  if (strcasecmp(dot, ".svg") == 0) return "image/svg+xml";
  if (strcasecmp(dot, ".html") == 0) return "text/html; charset=utf-8";
  return "application/octet-stream";
}

bool ensureParentDirFs(fs::FS& fs, const char* fullPath) {
  char tmp[160]{};
  snprintf(tmp, sizeof(tmp), "%.159s", fullPath);
  for (size_t i = 1; tmp[i] != '\0'; ++i) {
    if (tmp[i] == '/') {
      tmp[i] = '\0';
      if (!fs.exists(tmp)) {
        fs.mkdir(tmp);
      }
      tmp[i] = '/';
    }
  }
  return true;
}

void writeRadioProfileJson(JsonWriter& j, const core::RadioConfig& rc) {
  j.appendf("{\"profile\":%u,\"region\":%u,\"preset\":%u,\"freqKhz\":%lu,\"bwHz\":%lu,"
            "\"sf\":%u,\"crDenom\":%u,\"txPowerDbm\":%d,\"preambleLen\":%u,\"syncWord\":%u,"
            "\"channelSlot\":%u,\"crcEnabled\":%s,\"invertIq\":%s,\"boostedRxGain\":%s,"
            "\"powerSaveRx\":%s}",
            static_cast<unsigned>(rc.profile), static_cast<unsigned>(rc.region),
            static_cast<unsigned>(rc.preset), static_cast<unsigned long>(rc.freqKhz),
            static_cast<unsigned long>(rc.bwHz), static_cast<unsigned>(rc.sf),
            static_cast<unsigned>(rc.crDenom), static_cast<int>(rc.txPowerDbm),
            static_cast<unsigned>(rc.preambleLen), static_cast<unsigned>(rc.syncWord),
            static_cast<unsigned>(rc.channelSlot), rc.crcEnabled ? "true" : "false",
            rc.invertIq ? "true" : "false", rc.boostedRxGain ? "true" : "false",
            rc.powerSaveRx ? "true" : "false");
}

bool parseRadioProfileJson(const char* s,
                           size_t n,
                           core::RadioProfile expectedProfile,
                           core::RadioConfig& out) {
  out.profile = expectedProfile;
  int64_t iv = 0;
  bool bv = false;
  if (core::web::jsonGetInt(s, n, "region", iv) && iv >= 0 && iv <= 7) {
    out.region = static_cast<core::RegionId>(iv);
  }
  if (core::web::jsonGetInt(s, n, "preset", iv) && iv >= 0 && iv <= 15) {
    out.preset = static_cast<core::ModemPresetId>(iv);
  }
  if (core::web::jsonGetInt(s, n, "freqKhz", iv) && iv >= 150000 && iv <= 960000) {
    out.freqKhz = static_cast<uint32_t>(iv);
  }
  if (core::web::jsonGetInt(s, n, "bwHz", iv) && iv >= 7800 && iv <= 500000) {
    out.bwHz = static_cast<uint32_t>(iv);
  }
  if (core::web::jsonGetInt(s, n, "sf", iv) && iv >= 5 && iv <= 12) {
    out.sf = static_cast<uint8_t>(iv);
  }
  if (core::web::jsonGetInt(s, n, "crDenom", iv) && iv >= 5 && iv <= 8) {
    out.crDenom = static_cast<uint8_t>(iv);
  }
  if (core::web::jsonGetInt(s, n, "txPowerDbm", iv) && iv >= -9 && iv <= core::kMaxTxPowerDbm) {
    out.txPowerDbm = static_cast<int8_t>(iv);
  }
  if (core::web::jsonGetInt(s, n, "preambleLen", iv) && iv >= 4 && iv <= 64) {
    out.preambleLen = static_cast<uint16_t>(iv);
  }
  if (core::web::jsonGetInt(s, n, "syncWord", iv) && iv >= 0 && iv <= 255) {
    out.syncWord = static_cast<uint8_t>(iv);
  }
  if (core::web::jsonGetInt(s, n, "channelSlot", iv) && iv >= 0 && iv <= 255) {
    out.channelSlot = static_cast<uint8_t>(iv);
  }
  if (core::web::jsonGetBool(s, n, "crcEnabled", bv)) out.crcEnabled = bv;
  if (core::web::jsonGetBool(s, n, "invertIq", bv)) out.invertIq = bv;
  if (core::web::jsonGetBool(s, n, "boostedRxGain", bv)) out.boostedRxGain = bv;
  if (core::web::jsonGetBool(s, n, "powerSaveRx", bv)) out.powerSaveRx = bv;
  return true;
}

}  // namespace

void WebConsoleServer::handleLuaApps() {
  ++reqCount_;
  if (!requireAuth()) return;
  if (hooks_.onLuaListJson == nullptr) {
    sendErrJson(503, "LUA_UNAVAILABLE", "Lua runtime not initialized");
    return;
  }
  const size_t n = hooks_.onLuaListJson(jsonBuf_, sizeof(jsonBuf_), hooks_.ctx);
  if (n == 0) {
    sendJson(200, "{\"apps\":[],\"running\":false,\"logs\":[]}");
    return;
  }
  sendJson(200, jsonBuf_);
}

void WebConsoleServer::handleLuaFile() {
  ++reqCount_;
  if (!requireAuth()) return;
  const String slug = server_.arg("slug");
  const String file = server_.arg("file");
  if (!isStrictLuaSlug(slug.c_str()) || !isSafeLuaFileName(file.c_str())) {
    sendErrJson(422, "VALIDATION_ERROR", "Invalid Lua app slug or filename");
    return;
  }

  char path[96];
  snprintf(path, sizeof(path), "/apps/%.32s/%.32s", slug.c_str(), file.c_str());

  static constexpr size_t kLuaReadCap =
#if defined(LILYOS_COMPACT_RAM)
      8192U;
#else
      49152U;
#endif
  char* raw = static_cast<char*>(allocWorkBuf(kLuaReadCap));
  if (raw == nullptr) {
    sendErrJson(500, "OUT_OF_MEMORY", "Could not allocate PSRAM read buffer");
    return;
  }

  size_t got = 0;
  bool found = false;
  const char* storage = "sd";

  if (bsp_->storage().sdMounted()) {
    bsp::SpiGuard guard(bsp_->spi(), 250);
    if (guard.acquired() && SD.exists(path)) {
      File f = SD.open(path, FILE_READ);
      if (f && !f.isDirectory()) {
        const size_t sz = static_cast<size_t>(f.size());
        const size_t toRead = (sz < (kLuaReadCap - 1U)) ? sz : (kLuaReadCap - 1U);
        got = f.read(reinterpret_cast<uint8_t*>(raw), toRead);
        raw[got] = '\0';
        found = true;
      }
      if (f) f.close();
    }
  }
  if (!found && bsp_->storage().littlefsMounted() && LittleFS.exists(path)) {
    File f = LittleFS.open(path, FILE_READ);
    if (f && !f.isDirectory()) {
      const size_t sz = static_cast<size_t>(f.size());
      const size_t toRead = (sz < 49151U) ? sz : 49151U;
      got = f.read(reinterpret_cast<uint8_t*>(raw), toRead);
      raw[got] = '\0';
      found = true;
      storage = "lfs";
    }
    if (f) f.close();
  }

  if (!found) {
    heap_caps_free(raw);
    sendErrJson(404, "NOT_FOUND", "App file not found");
    return;
  }

  server_.sendHeader("Cache-Control", "no-store");
  server_.sendHeader("X-Storage", storage);
  server_.send_P(200, "text/plain; charset=utf-8", raw, got);
  heap_caps_free(raw);
}

void WebConsoleServer::handleLuaSave() {
  ++reqCount_;
  if (!requireAuth()) return;
  const String slug = server_.arg("slug");
  const String file = server_.arg("file");
  if (!isStrictLuaSlug(slug.c_str()) || !isSafeLuaFileName(file.c_str())) {
    sendErrJson(422, "VALIDATION_ERROR", "Invalid Lua app slug or filename");
    return;
  }

  const String content = server_.arg("plain");
  if (content.length() > 49152U) {
    sendErrJson(413, "TOO_LARGE", "Script exceeds 48 KB limit");
    return;
  }

  char dirPath[48];
  char filePath[96];
  snprintf(dirPath, sizeof(dirPath), "/apps/%.32s", slug.c_str());
  snprintf(filePath, sizeof(filePath), "/apps/%.32s/%.32s", slug.c_str(), file.c_str());

  bool saved = false;
  const char* storage = "sd";
  if (bsp_->storage().sdMounted()) {
    bsp::SpiGuard guard(bsp_->spi(), 300);
    if (guard.acquired()) {
      if (!SD.exists("/apps")) SD.mkdir("/apps");
      if (!SD.exists(dirPath)) SD.mkdir(dirPath);
      File f = SD.open(filePath, FILE_WRITE);
      if (f) {
        const size_t wr =
            f.write(reinterpret_cast<const uint8_t*>(content.c_str()), content.length());
        f.close();
        saved = (wr == content.length());
      }
    }
  } else if (bsp_->storage().littlefsMounted()) {
    storage = "lfs";
    if (!LittleFS.exists("/apps")) LittleFS.mkdir("/apps");
    if (!LittleFS.exists(dirPath)) LittleFS.mkdir(dirPath);
    File f = LittleFS.open(filePath, FILE_WRITE);
    if (f) {
      const size_t wr =
          f.write(reinterpret_cast<const uint8_t*>(content.c_str()), content.length());
      f.close();
      saved = (wr == content.length());
    }
  }

  if (!saved) {
    sendErrJson(500, "WRITE_FAILED", "Could not save Lua app file to storage");
    return;
  }

  if (hooks_.onLuaRescan != nullptr) {
    hooks_.onLuaRescan(hooks_.ctx);
  }
  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  j.appendf("{\"ok\":true,\"bytes\":%u,\"storage\":", static_cast<unsigned>(content.length()));
  j.appendQuoted(storage);
  j.append("}");
  sendJson(200, jsonBuf_);
}

void WebConsoleServer::handleLuaAction() {
  ++reqCount_;
  if (!requireAuth()) return;
  const String body = server_.arg("plain");
  const char* s = body.c_str();
  const size_t n = body.length();

  char act[24]{};
  char slug[36]{};
  if (!core::web::jsonGetString(s, n, "action", act, sizeof(act))) {
    sendErrJson(422, "VALIDATION_ERROR", "Missing action");
    return;
  }
  core::web::jsonGetString(s, n, "slug", slug, sizeof(slug));

  if (std::strcmp(act, "launch") == 0) {
    if (!isStrictLuaSlug(slug) || hooks_.onLuaLaunch == nullptr) {
      sendErrJson(422, "VALIDATION_ERROR", "Valid slug required to launch app");
      return;
    }
    if (hooks_.onLuaLaunch(slug, hooks_.ctx)) {
      sendOkJson();
    } else {
      sendErrJson(404, "NOT_FOUND", "App not found or manifest invalid (check manifest.json)");
    }
  } else if (std::strcmp(act, "stop") == 0) {
    if (hooks_.onLuaStop != nullptr) hooks_.onLuaStop(hooks_.ctx);
    sendOkJson();
  } else if (std::strcmp(act, "delete") == 0) {
    if (!isStrictLuaSlug(slug) || hooks_.onLuaUninstall == nullptr) {
      sendErrJson(422, "VALIDATION_ERROR", "Valid slug required");
      return;
    }
    if (hooks_.onLuaUninstall(slug, hooks_.ctx)) {
      sendOkJson();
    } else {
      sendErrJson(404, "NOT_FOUND", "App not found");
    }
  } else if (std::strcmp(act, "installStarters") == 0) {
    bool overwrite = false;
    core::web::jsonGetBool(s, n, "overwrite", overwrite);
    const size_t installed =
        hooks_.onLuaInstallStarters ? hooks_.onLuaInstallStarters(overwrite, hooks_.ctx) : 0U;
    JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
    j.appendf("{\"ok\":true,\"installed\":%u}", static_cast<unsigned>(installed));
    sendJson(200, jsonBuf_);
  } else if (std::strcmp(act, "rescan") == 0) {
    if (hooks_.onLuaRescan != nullptr) hooks_.onLuaRescan(hooks_.ctx);
    sendOkJson();
  } else {
    sendErrJson(422, "VALIDATION_ERROR", "Unknown Lua action");
  }
}

void WebConsoleServer::handleFsList() {
  ++reqCount_;
  if (!requireAuth()) return;
  const String fsArg = server_.hasArg("fs") ? server_.arg("fs") : "sd";
  String pathArg = server_.hasArg("path") ? server_.arg("path") : "/";
  if (pathArg.length() == 0) pathArg = "/";
  if (!core::web::isSafeSdPath(pathArg.c_str())) {
    sendErrJson(422, "VALIDATION_ERROR", "Invalid path");
    return;
  }

  const bool wantSd = (fsArg != "lfs");
  const bool sdReady = bsp_->storage().sdMounted();
  const bool useSd = wantSd && sdReady;
  if (wantSd && !sdReady) {
    JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
    j.append("{\"fs\":\"sd\",\"sdMounted\":false,\"path\":");
    j.appendQuoted(pathArg.c_str());
    j.append(",\"entries\":[]}");
    sendJson(200, jsonBuf_);
    return;
  }

  struct DirItem {
    char name[48]{};
    uint32_t size = 0;
    bool isDir = false;
  };
  static constexpr size_t kMaxItems =
#if defined(LILYOS_COMPACT_RAM)
      48;
#else
      120;
#endif
  auto* items = static_cast<DirItem*>(callocWorkBuf(kMaxItems, sizeof(DirItem)));
  if (items == nullptr) {
    sendErrJson(500, "OUT_OF_MEMORY", "PSRAM allocation failed");
    return;
  }

  size_t count = 0;
  bool truncated = false;
  auto scanFs = [&](fs::FS& fs) {
    if (!fs.exists(pathArg.c_str())) return;
    File dir = fs.open(pathArg.c_str());
    if (!dir || !dir.isDirectory()) {
      if (dir) dir.close();
      return;
    }
    File f = dir.openNextFile();
    while (f) {
      const char* bn = baseNameOf(f.name());
      if (bn[0] != '\0' && bn[0] != '.') {
        if (count < kMaxItems) {
          snprintf(items[count].name, sizeof(items[count].name), "%.47s", bn);
          items[count].isDir = f.isDirectory();
          items[count].size = items[count].isDir ? 0U : static_cast<uint32_t>(f.size());
          ++count;
        } else {
          truncated = true;
          f.close();
          break;
        }
      }
      f.close();
      f = dir.openNextFile();
    }
    dir.close();
  };

  if (useSd) {
    bsp::SpiGuard guard(bsp_->spi(), 300);
    if (guard.acquired()) scanFs(SD);
  } else if (bsp_->storage().littlefsMounted()) {
    scanFs(LittleFS);
  }

  std::sort(items, items + count, [](const DirItem& a, const DirItem& b) {
    if (a.isDir != b.isDir) return a.isDir;
    return strcasecmp(a.name, b.name) < 0;
  });

  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  j.appendf("{\"fs\":\"%s\",\"sdMounted\":%s,\"truncated\":%s,\"path\":", useSd ? "sd" : "lfs",
            sdReady ? "true" : "false", truncated ? "true" : "false");
  j.appendQuoted(pathArg.c_str());
  j.append(",\"entries\":[");
  for (size_t i = 0; i < count; ++i) {
    j.appendf("%s{\"name\":", i ? "," : "");
    j.appendQuoted(items[i].name);
    j.appendf(",\"isDir\":%s,\"size\":%lu}", items[i].isDir ? "true" : "false",
              static_cast<unsigned long>(items[i].size));
  }
  j.append("]}");
  heap_caps_free(items);
  sendJson(200, jsonBuf_);
}

void WebConsoleServer::handleFsDownload() {
  ++reqCount_;
  if (!requireAuth()) return;
  const String fsArg = server_.hasArg("fs") ? server_.arg("fs") : "sd";
  const String pathArg = server_.arg("path");
  const bool asAttachment = server_.hasArg("dl") && server_.arg("dl") == "1";
  if (!core::web::isSafeSdPath(pathArg.c_str()) || pathArg == "/") {
    sendErrJson(422, "VALIDATION_ERROR", "Invalid file path");
    return;
  }

  const bool useSd = (fsArg != "lfs");
  if (useSd && !bsp_->storage().sdMounted()) {
    sendErrJson(404, "NO_MEDIA", "MicroSD card not mounted");
    return;
  }

  size_t fileSize = 0;
  bool exists = false;
  if (useSd) {
    bsp::SpiGuard guard(bsp_->spi(), 250);
    if (guard.acquired() && SD.exists(pathArg.c_str())) {
      File f = SD.open(pathArg.c_str(), FILE_READ);
      if (f && !f.isDirectory()) {
        fileSize = static_cast<size_t>(f.size());
        exists = true;
      }
      if (f) f.close();
    }
  } else if (bsp_->storage().littlefsMounted() && LittleFS.exists(pathArg.c_str())) {
    File f = LittleFS.open(pathArg.c_str(), FILE_READ);
    if (f && !f.isDirectory()) {
      fileSize = static_cast<size_t>(f.size());
      exists = true;
    }
    if (f) f.close();
  }

  if (!exists) {
    sendErrJson(404, "NOT_FOUND", "File not found");
    return;
  }

  const char* mime = mimeForPath(pathArg.c_str());
  server_.sendHeader("Cache-Control", "no-store");
  if (asAttachment) {
    char disp[96];
    snprintf(disp, sizeof(disp), "attachment; filename=\"%.60s\"", baseNameOf(pathArg.c_str()));
    server_.sendHeader("Content-Disposition", disp);
  }

  // Fast single-shot path for small files
  static constexpr size_t kFastDlLimit =
#if defined(LILYOS_COMPACT_RAM)
      8192U;
#else
      65536U;
#endif
  if (fileSize <= kFastDlLimit) {
    uint8_t* buf = static_cast<uint8_t*>(allocWorkBuf(fileSize ? fileSize : 1U));
    if (buf == nullptr) {
      sendErrJson(500, "OUT_OF_MEMORY", "PSRAM allocation failed");
      return;
    }
    size_t got = 0;
    if (useSd) {
      bsp::SpiGuard guard(bsp_->spi(), 250);
      if (guard.acquired()) {
        File f = SD.open(pathArg.c_str(), FILE_READ);
        if (f) {
          got = f.read(buf, fileSize);
          f.close();
        }
      }
    } else {
      File f = LittleFS.open(pathArg.c_str(), FILE_READ);
      if (f) {
        got = f.read(buf, fileSize);
        f.close();
      }
    }
    server_.send_P(200, mime, reinterpret_cast<const char*>(buf), got);
    heap_caps_free(buf);
    return;
  }

  // Chunked streaming for large files (releases SPI lock between every 8 KB chunk!)
  static constexpr size_t kChunk =
#if defined(LILYOS_COMPACT_RAM)
      2048U;
#else
      8192U;
#endif
  uint8_t* chunk = static_cast<uint8_t*>(allocWorkBuf(kChunk));
  if (chunk == nullptr) {
    sendErrJson(500, "OUT_OF_MEMORY", "PSRAM allocation failed");
    return;
  }
  server_.setContentLength(fileSize);
  server_.send(200, mime, "");
  WiFiClient client = server_.client();
  size_t offset = 0;
  while (offset < fileSize && client.connected()) {
    const size_t want = ((fileSize - offset) < kChunk) ? (fileSize - offset) : kChunk;
    size_t got = 0;
    if (useSd) {
      bsp::SpiGuard guard(bsp_->spi(), 250);
      if (guard.acquired()) {
        File f = SD.open(pathArg.c_str(), FILE_READ);
        if (f) {
          if (f.seek(offset)) {
            got = f.read(chunk, want);
          }
          f.close();
        }
      }
    } else {
      File f = LittleFS.open(pathArg.c_str(), FILE_READ);
      if (f) {
        if (f.seek(offset)) {
          got = f.read(chunk, want);
        }
        f.close();
      }
    }
    if (got == 0) break;
    client.write(chunk, got);
    offset += got;
    yield();
  }
  heap_caps_free(chunk);
}

void WebConsoleServer::handleFsWrite() {
  ++reqCount_;
  if (!requireAuth()) return;
  const String fsArg = server_.hasArg("fs") ? server_.arg("fs") : "sd";
  const String pathArg = server_.arg("path");
  if (!core::web::isSafeSdPath(pathArg.c_str()) || pathArg == "/") {
    sendErrJson(422, "VALIDATION_ERROR", "Invalid file path");
    return;
  }
  const bool useSd = (fsArg != "lfs");
  if (!useSd && std::strncmp(pathArg.c_str(), "/mesh", 5) == 0) {
    sendErrJson(403, "PROTECTED_PATH", "Cannot overwrite internal mesh database");
    return;
  }
  const String content = server_.arg("plain");
  if (content.length() > 65536U) {
    sendErrJson(413, "TOO_LARGE", "Direct text save limited to 64 KB (use Upload for larger files)");
    return;
  }

  bool ok = false;
  if (useSd) {
    if (!bsp_->storage().sdMounted()) {
      sendErrJson(404, "NO_MEDIA", "MicroSD card not mounted");
      return;
    }
    bsp::SpiGuard guard(bsp_->spi(), 300);
    if (guard.acquired()) {
      ensureParentDirFs(SD, pathArg.c_str());
      File f = SD.open(pathArg.c_str(), FILE_WRITE);
      if (f) {
        ok = (f.write(reinterpret_cast<const uint8_t*>(content.c_str()), content.length()) ==
              content.length());
        f.close();
      }
    }
  } else if (bsp_->storage().littlefsMounted()) {
    ensureParentDirFs(LittleFS, pathArg.c_str());
    File f = LittleFS.open(pathArg.c_str(), FILE_WRITE);
    if (f) {
      ok = (f.write(reinterpret_cast<const uint8_t*>(content.c_str()), content.length()) ==
            content.length());
      f.close();
    }
  }

  if (!ok) {
    sendErrJson(500, "WRITE_FAILED", "Could not write file");
    return;
  }
  if (std::strncmp(pathArg.c_str(), "/apps/", 6) == 0 && hooks_.onLuaRescan != nullptr) {
    hooks_.onLuaRescan(hooks_.ctx);
  }
  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  j.appendf("{\"ok\":true,\"bytes\":%u}", static_cast<unsigned>(content.length()));
  sendJson(200, jsonBuf_);
}

void WebConsoleServer::handleFsUploadData() {
  HTTPUpload& up = server_.upload();
  if (up.status == UPLOAD_FILE_START) {
    server_.client().setTimeout(15000);
    if (wifi_ != nullptr) wifi_->setPowerSave(false);
    uploadOk_ = false;
    uploadBytes_ = 0;
    uploadPath_[0] = '\0';
    uploadErr_[0] = '\0';

    if (!isAuthenticated()) {
      snprintf(uploadErr_, sizeof(uploadErr_), "PIN required");
      return;
    }
    const String fsArg = server_.hasArg("fs") ? server_.arg("fs") : "sd";
    String dirArg = server_.hasArg("dir") ? server_.arg("dir") : "/";
    if (dirArg.length() == 0) dirArg = "/";
    uploadUseSd_ = (fsArg != "lfs");

    const char* leaf = baseNameOf(up.filename.c_str());
    if (!core::web::isSafeSdPath(dirArg.c_str()) || !isSafeUploadLeaf(leaf)) {
      snprintf(uploadErr_, sizeof(uploadErr_), "Invalid directory or filename");
      return;
    }
    if (dirArg == "/") {
      snprintf(uploadPath_, sizeof(uploadPath_), "/%.64s", leaf);
    } else {
      snprintf(uploadPath_, sizeof(uploadPath_), "%.90s/%.64s", dirArg.c_str(), leaf);
    }
    if (!uploadUseSd_ && std::strncmp(uploadPath_, "/mesh", 5) == 0) {
      snprintf(uploadErr_, sizeof(uploadErr_), "Cannot upload into internal /mesh");
      return;
    }

    if (uploadUseSd_) {
      if (!bsp_->storage().sdMounted()) {
        snprintf(uploadErr_, sizeof(uploadErr_), "MicroSD not mounted");
        return;
      }
      bsp::SpiGuard guard(bsp_->spi(), 300);
      if (guard.acquired()) {
        ensureParentDirFs(SD, uploadPath_);
        File f = SD.open(uploadPath_, FILE_WRITE);
        if (f) {
          f.close();
          uploadOk_ = true;
        } else {
          snprintf(uploadErr_, sizeof(uploadErr_), "Could not create SD file");
        }
      }
    } else if (bsp_->storage().littlefsMounted()) {
      ensureParentDirFs(LittleFS, uploadPath_);
      File f = LittleFS.open(uploadPath_, FILE_WRITE);
      if (f) {
        f.close();
        uploadOk_ = true;
      } else {
        snprintf(uploadErr_, sizeof(uploadErr_), "Could not create Flash file");
      }
    }
  } else if (up.status == UPLOAD_FILE_WRITE && uploadOk_) {
    const size_t maxBytes = uploadUseSd_ ? (4U * 1024U * 1024U) : (256U * 1024U);
    if (uploadBytes_ + up.currentSize > maxBytes) {
      uploadOk_ = false;
      snprintf(uploadErr_, sizeof(uploadErr_), "File exceeds upload limit");
      return;
    }
    if (uploadUseSd_) {
      bsp::SpiGuard guard(bsp_->spi(), 250);
      if (guard.acquired()) {
        File f = SD.open(uploadPath_, FILE_APPEND);
        if (f) {
          const size_t wr = f.write(up.buf, up.currentSize);
          f.close();
          if (wr == up.currentSize) {
            uploadBytes_ += wr;
          } else {
            uploadOk_ = false;
            snprintf(uploadErr_, sizeof(uploadErr_), "SD write error");
          }
        } else {
          uploadOk_ = false;
          snprintf(uploadErr_, sizeof(uploadErr_), "SD append error");
        }
      }
    } else {
      File f = LittleFS.open(uploadPath_, FILE_APPEND);
      if (f) {
        const size_t wr = f.write(up.buf, up.currentSize);
        f.close();
        if (wr == up.currentSize) {
          uploadBytes_ += wr;
        } else {
          uploadOk_ = false;
          snprintf(uploadErr_, sizeof(uploadErr_), "Flash write error");
        }
      }
    }
    vTaskDelay(1);
  } else if (up.status == UPLOAD_FILE_END || up.status == UPLOAD_FILE_ABORTED) {
    server_.client().setTimeout(HTTP_MAX_SEND_WAIT);
    if (up.status == UPLOAD_FILE_END && uploadOk_ &&
        std::strncmp(uploadPath_, "/apps/", 6) == 0 && hooks_.onLuaRescan != nullptr) {
      hooks_.onLuaRescan(hooks_.ctx);
    }
  }
}

void WebConsoleServer::handleFsUploadDone() {
  ++reqCount_;
  if (!requireAuth()) return;
  if (!uploadOk_) {
    sendErrJson(400, "UPLOAD_FAILED", uploadErr_[0] ? uploadErr_ : "Upload failed");
    return;
  }
  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  j.appendf("{\"ok\":true,\"bytes\":%u,\"path\":", static_cast<unsigned>(uploadBytes_));
  j.appendQuoted(uploadPath_);
  j.append("}");
  sendJson(200, jsonBuf_);
}

void WebConsoleServer::handleFsAction() {
  ++reqCount_;
  if (!requireAuth()) return;
  const String body = server_.arg("plain");
  const char* s = body.c_str();
  const size_t n = body.length();

  char fsName[8] = "sd";
  char act[16]{};
  char path[160]{};
  core::web::jsonGetString(s, n, "fs", fsName, sizeof(fsName));
  if (!core::web::jsonGetString(s, n, "action", act, sizeof(act)) ||
      !core::web::jsonGetString(s, n, "path", path, sizeof(path)) ||
      !core::web::isSafeSdPath(path) || std::strcmp(path, "/") == 0) {
    sendErrJson(422, "VALIDATION_ERROR", "Valid action and path required");
    return;
  }

  const bool useSd = (std::strcmp(fsName, "lfs") != 0);
  if (!useSd && std::strncmp(path, "/mesh", 5) == 0) {
    sendErrJson(403, "PROTECTED_PATH", "Internal mesh store is protected");
    return;
  }

  auto doAction = [&](fs::FS& fs) -> bool {
    if (std::strcmp(act, "mkdir") == 0) {
      return fs.exists(path) ? true : fs.mkdir(path);
    }
    if (std::strcmp(act, "delete") == 0) {
      if (!fs.exists(path)) return false;
      File f = fs.open(path);
      if (!f) return false;
      const bool isDir = f.isDirectory();
      f.close();
      return isDir ? fs.rmdir(path) : fs.remove(path);
    }
    return false;
  };

  bool ok = false;
  if (useSd) {
    if (!bsp_->storage().sdMounted()) {
      sendErrJson(404, "NO_MEDIA", "MicroSD card not mounted");
      return;
    }
    bsp::SpiGuard guard(bsp_->spi(), 300);
    if (guard.acquired()) ok = doAction(SD);
  } else if (bsp_->storage().littlefsMounted()) {
    ok = doAction(LittleFS);
  }

  if (!ok) {
    sendErrJson(409, "FS_ACTION_FAILED",
                std::strcmp(act, "delete") == 0 ? "Could not delete (directory must be empty)"
                                                : "Could not create folder");
    return;
  }
  if (std::strncmp(path, "/apps/", 6) == 0 && hooks_.onLuaRescan != nullptr) {
    hooks_.onLuaRescan(hooks_.ctx);
  }
  sendOkJson();
}

void WebConsoleServer::handleBackupExport() {
  ++reqCount_;
  if (!requireAuth()) return;

  const auto& st = bsp_->settings();
  const auto& rcActive = radio_->config();
  const auto& rcMt = radio_->savedProfileConfig(core::RadioProfile::Meshtastic);
  const auto& rcMc = radio_->savedProfileConfig(core::RadioProfile::MeshCore);
  const auto& rcRaw = radio_->savedProfileConfig(core::RadioProfile::RawLoRa);
  const auto& rcRns = radio_->savedProfileConfig(core::RadioProfile::Reticulum);

  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  j.append("{\"format\":\"offgrid-os-backup\",\"schemaVersion\":1,\"firmware\":");
  j.appendQuoted(core::kOsVersion);
  j.append(",\"boardId\":");
  j.appendQuoted(core::kBoardId);
  j.append(",");
  j.append("\"secretsOmitted\":true,\"device\":{\"nodeName\":");
  j.appendQuoted(st.nodeName);
  j.appendf(",\"displayBrightnessPct\":%u,\"displayTimeoutSec\":%u,"
            "\"kbBrightnessPct\":%u,\"kbTimeoutSec\":%u,\"kbAutoCap\":%s,"
            "\"kbDoubleSpacePeriod\":%s,\"trackballSpeed\":%u,\"trackballAccel\":%s,"
            "\"trackballHoldMs\":%u,\"volumePct\":%u,\"keyClicks\":%s,\"quietHours\":%s,"
            "\"showChatHops\":%s},",
            static_cast<unsigned>(st.displayBrightnessPct),
            static_cast<unsigned>(st.displayTimeoutSec),
            static_cast<unsigned>(st.kbBrightnessPct), static_cast<unsigned>(st.kbTimeoutSec),
            st.kbAutoCap ? "true" : "false", st.kbDoubleSpacePeriod ? "true" : "false",
            static_cast<unsigned>(st.trackballSpeed), st.trackballAccel ? "true" : "false",
            static_cast<unsigned>(st.trackballHoldMs), static_cast<unsigned>(st.volumePct),
            st.keyClicks ? "true" : "false", st.quietHours ? "true" : "false",
            st.showChatHops ? "true" : "false");

  j.appendf("\"radioActiveProfile\":%u,\"radioEnabled\":%s,\"radioListenOnly\":%s,",
            static_cast<unsigned>(rcActive.profile),
            radio_->metrics().enabled ? "true" : "false",
            radio_->metrics().listenOnly ? "true" : "false");
  j.append("\"radioMeshtastic\":");
  writeRadioProfileJson(j, rcMt);
  j.append(",\"radioMeshCore\":");
  writeRadioProfileJson(j, rcMc);
  j.append(",\"radioRaw\":");
  writeRadioProfileJson(j, rcRaw);
  j.append(",\"radioReticulum\":");
  writeRadioProfileJson(j, rcRns);

#if defined(LILYOS_HAS_GPS)
  if (gps_ != nullptr) {
    const auto& gc = gps_->config();
    j.appendf(",\"gps\":{\"enabled\":%s,\"constellationMask\":%u,\"powerMode\":%u,"
              "\"updateRateSec\":%u,\"broadcastPosition\":%s,\"broadcastIntervalMin\":%u,"
              "\"preciseLocation\":%s,\"coordFormat\":%u,\"imperialUnits\":%s,"
              "\"syncClockFromGps\":%s,\"tzOffsetMinutes\":%d},",
              gc.enabled ? "true" : "false", static_cast<unsigned>(gc.constellationMask),
              static_cast<unsigned>(gc.powerMode), static_cast<unsigned>(gc.updateRateSec),
              gc.broadcastPosition ? "true" : "false",
              static_cast<unsigned>(gc.broadcastIntervalMin), gc.preciseLocation ? "true" : "false",
              static_cast<unsigned>(gc.coordFormat), gc.imperialUnits ? "true" : "false",
              gc.syncClockFromGps ? "true" : "false", static_cast<int>(gc.tzOffsetMinutes));
  } else
#endif
  {
    j.append(",\"gps\":{\"enabled\":false,\"constellationMask\":0,\"powerMode\":0,"
             "\"updateRateSec\":1,\"broadcastPosition\":false,\"broadcastIntervalMin\":15,"
             "\"preciseLocation\":false,\"coordFormat\":0,\"imperialUnits\":false,"
             "\"syncClockFromGps\":false,\"tzOffsetMinutes\":0},");
  }

#if !defined(LILYOS_HEADLESS)
  if (audio_ != nullptr) {
    const auto& ac = audio_->config();
    j.appendf("\"audio\":{\"silent\":%s,\"msgTone\":%u,\"channelTone\":%u,"
              "\"quietStartHour\":%u,\"quietEndHour\":%u,\"keyRepeat\":%u,\"symbolLock\":%s},",
              audio_->isSilent() ? "true" : "false", static_cast<unsigned>(ac.msgTone),
              static_cast<unsigned>(ac.channelTone), static_cast<unsigned>(ac.quietStartHour),
              static_cast<unsigned>(ac.quietEndHour), static_cast<unsigned>(ac.keyRepeat),
              ac.symbolLock ? "true" : "false");
  } else
#endif
  {
    j.append("\"audio\":{\"silent\":true,\"msgTone\":0,\"channelTone\":0,"
             "\"quietStartHour\":22,\"quietEndHour\":7,\"keyRepeat\":0,\"symbolLock\":false},");
  }

  j.appendf("\"ble\":{\"profile\":%u},\"wifi\":{\"autoConnect\":%s},\"web\":{\"hostname\":",
            static_cast<unsigned>(ble_->profile()),
            wifi_->config().autoConnect ? "true" : "false");
  j.appendQuoted(config_.hostname);
  j.appendf(",\"mirrorEnabled\":%s,\"pinEnabled\":%s}}",
            config_.mirrorEnabled ? "true" : "false", config_.pinEnabled ? "true" : "false");

  char disp[96];
  snprintf(disp, sizeof(disp), "attachment; filename=\"offgrid-backup-%.24s.json\"", st.nodeName);
  server_.sendHeader("Content-Disposition", disp);
  sendJson(200, jsonBuf_);
}

void WebConsoleServer::handleBackupRestore() {
  ++reqCount_;
  if (!requireAuth()) return;
  const String body = server_.arg("plain");
  const char* s = body.c_str();
  const size_t n = body.length();

  char fmt[32]{};
  if (!core::web::jsonGetString(s, n, "format", fmt, sizeof(fmt)) ||
      std::strcmp(fmt, "offgrid-os-backup") != 0) {
    sendErrJson(422, "INVALID_BACKUP", "Not a valid Off Grid OS backup file");
    return;
  }

  const char* sub = nullptr;
  size_t subLen = 0;
  int64_t iv = 0;
  bool bv = false;
  int restoredSections = 0;

  // 1. Device Settings
  if (core::web::jsonGetObject(s, n, "device", sub, subLen)) {
    auto st = bsp_->settings();
    char nm[core::kNodeNameMaxLen]{};
    if (core::web::jsonGetString(sub, subLen, "nodeName", nm, sizeof(nm)) && nm[0] != '\0') {
      snprintf(st.nodeName, sizeof(st.nodeName), "%.23s", nm);
    }
    if (core::web::jsonGetInt(sub, subLen, "displayBrightnessPct", iv))
      st.displayBrightnessPct = static_cast<uint8_t>(iv);
    if (core::web::jsonGetInt(sub, subLen, "displayTimeoutSec", iv))
      st.displayTimeoutSec = static_cast<uint16_t>(iv);
    if (core::web::jsonGetInt(sub, subLen, "kbBrightnessPct", iv))
      st.kbBrightnessPct = static_cast<uint8_t>(iv);
    if (core::web::jsonGetInt(sub, subLen, "kbTimeoutSec", iv))
      st.kbTimeoutSec = static_cast<uint16_t>(iv);
    if (core::web::jsonGetBool(sub, subLen, "kbAutoCap", bv)) st.kbAutoCap = bv;
    if (core::web::jsonGetBool(sub, subLen, "kbDoubleSpacePeriod", bv)) st.kbDoubleSpacePeriod = bv;
    if (core::web::jsonGetInt(sub, subLen, "trackballSpeed", iv))
      st.trackballSpeed = static_cast<uint8_t>(iv);
    if (core::web::jsonGetBool(sub, subLen, "trackballAccel", bv)) st.trackballAccel = bv;
    if (core::web::jsonGetInt(sub, subLen, "trackballHoldMs", iv))
      st.trackballHoldMs = static_cast<uint16_t>(iv);
    if (core::web::jsonGetInt(sub, subLen, "volumePct", iv))
      st.volumePct = static_cast<uint8_t>(iv);
    if (core::web::jsonGetBool(sub, subLen, "keyClicks", bv)) st.keyClicks = bv;
    if (core::web::jsonGetBool(sub, subLen, "quietHours", bv)) st.quietHours = bv;
    if (core::web::jsonGetBool(sub, subLen, "showChatHops", bv)) st.showChatHops = bv;
    st = core::sanitizeSettings(st);
    bsp_->settings() = st;
    bsp_->settingsStore().save(st);
    bsp_->display().setBrightness(st.displayBrightnessPct);
    bsp_->keyboard().setBacklight(st.kbBrightnessPct);
    bsp_->keyboard().setBacklightTimeout(st.kbTimeoutSec);
    bsp_->trackball().configure(st.trackballSpeed, st.trackballAccel, st.trackballHoldMs);
#if !defined(LILYOS_HEADLESS)
    if (audio_ != nullptr) audio_->setVolumePct(st.volumePct);
#endif
    if (ble_ != nullptr) ble_->refreshDeviceName();
    ++restoredSections;
  }

  // 2. Radio Profiles (all 3 profiles + active profile)
  int64_t activeProf = static_cast<int64_t>(radio_->config().profile);
  core::web::jsonGetInt(s, n, "radioActiveProfile", activeProf);
  auto restoreProf = [&](const char* key, core::RadioProfile prof) {
    if (!core::web::jsonGetObject(s, n, key, sub, subLen)) return;
    auto rc = radio_->savedProfileConfig(prof);
    if (parseRadioProfileJson(sub, subLen, prof, rc)) {
      radio_->applyConfig(rc, true);
      ++restoredSections;
    }
  };
  restoreProf("radioReticulum", core::RadioProfile::Reticulum);
  restoreProf("radioRaw", core::RadioProfile::RawLoRa);
  restoreProf("radioMeshCore", core::RadioProfile::MeshCore);
  restoreProf("radioMeshtastic", core::RadioProfile::Meshtastic);
  if (activeProf >= 0 && activeProf <= 3) {
    radio_->switchProfile(static_cast<core::RadioProfile>(activeProf));
  }
  if (core::web::jsonGetBool(s, n, "radioListenOnly", bv)) radio_->setListenOnly(bv);
  if (core::web::jsonGetBool(s, n, "radioEnabled", bv)) radio_->setEnabled(bv);
  mesh_->syncDefaultMeshtasticChannel();

#if defined(LILYOS_HAS_GPS)
  // 3. GPS Config
  if (gps_ != nullptr && core::web::jsonGetObject(s, n, "gps", sub, subLen)) {
    auto gc = gps_->config();
    if (core::web::jsonGetBool(sub, subLen, "enabled", bv)) gc.enabled = bv;
    if (core::web::jsonGetInt(sub, subLen, "constellationMask", iv))
      gc.constellationMask = static_cast<uint8_t>(iv);
    if (core::web::jsonGetInt(sub, subLen, "powerMode", iv) && iv >= 0 && iv <= 2)
      gc.powerMode = static_cast<core::GpsPowerMode>(iv);
    if (core::web::jsonGetInt(sub, subLen, "updateRateSec", iv))
      gc.updateRateSec = static_cast<uint8_t>(iv);
    if (core::web::jsonGetBool(sub, subLen, "broadcastPosition", bv)) gc.broadcastPosition = bv;
    if (core::web::jsonGetInt(sub, subLen, "broadcastIntervalMin", iv))
      gc.broadcastIntervalMin = static_cast<uint16_t>(iv);
    if (core::web::jsonGetBool(sub, subLen, "preciseLocation", bv)) gc.preciseLocation = bv;
    if (core::web::jsonGetInt(sub, subLen, "coordFormat", iv) && iv >= 0 && iv <= 2)
      gc.coordFormat = static_cast<core::CoordFormat>(iv);
    if (core::web::jsonGetBool(sub, subLen, "imperialUnits", bv)) gc.imperialUnits = bv;
    if (core::web::jsonGetBool(sub, subLen, "syncClockFromGps", bv)) gc.syncClockFromGps = bv;
    if (core::web::jsonGetInt(sub, subLen, "tzOffsetMinutes", iv))
      gc.tzOffsetMinutes = static_cast<int16_t>(iv);
    gps_->applyConfig(gc, true);
    ++restoredSections;
  }
#endif

#if !defined(LILYOS_HEADLESS)
  // 4. Audio Config
  if (audio_ != nullptr && core::web::jsonGetObject(s, n, "audio", sub, subLen)) {
    auto ac = audio_->config();
    if (core::web::jsonGetBool(sub, subLen, "silent", bv)) audio_->setSilent(bv);
    if (core::web::jsonGetInt(sub, subLen, "msgTone", iv) && iv >= 0 && iv <= 4)
      ac.msgTone = static_cast<core::audio::MessageTone>(iv);
    if (core::web::jsonGetInt(sub, subLen, "channelTone", iv) && iv >= 0 && iv <= 4)
      ac.channelTone = static_cast<core::audio::ChannelTone>(iv);
    if (core::web::jsonGetInt(sub, subLen, "quietStartHour", iv))
      ac.quietStartHour = static_cast<uint8_t>(iv);
    if (core::web::jsonGetInt(sub, subLen, "quietEndHour", iv))
      ac.quietEndHour = static_cast<uint8_t>(iv);
    if (core::web::jsonGetInt(sub, subLen, "keyRepeat", iv) && iv >= 0 && iv <= 3)
      ac.keyRepeat = static_cast<core::audio::KeyRepeatPreset>(iv);
    if (core::web::jsonGetBool(sub, subLen, "symbolLock", bv)) ac.symbolLock = bv;
    audio_->applyConfig(ac, true);
    ++restoredSections;
  }
#endif

  // 5. BLE Profile
  if (core::web::jsonGetObject(s, n, "ble", sub, subLen)) {
    if (core::web::jsonGetInt(sub, subLen, "profile", iv) && iv >= 0 && iv <= 3) {
      ble_->setProfile(static_cast<BleProfile>(iv));
      ++restoredSections;
    }
  }

  // 6. Web Console (safe non-secret settings)
  if (core::web::jsonGetObject(s, n, "web", sub, subLen)) {
    auto wc = config_;
    char host[core::web::kHostnameMaxLen]{};
    if (core::web::jsonGetString(sub, subLen, "hostname", host, sizeof(host)) && host[0] != '\0') {
      snprintf(wc.hostname, sizeof(wc.hostname), "%.23s", host);
    }
    if (core::web::jsonGetBool(sub, subLen, "mirrorEnabled", bv)) wc.mirrorEnabled = bv;
    applyConfig(wc, true);
    ++restoredSections;
  }

  if (hooks_.onRadioConfigUpdated != nullptr) hooks_.onRadioConfigUpdated(hooks_.ctx);
  if (hooks_.onDeviceSettingsUpdated != nullptr) hooks_.onDeviceSettingsUpdated(hooks_.ctx);

  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  j.appendf("{\"ok\":true,\"restoredSections\":%d}", restoredSections);
  sendJson(200, jsonBuf_);
}

// ============================================================================
// Firmware OTA Update & Rollback (Dual app0/app1 6 MB Slots + SD Card Flash)
// ============================================================================

namespace {

const char* otaStateLabel(esp_ota_img_states_t st) {
  switch (st) {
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

const char* otaNvsSlotKey(const esp_partition_t* p) {
  return (p != nullptr && p->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_1) ? "slot1" : "slot0";
}

bool readOtaSlotMeta(const esp_partition_t* p, core::OtaSlotMeta& out) {
  out = core::OtaSlotMeta{};
  if (p == nullptr) return false;
  Preferences prefs;
  if (!prefs.begin(core::kOtaNvsNamespace, true)) return false;
  const char* key = otaNvsSlotKey(p);
  const bool ok = prefs.isKey(key) && prefs.getBytes(key, &out, sizeof(out)) == sizeof(out) &&
                  out.magic == core::kOtaSlotMetaMagic;
  prefs.end();
  return ok;
}

void writePendingOtaSlotMeta(const esp_partition_t* target, const char* sha256Hex) {
  if (target == nullptr) return;
  Preferences prefs;
  if (!prefs.begin(core::kOtaNvsNamespace, false)) return;
  core::OtaSlotMeta meta{};
  meta.magic = core::kOtaSlotMetaMagic;
  snprintf(meta.version, sizeof(meta.version), "Pending boot");
  if (sha256Hex != nullptr) {
    snprintf(meta.sha256, sizeof(meta.sha256), "%.64s", sha256Hex);
  }
  prefs.putBytes(otaNvsSlotKey(target), &meta, sizeof(meta));
  prefs.end();
}

void clearOtaSlotMeta(const esp_partition_t* target) {
  if (target == nullptr) return;
  Preferences prefs;
  if (!prefs.begin(core::kOtaNvsNamespace, false)) return;
  prefs.remove(otaNvsSlotKey(target));
  prefs.end();
}

void abortAndWipeOtaSlot(esp_ota_handle_t handle, const esp_partition_t* target) {
  esp_ota_abort(handle);
  if (target != nullptr) {
    // Erase first 4 KB sector so an aborted partial upload never leaves a stale app descriptor
    esp_partition_erase_range(target, 0, 4096U);
    clearOtaSlotMeta(target);
  }
}

bool isOtaPartitionBootable(const esp_partition_t* part,
                            esp_ota_img_states_t& outState,
                            esp_app_desc_t& outDesc) {
  outState = ESP_OTA_IMG_UNDEFINED;
  outDesc = esp_app_desc_t{};
  if (part == nullptr) return false;
  esp_ota_get_state_partition(part, &outState);
  if (outState == ESP_OTA_IMG_INVALID || outState == ESP_OTA_IMG_ABORTED) return false;
  if (esp_ota_get_partition_description(part, &outDesc) != ESP_OK) return false;

  // Full bootloader-grade image verification (segments + checksum + appended SHA-256)
  auto* meta = static_cast<esp_image_metadata_t*>(
      heap_caps_calloc(1, sizeof(esp_image_metadata_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (meta == nullptr) {
    meta = static_cast<esp_image_metadata_t*>(calloc(1, sizeof(esp_image_metadata_t)));
  }
  if (meta == nullptr) return false;

  const esp_partition_pos_t pos{part->address, part->size};
  const esp_err_t verr = esp_image_verify(ESP_IMAGE_VERIFY_SILENT, &pos, meta);
  free(meta);
  return verr == ESP_OK;
}

}  // namespace

void WebConsoleServer::handleOtaStatus() {
  ++reqCount_;
  if (!requireAuth()) return;

  const esp_partition_t* run = esp_ota_get_running_partition();
  const esp_partition_t* other = esp_ota_get_next_update_partition(nullptr);

  esp_ota_img_states_t runState = ESP_OTA_IMG_UNDEFINED;
  esp_app_desc_t runDesc{};
  if (run != nullptr) {
    esp_ota_get_state_partition(run, &runState);
    esp_ota_get_partition_description(run, &runDesc);
  }

  esp_ota_img_states_t otherState = ESP_OTA_IMG_UNDEFINED;
  esp_app_desc_t otherDesc{};
  const bool otherBootable = isOtaPartitionBootable(other, otherState, otherDesc);

  core::OtaSlotMeta runMeta{};
  const bool hasRunMeta = readOtaSlotMeta(run, runMeta);
  core::OtaSlotMeta otherMeta{};
  const bool hasOtherMeta = readOtaSlotMeta(other, otherMeta);

  char runElfHex[17]{};
  bytesToHex(runDesc.app_elf_sha256, 8, runElfHex, sizeof(runElfHex));
  char otherElfHex[17]{};
  if (otherBootable) {
    bytesToHex(otherDesc.app_elf_sha256, 8, otherElfHex, sizeof(otherElfHex));
  }

  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  j.append("{\"boardId\":");
  j.appendQuoted(core::kBoardId);
  j.append(",\"boardName\":");
  j.appendQuoted(core::kBoardName);
  j.append(",\"running\":{\"label\":");
  j.appendQuoted(run ? run->label : "app0");
  j.appendf(",\"offset\":%lu,\"sizeKb\":%lu,\"version\":",
            static_cast<unsigned long>(run ? run->address : 0U),
            static_cast<unsigned long>(run ? run->size / 1024U : 0U));
  j.appendQuoted(core::kOsVersion);
  j.append(",\"buildDate\":");
  j.appendQuoted(core::kOsBuildDate);
  j.append(",\"buildTime\":");
  j.appendQuoted(core::kOsBuildTime);
  j.append(",\"state\":");
  j.appendQuoted(otaStateLabel(runState));
  j.append(",\"elfSha\":");
  j.appendQuoted(runElfHex);
  j.append(",\"sha256\":");
  j.appendQuoted(hasRunMeta ? runMeta.sha256 : "");
  j.append("},\"other\":{\"label\":");
  j.appendQuoted(other ? other->label : "app1");
  j.appendf(",\"offset\":%lu,\"sizeKb\":%lu,\"bootable\":%s,\"version\":",
            static_cast<unsigned long>(other ? other->address : 0U),
            static_cast<unsigned long>(other ? other->size / 1024U : 0U),
            otherBootable ? "true" : "false");
  j.appendQuoted(otherBootable ? (hasOtherMeta && otherMeta.version[0] ? otherMeta.version : "Installed")
                               : "");
  j.append(",\"buildDate\":");
  j.appendQuoted(otherBootable && hasOtherMeta ? otherMeta.buildDate : "");
  j.append(",\"state\":");
  const char* otherStateStr =
      otherBootable ? otaStateLabel(otherState)
                    : ((otherState == ESP_OTA_IMG_ABORTED || otherState == ESP_OTA_IMG_INVALID)
                           ? otaStateLabel(otherState)
                           : "EMPTY");
  j.appendQuoted(otherStateStr);
  j.append(",\"elfSha\":");
  j.appendQuoted(otherElfHex);
  j.append(",\"sha256\":");
  j.appendQuoted(otherBootable && hasOtherMeta ? otherMeta.sha256 : "");
  j.appendf("},\"rollbackAvailable\":%s,\"autoRollbackPending\":%s",
            otherBootable ? "true" : "false",
            (runState == ESP_OTA_IMG_PENDING_VERIFY) ? "true" : "false");
  j.append(",\"protocol\":{\"meshtastic\":");
  j.appendQuoted(core::kMeshtasticCompatVersion);
  j.appendf(",\"meshcoreProto\":%u,\"meshcoreFw\":",
            static_cast<unsigned>(core::kMeshCoreCompanionProtoVer));
  j.appendQuoted(core::kMeshCoreCompanionFwVer);
  j.appendf("},\"sdMounted\":%s,\"sdFiles\":[",
            bsp_->storage().sdMounted() ? "true" : "false");

  if (bsp_->storage().sdMounted()) {
    bsp::SpiGuard guard(bsp_->spi(), 250);
    if (guard.acquired() && SD.exists("/firmware")) {
      File dir = SD.open("/firmware");
      if (dir && dir.isDirectory()) {
        size_t count = 0;
        bool first = true;
        File entry = dir.openNextFile();
        while (entry && count < 12U) {
          if (!entry.isDirectory()) {
            const char* leaf = baseNameOf(entry.name());
            char full[128];
            snprintf(full, sizeof(full), "/firmware/%.96s", leaf);
            if (core::web::isSafeOtaBinPath(full)) {
              if (!first) j.append(",");
              first = false;
              j.append("{\"path\":");
              j.appendQuoted(full);
              j.append(",\"name\":");
              j.appendQuoted(leaf);
              j.appendf(",\"size\":%lu}", static_cast<unsigned long>(entry.size()));
              ++count;
            }
          }
          entry.close();
          entry = dir.openNextFile();
        }
        if (entry) entry.close();
        dir.close();
      }
    }
  }
  j.append("]}");
  sendJson(200, jsonBuf_);
}

void WebConsoleServer::releaseOtaStageBuf() {
  if (otaStageBuf_ != nullptr) {
    free(otaStageBuf_);
    otaStageBuf_ = nullptr;
  }
  otaStageCap_ = 0;
  otaStageLen_ = 0;
}

bool WebConsoleServer::flushOtaStageBuf() {
  if (otaStageLen_ == 0) return true;
  const esp_err_t werr = esp_ota_write(otaHandle_, otaStageBuf_, otaStageLen_);
  if (werr != ESP_OK) {
    abortAndWipeOtaSlot(otaHandle_, otaTarget_);
    otaBegun_ = false;
    releaseOtaStageBuf();
    otaOk_ = false;
    snprintf(otaErr_, sizeof(otaErr_), "Flash write failed (0x%x)",
             static_cast<unsigned>(werr));
    return false;
  }
  otaSha_.update(otaStageBuf_, otaStageLen_);
  otaBytes_ += otaStageLen_;
  otaStageLen_ = 0;
  // Yield a full RTOS tick after every 4 KB flash write so Core 0 (Wi-Fi/LwIP/IDLE0)
  // never starves the 5-second Task Watchdog during multi-megabyte uploads.
  vTaskDelay(1);
  return true;
}

void WebConsoleServer::handleOtaUploadData() {
  HTTPUpload& up = server_.upload();
  if (up.status == UPLOAD_FILE_START) {
    server_.client().setTimeout(15000);
    if (wifi_ != nullptr) wifi_->setPowerSave(false);
    if (otaBegun_) {
      abortAndWipeOtaSlot(otaHandle_, otaTarget_);
      otaBegun_ = false;
    }
    releaseOtaStageBuf();
    otaOk_ = false;
    otaFinished_ = false;
    otaHandle_ = 0;
    otaTarget_ = nullptr;
    otaBytes_ = 0;
    otaHdrLen_ = 0;
    otaSha_.reset();
    otaShaHex_[0] = '\0';
    otaExpectedSha_[0] = '\0';
    otaErr_[0] = '\0';

    if (!isAuthenticated()) {
      snprintf(otaErr_, sizeof(otaErr_), "PIN required");
      return;
    }
    // Reject obvious cross-board firmware uploads by filename before touching flash
    {
      String fnLow = up.filename;
      fnLow.toLowerCase();
#if defined(LILYOS_TARGET_HELTEC_V4)
      if (fnLow.indexOf("tdeck") >= 0 || fnLow.indexOf("t-deck") >= 0 ||
          fnLow.indexOf("heltec-v3") >= 0 || fnLow.indexOf("heltec_v3") >= 0) {
        snprintf(otaErr_, sizeof(otaErr_),
                 "Wrong board: image cannot be flashed to Heltec V4");
        return;
      }
#elif defined(LILYOS_TARGET_HELTEC_V3)
      if (fnLow.indexOf("tdeck") >= 0 || fnLow.indexOf("t-deck") >= 0 ||
          fnLow.indexOf("heltec-v4") >= 0 || fnLow.indexOf("heltec_v4") >= 0) {
        snprintf(otaErr_, sizeof(otaErr_),
                 "Wrong board: image cannot be flashed to Heltec V3");
        return;
      }
#else
      if (fnLow.indexOf("heltec") >= 0) {
        snprintf(otaErr_, sizeof(otaErr_),
                 "Wrong board: Heltec image cannot be flashed to T-Deck Plus");
        return;
      }
#endif
    }
    if (server_.hasArg("sha256")) {
      String exp = server_.arg("sha256");
      exp.trim();
      if (exp.length() > 0) {
        if (!core::web::isValidSha256Hex(exp.c_str())) {
          snprintf(otaErr_, sizeof(otaErr_), "Invalid expected SHA-256 hex (must be 64 hex chars)");
          return;
        }
        snprintf(otaExpectedSha_, sizeof(otaExpectedSha_), "%.64s", exp.c_str());
      }
    }
    otaTarget_ = esp_ota_get_next_update_partition(nullptr);
    if (otaTarget_ == nullptr) {
      snprintf(otaErr_, sizeof(otaErr_), "No standby OTA partition available");
      return;
    }
    releaseMirrorResources();
    // Stage writes in a 4 KB internal DRAM buffer so esp_ota_write() executes
    // sector-aligned chunks (~3x fewer Core-0 IPC cache freezes, zero PSRAM bounce).
    constexpr size_t kOtaStageBytes = 4096U;
    otaStageBuf_ = static_cast<uint8_t*>(
        heap_caps_malloc(kOtaStageBytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    otaStageCap_ = (otaStageBuf_ != nullptr) ? kOtaStageBytes : 0U;
    otaStageLen_ = 0U;
    otaOk_ = true;
    Serial.printf("[OTA] Upload start (%s) -> target=%s (max %lu KB, stage=%u B)\n",
                  up.filename.c_str(), otaTarget_->label,
                  static_cast<unsigned long>(otaTarget_->size / 1024U),
                  static_cast<unsigned>(otaStageCap_));
    return;
  }

  if (up.status == UPLOAD_FILE_WRITE && otaOk_) {
    if (up.currentSize == 0) return;
    if (otaTarget_ == nullptr || (otaBytes_ + otaStageLen_ + up.currentSize) > otaTarget_->size) {
      if (otaBegun_) {
        abortAndWipeOtaSlot(otaHandle_, otaTarget_);
        otaBegun_ = false;
      }
      releaseOtaStageBuf();
      otaOk_ = false;
      snprintf(otaErr_, sizeof(otaErr_), "Firmware image exceeds partition capacity");
      return;
    }

    const uint8_t* ptr = up.buf;
    size_t rem = up.currentSize;

    if (!otaBegun_) {
      const size_t need = core::web::kOtaHeaderProbeBytes - otaHdrLen_;
      const size_t take = (rem < need) ? rem : need;
      std::memcpy(otaHdrBuf_ + otaHdrLen_, ptr, take);
      otaHdrLen_ += take;
      ptr += take;
      rem -= take;

      if (otaHdrLen_ < core::web::kOtaHeaderProbeBytes) {
        return;  // Wait for full 288-byte image + app descriptor header
      }

      const auto probe = core::web::probeEsp32S3FirmwareHeader(otaHdrBuf_, otaHdrLen_);
      if (!probe.valid) {
        releaseOtaStageBuf();
        otaOk_ = false;
        snprintf(otaErr_, sizeof(otaErr_), "%.95s", probe.error);
        Serial.printf("[OTA] Header rejected: %s\n", otaErr_);
        return;
      }

      const esp_err_t berr = esp_ota_begin(otaTarget_, OTA_WITH_SEQUENTIAL_WRITES, &otaHandle_);
      if (berr != ESP_OK) {
        releaseOtaStageBuf();
        otaOk_ = false;
        snprintf(otaErr_, sizeof(otaErr_), "esp_ota_begin failed (0x%x)",
                 static_cast<unsigned>(berr));
        return;
      }
      otaBegun_ = true;

      if (otaStageBuf_ != nullptr && otaStageCap_ >= otaHdrLen_) {
        std::memcpy(otaStageBuf_, otaHdrBuf_, otaHdrLen_);
        otaStageLen_ = otaHdrLen_;
      } else {
        uint8_t hdrDram[core::web::kOtaHeaderProbeBytes];
        std::memcpy(hdrDram, otaHdrBuf_, otaHdrLen_);
        const esp_err_t werr0 = esp_ota_write(otaHandle_, hdrDram, otaHdrLen_);
        if (werr0 != ESP_OK) {
          abortAndWipeOtaSlot(otaHandle_, otaTarget_);
          otaBegun_ = false;
          otaOk_ = false;
          snprintf(otaErr_, sizeof(otaErr_), "Flash write failed (0x%x)",
                   static_cast<unsigned>(werr0));
          return;
        }
        otaSha_.update(hdrDram, otaHdrLen_);
        otaBytes_ += otaHdrLen_;
        vTaskDelay(1);
      }
    }

    if (otaStageBuf_ != nullptr && otaStageCap_ > 0) {
      while (rem > 0) {
        const size_t space = otaStageCap_ - otaStageLen_;
        const size_t take = (rem < space) ? rem : space;
        std::memcpy(otaStageBuf_ + otaStageLen_, ptr, take);
        otaStageLen_ += take;
        ptr += take;
        rem -= take;
        if (otaStageLen_ == otaStageCap_) {
          if (!flushOtaStageBuf()) return;
        }
      }
    } else if (rem > 0) {
      const esp_err_t werr = esp_ota_write(otaHandle_, ptr, rem);
      if (werr != ESP_OK) {
        abortAndWipeOtaSlot(otaHandle_, otaTarget_);
        otaBegun_ = false;
        otaOk_ = false;
        snprintf(otaErr_, sizeof(otaErr_), "Flash write failed (0x%x)",
                 static_cast<unsigned>(werr));
        return;
      }
      otaSha_.update(ptr, rem);
      otaBytes_ += rem;
      vTaskDelay(1);
    }
    return;
  }

  if (up.status == UPLOAD_FILE_ABORTED) {
    server_.client().setTimeout(HTTP_MAX_SEND_WAIT);
    if (otaBegun_) {
      abortAndWipeOtaSlot(otaHandle_, otaTarget_);
      otaBegun_ = false;
    }
    releaseOtaStageBuf();
    otaOk_ = false;
    snprintf(otaErr_, sizeof(otaErr_), "Upload aborted");
    Serial.println("[OTA] Upload aborted by client");
    return;
  }

  if (up.status == UPLOAD_FILE_END) {
    server_.client().setTimeout(HTTP_MAX_SEND_WAIT);
    if (!otaOk_) {
      if (otaBegun_) {
        abortAndWipeOtaSlot(otaHandle_, otaTarget_);
        otaBegun_ = false;
      }
      releaseOtaStageBuf();
      return;
    }
    if (otaBegun_ && otaStageLen_ > 0) {
      if (!flushOtaStageBuf()) return;
    }
    releaseOtaStageBuf();

    if (!otaBegun_ || otaBytes_ < core::web::kOtaMinImageBytes) {
      if (otaBegun_) {
        abortAndWipeOtaSlot(otaHandle_, otaTarget_);
        otaBegun_ = false;
      }
      otaOk_ = false;
      snprintf(otaErr_, sizeof(otaErr_), "Firmware file too small (<64 KB)");
      return;
    }

    uint8_t digest[32]{};
    otaSha_.finalize(digest);
    core::crypto::hexEncode(digest, sizeof(digest), otaShaHex_, sizeof(otaShaHex_));

    if (otaExpectedSha_[0] != '\0' &&
        !core::web::sha256HexEqualCaseInsensitive(otaExpectedSha_, otaShaHex_)) {
      abortAndWipeOtaSlot(otaHandle_, otaTarget_);
      otaBegun_ = false;
      otaOk_ = false;
      snprintf(otaErr_, sizeof(otaErr_), "SHA-256 mismatch — firmware rejected");
      Serial.printf("[OTA] SHA-256 mismatch! got=%.16s... exp=%.16s...\n", otaShaHex_,
                    otaExpectedSha_);
      return;
    }

    vTaskDelay(1);
    const esp_err_t eerr = esp_ota_end(otaHandle_);
    otaBegun_ = false;
    vTaskDelay(1);
    if (eerr != ESP_OK) {
      if (otaTarget_ != nullptr) {
        esp_partition_erase_range(otaTarget_, 0, 4096U);
        clearOtaSlotMeta(otaTarget_);
      }
      otaOk_ = false;
      snprintf(otaErr_, sizeof(otaErr_), "ESP-IDF image verification failed (0x%x)",
               static_cast<unsigned>(eerr));
      Serial.printf("[OTA] esp_ota_end failed: 0x%x\n", static_cast<unsigned>(eerr));
      return;
    }

    const esp_err_t serr = esp_ota_set_boot_partition(otaTarget_);
    if (serr != ESP_OK) {
      otaOk_ = false;
      snprintf(otaErr_, sizeof(otaErr_), "Failed to activate boot slot (0x%x)",
               static_cast<unsigned>(serr));
      return;
    }

    writePendingOtaSlotMeta(otaTarget_, otaShaHex_);
    if (mesh_ != nullptr) {
      mesh_->flushPersistence();
    }
    if (hooks_.secNotes != nullptr) {
      hooks_.secNotes->flushPersistence();
    }
    otaFinished_ = true;
    pendingReboot_ = true;
    rebootAtMs_ = millis() + 1200U;
    Serial.printf("[OTA] Flash OK! slot=%s bytes=%lu sha256=%.16s... rebooting\n",
                  otaTarget_->label, static_cast<unsigned long>(otaBytes_), otaShaHex_);
  }
}

void WebConsoleServer::handleOtaUploadDone() {
  ++reqCount_;
  if (!requireAuth()) return;
  if (!otaOk_ || !otaFinished_) {
    sendErrJson(400, "OTA_FAILED", otaErr_[0] ? otaErr_ : "Firmware update failed");
    return;
  }
  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  j.append("{\"ok\":true,\"slot\":");
  j.appendQuoted(otaTarget_ ? otaTarget_->label : "app1");
  j.appendf(",\"bytes\":%lu,\"sha256\":", static_cast<unsigned long>(otaBytes_));
  j.appendQuoted(otaShaHex_);
  j.append(",\"rebooting\":true}");
  sendJson(200, jsonBuf_);
}

void WebConsoleServer::handleOtaFromSd() {
  ++reqCount_;
  if (!requireAuth()) return;
  if (!bsp_->storage().sdMounted()) {
    sendErrJson(503, "SD_UNAVAILABLE", "MicroSD card is not mounted");
    return;
  }

  const String body = server_.arg("plain");
  char path[128]{};
  char expectedSha[65]{};
  if (!core::web::jsonGetString(body.c_str(), body.length(), "path", path, sizeof(path)) ||
      !core::web::isSafeOtaBinPath(path)) {
    sendErrJson(422, "VALIDATION_ERROR", "Valid .bin path on MicroSD is required");
    return;
  }
  if (core::web::jsonGetString(body.c_str(), body.length(), "sha256", expectedSha,
                               sizeof(expectedSha)) &&
      expectedSha[0] != '\0' && !core::web::isValidSha256Hex(expectedSha)) {
    sendErrJson(422, "VALIDATION_ERROR", "Invalid expected SHA-256 hex");
    return;
  }

  const esp_partition_t* target = esp_ota_get_next_update_partition(nullptr);
  if (target == nullptr) {
    sendErrJson(500, "OTA_NO_SLOT", "No standby OTA partition available");
    return;
  }

  releaseMirrorResources();

  // Open & validate file size + ESP32-S3 header before touching flash
  size_t fileSize = 0;
  size_t hdrRead = 0;
  {
    bsp::SpiGuard guard(bsp_->spi(), 300);
    if (!guard.acquired()) {
      sendErrJson(503, "SPI_BUSY", "SD bus busy");
      return;
    }
    if (!SD.exists(path)) {
      sendErrJson(404, "NOT_FOUND", "Firmware file not found on MicroSD");
      return;
    }
    File f = SD.open(path, FILE_READ);
    if (!f || f.isDirectory()) {
      if (f) f.close();
      sendErrJson(404, "NOT_FOUND", "Could not open firmware file");
      return;
    }
    fileSize = f.size();
    hdrRead = f.read(otaHdrBuf_, core::web::kOtaHeaderProbeBytes);
    f.close();
  }

  if (fileSize < core::web::kOtaMinImageBytes || fileSize > target->size) {
    sendErrJson(422, "INVALID_SIZE", "Firmware file size out of valid bounds (64 KB .. 6 MB)");
    return;
  }
  const auto probe = core::web::probeEsp32S3FirmwareHeader(otaHdrBuf_, hdrRead);
  if (!probe.valid) {
    sendErrJson(422, "INVALID_IMAGE", probe.error);
    return;
  }

  esp_ota_handle_t handle = 0;
  const esp_err_t berr = esp_ota_begin(target, OTA_WITH_SEQUENTIAL_WRITES, &handle);
  if (berr != ESP_OK) {
    sendErrJson(500, "OTA_BEGIN_FAILED", "Could not begin OTA partition write");
    return;
  }

  core::crypto::Sha256 sha;
  size_t written = 0;
  bool ok = true;
  char errMsg[96]{};

  {
    bsp::SpiGuard guard(bsp_->spi(), 500);
    File f = guard.acquired() ? SD.open(path, FILE_READ) : File();
    if (!f) {
      ok = false;
      snprintf(errMsg, sizeof(errMsg), "Could not reopen SD firmware file");
    } else {
      while (written < fileSize) {
        const size_t nRead = f.read(otaSdBuf_, sizeof(otaSdBuf_));
        if (nRead == 0) {
          ok = false;
          snprintf(errMsg, sizeof(errMsg), "Unexpected EOF reading MicroSD");
          break;
        }
        const esp_err_t werr = esp_ota_write(handle, otaSdBuf_, nRead);
        if (werr != ESP_OK) {
          ok = false;
          snprintf(errMsg, sizeof(errMsg), "Flash write error (0x%x)",
                   static_cast<unsigned>(werr));
          break;
        }
        sha.update(otaSdBuf_, nRead);
        written += nRead;
        vTaskDelay(1);
      }
      f.close();
    }
  }

  if (!ok) {
    abortAndWipeOtaSlot(handle, target);
    sendErrJson(500, "OTA_SD_FAILED", errMsg);
    return;
  }

  uint8_t digest[32]{};
  sha.finalize(digest);
  char shaHex[65]{};
  core::crypto::hexEncode(digest, sizeof(digest), shaHex, sizeof(shaHex));

  if (expectedSha[0] != '\0' && !core::web::sha256HexEqualCaseInsensitive(expectedSha, shaHex)) {
    abortAndWipeOtaSlot(handle, target);
    sendErrJson(400, "SHA256_MISMATCH", "SHA-256 mismatch — firmware rejected");
    return;
  }

  const esp_err_t eerr = esp_ota_end(handle);
  if (eerr != ESP_OK) {
    esp_partition_erase_range(target, 0, 4096U);
    clearOtaSlotMeta(target);
    sendErrJson(400, "OTA_VERIFY_FAILED", "ESP-IDF image verification failed");
    return;
  }

  const esp_err_t serr = esp_ota_set_boot_partition(target);
  if (serr != ESP_OK) {
    sendErrJson(500, "OTA_ACTIVATE_FAILED", "Failed to activate new boot slot");
    return;
  }

  writePendingOtaSlotMeta(target, shaHex);
  if (mesh_ != nullptr) {
    mesh_->flushPersistence();
  }
  pendingReboot_ = true;
  rebootAtMs_ = millis() + 900U;
  Serial.printf("[OTA] SD flash OK! path=%s slot=%s bytes=%lu sha256=%.16s... rebooting\n", path,
                target->label, static_cast<unsigned long>(written), shaHex);

  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  j.append("{\"ok\":true,\"slot\":");
  j.appendQuoted(target->label);
  j.appendf(",\"bytes\":%lu,\"sha256\":", static_cast<unsigned long>(written));
  j.appendQuoted(shaHex);
  j.append(",\"rebooting\":true}");
  sendJson(200, jsonBuf_);
}

void WebConsoleServer::handleOtaRollback() {
  ++reqCount_;
  if (!requireAuth()) return;

  const esp_partition_t* other = esp_ota_get_next_update_partition(nullptr);
  if (other == nullptr) {
    sendErrJson(404, "NO_STANDBY_SLOT", "No standby OTA partition found");
    return;
  }
  esp_app_desc_t desc{};
  esp_ota_img_states_t st = ESP_OTA_IMG_UNDEFINED;
  if (!isOtaPartitionBootable(other, st, desc)) {
    sendErrJson(409, "NOT_BOOTABLE", "Standby slot does not contain a valid firmware image");
    return;
  }

  const esp_err_t err = esp_ota_set_boot_partition(other);
  if (err != ESP_OK) {
    sendErrJson(500, "ROLLBACK_FAILED", "Failed to switch boot partition");
    return;
  }
  if (mesh_ != nullptr) {
    mesh_->flushPersistence();
  }
  pendingReboot_ = true;
  rebootAtMs_ = millis() + 900U;
  Serial.printf("[OTA] Manual rollback -> switching boot slot to %s\n", other->label);

  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  j.append("{\"ok\":true,\"targetSlot\":");
  j.appendQuoted(other->label);
  j.append(",\"rebooting\":true}");
  sendJson(200, jsonBuf_);
}

void WebConsoleServer::handleOtaConfirm() {
  ++reqCount_;
  if (!requireAuth()) return;
  const esp_err_t err = esp_ota_mark_app_valid_cancel_rollback();
  if (err != ESP_OK) {
    sendErrJson(500, "CONFIRM_FAILED", "Could not confirm running OTA slot");
    return;
  }
  sendJson(200, "{\"ok\":true,\"state\":\"VALID\"}");
}

// ============================================================================
// Secure Notes over LoRa (OGSN v1 Vault, Chunked TX/RX, Unlock, Burn, Import)
// ============================================================================

void WebConsoleServer::handleSecNoteList() {
  ++reqCount_;
  if (!requireAuth()) return;
  if (hooks_.secNotes == nullptr || mesh_ == nullptr) {
    sendErrJson(503, "UNAVAILABLE", "Secure Notes service not ready");
    return;
  }

  auto* sn = hooks_.secNotes;
  const uint32_t nowMs = millis();
  const auto tx = sn->txProgress();
  const auto rx = sn->rxProgress();

  char xPubHex[65]{};
  bytesToHex(mesh_->identity().x25519Pub, 32, xPubHex, sizeof(xPubHex));

  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  j.append("{\"revision\":");
  j.appendf("%lu,\"unread\":%u,\"transport\":", static_cast<unsigned long>(sn->revision()),
            static_cast<unsigned>(sn->unreadCount()));
  j.appendQuoted(mesh::secureTransportName(sn->activeTransport()));
  j.append(",\"transportTag\":");
  j.appendQuoted(mesh::secureTransportTag(sn->activeTransport()));
  j.append(",\"myX25519PubHex\":");
  j.appendQuoted(xPubHex);
  j.appendf(",\"tx\":{\"active\":%s,\"noteId\":%lu,\"sent\":%u,\"acked\":%u,\"total\":%u,"
            "\"retry\":%u,\"transport\":",
            tx.active ? "true" : "false", static_cast<unsigned long>(tx.noteId),
            static_cast<unsigned>(tx.sentChunks), static_cast<unsigned>(tx.ackedChunks),
            static_cast<unsigned>(tx.totalChunks), static_cast<unsigned>(tx.retryRound));
  j.appendQuoted(mesh::secureTransportName(tx.transport));
  j.appendf("},\"rx\":{\"active\":%s,\"noteId\":%lu,\"received\":%u,\"total\":%u,\"transport\":",
            rx.active ? "true" : "false", static_cast<unsigned long>(rx.noteId),
            static_cast<unsigned>(rx.receivedChunks), static_cast<unsigned>(rx.totalChunks));
  j.appendQuoted(mesh::secureTransportName(rx.transport));
  j.append("},\"peers\":[");

  bool firstPeer = true;
  for (size_t i = 0; i < mesh_->peerCount(); ++i) {
    const auto* p = mesh_->peerAt(i);
    if (p == nullptr || !p->hasPubKey) continue;
    if (!firstPeer) j.append(",");
    firstPeer = false;
    j.appendf("{\"protocol\":%u,\"nodeId\":%lu,\"name\":", static_cast<unsigned>(p->protocol),
              static_cast<unsigned long>(p->nodeId));
    j.appendQuoted(p->longName[0] ? p->longName : p->shortName);
    j.append(",\"shortName\":");
    j.appendQuoted(p->shortName);
    j.appendf(",\"rssi\":%.1f}", static_cast<double>(p->lastRssiDbm));
  }

  j.append("],\"notes\":[");
  const size_t cnt = sn->count();
  for (size_t i = 0; i < cnt; ++i) {
    const auto* e = sn->entryAt(i);
    if (e == nullptr) continue;
    if (i > 0) j.append(",");
    const char* txStateStr = "none";
    switch (e->txState) {
      case mesh::SecureTxState::Sending:
        txStateStr = "sending";
        break;
      case mesh::SecureTxState::Sent:
        txStateStr = "sent";
        break;
      case mesh::SecureTxState::Delivered:
        txStateStr = "delivered";
        break;
      case mesh::SecureTxState::Failed:
        txStateStr = "failed";
        break;
      default:
        break;
    }
    const uint32_t remTtl = sn->remainingTtlSec(*e, nowMs);
    char idHex[10]{};
    snprintf(idHex, sizeof(idHex), "%08lX", static_cast<unsigned long>(e->noteId));
    j.appendf("{\"noteId\":%lu,\"idHex\":", static_cast<unsigned long>(e->noteId));
    j.appendQuoted(idHex);
    j.appendf(",\"outgoing\":%s,\"unread\":%s,\"openedOnce\":%s,\"sealedDrop\":%s,"
              "\"needsPassphrase\":%s,\"burnAfterRead\":%s,\"signed\":%s,"
              "\"ttlSec\":%lu,\"remTtlSec\":%lu,\"bytes\":%u,\"chunks\":%u,\"ackedChunks\":%u,"
              "\"rssi\":%.1f,\"snr\":%.1f,\"hops\":%u,\"txState\":",
              e->outgoing ? "true" : "false", e->unread ? "true" : "false",
              e->openedOnce ? "true" : "false", e->isSealedDrop() ? "true" : "false",
              e->needsPassphrase() ? "true" : "false", e->isBurnAfterRead() ? "true" : "false",
              e->isSigned() ? "true" : "false", static_cast<unsigned long>(e->ttlSec),
              static_cast<unsigned long>(remTtl), static_cast<unsigned>(e->blobLen),
              static_cast<unsigned>(e->totalChunks), static_cast<unsigned>(e->ackedChunks),
              static_cast<double>(e->rssiDbm), static_cast<double>(e->snrDb),
              static_cast<unsigned>(e->hops));
    j.appendQuoted(txStateStr);
    j.append(",\"transport\":");
    j.appendQuoted(mesh::secureTransportName(e->transport));
    j.append(",\"transportTag\":");
    j.appendQuoted(mesh::secureTransportTag(e->transport));
    j.append(",\"peerLabel\":");
    j.appendQuoted(e->peerLabel);
    j.append(",\"canOpen\":");
    j.append((!e->outgoing || e->isSealedDrop()) ? "true" : "false");
    j.append("}");
  }
  j.append("]}");
  sendJson(200, jsonBuf_);
}

void WebConsoleServer::handleSecNoteSend() {
  ++reqCount_;
  if (!requireAuth()) return;
  if (hooks_.secNotes == nullptr) {
    sendErrJson(503, "UNAVAILABLE", "Secure Notes service not ready");
    return;
  }

  const String body = server_.arg("plain");
  const char* s = body.c_str();
  const size_t n = body.length();

  char modeStr[16]{};
  char title[36]{};
  char pass[64]{};
  int64_t peerProto = 1;
  int64_t peerNodeId = 0;
  int64_t ttlSec = 3600;
  bool burn = true;
  bool selfTest = false;
  bool txLora = true;

  core::web::jsonGetString(s, n, "mode", modeStr, sizeof(modeStr));
  core::web::jsonGetString(s, n, "title", title, sizeof(title));
  core::web::jsonGetString(s, n, "passphrase", pass, sizeof(pass));
  core::web::jsonGetInt(s, n, "peerProtocol", peerProto);
  core::web::jsonGetInt(s, n, "peerNodeId", peerNodeId);
  core::web::jsonGetInt(s, n, "ttlSec", ttlSec);
  core::web::jsonGetBool(s, n, "burnAfterRead", burn);
  core::web::jsonGetBool(s, n, "selfTest", selfTest);
  core::web::jsonGetBool(s, n, "transmit", txLora);

  core::secnote::secureZero(secTextBuf_, sizeof(secTextBuf_));
  if (!core::web::jsonGetString(s, n, "body", secTextBuf_, core::secnote::kMaxBodyLen + 1U) ||
      secTextBuf_[0] == '\0') {
    core::secnote::secureZero(pass, sizeof(pass));
    sendErrJson(422, "VALIDATION_ERROR", "Note body is required (1..1400 chars)");
    return;
  }

  const bool isDrop = (std::strcmp(modeStr, "drop") == 0);
  if (isDrop && pass[0] == '\0') {
    core::secnote::secureZero(secTextBuf_, sizeof(secTextBuf_));
    sendErrJson(422, "VALIDATION_ERROR", "Sealed Drop mode requires a passphrase");
    return;
  }

  if (ttlSec < 0) ttlSec = 0;
  if (ttlSec > 604800) ttlSec = 604800;

  mesh::SecureSendRequest req{};
  req.mode = isDrop ? core::secnote::KeyMode::SealedDrop : core::secnote::KeyMode::PeerE2EE;
  req.selfTest = selfTest;
  req.peerProtocol =
      (peerProto == 0) ? core::MeshProtocol::Meshtastic : core::MeshProtocol::MeshCore;
  req.peerNodeId = static_cast<uint32_t>(peerNodeId);
  req.title = title;
  req.body = secTextBuf_;
  req.passphrase = pass[0] ? pass : nullptr;
  req.ttlSec = static_cast<uint32_t>(ttlSec);
  req.burnAfterRead = burn;
  req.transmitOverLora = txLora && !selfTest;

  uint32_t noteId = 0;
  const auto err = hooks_.secNotes->sendNote(req, &noteId);
  core::secnote::secureZero(pass, sizeof(pass));
  core::secnote::secureZero(secTextBuf_, sizeof(secTextBuf_));

  if (err != core::Error::Ok) {
    if (err == core::Error::BusBusy) {
      sendErrJson(409, "TX_BUSY", "A Secure Note LoRa transfer is already in progress");
    } else if (err == core::Error::Unsupported) {
      sendErrJson(409, "LISTEN_ONLY", "Listen-Only mode blocks LoRa transmission");
    } else if (err == core::Error::NotFound) {
      sendErrJson(404, "PEER_NO_KEY", "Selected peer has no advertised public key");
    } else {
      sendErrJson(422, "SEND_FAILED", "Could not seal or transmit note");
    }
    return;
  }

  const auto* e = hooks_.secNotes->findById(noteId);
  const size_t armorLen =
      hooks_.secNotes->exportArmored(noteId, secTextBuf_, sizeof(secTextBuf_));

  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  j.appendf("{\"ok\":true,\"noteId\":%lu,\"chunks\":%u,\"bytes\":%u,\"transport\":",
            static_cast<unsigned long>(noteId),
            static_cast<unsigned>(e ? e->totalChunks : 0U),
            static_cast<unsigned>(e ? e->blobLen : 0U));
  j.appendQuoted(e ? mesh::secureTransportName(e->transport) : "LoRa");
  j.append(",\"armored\":");
  j.appendQuoted(armorLen > 0 ? secTextBuf_ : "");
  j.append("}");
  core::secnote::secureZero(secTextBuf_, sizeof(secTextBuf_));
  sendJson(200, jsonBuf_);
}

void WebConsoleServer::handleSecNoteOpen() {
  ++reqCount_;
  if (!requireAuth()) return;
  if (hooks_.secNotes == nullptr) {
    sendErrJson(503, "UNAVAILABLE", "Secure Notes service not ready");
    return;
  }

  const String body = server_.arg("plain");
  const char* s = body.c_str();
  const size_t n = body.length();

  int64_t noteIdVal = 0;
  char pass[64]{};
  bool burnNow = false;
  bool exportOnly = false;
  if (!core::web::jsonGetInt(s, n, "noteId", noteIdVal) || noteIdVal <= 0) {
    sendErrJson(422, "VALIDATION_ERROR", "Valid noteId is required");
    return;
  }
  core::web::jsonGetString(s, n, "passphrase", pass, sizeof(pass));
  core::web::jsonGetBool(s, n, "burnNow", burnNow);
  core::web::jsonGetBool(s, n, "exportOnly", exportOnly);

  const uint32_t noteId = static_cast<uint32_t>(noteIdVal);
  if (exportOnly) {
    core::secnote::secureZero(pass, sizeof(pass));
    const size_t aLen = hooks_.secNotes->exportArmored(noteId, secTextBuf_, sizeof(secTextBuf_));
    if (aLen == 0) {
      sendErrJson(404, "NOT_FOUND", "Secure note not found or already burned");
      return;
    }
    JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
    j.appendf("{\"ok\":true,\"noteId\":%lu,\"armored\":", static_cast<unsigned long>(noteId));
    j.appendQuoted(secTextBuf_);
    j.append("}");
    core::secnote::secureZero(secTextBuf_, sizeof(secTextBuf_));
    sendJson(200, jsonBuf_);
    return;
  }

  auto& opened = hooks_.secNotes->openScratch();
  const auto err = hooks_.secNotes->openNote(noteId, pass[0] ? pass : nullptr, opened, burnNow);
  core::secnote::secureZero(pass, sizeof(pass));
  if (err == core::Error::NotFound) {
    hooks_.secNotes->clearOpenScratch();
    sendErrJson(404, "NOT_FOUND", "Secure note expired or already burned");
    return;
  }
  if (err != core::Error::Ok) {
    hooks_.secNotes->clearOpenScratch();
    sendErrJson(403, "DECRYPT_FAILED", "Wrong passphrase, wrong key, or tampered note");
    return;
  }

  char sigPubHex[65]{};
  if (opened.signaturePresent) {
    bytesToHex(opened.senderEdPub32, 32, sigPubHex, sizeof(sigPubHex));
  }

  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  j.appendf("{\"ok\":true,\"noteId\":%lu,\"burnAfterRead\":%s,\"burnedNow\":%s,"
            "\"sealedDrop\":%s,\"signaturePresent\":%s,\"signatureValid\":%s,\"ttlSec\":%lu,"
            "\"title\":",
            static_cast<unsigned long>(noteId),
            opened.header.isBurnAfterRead() ? "true" : "false",
            (burnNow && opened.header.isBurnAfterRead()) ? "true" : "false",
            opened.header.isSealedDrop() ? "true" : "false",
            opened.signaturePresent ? "true" : "false",
            opened.signatureValid ? "true" : "false",
            static_cast<unsigned long>(opened.header.ttlSec));
  j.appendQuoted(opened.title);
  j.append(",\"senderName\":");
  j.appendQuoted(opened.senderName);
  j.append(",\"senderEdPubHex\":");
  j.appendQuoted(sigPubHex);
  j.append(",\"body\":");
  j.appendQuoted(opened.body);
  j.append("}");

  hooks_.secNotes->clearOpenScratch();
  sendJson(200, jsonBuf_);
  core::secnote::secureZero(jsonBuf_, j.pos);
}

void WebConsoleServer::handleSecNoteBurn() {
  ++reqCount_;
  if (!requireAuth()) return;
  if (hooks_.secNotes == nullptr) {
    sendErrJson(503, "UNAVAILABLE", "Secure Notes service not ready");
    return;
  }
  const String body = server_.arg("plain");
  int64_t noteIdVal = 0;
  if (!core::web::jsonGetInt(body.c_str(), body.length(), "noteId", noteIdVal) || noteIdVal <= 0) {
    sendErrJson(422, "VALIDATION_ERROR", "Valid noteId is required");
    return;
  }
  const auto err = hooks_.secNotes->burnNote(static_cast<uint32_t>(noteIdVal));
  if (err == core::Error::NotFound) {
    sendErrJson(404, "NOT_FOUND", "Note already burned or not found");
    return;
  }
  sendOkJson();
}

void WebConsoleServer::handleSecNoteImport() {
  ++reqCount_;
  if (!requireAuth()) return;
  if (hooks_.secNotes == nullptr) {
    sendErrJson(503, "UNAVAILABLE", "Secure Notes service not ready");
    return;
  }
  const String body = server_.arg("plain");
  core::secnote::secureZero(secTextBuf_, sizeof(secTextBuf_));
  if (!core::web::jsonGetString(body.c_str(), body.length(), "armored", secTextBuf_,
                                sizeof(secTextBuf_)) ||
      secTextBuf_[0] == '\0') {
    sendErrJson(422, "VALIDATION_ERROR", "Armored OGSN1:... string is required");
    return;
  }
  uint32_t noteId = 0;
  const auto err = hooks_.secNotes->importArmoredNote(secTextBuf_, &noteId);
  core::secnote::secureZero(secTextBuf_, sizeof(secTextBuf_));
  if (err != core::Error::Ok) {
    sendErrJson(422, "INVALID_BLOB", "Not a valid OGSN1 encrypted note drop");
    return;
  }
  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  j.appendf("{\"ok\":true,\"noteId\":%lu}", static_cast<unsigned long>(noteId));
  sendJson(200, jsonBuf_);
}

// ============================================================================
// Agent Mode API (Grok / ChatGPT / Custom OpenAI-Compat LoRa Auto-Responder)
// ============================================================================

namespace {

const char* agentTriggerLabel(core::agent::TriggerKind t, bool offlineFallback, bool dryRun) {
  if (dryRun) return "TEST";
  if (offlineFallback) return "OFFLINE";
  switch (t) {
    case core::agent::TriggerKind::DirectMessage:
      return "DM";
    case core::agent::TriggerKind::Mention:
      return "@MENTION";
    case core::agent::TriggerKind::PublicRandom:
      return "PUBLIC";
    default:
      return "AUTO";
  }
}

}  // namespace

void WebConsoleServer::handleAgentState() {
  ++reqCount_;
  if (!requireAuth()) return;
  if (hooks_.agent == nullptr) {
    sendErrJson(503, "UNAVAILABLE", "Agent Mode service not ready");
    return;
  }

  hooks_.agent->copySnapshot(agentSnapScratch_);
  hooks_.agent->copyTestStatus(agentTestScratch_);
  hooks_.agent->copyKeyTestStatus(agentKeyTestScratch_);
  hooks_.agent->copySummaryStatus(agentSummaryScratch_);
  hooks_.agent->copyStorageStats(agentStorageScratch_);
  const auto& cfg = hooks_.agent->config();
  const auto& lcfg = hooks_.agent->logSettings();

  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  j.appendf("{\"revision\":%lu,\"runtime\":{",
            static_cast<unsigned long>(hooks_.agent->revision()));
  j.appendf("\"enabled\":%s,\"busy\":%s,\"txActive\":%s,\"hasApiKey\":%s,\"wifiOnline\":%s,"
            "\"totalReplies\":%lu,\"hourlyUsed\":%u,\"hourlyLimit\":%u,\"maskedKey\":",
            agentSnapScratch_.enabled ? "true" : "false",
            agentSnapScratch_.busy ? "true" : "false",
            agentSnapScratch_.txActive ? "true" : "false",
            agentSnapScratch_.hasApiKey ? "true" : "false",
            agentSnapScratch_.wifiOnline ? "true" : "false",
            static_cast<unsigned long>(agentSnapScratch_.totalReplies),
            static_cast<unsigned>(agentSnapScratch_.hourlyUsed),
            static_cast<unsigned>(agentSnapScratch_.hourlyLimit));
  j.appendQuoted(agentSnapScratch_.maskedKey);
  j.append(",\"status\":");
  j.appendQuoted(agentSnapScratch_.statusText);
  j.append(",\"lastError\":");
  j.appendQuoted(agentSnapScratch_.lastError);

  j.append("},\"config\":{");
  j.appendf("\"enabled\":%s,\"provider\":%u,\"providerName\":", cfg.enabled ? "true" : "false",
            static_cast<unsigned>(cfg.provider));
  j.appendQuoted(core::agent::providerName(cfg.provider));
  j.append(",\"endpointUrl\":");
  j.appendQuoted(core::agent::resolveEndpointUrl(cfg));
  j.append(",\"model\":");
  j.appendQuoted(cfg.model);
  j.append(",\"customUrl\":");
  j.appendQuoted(cfg.customUrl);
  j.append(",\"persona\":");
  j.appendQuoted(cfg.persona);
  j.append(",\"offlineAwayMsg\":");
  j.appendQuoted(cfg.offlineAwayMsg);
  j.appendf(",\"replyDms\":%s,\"replyMentions\":%s,\"replyPublicRandom\":%s,"
            "\"publicRandomPct\":%u,\"maxReplyChars\":%u,\"addAutoTag\":%s,"
            "\"offlineFallback\":%s,\"peerCooldownSec\":%u,\"publicCooldownSec\":%u,"
            "\"maxConsecutivePeer\":%u,\"maxRepliesPerHour\":%u",
            cfg.replyDms ? "true" : "false", cfg.replyMentions ? "true" : "false",
            cfg.replyPublicRandom ? "true" : "false", static_cast<unsigned>(cfg.publicRandomPct),
            static_cast<unsigned>(cfg.maxReplyChars), cfg.addAutoTag ? "true" : "false",
            cfg.offlineFallback ? "true" : "false", static_cast<unsigned>(cfg.peerCooldownSec),
            static_cast<unsigned>(cfg.publicCooldownSec),
            static_cast<unsigned>(cfg.maxConsecutivePeer),
            static_cast<unsigned>(cfg.maxRepliesPerHour));

  j.append("},\"test\":{");
  j.appendf("\"running\":%s,\"hasResult\":%s,\"ok\":%s,\"latencyMs\":%lu,\"chunkCount\":%u,"
            "\"prompt\":",
            agentTestScratch_.running ? "true" : "false",
            agentTestScratch_.hasResult ? "true" : "false",
            agentTestScratch_.ok ? "true" : "false",
            static_cast<unsigned long>(agentTestScratch_.latencyMs),
            static_cast<unsigned>(agentTestScratch_.chunkCount));
  j.appendQuoted(agentTestScratch_.prompt);
  j.append(",\"reply\":");
  j.appendQuoted(agentTestScratch_.reply);
  j.append(",\"error\":");
  j.appendQuoted(agentTestScratch_.error);

  j.append("},\"keyTest\":{");
  j.appendf("\"running\":%s,\"hasResult\":%s,\"ok\":%s,\"httpStatus\":%u,\"latencyMs\":%lu,"
            "\"provider\":",
            agentKeyTestScratch_.running ? "true" : "false",
            agentKeyTestScratch_.hasResult ? "true" : "false",
            agentKeyTestScratch_.ok ? "true" : "false",
            static_cast<unsigned>(agentKeyTestScratch_.httpStatus),
            static_cast<unsigned long>(agentKeyTestScratch_.latencyMs));
  j.appendQuoted(agentKeyTestScratch_.providerName);
  j.append(",\"model\":");
  j.appendQuoted(agentKeyTestScratch_.model);
  j.append(",\"message\":");
  j.appendQuoted(agentKeyTestScratch_.message);

  j.append("},\"logConfig\":{");
  j.appendf("\"persistToSd\":%s,\"retentionDays\":%u,\"maxFileKb\":%u,"
            "\"clearOnDisarm\":%s,\"lastCaughtUpId\":%lu",
            lcfg.persistToSd ? "true" : "false", static_cast<unsigned>(lcfg.retentionDays),
            static_cast<unsigned>(lcfg.maxFileKb), lcfg.clearOnDisarm ? "true" : "false",
            static_cast<unsigned long>(lcfg.lastCaughtUpId));

  j.append("},\"storage\":{");
  j.appendf("\"sdMounted\":%s,\"activeBytes\":%lu,\"archiveBytes\":%lu,\"totalEntries\":%u,"
            "\"uncaughtUpCount\":%u,\"latestId\":%lu,\"todayDay\":",
            agentStorageScratch_.sdMounted ? "true" : "false",
            static_cast<unsigned long>(agentStorageScratch_.activeBytes),
            static_cast<unsigned long>(agentStorageScratch_.archiveBytes),
            static_cast<unsigned>(agentStorageScratch_.totalEntries),
            static_cast<unsigned>(agentStorageScratch_.uncaughtUpCount),
            static_cast<unsigned long>(agentStorageScratch_.latestId));
  j.appendQuoted(agentStorageScratch_.todayDay);
  j.append(",\"yesterdayDay\":");
  j.appendQuoted(agentStorageScratch_.yesterdayDay);
  j.append(",\"days\":[");
  for (size_t i = 0; i < agentStorageScratch_.dayCount; ++i) {
    j.appendf("%s{\"day\":", (i > 0) ? "," : "");
    j.appendQuoted(agentStorageScratch_.days[i].day);
    j.appendf(",\"count\":%u}", static_cast<unsigned>(agentStorageScratch_.days[i].count));
  }
  j.append("]},\"summary\":{");
  j.appendf("\"running\":%s,\"hasResult\":%s,\"ok\":%s,\"entryCount\":%u,\"latencyMs\":%lu,"
            "\"scope\":",
            agentSummaryScratch_.running ? "true" : "false",
            agentSummaryScratch_.hasResult ? "true" : "false",
            agentSummaryScratch_.ok ? "true" : "false",
            static_cast<unsigned>(agentSummaryScratch_.entryCount),
            static_cast<unsigned long>(agentSummaryScratch_.latencyMs));
  j.appendQuoted(agentSummaryScratch_.scope);
  j.append(",\"targetDay\":");
  j.appendQuoted(agentSummaryScratch_.targetDay);
  j.append(",\"scopeLabel\":");
  j.appendQuoted(agentSummaryScratch_.scopeLabel);
  j.append(",\"model\":");
  j.appendQuoted(agentSummaryScratch_.model);
  j.append(",\"text\":");
  j.appendQuoted(agentSummaryScratch_.text);
  j.append(",\"error\":");
  j.appendQuoted(agentSummaryScratch_.error);

  j.append("},\"log\":[");
  const size_t cnt = hooks_.agent->logCount();
  for (size_t i = 0; i < cnt; ++i) {
    if (!hooks_.agent->copyLogEntry(i, agentLogScratch_)) continue;
    const auto& e = agentLogScratch_;
    j.appendf("%s{\"id\":%lu,\"epochSec\":%lu,\"unixSec\":%lu,\"latencyMs\":%lu,\"protocol\":%u,"
              "\"trigger\":%u,\"isChannel\":%s,\"offlineFallback\":%s,\"dryRun\":%s,\"chunks\":%u,"
              "\"day\":",
              (i > 0) ? "," : "", static_cast<unsigned long>(e.id),
              static_cast<unsigned long>(e.epochSec), static_cast<unsigned long>(e.unixSec),
              static_cast<unsigned long>(e.latencyMs), static_cast<unsigned>(e.protocol),
              static_cast<unsigned>(e.trigger), e.isChannel ? "true" : "false",
              e.offlineFallback ? "true" : "false", e.dryRun ? "true" : "false",
              static_cast<unsigned>(e.chunksSent));
    j.appendQuoted(e.dayKey);
    j.append(",\"time\":");
    j.appendQuoted(e.timeHm);
    j.append(",\"triggerName\":");
    j.appendQuoted(agentTriggerLabel(e.trigger, e.offlineFallback, e.dryRun));
    j.append(",\"thread\":");
    j.appendQuoted(e.threadLabel);
    j.append(",\"sender\":");
    j.appendQuoted(e.senderName);
    j.append(",\"incoming\":");
    j.appendQuoted(e.incomingText);
    j.append(",\"reply\":");
    j.appendQuoted(e.replyText);
    j.append(",\"model\":");
    j.appendQuoted(e.modelTag);
    j.append("}");
  }
  j.append("]}");
  sendJson(200, jsonBuf_);
}

void WebConsoleServer::handleAgentConfig() {
  ++reqCount_;
  if (!requireAuth()) return;
  if (hooks_.agent == nullptr) {
    sendErrJson(503, "UNAVAILABLE", "Agent Mode service not ready");
    return;
  }

  const String body = server_.arg("plain");
  const char* s = body.c_str();
  const size_t n = body.length();

  agentCfgScratch_ = hooks_.agent->config();
  auto& cfg = agentCfgScratch_;

  bool bv = false;
  int64_t iv = 0;

  if (core::web::jsonGetBool(s, n, "enabled", bv)) cfg.enabled = bv;
  if (core::web::jsonGetInt(s, n, "provider", iv)) {
    if (iv < 0 || iv > 2) {
      sendErrJson(422, "VALIDATION_ERROR", "Provider must be 0 (Grok), 1 (OpenAI), or 2 (Custom)");
      return;
    }
    const auto newProv = static_cast<core::agent::AgentProvider>(iv);
    if (newProv != cfg.provider) {
      cfg.provider = newProv;
      // Switch to provider default model if caller did not explicitly provide model
      char probeModel[core::agent::kMaxModelLen]{};
      if (!core::web::jsonGetString(s, n, "model", probeModel, sizeof(probeModel))) {
        snprintf(cfg.model, sizeof(cfg.model), "%s",
                 core::agent::defaultModelForProvider(cfg.provider));
      }
    }
  }
  if (core::web::jsonGetString(s, n, "model", cfg.model, sizeof(cfg.model))) {
    // sanitized below
  }
  char urlIn[core::agent::kMaxUrlLen]{};
  if (core::web::jsonGetString(s, n, "customUrl", urlIn, sizeof(urlIn))) {
    if (urlIn[0] != '\0' && !core::agent::isSafeEndpointUrl(urlIn)) {
      sendErrJson(422, "INVALID_URL",
                  "Custom URL must use https:// (or http:// on private LAN 192.168./10./172./.local)");
      return;
    }
    snprintf(cfg.customUrl, sizeof(cfg.customUrl), "%s", urlIn);
  }
  if (cfg.provider == core::agent::AgentProvider::Custom && cfg.customUrl[0] != '\0' &&
      !core::agent::isSafeEndpointUrl(cfg.customUrl)) {
    sendErrJson(422, "INVALID_URL", "Custom URL is invalid");
    return;
  }

  core::web::jsonGetString(s, n, "persona", cfg.persona, sizeof(cfg.persona));
  core::web::jsonGetString(s, n, "offlineAwayMsg", cfg.offlineAwayMsg, sizeof(cfg.offlineAwayMsg));

  if (core::web::jsonGetBool(s, n, "replyDms", bv)) cfg.replyDms = bv;
  if (core::web::jsonGetBool(s, n, "replyMentions", bv)) cfg.replyMentions = bv;
  if (core::web::jsonGetBool(s, n, "replyPublicRandom", bv)) cfg.replyPublicRandom = bv;
  if (core::web::jsonGetBool(s, n, "addAutoTag", bv)) cfg.addAutoTag = bv;
  if (core::web::jsonGetBool(s, n, "offlineFallback", bv)) cfg.offlineFallback = bv;

  if (core::web::jsonGetInt(s, n, "publicRandomPct", iv)) {
    if (iv < 0) iv = 0;
    if (iv > 100) iv = 100;
    cfg.publicRandomPct = static_cast<uint8_t>(iv);
  }
  if (core::web::jsonGetInt(s, n, "maxReplyChars", iv)) {
    if (iv < static_cast<int64_t>(core::agent::kMinReplyChars))
      iv = core::agent::kMinReplyChars;
    if (iv > static_cast<int64_t>(core::agent::kMaxReplyChars))
      iv = core::agent::kMaxReplyChars;
    cfg.maxReplyChars = static_cast<uint16_t>(iv);
  }
  if (core::web::jsonGetInt(s, n, "peerCooldownSec", iv)) {
    if (iv < 15) iv = 15;
    if (iv > 600) iv = 600;
    cfg.peerCooldownSec = static_cast<uint16_t>(iv);
  }
  if (core::web::jsonGetInt(s, n, "publicCooldownSec", iv)) {
    if (iv < 30) iv = 30;
    if (iv > 1800) iv = 1800;
    cfg.publicCooldownSec = static_cast<uint16_t>(iv);
  }
  if (core::web::jsonGetInt(s, n, "maxConsecutivePeer", iv)) {
    if (iv < 1) iv = 1;
    if (iv > 20) iv = 20;
    cfg.maxConsecutivePeer = static_cast<uint8_t>(iv);
  }
  if (core::web::jsonGetInt(s, n, "maxRepliesPerHour", iv)) {
    if (iv < 1) iv = 1;
    if (iv > 120) iv = 120;
    cfg.maxRepliesPerHour = static_cast<uint8_t>(iv);
  }

  // Handle API key updates strictly in zeroed PSRAM scratch (never echoed or logged!)
  bool clearKey = false;
  core::web::jsonGetBool(s, n, "clearApiKey", clearKey);
  if (clearKey) {
    hooks_.agent->clearApiKey();
  } else {
    core::secnote::secureZero(secTextBuf_, sizeof(secTextBuf_));
    if (core::web::jsonGetString(s, n, "apiKey", secTextBuf_, core::agent::kMaxApiKeyLen + 2U) &&
        secTextBuf_[0] != '\0') {
      const auto kErr = hooks_.agent->setApiKey(secTextBuf_);
      core::secnote::secureZero(secTextBuf_, sizeof(secTextBuf_));
      if (kErr != core::Error::Ok) {
        sendErrJson(422, "INVALID_API_KEY", "API key length invalid");
        return;
      }
    }
    core::secnote::secureZero(secTextBuf_, sizeof(secTextBuf_));
  }

  hooks_.agent->applyConfig(cfg, true);

  // Optional persistent log & retention configuration updates
  auto logCfg = hooks_.agent->logSettings();
  bool logCfgChanged = false;
  if (core::web::jsonGetBool(s, n, "persistToSd", bv)) {
    logCfg.persistToSd = bv;
    logCfgChanged = true;
  }
  if (core::web::jsonGetInt(s, n, "retentionDays", iv)) {
    if (iv < 0) iv = 0;
    if (iv > 365) iv = 365;
    logCfg.retentionDays = static_cast<uint16_t>(iv);
    logCfgChanged = true;
  }
  if (core::web::jsonGetInt(s, n, "maxFileKb", iv)) {
    if (iv < 100) iv = 100;
    if (iv > 2048) iv = 2048;
    logCfg.maxFileKb = static_cast<uint16_t>(iv);
    logCfgChanged = true;
  }
  if (core::web::jsonGetBool(s, n, "clearOnDisarm", bv)) {
    logCfg.clearOnDisarm = bv;
    logCfgChanged = true;
  }
  if (logCfgChanged) {
    hooks_.agent->applyLogSettings(logCfg, true);
  }

  if (hooks_.onAgentStateUpdated != nullptr) {
    hooks_.onAgentStateUpdated(hooks_.ctx);
  }

  hooks_.agent->copySnapshot(agentSnapScratch_);
  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  j.appendf("{\"ok\":true,\"revision\":%lu,\"enabled\":%s,\"hasApiKey\":%s,\"maskedKey\":",
            static_cast<unsigned long>(hooks_.agent->revision()),
            agentSnapScratch_.enabled ? "true" : "false",
            agentSnapScratch_.hasApiKey ? "true" : "false");
  j.appendQuoted(agentSnapScratch_.maskedKey);
  j.append("}");
  sendJson(200, jsonBuf_);
}

void WebConsoleServer::handleAgentTest() {
  ++reqCount_;
  if (!requireAuth()) return;
  if (hooks_.agent == nullptr) {
    sendErrJson(503, "UNAVAILABLE", "Agent Mode service not ready");
    return;
  }

  const String body = server_.arg("plain");
  char prompt[180]{};
  if (!core::web::jsonGetString(body.c_str(), body.length(), "prompt", prompt, sizeof(prompt)) ||
      prompt[0] == '\0') {
    sendErrJson(422, "VALIDATION_ERROR", "Test prompt cannot be empty");
    return;
  }

  const auto err = hooks_.agent->startTestPrompt(prompt);
  if (err != core::Error::Ok) {
    hooks_.agent->copySnapshot(agentSnapScratch_);
    const char* msg = agentSnapScratch_.lastError[0] ? agentSnapScratch_.lastError
                                                     : "Could not start Agent dry-run test";
    if (err == core::Error::BusBusy) {
      sendErrJson(409, "AGENT_BUSY", "Agent is already handling a request");
    } else if (err == core::Error::Blocked) {
      sendErrJson(409, "WIFI_OFFLINE", msg);
    } else if (err == core::Error::OutOfMemory) {
      sendErrJson(503, "LOW_RAM", msg);
    } else {
      sendErrJson(422, "TEST_FAILED", msg);
    }
    return;
  }

  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  j.appendf("{\"ok\":true,\"revision\":%lu}",
            static_cast<unsigned long>(hooks_.agent->revision()));
  sendJson(200, jsonBuf_);
}

void WebConsoleServer::handleAgentTestKey() {
  ++reqCount_;
  if (!requireAuth()) return;
  if (hooks_.agent == nullptr) {
    sendErrJson(503, "UNAVAILABLE", "Agent Mode service not ready");
    return;
  }

  const String body = server_.arg("plain");
  const char* s = body.c_str();
  const size_t n = body.length();

  const auto& cfg = hooks_.agent->config();
  auto prov = cfg.provider;
  int64_t iv = 0;
  if (core::web::jsonGetInt(s, n, "provider", iv)) {
    if (iv < 0 || iv > 2) {
      sendErrJson(422, "VALIDATION_ERROR", "Provider must be 0 (Grok), 1 (OpenAI), or 2 (Custom)");
      return;
    }
    prov = static_cast<core::agent::AgentProvider>(iv);
  }

  char modelIn[core::agent::kMaxModelLen]{};
  if (!core::web::jsonGetString(s, n, "model", modelIn, sizeof(modelIn)) || modelIn[0] == '\0') {
    snprintf(modelIn, sizeof(modelIn), "%s",
             (prov == cfg.provider && cfg.model[0]) ? cfg.model
                                                    : core::agent::defaultModelForProvider(prov));
  }

  char urlIn[core::agent::kMaxUrlLen]{};
  if (!core::web::jsonGetString(s, n, "customUrl", urlIn, sizeof(urlIn))) {
    snprintf(urlIn, sizeof(urlIn), "%s", cfg.customUrl);
  }
  if (prov == core::agent::AgentProvider::Custom && !core::agent::isSafeEndpointUrl(urlIn)) {
    sendErrJson(422, "INVALID_URL",
                "Custom URL must use https:// (or http:// on private LAN 192.168./10./172./.local)");
    return;
  }

  // Optional unsaved key override read into PSRAM scratch and zeroed immediately
  core::secnote::secureZero(secTextBuf_, sizeof(secTextBuf_));
  const bool hasInKey =
      core::web::jsonGetString(s, n, "apiKey", secTextBuf_, core::agent::kMaxApiKeyLen + 2U) &&
      secTextBuf_[0] != '\0';

  const auto err =
      hooks_.agent->startKeyTest(prov, modelIn, urlIn, hasInKey ? secTextBuf_ : nullptr);
  core::secnote::secureZero(secTextBuf_, sizeof(secTextBuf_));

  if (err != core::Error::Ok) {
    hooks_.agent->copySnapshot(agentSnapScratch_);
    const char* msg = agentSnapScratch_.lastError[0] ? agentSnapScratch_.lastError
                                                     : "Could not start API key check";
    if (err == core::Error::BusBusy) {
      sendErrJson(409, "AGENT_BUSY", "Agent is already handling a request");
    } else if (err == core::Error::Blocked) {
      sendErrJson(409, "WIFI_OFFLINE", msg);
    } else if (err == core::Error::OutOfMemory) {
      sendErrJson(503, "LOW_RAM", msg);
    } else {
      sendErrJson(422, "KEY_TEST_FAILED", msg);
    }
    return;
  }

  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  j.appendf("{\"ok\":true,\"revision\":%lu}",
            static_cast<unsigned long>(hooks_.agent->revision()));
  sendJson(200, jsonBuf_);
}

void WebConsoleServer::handleAgentSummarize() {
  ++reqCount_;
  if (!requireAuth()) return;
  if (hooks_.agent == nullptr) {
    sendErrJson(503, "UNAVAILABLE", "Agent Mode service not ready");
    return;
  }

  const String body = server_.arg("plain");
  char scope[16] = "catchup";
  char day[16]{};
  core::web::jsonGetString(body.c_str(), body.length(), "scope", scope, sizeof(scope));
  core::web::jsonGetString(body.c_str(), body.length(), "day", day, sizeof(day));

  const auto err = hooks_.agent->startSummary(scope, day[0] ? day : nullptr);
  if (err != core::Error::Ok) {
    hooks_.agent->copySnapshot(agentSnapScratch_);
    const char* msg = agentSnapScratch_.lastError[0] ? agentSnapScratch_.lastError
                                                     : "Could not start conversation summary";
    if (err == core::Error::BusBusy) {
      sendErrJson(409, "AGENT_BUSY", "Agent is already handling a request");
    } else if (err == core::Error::Blocked) {
      sendErrJson(409, "WIFI_OFFLINE", msg);
    } else if (err == core::Error::NotFound) {
      sendErrJson(404, "NO_LOGS", msg);
    } else if (err == core::Error::OutOfMemory) {
      sendErrJson(503, "LOW_RAM", msg);
    } else {
      sendErrJson(422, "SUMMARY_FAILED", msg);
    }
    return;
  }

  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  j.appendf("{\"ok\":true,\"revision\":%lu}",
            static_cast<unsigned long>(hooks_.agent->revision()));
  sendJson(200, jsonBuf_);
}

void WebConsoleServer::handleAgentLogAction() {
  ++reqCount_;
  if (!requireAuth()) return;
  if (hooks_.agent == nullptr) {
    sendErrJson(503, "UNAVAILABLE", "Agent Mode service not ready");
    return;
  }

  const String body = server_.arg("plain");
  char act[24]{};
  char day[16]{};
  if (!core::web::jsonGetString(body.c_str(), body.length(), "action", act, sizeof(act))) {
    sendErrJson(422, "VALIDATION_ERROR", "Missing action");
    return;
  }
  core::web::jsonGetString(body.c_str(), body.length(), "day", day, sizeof(day));

  uint32_t removed = 0;
  if (std::strcmp(act, "markCaughtUp") == 0) {
    hooks_.agent->markCaughtUp();
  } else if (std::strcmp(act, "prune") == 0) {
    removed = hooks_.agent->pruneOldEntries();
  } else if (std::strcmp(act, "clearDay") == 0) {
    if (!core::agent::isValidDayKey(day)) {
      sendErrJson(422, "VALIDATION_ERROR", "Valid YYYY-MM-DD day required");
      return;
    }
    hooks_.agent->clearLog(day);
  } else if (std::strcmp(act, "clearAll") == 0) {
    hooks_.agent->clearLog(nullptr);
  } else {
    sendErrJson(422, "VALIDATION_ERROR", "Unknown log action");
    return;
  }

  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  j.appendf("{\"ok\":true,\"removed\":%lu,\"revision\":%lu}",
            static_cast<unsigned long>(removed),
            static_cast<unsigned long>(hooks_.agent->revision()));
  sendJson(200, jsonBuf_);
}

void WebConsoleServer::handleAgentLogDownload() {
  ++reqCount_;
  if (!requireAuth()) return;
  if (hooks_.agent == nullptr) {
    sendErrJson(503, "UNAVAILABLE", "Agent Mode service not ready");
    return;
  }

  server_.sendHeader("Content-Disposition", "attachment; filename=\"offgrid-agent-log.jsonl\"");
  server_.sendHeader("Cache-Control", "no-store");

  if (bsp_ != nullptr && bsp_->storage().sdMounted()) {
    bsp::SpiGuard guard(bsp_->spi(), 400);
    if (guard.acquired() && SD.exists(AgentService::kSdLogPath)) {
      File f = SD.open(AgentService::kSdLogPath, FILE_READ);
      if (f && !f.isDirectory()) {
        server_.streamFile(f, "application/x-ndjson");
        f.close();
        return;
      }
      if (f) f.close();
    }
  }

  const size_t n = hooks_.agent->exportRamLogJsonl(jsonBuf_, sizeof(jsonBuf_));
  server_.send_P(200, "application/x-ndjson", jsonBuf_, n);
}

void WebConsoleServer::handleAgentClearLog() {
  ++reqCount_;
  if (!requireAuth()) return;
  if (hooks_.agent == nullptr) {
    sendErrJson(503, "UNAVAILABLE", "Agent Mode service not ready");
    return;
  }
  const String body = server_.arg("plain");
  char day[16]{};
  core::web::jsonGetString(body.c_str(), body.length(), "day", day, sizeof(day));
  hooks_.agent->clearLog(core::agent::isValidDayKey(day) ? day : nullptr);
  JsonWriter j{jsonBuf_, sizeof(jsonBuf_), 0};
  j.appendf("{\"ok\":true,\"revision\":%lu}",
            static_cast<unsigned long>(hooks_.agent->revision()));
  sendJson(200, jsonBuf_);
}

}  // namespace lily::conn
