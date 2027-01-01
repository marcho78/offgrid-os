#pragma once

#include <WebServer.h>
#include <cstddef>
#include <cstdint>
#include <esp_ota_ops.h>
#if !defined(LILYOS_HEADLESS)
#include "lily/audio/audio_service.hpp"
#include "lily/ui/lvgl_bridge.hpp"
#else
namespace lily::audio {
class AudioService;
}
namespace lily::ui {
class LvglBridge;
}
#endif
#if defined(LILYOS_HAS_GPS)
#include "lily/gps/gps_service.hpp"
#else
namespace lily::gps {
class GpsService;
}
#endif
#include "lily/bsp/bsp.hpp"
#include "lily/conn/agent_service.hpp"
#include "lily/conn/ble_service.hpp"
#include "lily/conn/companion_bridge.hpp"
#include "lily/conn/mqtt_service.hpp"
#include "lily/conn/wifi_service.hpp"
#include "lily/core/crypto_primitives.hpp"
#include "lily/core/result.hpp"
#include "lily/core/theme_model.hpp"
#include "lily/core/web_console_types.hpp"
#include "lily/mesh/mesh_service.hpp"
#include "lily/mesh/secure_note_service.hpp"
#include "lily/radio/radio_service.hpp"

namespace lily::conn {

struct WebConsoleHooks {
  void (*onRadioProfileSwitched)(uint8_t profileIdx, void* ctx) = nullptr;
  void (*onRadioConfigUpdated)(void* ctx) = nullptr;
  void (*onDeviceSettingsUpdated)(void* ctx) = nullptr;
  void (*onThemeUpdated)(void* ctx) = nullptr;
  void (*onReplayBoot)(void* ctx) = nullptr;
  void (*onGoHome)(void* ctx) = nullptr;
  void (*onWifiBeforeEnable)(void* ctx) = nullptr;
  void (*onBleBeforeEnable)(void* ctx) = nullptr;
  // Phase 3: Lua App Studio hooks (decoupled from lua_apps library)
  size_t (*onLuaListJson)(char* out, size_t outCap, void* ctx) = nullptr;
  bool (*onLuaLaunch)(const char* slug, void* ctx) = nullptr;
  void (*onLuaStop)(void* ctx) = nullptr;
  bool (*onLuaUninstall)(const char* slug, void* ctx) = nullptr;
  size_t (*onLuaInstallStarters)(bool overwrite, void* ctx) = nullptr;
  void (*onLuaRescan)(void* ctx) = nullptr;
  ui::LvglBridge* lvgl = nullptr;
  mesh::SecureNoteService* secNotes = nullptr;
  AgentService* agent = nullptr;
  MqttService* mqtt = nullptr;
  void (*onAgentStateUpdated)(void* ctx) = nullptr;
  void* ctx = nullptr;
};

// Embedded Apple/Google-style Web Console HTTP + mDNS server (port 80).
// Allocated in PSRAM via placement new so internal DRAM footprint is near zero.
class WebConsoleServer {
 public:
  core::Error init(bsp::Bsp& bsp,
                   radio::RadioService& radio,
                   mesh::MeshService& mesh,
                   gps::GpsService* gps,
                   audio::AudioService* audio,
                   WifiService& wifi,
                   BleService& ble,
                   CompanionBridge& companion,
                   const WebConsoleHooks& hooks);
#if !defined(LILYOS_HEADLESS)
  core::Error init(bsp::Bsp& bsp,
                   radio::RadioService& radio,
                   mesh::MeshService& mesh,
                   gps::GpsService& gps,
                   audio::AudioService& audio,
                   WifiService& wifi,
                   BleService& ble,
                   CompanionBridge& companion,
                   const WebConsoleHooks& hooks) {
    return init(bsp, radio, mesh, &gps, &audio, wifi, ble, companion, hooks);
  }
#endif

  void tick(uint32_t nowMs);

  const core::web::WebConsoleConfig& config() const { return config_; }
  core::Error applyConfig(const core::web::WebConsoleConfig& cfg, bool saveToNvs = true);
  core::Error setEnabled(bool enabled);
  core::Error setPinEnabled(bool enabled);
  core::Error setMirrorEnabled(bool enabled);
  bool isMirrorActive() const { return mirrorSessionActive_; }

