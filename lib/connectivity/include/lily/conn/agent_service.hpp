#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include "lily/bsp/bsp.hpp"
#include "lily/conn/wifi_service.hpp"
#include "lily/core/agent_types.hpp"
#include "lily/core/mesh_types.hpp"
#include "lily/core/result.hpp"
#include "lily/mesh/mesh_service.hpp"
#include "lily/radio/radio_service.hpp"

namespace lily::conn {

struct AgentLogEntry {
  uint32_t id = 0;
  uint32_t epochSec = 0;
  uint32_t unixSec = 0;
  uint32_t latencyMs = 0;
  core::MeshProtocol protocol = core::MeshProtocol::MeshCore;
  core::agent::TriggerKind trigger = core::agent::TriggerKind::DirectMessage;
  bool isChannel = false;
  bool offlineFallback = false;
  bool dryRun = false;
  uint8_t chunksSent = 0;
  char dayKey[11]{};
  char timeHm[6]{};
  char threadLabel[28]{};
  char senderName[28]{};
  char incomingText[180]{};
  char replyText[core::agent::kMaxReplyChars + 1]{};
  char modelTag[44]{};
};

struct AgentDayCount {
  char day[11]{};
  uint16_t count = 0;
};

struct AgentLogStorageStats {
  bool sdMounted = false;
  uint32_t activeBytes = 0;
  uint32_t archiveBytes = 0;
  uint16_t totalEntries = 0;
  uint16_t uncaughtUpCount = 0;
  uint32_t latestId = 0;
  char todayDay[11]{};
  char yesterdayDay[11]{};
  AgentDayCount days[14]{};
  size_t dayCount = 0;
};

struct AgentSummaryStatus {
  bool running = false;
  bool hasResult = false;
  bool ok = false;
  uint16_t entryCount = 0;
  uint32_t latencyMs = 0;
  char scope[16]{};
  char targetDay[11]{};
  char scopeLabel[44]{};
  char model[core::agent::kMaxModelLen]{};
  char text[2048]{};
  char error[140]{};
};

struct AgentTestStatus {
  bool running = false;
  bool hasResult = false;
  bool ok = false;
  uint32_t latencyMs = 0;
  uint8_t chunkCount = 0;
  char prompt[180]{};
  char reply[core::agent::kMaxReplyChars + 1]{};
  char error[128]{};
};

struct AgentKeyTestStatus {
  bool running = false;
  bool hasResult = false;
  bool ok = false;
  uint16_t httpStatus = 0;
  uint32_t latencyMs = 0;
  char providerName[28]{};
  char model[core::agent::kMaxModelLen]{};
  char message[140]{};
};

struct AgentRuntimeSnapshot {
  bool enabled = false;
  bool busy = false;
  bool txActive = false;
  bool hasApiKey = false;
  bool wifiOnline = false;
  char maskedKey[24]{};
  char statusText[96]{};
  char lastError[128]{};
  uint32_t totalReplies = 0;
  uint16_t hourlyUsed = 0;
  uint16_t hourlyLimit = 20;
};

using AgentReplyCallback = void (*)(const AgentLogEntry& entry, void* ctx);
using AgentTzProvider = int16_t (*)(void* ctx);

// PSRAM-allocated Agent Mode service with Core 0 HTTPS TLS worker, persistent MicroSD JSONL
// conversation log, Catch-Up AI summarizer, and paced Core 1 LoRa TX.
class AgentService {
 public:
#if defined(LILYOS_COMPACT_RAM)
  static constexpr size_t kLogCap = 8;
  static constexpr size_t kPeerGuardCap = 8;
  static constexpr size_t kReqBufCap = 3072;
  static constexpr size_t kRespBufCap = 4096;
  static constexpr size_t kSummaryTranscriptCap = 2048;
  static constexpr size_t kWorkerSummaryCap = 1024;
#else
  static constexpr size_t kLogCap = 64;
  static constexpr size_t kPeerGuardCap = 16;
  static constexpr size_t kReqBufCap = 12288;
  static constexpr size_t kRespBufCap = 12288;
  static constexpr size_t kSummaryTranscriptCap = 8192;
  static constexpr size_t kWorkerSummaryCap = 2048;
#endif
  static constexpr const char* kSdLogPath = "/logs/agent_history.jsonl";
  static constexpr const char* kSdArchivePath = "/logs/agent_history.prev.jsonl";

  void setTimezoneProvider(AgentTzProvider fn, void* ctx) {
    tzFn_ = fn;
    tzCtx_ = ctx;
  }

