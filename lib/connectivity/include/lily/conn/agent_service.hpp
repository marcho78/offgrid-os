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
  uint32_t latencyMs = 0;
  core::MeshProtocol protocol = core::MeshProtocol::MeshCore;
  core::agent::TriggerKind trigger = core::agent::TriggerKind::DirectMessage;
  bool isChannel = false;
  bool offlineFallback = false;
  bool dryRun = false;
  uint8_t chunksSent = 0;
  char threadLabel[28]{};
  char senderName[28]{};
  char incomingText[180]{};
  char replyText[core::agent::kMaxReplyChars + 1]{};
  char modelTag[44]{};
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

// PSRAM-allocated Agent Mode service with Core 0 HTTPS TLS worker and paced Core 1 LoRa TX.
class AgentService {
 public:
  static constexpr size_t kLogCap = 24;
  static constexpr size_t kPeerGuardCap = 16;
  static constexpr size_t kReqBufCap = 4096;
  static constexpr size_t kRespBufCap = 8192;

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
  void clearLog();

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
    uint16_t httpStatus = 0;
    uint32_t latencyMs = 0;
    char providerName[28]{};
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

  AgentReplyCallback replyCb_ = nullptr;
  void* replyCtx_ = nullptr;

  // PSRAM HTTP JSON & tick scratch buffers (zero loopTask stack bloat!)
  WorkerOutput workerDoneScratch_{};
  WorkerOutput workerRunOut_{};
  AgentLogEntry logScratch_{};
  core::agent::ReplySplit splitScratch_{};
  char reqBuf_[kReqBufCap]{};
  char respBuf_[kRespBufCap]{};
  size_t respLen_ = 0;
};

}  // namespace lily::conn