  bool isRunning() const { return running_; }
  bool isMdnsActive() const { return mdnsActive_; }
  bool isOtaActive() const { return otaBegun_; }
  bool hasRecentClient(uint32_t nowMs, uint32_t windowMs = 120000U) const {
    return lastClientActivityMs_ != 0U && (nowMs - lastClientActivityMs_) < windowMs;
  }
  void formatUrl(char* out, size_t outCap) const;
  void formatMdnsUrl(char* out, size_t outCap) const;
  void syncThemeFromNvs();
  uint32_t requestCount() const { return reqCount_; }
  uint32_t revision() const { return revision_; }

 private:
  void loadConfigFromNvs();
  void saveConfigToNvs() const;
  void loadThemeFromNvs();
  void saveThemeToNvs() const;
  void rotateSessionToken();
  void startServer();
  void stopServer();
  void startMdns();
  void announceMdns();
  void registerRoutes();

  bool isAuthenticated();
  bool requireAuth();
  void noteClientActivity();
  void sendJson(int code, const char* body);
  void sendOkJson();
  void sendErrJson(int code, const char* errCode, const char* msg);

  // Route handlers
  void handleRoot();
  void handleManifest();
  void handleIcon();
  void handleChatApp();
  void handleChatManifest();
  void handleChatIcon();
  void handleAuthStatus();
  void handleAuthLogin();
  void handleAuthLogout();
  void handleStatus();
  void handleRadioMeta();
  void handleRadioPackets();
  void handleRadioSwitch();
  void handleRadioConfig();
  void handleRadioPing();
  void handleDeviceSettings();
  void handleAudioSettings();
  void handleGpsSettings();
  void handleThemeConfig();
  void handleThemeWallpaperGet();
  void handleThemeWallpaperUploadData();
  void handleThemeWallpaperUploadDone();
  void handleThemeWallpapersList();
  void handleWifiScan();
  void handleWifiAction();
  void handleBleAction();
  void handleMqttAction();
  void handleRnsHubAction();
  void handleWebConfig();
  void handleSystemAction();
  void handleMirrorFrame();
  void handleMirrorInput();
  void handleMeshState();
  void handleMeshSend();
  void handleMeshRead();
  void handleMeshPin();
  void handleMeshChannels();
  void handleMeshMtUrl();
  void handleMeshTrace();
  void handleMeshRepeater();
  void handleMapMeta();
  void handleMapTile();
  void handleMapBroadcast();
  void scanMapStyles(bool force);
  void handleLuaApps();
  void handleLuaFile();
  void handleLuaSave();
  void handleLuaAction();
  void handleFsList();
  void handleFsDownload();
  void handleFsWrite();
  void handleFsUploadDone();
  void handleFsUploadData();
  void handleFsAction();
  void handleBackupExport();
  void handleBackupRestore();
  void handleOtaStatus();
  void handleOtaUploadData();
  void handleOtaUploadDone();
  void handleOtaFromSd();
  void handleOtaRollback();
  void handleOtaConfirm();
  void handleSecNoteList();
  void handleSecNoteSend();
  void handleSecNoteOpen();
  void handleSecNoteBurn();
  void handleSecNoteImport();
  void handleAgentState();
  void handleAgentConfig();
  void handleAgentTest();
  void handleAgentTestKey();
  void handleAgentSummarize();
  void handleAgentLogAction();
  void handleAgentLogDownload();
  void handleAgentClearLog();
  void releaseMirrorResources();
  bool flushOtaStageBuf();
  void releaseOtaStageBuf();

  struct MapStyleEntry {
    char id[24]{};
    char label[24]{};
    char basePath[40]{};
    char fallbackPath[40]{};
    uint8_t minZ = 0;
    uint8_t maxZ = 0;
    bool hasCenter = false;
    double centerLat = 34.0522;
    double centerLon = -118.2437;
  };

  bsp::Bsp* bsp_ = nullptr;
  radio::RadioService* radio_ = nullptr;
  mesh::MeshService* mesh_ = nullptr;
  gps::GpsService* gps_ = nullptr;
  audio::AudioService* audio_ = nullptr;
  WifiService* wifi_ = nullptr;
  BleService* ble_ = nullptr;
  CompanionBridge* companion_ = nullptr;
  WebConsoleHooks hooks_{};