  core::Error init(bsp::Bsp& bsp,
                   radio::RadioService& radio,
                   mesh::MeshService& mesh,
                   WifiService& wifi);
  void tick(uint32_t nowMs);

  // Called from main.cpp onMeshIncoming() for every received LoRa message
  void onIncomingMessage(const core::MeshMessage& msg);

  // Called when the user interacts manually (resets consecutive anti-loop counters)
  void notifyUserActivity();

  const core::agent::AgentConfig& config() const { return config_; }
  core::Error applyConfig(const core::agent::AgentConfig& cfg, bool saveToNvs = true);
  core::Error setEnabled(bool enabled);
  core::Error setApiKey(const char* rawKey);
  core::Error clearApiKey();
  bool hasApiKey() const { return apiKey_[0] != '\0'; }
  bool isBusy() const { return workerBusy_.load(); }

  // Safe dry-run test against configured Grok / ChatGPT endpoint (zero LoRa TX)
  core::Error startTestPrompt(const char* promptText);
  void copyTestStatus(AgentTestStatus& out) const;
  AgentTestStatus testStatus() const;

  // Lightweight API key & model verification ping (optional unsaved key override; zero LoRa TX)
  core::Error startKeyTest(core::agent::AgentProvider provider,
                           const char* model,
                           const char* customUrl,
                           const char* overrideApiKey = nullptr);
  void copyKeyTestStatus(AgentKeyTestStatus& out) const;

  void copySnapshot(AgentRuntimeSnapshot& out) const;
  AgentRuntimeSnapshot snapshot() const;
  size_t logCount() const;
  bool copyLogEntry(size_t newestIdx, AgentLogEntry& out) const;
  void clearLog(const char* onlyDay = nullptr);

  // Persistent MicroSD log settings, retention, stats & Catch-Up AI summary
  const core::agent::AgentLogSettings& logSettings() const { return logSettings_; }
  core::Error applyLogSettings(const core::agent::AgentLogSettings& cfg, bool saveToNvs = true);
  void markCaughtUp();
  uint32_t pruneOldEntries();
  void copyStorageStats(AgentLogStorageStats& out);
  size_t exportRamLogJsonl(char* out, size_t outCap) const;

  core::Error startSummary(const char* scope, const char* targetDay = nullptr);
  void copySummaryStatus(AgentSummaryStatus& out) const;

  void setReplyCallback(AgentReplyCallback cb, void* ctx) {
    replyCb_ = cb;
    replyCtx_ = ctx;
  }

  uint32_t revision() const { return revision_.load(); }

 private:
  struct PeerGuard {
    bool used = false;
    uint32_t keyHash = 0;
    uint32_t lastReplyMs = 0;
    uint8_t consecutive = 0;
  };

  struct PendingJob {
    bool dryRun = false;
    bool keyTest = false;
    bool summarize = false;
    uint16_t summaryEntryCount = 0;
    char summaryScope[16]{};
    char summaryTargetDay[11]{};
    char summaryScopeLabel[44]{};
    core::agent::AgentProvider testProvider = core::agent::AgentProvider::Grok;
    char testModel[core::agent::kMaxModelLen]{};
    char testCustomUrl[core::agent::kMaxUrlLen]{};
    bool hasOverrideKey = false;
    char overrideKey[core::agent::kMaxApiKeyLen + 1]{};
    core::MeshProtocol protocol = core::MeshProtocol::MeshCore;
    bool isChannel = false;
    uint8_t channelId = 0;
    uint32_t peerNodeId = 0;
    core::agent::TriggerKind trigger = core::agent::TriggerKind::DirectMessage;
    uint32_t peerGuardKey = 0;
    char threadLabel[28]{};
    char senderName[28]{};
    char incomingText[180]{};
    core::agent::ContextTurn history[6]{};
    size_t historyCount = 0;
  };

  struct WorkerOutput {
    bool ready = false;
    bool ok = false;
    bool dryRun = false;
    bool keyTest = false;
    bool summarize = false;
    uint16_t summaryEntryCount = 0;
    uint16_t httpStatus = 0;
    uint32_t latencyMs = 0;
    char providerName[28]{};
    char summaryScope[16]{};
    char summaryTargetDay[11]{};
    char summaryScopeLabel[44]{};
    core::MeshProtocol protocol = core::MeshProtocol::MeshCore;
    bool isChannel = false;
    uint8_t channelId = 0;
    uint32_t peerNodeId = 0;
    core::agent::TriggerKind trigger = core::agent::TriggerKind::DirectMessage;
    uint32_t peerGuardKey = 0;
    char threadLabel[28]{};
    char senderName[28]{};
    char incomingText[180]{};
    char replyText[core::agent::kMaxReplyChars + 1]{};
    char errorText[128]{};
    char modelTag[44]{};
  };

  struct OutboundQueue {
    bool active = false;
    bool isChannel = false;
    uint8_t channelId = 0;
    uint32_t peerNodeId = 0;
    core::agent::ReplySplit split{};
    uint8_t nextIdx = 0;
    uint32_t nextSendMs = 0;
  };

  static void workerEntry(void* arg);
  void runHttpsWorker();
  void loadFromNvs();
  void saveConfigToNvs() const;
  void saveLogSettingsToNvs() const;
  void loadLogFromSd();
  void appendEntryToSd(const AgentLogEntry& entry);
  uint32_t rewriteSdLogFiltered(uint32_t minUnixSec, const char* excludeDay);
  void refreshStorageStats();
  void stampEntryTime(AgentLogEntry& entry) const;
  int16_t tzOffsetMinutes() const;
  uint32_t currentWallUnixSec() const;
  size_t formatLogLine(const AgentLogEntry& entry, char* out, size_t outCap) const;
  bool parseLogLine(const char* line, size_t len, AgentLogEntry& out) const;
  uint16_t buildTranscriptForScope(const char* scope,
                                   const char* targetDay,
                                   char* outBuf,
                                   size_t outCap) const;
  void setStatus(const char* msg);
  void setLastError(const char* msg);
  uint16_t countHourlyReplies(uint32_t nowMs) const;
  void recordHourlyReply(uint32_t nowMs);
  bool checkAndReserveGuard(uint32_t peerKey, bool isPublic, uint32_t nowMs);
  void commitGuardReply(uint32_t peerKey, bool isPublic, uint32_t nowMs);
  void appendLog(const AgentLogEntry& entry);
  void gatherThreadHistory(const core::MeshMessage& triggerMsg,
                           core::agent::ContextTurn out[6],
                           size_t& outCount) const;
  uint32_t currentEpochSec() const;

  bsp::Bsp* bsp_ = nullptr;
  radio::RadioService* radio_ = nullptr;
  mesh::MeshService* mesh_ = nullptr;
  WifiService* wifi_ = nullptr;
  SemaphoreHandle_t lock_ = nullptr;
  TaskHandle_t taskHandle_ = nullptr;
  bool initialized_ = false;

  core::agent::AgentConfig config_{};
  core::agent::AgentLogSettings logSettings_{};
  char apiKey_[core::agent::kMaxApiKeyLen + 1]{};

  std::atomic<bool> workerBusy_{false};
  std::atomic<uint32_t> revision_{1};

  char statusText_[96] = "Standby";
  char lastError_[128]{};
  uint32_t totalReplies_ = 0;
  uint32_t nextLogId_ = 1;
  uint32_t lastPublicReplyMs_ = 0;

  PeerGuard peerGuards_[kPeerGuardCap]{};
  uint32_t hourlyStamps_[120]{};
  size_t hourlyHead_ = 0;
  size_t hourlyCount_ = 0;

  AgentLogEntry log_[kLogCap]{};
  size_t logHead_ = 0;
  size_t logCount_ = 0;

  PendingJob job_{};
  WorkerOutput workerOut_{};
  OutboundQueue txQueue_{};
  AgentTestStatus testStatus_{};
  AgentKeyTestStatus keyTestStatus_{};
  AgentSummaryStatus summaryStatus_{};
  AgentLogStorageStats storageStats_{};
  bool statsDirty_ = true;
  uint32_t lastAutoPruneMs_ = 0;

  AgentReplyCallback replyCb_ = nullptr;
  void* replyCtx_ = nullptr;
  AgentTzProvider tzFn_ = nullptr;
  void* tzCtx_ = nullptr;

  // PSRAM HTTP JSON, MicroSD JSONL & summary scratch buffers (zero loopTask stack bloat!)
  WorkerOutput workerDoneScratch_{};
  WorkerOutput workerRunOut_{};
  AgentLogEntry logScratch_{};
  AgentLogEntry appendScratch_{};
  mutable AgentLogEntry sdEntryScratch_{};
  AgentLogStorageStats statsWorkScratch_{};
  core::agent::ReplySplit splitScratch_{};
  char reqBuf_[kReqBufCap]{};
  char respBuf_[kRespBufCap]{};
  char summaryTranscript_[kSummaryTranscriptCap]{};
  char workerSummaryText_[kWorkerSummaryCap]{};
  mutable char sdLineBuf_[768]{};
  size_t respLen_ = 0;
};

}  // namespace lily::conn