  core::web::WebConsoleConfig config_{};
  core::ThemeConfig themeCfg_ = core::defaultThemeConfig();
  uint32_t themeRev_ = 1;
  WebServer server_{80};
  bool initialized_ = false;
  bool running_ = false;
  bool mdnsActive_ = false;
  bool routesRegistered_ = false;
  bool pendingReboot_ = false;
  uint32_t rebootAtMs_ = 0;

  char sessionToken_[core::web::kSessionTokenLen + 1]{};
  uint32_t reqCount_ = 0;
  uint32_t revision_ = 1;
  uint32_t lastClientActivityMs_ = 0;
  uint32_t lastMdnsAnnounceMs_ = 0;
  bsp::StorageStats cachedStorage_{};
  uint32_t lastStorageStatMs_ = 0;

  // Cached SD map tile style discovery (rescanned lazily every 30s or on demand)
#if defined(LILYOS_COMPACT_RAM)
  static constexpr size_t kMaxMapStyles = 2;
  static constexpr size_t kOtaSdBufCap = 64;
  static constexpr size_t kSecTextBufCap = 2048;
  static constexpr size_t kJsonBufCap = 16384;
#else
  static constexpr size_t kMaxMapStyles = 8;
  static constexpr size_t kOtaSdBufCap = 4096;
  static constexpr size_t kSecTextBufCap = 3200;
  static constexpr size_t kJsonBufCap = 49152;
#endif
  MapStyleEntry mapStyles_[kMaxMapStyles]{};
  size_t mapStyleCount_ = 0;
  uint32_t lastMapScanMs_ = 0;

  // Lazy PSRAM buffer for RLE screen mirror frames (freed automatically when idle or disabled)
  uint8_t* mirrorEncBuf_ = nullptr;
  bool mirrorSessionActive_ = false;
  uint32_t lastMirrorActivityMs_ = 0;

  // Streaming upload state for /api/v1/fs/upload
  bool uploadUseSd_ = true;
  bool uploadOk_ = false;
  char uploadPath_[160]{};
  char uploadErr_[64]{};
  size_t uploadBytes_ = 0;

  // Streaming upload state for /api/v1/theme/wallpaper
  bool wpUploadOk_ = false;
  bool wpUploadToSd_ = false;
  bool wpUploadIsTdeck_ = false;
  char wpUploadPath_[64]{};
  char wpUploadSlug_[32]{};
  char wpUploadErr_[64]{};
  size_t wpUploadBytes_ = 0;

  // Streaming OTA firmware update state (lives in PSRAM with WebConsoleServer)
  bool otaOk_ = false;
  bool otaBegun_ = false;
  bool otaFinished_ = false;
  esp_ota_handle_t otaHandle_ = 0;
  const esp_partition_t* otaTarget_ = nullptr;
  size_t otaBytes_ = 0;
  uint8_t otaHdrBuf_[core::web::kOtaHeaderProbeBytes]{};
  size_t otaHdrLen_ = 0;
  core::crypto::Sha256 otaSha_{};
  char otaShaHex_[65]{};
  char otaExpectedSha_[65]{};
  char otaErr_[96]{};
  uint8_t otaSdBuf_[kOtaSdBufCap]{};
  uint8_t* otaStageBuf_ = nullptr;
  size_t otaStageCap_ = 0;
  size_t otaStageLen_ = 0;

  // Large JSON serialization, secure note & Agent Mode scratch buffers
  char secTextBuf_[kSecTextBufCap]{};
  char jsonBuf_[kJsonBufCap]{};
  core::agent::AgentConfig agentCfgScratch_{};
  AgentRuntimeSnapshot agentSnapScratch_{};
  AgentTestStatus agentTestScratch_{};
  AgentKeyTestStatus agentKeyTestScratch_{};
  AgentSummaryStatus agentSummaryScratch_{};
  AgentLogStorageStats agentStorageScratch_{};
  AgentLogEntry agentLogScratch_{};
};

}  // namespace lily::conn
