#include "lily/conn/agent_service.hpp"

#include <Arduino.h>
#include <Preferences.h>
#include <SD.h>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <esp_crt_bundle.h>
#include <esp_heap_caps.h>
#include <esp_http_client.h>
#include <esp_system.h>
#include "lily/core/secure_note_codec.hpp"

namespace lily::conn {

namespace {

constexpr const char* kNvsNs = "offgrid_agent";
constexpr const char* kNvsCfgKey = "cfg_v1";
constexpr const char* kNvsLogCfgKey = "log_cfg_v1";
constexpr const char* kNvsApiKey = "api_key";
constexpr uint32_t kWorkerStackBytes = 10240U;
constexpr size_t kMinInternalDramForTls = 50000U;
constexpr uint32_t kChunkPaceMs = 1800U;
constexpr const char* kSdLogDir = "/logs";
constexpr const char* kSdLogTmpPath = "/logs/agent_history.tmp";
constexpr uint16_t kMaxSummaryExchanges = 50U;

uint32_t fnv1a(const char* s) {
  uint32_t h = 2166136261U;
  if (s == nullptr) return h;
  while (*s != '\0') {
    h ^= static_cast<uint8_t>(*s++);
    h *= 16777619U;
  }
  return h;
}

template <size_t N>
void copyStr(char (&dst)[N], const char* src) {
  if (src == nullptr) {
    dst[0] = '\0';
    return;
  }
  snprintf(dst, N, "%s", src);
}

struct HttpCaptureCtx {
  char* buf = nullptr;
  size_t cap = 0;
  size_t len = 0;
};

esp_err_t onHttpEvent(esp_http_client_event_t* evt) {
  if (evt == nullptr || evt->user_data == nullptr) return ESP_OK;
  if (evt->event_id == HTTP_EVENT_ON_DATA && evt->data != nullptr && evt->data_len > 0) {
    auto* ctx = static_cast<HttpCaptureCtx*>(evt->user_data);
    const size_t avail = (ctx->cap > ctx->len + 1U) ? (ctx->cap - ctx->len - 1U) : 0U;
    const size_t take = (static_cast<size_t>(evt->data_len) < avail)
                            ? static_cast<size_t>(evt->data_len)
                            : avail;
    if (take > 0) {
      std::memcpy(ctx->buf + ctx->len, evt->data, take);
      ctx->len += take;
      ctx->buf[ctx->len] = '\0';
    }
  }
  return ESP_OK;
}

}  // namespace

core::Error AgentService::init(bsp::Bsp& bsp,
                               radio::RadioService& radio,
                               mesh::MeshService& mesh,
                               WifiService& wifi) {
  if (initialized_) return core::Error::Ok;
  bsp_ = &bsp;
  radio_ = &radio;
  mesh_ = &mesh;
  wifi_ = &wifi;
  lock_ = xSemaphoreCreateMutex();
  if (lock_ == nullptr) return core::Error::OutOfMemory;

  loadFromNvs();
  loadLogFromSd();
  statsDirty_ = true;
  setStatus(config_.enabled ? "Armed · Listening" : "Off");
  initialized_ = true;
  ++revision_;
  return core::Error::Ok;
}

void AgentService::loadFromNvs() {
  config_ = core::agent::defaultAgentConfig();
  logSettings_ = core::agent::defaultAgentLogSettings();
  core::secnote::secureZero(apiKey_, sizeof(apiKey_));

  Preferences prefs;
  if (!prefs.begin(kNvsNs, true)) return;
  if (prefs.isKey(kNvsCfgKey)) {
    if (prefs.getBytes(kNvsCfgKey, &config_, sizeof(config_)) == sizeof(config_)) {
      core::agent::sanitizeAgentConfigInPlace(config_);
    } else {
      config_ = core::agent::defaultAgentConfig();
    }
  }
  if (prefs.isKey(kNvsLogCfgKey)) {
    if (prefs.getBytes(kNvsLogCfgKey, &logSettings_, sizeof(logSettings_)) ==
        sizeof(logSettings_)) {
      core::agent::sanitizeLogSettingsInPlace(logSettings_);
    } else {
      logSettings_ = core::agent::defaultAgentLogSettings();
    }
  }
  if (prefs.isKey(kNvsApiKey)) {
    const size_t got = prefs.getString(kNvsApiKey, apiKey_, sizeof(apiKey_));
    if (got >= sizeof(apiKey_)) {
      apiKey_[sizeof(apiKey_) - 1] = '\0';
    }
  }
  prefs.end();
}

void AgentService::saveConfigToNvs() const {
  Preferences prefs;
  if (!prefs.begin(kNvsNs, false)) return;
  prefs.putBytes(kNvsCfgKey, &config_, sizeof(config_));
  prefs.end();
}

void AgentService::saveLogSettingsToNvs() const {
  Preferences prefs;
  if (!prefs.begin(kNvsNs, false)) return;
  prefs.putBytes(kNvsLogCfgKey, &logSettings_, sizeof(logSettings_));
  prefs.end();
}

int16_t AgentService::tzOffsetMinutes() const {
  return (tzFn_ != nullptr) ? tzFn_(tzCtx_) : static_cast<int16_t>(-480);
}

uint32_t AgentService::currentWallUnixSec() const {
  const time_t nowT = std::time(nullptr);
  if (nowT >= 1577836800) {
    return static_cast<uint32_t>(nowT);
  }
  return 0U;
}

void AgentService::stampEntryTime(AgentLogEntry& entry) const {
  if (entry.epochSec == 0U) entry.epochSec = currentEpochSec();
  if (entry.unixSec == 0U) entry.unixSec = currentWallUnixSec();
  if (entry.unixSec >= 1577836800U && entry.dayKey[0] == '\0') {
    core::agent::formatLocalDateTime(entry.unixSec, tzOffsetMinutes(), entry.dayKey, entry.timeHm);
  }
}

void AgentService::setStatus(const char* msg) {
  if (lock_ != nullptr && xSemaphoreTake(lock_, pdMS_TO_TICKS(50)) == pdTRUE) {
    copyStr(statusText_, msg);
    xSemaphoreGive(lock_);
  }
  ++revision_;
}

void AgentService::setLastError(const char* msg) {
  if (lock_ != nullptr && xSemaphoreTake(lock_, pdMS_TO_TICKS(50)) == pdTRUE) {
    copyStr(lastError_, msg);
    xSemaphoreGive(lock_);
  }
  ++revision_;
}

uint32_t AgentService::currentEpochSec() const { return millis() / 1000U; }

core::Error AgentService::applyConfig(const core::agent::AgentConfig& cfg, bool saveToNvs) {
  const bool wasEnabled = config_.enabled;
  if (&cfg != &config_) {
    config_ = cfg;
  }
  core::agent::sanitizeAgentConfigInPlace(config_);
  if (saveToNvs) {
    saveConfigToNvs();
  }
  if (!config_.enabled && wasEnabled) {
    notifyUserActivity();
    if (logSettings_.clearOnDisarm) {
      clearLog(nullptr);
    }
    setStatus("Off");
  } else if (config_.enabled && !workerBusy_.load()) {
    setStatus(hasApiKey() ? "Armed · Listening" : "Armed · Offline fallback (no API key)");
  }
  ++revision_;
  return core::Error::Ok;
}

core::Error AgentService::setEnabled(bool enabled) {
  if (config_.enabled == enabled) return core::Error::Ok;
  config_.enabled = enabled;
  return applyConfig(config_, true);
}

core::Error AgentService::setApiKey(const char* rawKey) {
  if (rawKey == nullptr) return core::Error::InvalidArg;
  // Trim leading/trailing whitespace
  while (*rawKey == ' ' || *rawKey == '\t' || *rawKey == '\r' || *rawKey == '\n') ++rawKey;
  size_t len = std::strlen(rawKey);
  while (len > 0 &&
         (rawKey[len - 1] == ' ' || rawKey[len - 1] == '\t' || rawKey[len - 1] == '\r' ||
          rawKey[len - 1] == '\n')) {
    --len;
  }
  if (len == 0) return clearApiKey();
  if (len > core::agent::kMaxApiKeyLen) return core::Error::InvalidArg;

  if (lock_ != nullptr && xSemaphoreTake(lock_, pdMS_TO_TICKS(100)) == pdTRUE) {
    core::secnote::secureZero(apiKey_, sizeof(apiKey_));
    std::memcpy(apiKey_, rawKey, len);
    apiKey_[len] = '\0';
    xSemaphoreGive(lock_);
  }

  Preferences prefs;
  if (prefs.begin(kNvsNs, false)) {
    prefs.putString(kNvsApiKey, apiKey_);
    prefs.end();
  }
  setLastError("");
  if (config_.enabled && !workerBusy_.load()) {
    setStatus("Armed · Listening");
  }
  ++revision_;
  return core::Error::Ok;
}

core::Error AgentService::clearApiKey() {
  if (lock_ != nullptr && xSemaphoreTake(lock_, pdMS_TO_TICKS(100)) == pdTRUE) {
    core::secnote::secureZero(apiKey_, sizeof(apiKey_));
    keyTestStatus_ = AgentKeyTestStatus{};
    xSemaphoreGive(lock_);
  }
  Preferences prefs;
  if (prefs.begin(kNvsNs, false)) {
    prefs.remove(kNvsApiKey);
    prefs.end();
  }
  if (config_.enabled && !workerBusy_.load()) {
    setStatus("Armed · Offline fallback (no API key)");
  }
  ++revision_;
  return core::Error::Ok;
}

void AgentService::notifyUserActivity() {
  for (size_t i = 0; i < kPeerGuardCap; ++i) {
    peerGuards_[i].consecutive = 0;
  }
}

uint16_t AgentService::countHourlyReplies(uint32_t nowMs) const {
  uint16_t n = 0;
  for (size_t i = 0; i < hourlyCount_; ++i) {
    const size_t idx = (hourlyHead_ + 120U - hourlyCount_ + i) % 120U;
    if ((nowMs - hourlyStamps_[idx]) < 3600000U) {
      ++n;
    }
  }
  return n;
}

void AgentService::recordHourlyReply(uint32_t nowMs) {
  hourlyStamps_[hourlyHead_] = nowMs;
  hourlyHead_ = (hourlyHead_ + 1U) % 120U;
  if (hourlyCount_ < 120U) ++hourlyCount_;
}

bool AgentService::checkAndReserveGuard(uint32_t peerKey, bool isPublic, uint32_t nowMs) {
  if (countHourlyReplies(nowMs) >= config_.maxRepliesPerHour) {
    setStatus("Hourly TX limit reached");
    return false;
  }
  if (isPublic && lastPublicReplyMs_ != 0 &&
      (nowMs - lastPublicReplyMs_) < static_cast<uint32_t>(config_.publicCooldownSec) * 1000U) {
    return false;
  }
  for (size_t i = 0; i < kPeerGuardCap; ++i) {
    if (peerGuards_[i].used && peerGuards_[i].keyHash == peerKey) {
      const uint32_t dt = nowMs - peerGuards_[i].lastReplyMs;
      if (dt < static_cast<uint32_t>(config_.peerCooldownSec) * 1000U) {
        return false;
      }
      // Reset consecutive counter automatically after 15 minutes of silence
      if (dt >= 900000U) {
        peerGuards_[i].consecutive = 0;
      }
      if (peerGuards_[i].consecutive >= config_.maxConsecutivePeer) {
        return false;
      }
      return true;
    }
  }
  return true;
}

void AgentService::commitGuardReply(uint32_t peerKey, bool isPublic, uint32_t nowMs) {
  recordHourlyReply(nowMs);
  if (isPublic) {
    lastPublicReplyMs_ = nowMs;
  }
  PeerGuard* slot = nullptr;
  for (size_t i = 0; i < kPeerGuardCap; ++i) {
    if (peerGuards_[i].used && peerGuards_[i].keyHash == peerKey) {
      slot = &peerGuards_[i];
      break;
    }
  }
  if (slot == nullptr) {
    size_t pick = 0;
    for (size_t i = 0; i < kPeerGuardCap; ++i) {
      if (!peerGuards_[i].used) {
        pick = i;
        break;
      }
      if (static_cast<int32_t>(peerGuards_[i].lastReplyMs - peerGuards_[pick].lastReplyMs) < 0) {
        pick = i;
      }
    }
    slot = &peerGuards_[pick];
    slot->used = true;
    slot->keyHash = peerKey;
    slot->consecutive = 0;
  }
  slot->lastReplyMs = nowMs;
  if (slot->consecutive < 255U) ++slot->consecutive;
}

size_t AgentService::formatLogLine(const AgentLogEntry& e, char* out, size_t outCap) const {
  if (out == nullptr || outCap < 128U) return 0U;
  size_t pos = 0;
  auto ap = [&](const char* s) {
    if (s == nullptr) return;
    while (*s && pos + 1 < outCap) out[pos++] = *s++;
    out[pos] = '\0';
  };
  auto apq = [&](const char* s) {
    ap("\"");
    if (pos + 2 < outCap) {
      pos += core::web::jsonEscape(s ? s : "", out + pos, outCap - pos - 1);
      out[pos] = '\0';
    }
    ap("\"");
  };
  char head[192]{};
  snprintf(head, sizeof(head),
           "{\"id\":%lu,\"ts\":%lu,\"p\":%u,\"t\":%u,\"ch\":%u,\"off\":%u,\"ms\":%lu,\"c\":%u,"
           "\"day\":",
           static_cast<unsigned long>(e.id), static_cast<unsigned long>(e.unixSec),
           static_cast<unsigned>(e.protocol), static_cast<unsigned>(e.trigger),
           e.isChannel ? 1U : 0U, e.offlineFallback ? 1U : 0U,
           static_cast<unsigned long>(e.latencyMs), static_cast<unsigned>(e.chunksSent));
  ap(head);
  apq(e.dayKey);
  ap(",\"hm\":");
  apq(e.timeHm);
  ap(",\"thr\":");
  apq(e.threadLabel);
  ap(",\"snd\":");
  apq(e.senderName);
  ap(",\"in\":");
  apq(e.incomingText);
  ap(",\"out\":");
  apq(e.replyText);
  ap(",\"m\":");
  apq(e.modelTag);
  ap("}");
  return (pos + 1 < outCap) ? pos : 0U;
}

bool AgentService::parseLogLine(const char* line, size_t len, AgentLogEntry& out) const {
  if (line == nullptr || len < 16U || line[0] != '{') return false;
  out = AgentLogEntry{};
  int64_t iv = 0;
  if (core::web::jsonGetInt(line, len, "id", iv) && iv > 0) out.id = static_cast<uint32_t>(iv);
  if (core::web::jsonGetInt(line, len, "ts", iv) && iv > 0) out.unixSec = static_cast<uint32_t>(iv);
  if (core::web::jsonGetInt(line, len, "p", iv)) {
    if (iv == 0) {
      out.protocol = core::MeshProtocol::Meshtastic;
    } else if (iv == 2) {
      out.protocol = core::MeshProtocol::Reticulum;
    } else {
      out.protocol = core::MeshProtocol::MeshCore;
    }
  }
  if (core::web::jsonGetInt(line, len, "t", iv) && iv >= 0 && iv <= 3) {
    out.trigger = static_cast<core::agent::TriggerKind>(iv);
  }
  if (core::web::jsonGetInt(line, len, "ch", iv)) out.isChannel = (iv != 0);
  if (core::web::jsonGetInt(line, len, "off", iv)) out.offlineFallback = (iv != 0);
  if (core::web::jsonGetInt(line, len, "ms", iv) && iv > 0) {
    out.latencyMs = static_cast<uint32_t>(iv);
  }
  if (core::web::jsonGetInt(line, len, "c", iv) && iv >= 0 && iv <= 8) {
    out.chunksSent = static_cast<uint8_t>(iv);
  }
  core::web::jsonGetString(line, len, "day", out.dayKey, sizeof(out.dayKey));
  core::web::jsonGetString(line, len, "hm", out.timeHm, sizeof(out.timeHm));
  core::web::jsonGetString(line, len, "thr", out.threadLabel, sizeof(out.threadLabel));
  core::web::jsonGetString(line, len, "snd", out.senderName, sizeof(out.senderName));
  core::web::jsonGetString(line, len, "in", out.incomingText, sizeof(out.incomingText));
  core::web::jsonGetString(line, len, "out", out.replyText, sizeof(out.replyText));
  core::web::jsonGetString(line, len, "m", out.modelTag, sizeof(out.modelTag));
  if (out.unixSec >= 1577836800U && out.dayKey[0] == '\0') {
    core::agent::formatLocalDateTime(out.unixSec, tzOffsetMinutes(), out.dayKey, out.timeHm);
  }
  return out.replyText[0] != '\0';
}

void AgentService::loadLogFromSd() {
  if (bsp_ == nullptr || !bsp_->storage().sdMounted()) return;
  bsp::SpiGuard guard(bsp_->spi(), 300);
  if (!guard.acquired()) return;
  if (!SD.exists(kSdLogPath)) return;

  File f = SD.open(kSdLogPath, FILE_READ);
  if (!f || f.isDirectory()) {
    if (f) f.close();
    return;
  }

  uint32_t maxId = 0;
  size_t lineLen = 0;
  while (f.available()) {
    const int ch = f.read();
    if (ch < 0) break;
    if (ch == '\r') continue;
    if (ch == '\n') {
      if (lineLen > 0) {
        sdLineBuf_[lineLen] = '\0';
        if (parseLogLine(sdLineBuf_, lineLen, sdEntryScratch_)) {
          if (sdEntryScratch_.id > maxId) maxId = sdEntryScratch_.id;
          if (lock_ != nullptr && xSemaphoreTake(lock_, pdMS_TO_TICKS(50)) == pdTRUE) {
            log_[logHead_] = sdEntryScratch_;
            logHead_ = (logHead_ + 1U) % kLogCap;
            if (logCount_ < kLogCap) ++logCount_;
            xSemaphoreGive(lock_);
          }
        }
        lineLen = 0;
      }
    } else if (lineLen + 1 < sizeof(sdLineBuf_)) {
      sdLineBuf_[lineLen++] = static_cast<char>(ch);
    }
  }
  if (lineLen > 0) {
    sdLineBuf_[lineLen] = '\0';
    if (parseLogLine(sdLineBuf_, lineLen, sdEntryScratch_)) {
      if (sdEntryScratch_.id > maxId) maxId = sdEntryScratch_.id;
      if (lock_ != nullptr && xSemaphoreTake(lock_, pdMS_TO_TICKS(50)) == pdTRUE) {
        log_[logHead_] = sdEntryScratch_;
        logHead_ = (logHead_ + 1U) % kLogCap;
        if (logCount_ < kLogCap) ++logCount_;
        xSemaphoreGive(lock_);
      }
    }
  }
  f.close();
  if (maxId >= nextLogId_) nextLogId_ = maxId + 1U;
  statsDirty_ = true;
}

void AgentService::appendEntryToSd(const AgentLogEntry& entry) {
  if (!logSettings_.persistToSd || entry.dryRun) return;
  if (bsp_ == nullptr || !bsp_->storage().sdMounted()) return;
  const size_t n = formatLogLine(entry, sdLineBuf_, sizeof(sdLineBuf_) - 2U);
  if (n == 0U) return;
  sdLineBuf_[n] = '\n';
  sdLineBuf_[n + 1U] = '\0';

  bsp::SpiGuard guard(bsp_->spi(), 300);
  if (!guard.acquired()) return;

  if (!SD.exists(kSdLogDir)) SD.mkdir(kSdLogDir);
  const uint32_t maxBytes = static_cast<uint32_t>(logSettings_.maxFileKb) * 1024U;
  if (SD.exists(kSdLogPath)) {
    File checkF = SD.open(kSdLogPath, FILE_READ);
    const uint32_t curSz = checkF ? static_cast<uint32_t>(checkF.size()) : 0U;
    if (checkF) checkF.close();
    if (curSz + n + 1U >= maxBytes) {
      if (SD.exists(kSdArchivePath)) SD.remove(kSdArchivePath);
      SD.rename(kSdLogPath, kSdArchivePath);
    }
  }

  File f = SD.open(kSdLogPath, FILE_APPEND);
  if (f) {
    f.write(reinterpret_cast<const uint8_t*>(sdLineBuf_), n + 1U);
    f.close();
  }
  statsDirty_ = true;
}

uint32_t AgentService::rewriteSdLogFiltered(uint32_t minUnixSec, const char* excludeDay) {
  uint32_t removed = 0;
  const bool hasExcludeDay = (excludeDay != nullptr && core::agent::isValidDayKey(excludeDay));

  // 1. Filter PSRAM live ring first
  if (lock_ != nullptr && xSemaphoreTake(lock_, pdMS_TO_TICKS(100)) == pdTRUE) {
    size_t kept = 0;
    size_t keepIdx[kLogCap]{};
    for (size_t i = 0; i < logCount_; ++i) {
      const size_t idx = (logHead_ + kLogCap - logCount_ + i) % kLogCap;
      const auto& e = log_[idx];
      bool drop = false;
      if (hasExcludeDay && std::strcmp(e.dayKey, excludeDay) == 0) drop = true;
      if (minUnixSec > 0 && e.unixSec >= 1577836800U && e.unixSec < minUnixSec) drop = true;
      if (!drop) {
        keepIdx[kept++] = idx;
      } else {
        ++removed;
      }
    }
    if (kept != logCount_) {
      // Compact kept entries in chronological order via temporary heap buffer (PSRAM preferred)
      const size_t needBytes = kept > 0 ? kept * sizeof(AgentLogEntry) : sizeof(AgentLogEntry);
      auto* tmp = static_cast<AgentLogEntry*>(
          heap_caps_malloc(needBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
      if (tmp == nullptr) {
        tmp = static_cast<AgentLogEntry*>(heap_caps_malloc(needBytes, MALLOC_CAP_8BIT));
      }
      if (tmp != nullptr) {
        for (size_t i = 0; i < kept; ++i) tmp[i] = log_[keepIdx[i]];
        for (size_t i = 0; i < kept; ++i) log_[i] = tmp[i];
        logHead_ = kept % kLogCap;
        logCount_ = kept;
        heap_caps_free(tmp);
      }
    }
    xSemaphoreGive(lock_);
  }

  // 2. Rewrite MicroSD JSONL file cleanly via temp file (skip SD write if zero lines match)
  if (bsp_ != nullptr && bsp_->storage().sdMounted()) {
    bsp::SpiGuard guard(bsp_->spi(), 400);
    if (guard.acquired() && SD.exists(kSdLogPath)) {
      bool needsSdRewrite = false;
      {
        File scanF = SD.open(kSdLogPath, FILE_READ);
        if (scanF && !scanF.isDirectory()) {
          size_t lineLen = 0;
          auto checkLine = [&]() {
            if (lineLen == 0 || needsSdRewrite) {
              lineLen = 0;
              return;
            }
            sdLineBuf_[lineLen] = '\0';
            if (parseLogLine(sdLineBuf_, lineLen, sdEntryScratch_)) {
              if (hasExcludeDay && std::strcmp(sdEntryScratch_.dayKey, excludeDay) == 0) {
                needsSdRewrite = true;
              } else if (minUnixSec > 0 && sdEntryScratch_.unixSec >= 1577836800U &&
                         sdEntryScratch_.unixSec < minUnixSec) {
                needsSdRewrite = true;
              }
            }
            lineLen = 0;
          };
          while (scanF.available() && !needsSdRewrite) {
            const int ch = scanF.read();
            if (ch < 0) break;
            if (ch == '\r') continue;
            if (ch == '\n') {
              checkLine();
            } else if (lineLen + 1 < sizeof(sdLineBuf_)) {
              sdLineBuf_[lineLen++] = static_cast<char>(ch);
            }
          }
          checkLine();
        }
        if (scanF) scanF.close();
      }
      if (needsSdRewrite) {
        File inF = SD.open(kSdLogPath, FILE_READ);
        if (inF && !inF.isDirectory()) {
          if (SD.exists(kSdLogTmpPath)) SD.remove(kSdLogTmpPath);
          File outF = SD.open(kSdLogTmpPath, FILE_WRITE);
          if (outF) {
            uint32_t sdRemoved = 0;
            size_t lineLen = 0;
            auto processLine = [&]() {
              if (lineLen == 0) return;
              sdLineBuf_[lineLen] = '\0';
              bool drop = false;
              if (parseLogLine(sdLineBuf_, lineLen, sdEntryScratch_)) {
                if (hasExcludeDay && std::strcmp(sdEntryScratch_.dayKey, excludeDay) == 0) {
                  drop = true;
                }
                if (minUnixSec > 0 && sdEntryScratch_.unixSec >= 1577836800U &&
                    sdEntryScratch_.unixSec < minUnixSec) {
                  drop = true;
                }
              }
              if (!drop) {
                outF.write(reinterpret_cast<const uint8_t*>(sdLineBuf_), lineLen);
                outF.write(static_cast<uint8_t>('\n'));
              } else {
                ++sdRemoved;
              }
              lineLen = 0;
            };
            while (inF.available()) {
              const int ch = inF.read();
              if (ch < 0) break;
              if (ch == '\r') continue;
              if (ch == '\n') {
                processLine();
              } else if (lineLen + 1 < sizeof(sdLineBuf_)) {
                sdLineBuf_[lineLen++] = static_cast<char>(ch);
              }
            }
            processLine();
            outF.close();
            inF.close();
            if (sdRemoved > 0) {
              SD.remove(kSdLogPath);
              SD.rename(kSdLogTmpPath, kSdLogPath);
              if (sdRemoved > removed) removed = sdRemoved;
            } else {
              SD.remove(kSdLogTmpPath);
            }
          } else {
            inF.close();
          }
        } else if (inF) {
          inF.close();
        }
      }
    }
  }

  if (removed > 0) {
    statsDirty_ = true;
    ++revision_;
  }
  return removed;
}

void AgentService::refreshStorageStats() {
  statsWorkScratch_ = AgentLogStorageStats{};
  AgentLogStorageStats& st = statsWorkScratch_;
  st.sdMounted = (bsp_ != nullptr && bsp_->storage().sdMounted());
  const uint32_t nowUnix = currentWallUnixSec();
  if (nowUnix >= 1577836800U) {
    core::agent::formatLocalDateTime(nowUnix, tzOffsetMinutes(), st.todayDay, nullptr);
    core::agent::shiftDayKey(nowUnix, tzOffsetMinutes(), -1, st.yesterdayDay);
  }

  auto tallyEntry = [&](uint32_t id, const char* day, bool dryRun) {
    if (dryRun) return;
    ++st.totalEntries;
    if (id > st.latestId) st.latestId = id;
    if (id > logSettings_.lastCaughtUpId) ++st.uncaughtUpCount;
    if (day != nullptr && core::agent::isValidDayKey(day)) {
      for (size_t i = 0; i < st.dayCount; ++i) {
        if (std::strcmp(st.days[i].day, day) == 0) {
          ++st.days[i].count;
          return;
        }
      }
      if (st.dayCount < 14U) {
        copyStr(st.days[st.dayCount].day, day);
        st.days[st.dayCount].count = 1U;
        ++st.dayCount;
      } else {
        // Keep newest 14 days by replacing oldest lexicographical day if newer
        size_t oldest = 0;
        for (size_t i = 1; i < st.dayCount; ++i) {
          if (std::strcmp(st.days[i].day, st.days[oldest].day) < 0) oldest = i;
        }
        if (std::strcmp(day, st.days[oldest].day) > 0) {
          copyStr(st.days[oldest].day, day);
          st.days[oldest].count = 1U;
        }
      }
    }
  };

  bool scannedSd = false;
  if (st.sdMounted) {
    bsp::SpiGuard guard(bsp_->spi(), 300);
    if (guard.acquired()) {
      if (SD.exists(kSdArchivePath)) {
        File af = SD.open(kSdArchivePath, FILE_READ);
        if (af) {
          st.archiveBytes = static_cast<uint32_t>(af.size());
          af.close();
        }
      }
      if (SD.exists(kSdLogPath)) {
        File f = SD.open(kSdLogPath, FILE_READ);
        if (f && !f.isDirectory()) {
          st.activeBytes = static_cast<uint32_t>(f.size());
          size_t lineLen = 0;
          auto onLine = [&]() {
            if (lineLen == 0) return;
            sdLineBuf_[lineLen] = '\0';
            int64_t idv = 0;
            char dayB[12]{};
            core::web::jsonGetInt(sdLineBuf_, lineLen, "id", idv);
            core::web::jsonGetString(sdLineBuf_, lineLen, "day", dayB, sizeof(dayB));
            if (idv > 0) tallyEntry(static_cast<uint32_t>(idv), dayB, false);
            lineLen = 0;
          };
          while (f.available()) {
            const int ch = f.read();
            if (ch < 0) break;
            if (ch == '\r') continue;
            if (ch == '\n') onLine();
            else if (lineLen + 1 < sizeof(sdLineBuf_)) sdLineBuf_[lineLen++] = static_cast<char>(ch);
          }
          onLine();
          f.close();
          scannedSd = true;
        } else if (f) {
          f.close();
        }
      }
    }
  }

  if (!scannedSd && lock_ != nullptr && xSemaphoreTake(lock_, pdMS_TO_TICKS(50)) == pdTRUE) {
    for (size_t i = 0; i < logCount_; ++i) {
      const size_t idx = (logHead_ + kLogCap - logCount_ + i) % kLogCap;
      tallyEntry(log_[idx].id, log_[idx].dayKey, log_[idx].dryRun);
    }
    xSemaphoreGive(lock_);
  }

  // Sort day list descending (newest day first)
  for (size_t i = 0; i < st.dayCount; ++i) {
    for (size_t j = i + 1; j < st.dayCount; ++j) {
      if (std::strcmp(st.days[j].day, st.days[i].day) > 0) {
        const auto tmp = st.days[i];
        st.days[i] = st.days[j];
        st.days[j] = tmp;
      }
    }
  }

  storageStats_ = st;
  statsDirty_ = false;
}

void AgentService::copyStorageStats(AgentLogStorageStats& out) {
  if (statsDirty_) {
    refreshStorageStats();
  } else {
    // Keep today/yesterday fresh even if no new log arrived
    const uint32_t nowUnix = currentWallUnixSec();
    if (nowUnix >= 1577836800U) {
      core::agent::formatLocalDateTime(nowUnix, tzOffsetMinutes(), storageStats_.todayDay, nullptr);
      core::agent::shiftDayKey(nowUnix, tzOffsetMinutes(), -1, storageStats_.yesterdayDay);
    }
  }
  out = storageStats_;
}

size_t AgentService::exportRamLogJsonl(char* out, size_t outCap) const {
  if (out == nullptr || outCap < 64U) return 0U;
  size_t pos = 0;
  out[0] = '\0';
  if (lock_ != nullptr && xSemaphoreTake(lock_, pdMS_TO_TICKS(100)) == pdTRUE) {
    for (size_t i = 0; i < logCount_; ++i) {
      const size_t idx = (logHead_ + kLogCap - logCount_ + i) % kLogCap;
      if (log_[idx].dryRun) continue;
      const size_t n = formatLogLine(log_[idx], sdLineBuf_, sizeof(sdLineBuf_) - 2U);
      if (n > 0 && pos + n + 2U < outCap) {
        std::memcpy(out + pos, sdLineBuf_, n);
        pos += n;
        out[pos++] = '\n';
        out[pos] = '\0';
      }
    }
    xSemaphoreGive(lock_);
  }
  return pos;
}

core::Error AgentService::applyLogSettings(const core::agent::AgentLogSettings& cfg, bool saveToNvs) {
  if (&cfg != &logSettings_) {
    logSettings_ = cfg;
  }
  core::agent::sanitizeLogSettingsInPlace(logSettings_);
  if (saveToNvs) {
    saveLogSettingsToNvs();
  }
  statsDirty_ = true;
  ++revision_;
  return core::Error::Ok;
}

void AgentService::markCaughtUp() {
  refreshStorageStats();
  uint32_t topId = storageStats_.latestId;
  if (nextLogId_ > 1U && (nextLogId_ - 1U) > topId) {
    topId = nextLogId_ - 1U;
  }
  logSettings_.lastCaughtUpId = topId;
  saveLogSettingsToNvs();
  statsDirty_ = true;
  ++revision_;
}

uint32_t AgentService::pruneOldEntries() {
  if (logSettings_.retentionDays == 0U) return 0U;
  const uint32_t nowUnix = currentWallUnixSec();
  if (nowUnix < 1577836800U) return 0U;
  const uint32_t spanSec = static_cast<uint32_t>(logSettings_.retentionDays) * 86400U;
  const uint32_t cutoff = (nowUnix > spanSec) ? (nowUnix - spanSec) : 0U;
  if (cutoff == 0U) return 0U;
  return rewriteSdLogFiltered(cutoff, nullptr);
}

void AgentService::appendLog(const AgentLogEntry& entry) {
  appendScratch_ = entry;
  stampEntryTime(appendScratch_);
  if (lock_ != nullptr && xSemaphoreTake(lock_, pdMS_TO_TICKS(50)) == pdTRUE) {
    appendScratch_.id = nextLogId_++;
    log_[logHead_] = appendScratch_;
    logHead_ = (logHead_ + 1U) % kLogCap;
    if (logCount_ < kLogCap) ++logCount_;
    xSemaphoreGive(lock_);
  }
  appendEntryToSd(appendScratch_);
  statsDirty_ = true;
  ++revision_;
}

size_t AgentService::logCount() const {
  size_t n = 0;
  if (lock_ != nullptr && xSemaphoreTake(lock_, pdMS_TO_TICKS(50)) == pdTRUE) {
    n = logCount_;
    xSemaphoreGive(lock_);
  }
  return n;
}

bool AgentService::copyLogEntry(size_t newestIdx, AgentLogEntry& out) const {
  bool ok = false;
  if (lock_ != nullptr && xSemaphoreTake(lock_, pdMS_TO_TICKS(50)) == pdTRUE) {
    if (newestIdx < logCount_) {
      const size_t idx = (logHead_ + kLogCap - 1U - newestIdx) % kLogCap;
      out = log_[idx];
      ok = true;
    }
    xSemaphoreGive(lock_);
  }
  return ok;
}

void AgentService::clearLog(const char* onlyDay) {
  if (onlyDay != nullptr && onlyDay[0] != '\0') {
    rewriteSdLogFiltered(0U, onlyDay);
    return;
  }
  if (lock_ != nullptr && xSemaphoreTake(lock_, pdMS_TO_TICKS(50)) == pdTRUE) {
    logHead_ = 0;
    logCount_ = 0;
    summaryStatus_ = AgentSummaryStatus{};
    xSemaphoreGive(lock_);
  }
  if (bsp_ != nullptr && bsp_->storage().sdMounted()) {
    bsp::SpiGuard guard(bsp_->spi(), 300);
    if (guard.acquired()) {
      if (SD.exists(kSdLogPath)) SD.remove(kSdLogPath);
      if (SD.exists(kSdArchivePath)) SD.remove(kSdArchivePath);
    }
  }
  statsDirty_ = true;
  ++revision_;
}

void AgentService::copySummaryStatus(AgentSummaryStatus& out) const {
  out = AgentSummaryStatus{};
  if (lock_ != nullptr && xSemaphoreTake(lock_, pdMS_TO_TICKS(50)) == pdTRUE) {
    out = summaryStatus_;
    xSemaphoreGive(lock_);
  }
}

uint16_t AgentService::buildTranscriptForScope(const char* scope,
                                               const char* targetDay,
                                               char* outBuf,
                                               size_t outCap) const {
  if (outBuf == nullptr || outCap < 256U) return 0U;
  outBuf[0] = '\0';

  const uint32_t nowUnix = currentWallUnixSec();
  char matchDay[11]{};
  const bool wantCatchup = (scope != nullptr && std::strcmp(scope, "catchup") == 0);
  const bool wantToday = (scope != nullptr && std::strcmp(scope, "today") == 0);
  const bool wantYesterday = (scope != nullptr && std::strcmp(scope, "yesterday") == 0);
  const bool wantDay = (scope != nullptr && std::strcmp(scope, "day") == 0);

  if (wantToday && nowUnix >= 1577836800U) {
    core::agent::formatLocalDateTime(nowUnix, tzOffsetMinutes(), matchDay, nullptr);
  } else if (wantYesterday && nowUnix >= 1577836800U) {
    core::agent::shiftDayKey(nowUnix, tzOffsetMinutes(), -1, matchDay);
  } else if (wantDay && targetDay != nullptr && core::agent::isValidDayKey(targetDay)) {
    copyStr(matchDay, targetDay);
  }

  auto matchesEntry = [&](const AgentLogEntry& e) -> bool {
    if (e.dryRun || e.replyText[0] == '\0') return false;
    if (wantCatchup) return e.id > logSettings_.lastCaughtUpId;
    if (wantToday || wantYesterday || wantDay) {
      return matchDay[0] != '\0' && std::strcmp(e.dayKey, matchDay) == 0;
    }
    return true;  // "recent"
  };

  size_t pos = 0;
  uint16_t written = 0;
  auto appendFormatted = [&](const AgentLogEntry& e) {
    char line[360]{};
    const char* tsLbl = e.timeHm[0] ? e.timeHm : "mesh";
    const char* dLbl = e.dayKey[0] ? e.dayKey : "";
    const int n = snprintf(line, sizeof(line), "[%s%s%s | %.20s | %.20s] In: \"%.110s\" -> Agent: \"%.130s\"\n",
                           dLbl, dLbl[0] ? " " : "", tsLbl,
                           e.threadLabel[0] ? e.threadLabel : "Mesh",
                           e.senderName[0] ? e.senderName : "Peer",
                           e.incomingText, e.replyText);
    if (n > 0 && pos + static_cast<size_t>(n) + 1U < outCap) {
      std::memcpy(outBuf + pos, line, static_cast<size_t>(n));
      pos += static_cast<size_t>(n);
      outBuf[pos] = '\0';
      ++written;
    }
  };

  // Prefer MicroSD JSONL (holds full multi-day history beyond the 64-entry RAM ring!)
  bool usedSd = false;
  if (bsp_ != nullptr && bsp_->storage().sdMounted()) {
    bsp::SpiGuard guard(bsp_->spi(), 350);
    if (guard.acquired() && SD.exists(kSdLogPath)) {
      File f = SD.open(kSdLogPath, FILE_READ);
      if (f && !f.isDirectory()) {
        // Pass 1: count matches so we take the newest kMaxSummaryExchanges if more exist
        uint32_t totalMatches = 0;
        size_t lineLen = 0;
        while (f.available()) {
          const int ch = f.read();
          if (ch < 0) break;
          if (ch == '\r') continue;
          if (ch == '\n') {
            if (lineLen > 0) {
              sdLineBuf_[lineLen] = '\0';
              if (parseLogLine(sdLineBuf_, lineLen, sdEntryScratch_) &&
                  matchesEntry(sdEntryScratch_)) {
                ++totalMatches;
              }
              lineLen = 0;
            }
          } else if (lineLen + 1 < sizeof(sdLineBuf_)) {
            sdLineBuf_[lineLen++] = static_cast<char>(ch);
          }
        }
        if (lineLen > 0) {
          sdLineBuf_[lineLen] = '\0';
          if (parseLogLine(sdLineBuf_, lineLen, sdEntryScratch_) && matchesEntry(sdEntryScratch_)) {
            ++totalMatches;
          }
        }
        f.close();

        // Pass 2: collect the newest up to kMaxSummaryExchanges matching entries
        const uint32_t skip = (totalMatches > kMaxSummaryExchanges)
                                  ? (totalMatches - kMaxSummaryExchanges)
                                  : 0U;
        if (totalMatches > 0) {
          File f2 = SD.open(kSdLogPath, FILE_READ);
          if (f2) {
            uint32_t seen = 0;
            lineLen = 0;
            while (f2.available()) {
              const int ch = f2.read();
              if (ch < 0) break;
              if (ch == '\r') continue;
              if (ch == '\n') {
                if (lineLen > 0) {
                  sdLineBuf_[lineLen] = '\0';
                  if (parseLogLine(sdLineBuf_, lineLen, sdEntryScratch_) &&
                      matchesEntry(sdEntryScratch_)) {
                    if (seen++ >= skip) appendFormatted(sdEntryScratch_);
                  }
                  lineLen = 0;
                }
              } else if (lineLen + 1 < sizeof(sdLineBuf_)) {
                sdLineBuf_[lineLen++] = static_cast<char>(ch);
              }
            }
            if (lineLen > 0) {
              sdLineBuf_[lineLen] = '\0';
              if (parseLogLine(sdLineBuf_, lineLen, sdEntryScratch_) &&
                  matchesEntry(sdEntryScratch_)) {
                if (seen++ >= skip) appendFormatted(sdEntryScratch_);
              }
            }
            f2.close();
          }
        }
        usedSd = true;
      } else if (f) {
        f.close();
      }
    }
  }

  if (!usedSd && lock_ != nullptr && xSemaphoreTake(lock_, pdMS_TO_TICKS(100)) == pdTRUE) {
    uint32_t totalMatches = 0;
    for (size_t i = 0; i < logCount_; ++i) {
      const size_t idx = (logHead_ + kLogCap - logCount_ + i) % kLogCap;
      if (matchesEntry(log_[idx])) ++totalMatches;
    }
    const uint32_t skip =
        (totalMatches > kMaxSummaryExchanges) ? (totalMatches - kMaxSummaryExchanges) : 0U;
    uint32_t seen = 0;
    for (size_t i = 0; i < logCount_; ++i) {
      const size_t idx = (logHead_ + kLogCap - logCount_ + i) % kLogCap;
      if (matchesEntry(log_[idx])) {
        if (seen++ >= skip) appendFormatted(log_[idx]);
      }
    }
    xSemaphoreGive(lock_);
  }

  return written;
}

core::Error AgentService::startSummary(const char* scope, const char* targetDay) {
  if (!initialized_) return core::Error::NotInitialized;
  if (workerBusy_.load()) return core::Error::BusBusy;
  if (wifi_ == nullptr || !wifi_->isConnected()) {
    setLastError("Connect to Wi-Fi first to generate an AI summary");
    return core::Error::Blocked;
  }
  if (config_.provider != core::agent::AgentProvider::Custom && !hasApiKey()) {
    setLastError("Save a Grok or ChatGPT API key first");
    return core::Error::InvalidArg;
  }
  const char* url = core::agent::resolveEndpointUrl(config_);
  if (!core::agent::isSafeEndpointUrl(url)) {
    setLastError("Invalid endpoint URL");
    return core::Error::InvalidArg;
  }
  if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < kMinInternalDramForTls) {
    setLastError("Low internal DRAM for TLS (pause BLE first)");
    return core::Error::OutOfMemory;
  }

  const char* useScope = (scope != nullptr && scope[0] != '\0') ? scope : "catchup";
  char scopeLbl[44]{};
  const uint32_t nowUnix = currentWallUnixSec();
  if (std::strcmp(useScope, "today") == 0) {
    char td[11]{};
    if (!core::agent::formatLocalDateTime(nowUnix, tzOffsetMinutes(), td, nullptr)) {
      setLastError("Clock not NTP-synced yet (sync time on Connectivity tab)");
      return core::Error::InvalidArg;
    }
    snprintf(scopeLbl, sizeof(scopeLbl), "Today (%s)", td);
  } else if (std::strcmp(useScope, "yesterday") == 0) {
    char yd[11]{};
    if (!core::agent::shiftDayKey(nowUnix, tzOffsetMinutes(), -1, yd)) {
      setLastError("Clock not NTP-synced yet");
      return core::Error::InvalidArg;
    }
    snprintf(scopeLbl, sizeof(scopeLbl), "Yesterday (%s)", yd);
  } else if (std::strcmp(useScope, "day") == 0) {
    if (targetDay == nullptr || !core::agent::isValidDayKey(targetDay)) {
      setLastError("Pick a valid YYYY-MM-DD date");
      return core::Error::InvalidArg;
    }
    snprintf(scopeLbl, sizeof(scopeLbl), "Day %s", targetDay);
  } else if (std::strcmp(useScope, "recent") == 0) {
    copyStr(scopeLbl, "Recent Conversations");
  } else {
    useScope = "catchup";
    copyStr(scopeLbl, "Since Last Catch-Up");
  }

  const uint16_t count =
      buildTranscriptForScope(useScope, targetDay, summaryTranscript_, sizeof(summaryTranscript_));
  if (count == 0U) {
    setLastError("No Agent conversations found for that day / scope");
    return core::Error::NotFound;
  }

  job_ = PendingJob{};
  job_.summarize = true;
  job_.summaryEntryCount = count;
  copyStr(job_.summaryScope, useScope);
  if (targetDay != nullptr) copyStr(job_.summaryTargetDay, targetDay);
  copyStr(job_.summaryScopeLabel, scopeLbl);

  if (lock_ != nullptr && xSemaphoreTake(lock_, pdMS_TO_TICKS(50)) == pdTRUE) {
    summaryStatus_ = AgentSummaryStatus{};
    summaryStatus_.running = true;
    summaryStatus_.entryCount = count;
    copyStr(summaryStatus_.scope, useScope);
    if (targetDay != nullptr) copyStr(summaryStatus_.targetDay, targetDay);
    copyStr(summaryStatus_.scopeLabel, scopeLbl);
    copyStr(summaryStatus_.model, config_.model[0]
                                      ? config_.model
                                      : core::agent::defaultModelForProvider(config_.provider));
    xSemaphoreGive(lock_);
  }

  workerBusy_.store(true);
  setLastError("");
  setStatus("Summarizing conversations...");

  const BaseType_t rc =
      xTaskCreatePinnedToCore(workerEntry, "agent_sum", kWorkerStackBytes, this, 1, &taskHandle_, 0);
  if (rc != pdPASS) {
    workerBusy_.store(false);
    if (lock_ != nullptr && xSemaphoreTake(lock_, pdMS_TO_TICKS(50)) == pdTRUE) {
      summaryStatus_.running = false;
      summaryStatus_.hasResult = true;
      summaryStatus_.ok = false;
      copyStr(summaryStatus_.error, "Worker start failed");
      xSemaphoreGive(lock_);
    }
    return core::Error::OutOfMemory;
  }
  return core::Error::Ok;
}

void AgentService::copyTestStatus(AgentTestStatus& out) const {
  out = AgentTestStatus{};
  if (lock_ != nullptr && xSemaphoreTake(lock_, pdMS_TO_TICKS(50)) == pdTRUE) {
    out = testStatus_;
    xSemaphoreGive(lock_);
  }
}

void AgentService::copyKeyTestStatus(AgentKeyTestStatus& out) const {
  out = AgentKeyTestStatus{};
  if (lock_ != nullptr && xSemaphoreTake(lock_, pdMS_TO_TICKS(50)) == pdTRUE) {
    out = keyTestStatus_;
    xSemaphoreGive(lock_);
  }
}

AgentTestStatus AgentService::testStatus() const {
  AgentTestStatus s{};
  copyTestStatus(s);
  return s;
}

void AgentService::copySnapshot(AgentRuntimeSnapshot& out) const {
  out = AgentRuntimeSnapshot{};
  out.enabled = config_.enabled;
  out.busy = workerBusy_.load();
  out.txActive = txQueue_.active;
  out.wifiOnline = (wifi_ != nullptr && wifi_->isConnected());
  out.totalReplies = totalReplies_;
  out.hourlyUsed = countHourlyReplies(millis());
  out.hourlyLimit = config_.maxRepliesPerHour;
  if (lock_ != nullptr && xSemaphoreTake(lock_, pdMS_TO_TICKS(50)) == pdTRUE) {
    out.hasApiKey = (apiKey_[0] != '\0');
    core::agent::maskApiKey(apiKey_, out.maskedKey, sizeof(out.maskedKey));
    copyStr(out.statusText, statusText_);
    copyStr(out.lastError, lastError_);
    xSemaphoreGive(lock_);
  }
}

AgentRuntimeSnapshot AgentService::snapshot() const {
  AgentRuntimeSnapshot s{};
  copySnapshot(s);
  return s;
}

void AgentService::gatherThreadHistory(const core::MeshMessage& triggerMsg,
                                       core::agent::ContextTurn out[6],
                                       size_t& outCount) const {
  outCount = 0;
  if (mesh_ == nullptr) return;
  const size_t total = mesh_->messageCount();
  size_t matched[6]{};
  size_t mCount = 0;

  for (size_t i = total; i > 0 && mCount < 6U; --i) {
    const auto* m = mesh_->messageAt(i - 1U);
    if (m == nullptr) continue;
    if (m->protocol != triggerMsg.protocol || m->isChannel != triggerMsg.isChannel) continue;
    if (triggerMsg.isChannel && m->channelId != triggerMsg.channelId) continue;
    if (!triggerMsg.isChannel && m->peerNodeId != triggerMsg.peerNodeId) continue;
    // Skip the exact triggering message (passed as the final user turn)
    if (!m->outgoing && m->seqId == triggerMsg.seqId) continue;
    matched[mCount++] = i - 1U;
  }

  // Copy in chronological order (oldest -> newest)
  for (size_t k = mCount; k > 0; --k) {
    const auto* m = mesh_->messageAt(matched[k - 1U]);
    if (m == nullptr) continue;
    auto& turn = out[outCount++];
    turn.fromSelf = m->outgoing;
    copyStr(turn.sender, m->senderName);
    copyStr(turn.text, m->text);
  }
}

void AgentService::onIncomingMessage(const core::MeshMessage& msg) {
  if (!initialized_ || !config_.enabled || msg.outgoing || msg.text[0] == '\0') return;
  if (mesh_ == nullptr || msg.protocol != mesh_->activeProtocol()) return;
  const bool viaReticulumTcp = msg.viaMqtt && msg.protocol == core::MeshProtocol::Reticulum;
  if (!viaReticulumTcp &&
      (radio_ == nullptr || !radio_->metrics().enabled || radio_->metrics().listenOnly)) {
    return;
  }
  if (workerBusy_.load() || txQueue_.active) return;

  char shortName[5]{};
  if (mesh_ != nullptr) mesh_->formatShortName(shortName);
  const char* nodeName = (bsp_ != nullptr) ? bsp_->settings().nodeName : "OffGrid";

  // Ignore MeshCore/Meshtastic repeater echoes of our own node name
  if (msg.senderName[0] != '\0' && nodeName != nullptr && nodeName[0] != '\0' &&
      strcasecmp(msg.senderName, nodeName) == 0) {
    return;
  }

  const uint8_t rng = static_cast<uint8_t>(esp_random() % 100U);
  const auto trig = core::agent::classifyTrigger(msg.isChannel, msg.text, nodeName, shortName,
                                                 config_, rng);
  if (trig == core::agent::TriggerKind::None) return;

  const uint32_t nowMs = millis();
  const uint32_t peerKey = msg.isChannel
                               ? (0x80000000U ^ fnv1a(msg.senderName) ^
                                  (static_cast<uint32_t>(msg.channelId) << 8))
                               : (msg.peerNodeId != 0 ? msg.peerNodeId : fnv1a(msg.senderName));
  if (!checkAndReserveGuard(peerKey, msg.isChannel, nowMs)) return;

  char threadLbl[28]{};
  if (msg.isChannel && mesh_ != nullptr) {
    const auto* ch = mesh_->findChannelById(msg.channelId);
    copyStr(threadLbl, (ch != nullptr && ch->name[0]) ? ch->name : "#channel");
  } else {
    snprintf(threadLbl, sizeof(threadLbl), "DM · %.20s",
             msg.senderName[0] ? msg.senderName : "Peer");
  }

  const bool wifiOk = (wifi_ != nullptr && wifi_->isConnected());
  const bool needKey = (config_.provider != core::agent::AgentProvider::Custom);
  const bool canUseLlm = wifiOk && (!needKey || hasApiKey()) &&
                         core::agent::isSafeEndpointUrl(core::agent::resolveEndpointUrl(config_)) &&
                         (heap_caps_get_free_size(MALLOC_CAP_INTERNAL) >= kMinInternalDramForTls);

  if (!canUseLlm) {
    // Graceful offline away-message fallback for DMs when off Wi-Fi or missing API key
    if (!msg.isChannel && config_.offlineFallback && config_.offlineAwayMsg[0] != '\0') {
      core::agent::splitReplyForLoraInto(config_.offlineAwayMsg, config_.maxReplyChars,
                                         config_.addAutoTag, splitScratch_);
      if (splitScratch_.count > 0) {
        txQueue_ = OutboundQueue{};
        txQueue_.active = true;
        txQueue_.isChannel = false;
        txQueue_.peerNodeId = msg.peerNodeId;
        txQueue_.split = splitScratch_;
        txQueue_.nextIdx = 0;
        txQueue_.nextSendMs = nowMs + 600U;
        commitGuardReply(peerKey, false, nowMs);
        ++totalReplies_;

        logScratch_ = AgentLogEntry{};
        logScratch_.epochSec = currentEpochSec();
        logScratch_.protocol = msg.protocol;
        logScratch_.trigger = trig;
        logScratch_.isChannel = false;
        logScratch_.offlineFallback = true;
        logScratch_.chunksSent = splitScratch_.count;
        copyStr(logScratch_.threadLabel, threadLbl);
        copyStr(logScratch_.senderName, msg.senderName);
        copyStr(logScratch_.incomingText, msg.text);
        copyStr(logScratch_.replyText, config_.offlineAwayMsg);
        copyStr(logScratch_.modelTag, "Offline Away");
        appendLog(logScratch_);
        setStatus("Sent offline away reply");
        if (replyCb_ != nullptr) replyCb_(logScratch_, replyCtx_);
      }
    }
    return;
  }

  // Prepare Core 0 background LLM job (never blocks LVGL/LoRa loop!)
  job_ = PendingJob{};
  job_.dryRun = false;
  job_.protocol = msg.protocol;
  job_.isChannel = msg.isChannel;
  job_.channelId = msg.channelId;
  job_.peerNodeId = msg.peerNodeId;
  job_.trigger = trig;
  job_.peerGuardKey = peerKey;
  copyStr(job_.threadLabel, threadLbl);
  copyStr(job_.senderName, msg.senderName);
  copyStr(job_.incomingText, msg.text);
  gatherThreadHistory(msg, job_.history, job_.historyCount);

  workerBusy_.store(true);
  setStatus(config_.provider == core::agent::AgentProvider::Grok
                ? "Thinking via Grok..."
                : (config_.provider == core::agent::AgentProvider::OpenAI
                       ? "Thinking via ChatGPT..."
                       : "Thinking via Custom AI..."));

  const BaseType_t rc =
      xTaskCreatePinnedToCore(workerEntry, "agent_llm", kWorkerStackBytes, this, 1, &taskHandle_, 0);
  if (rc != pdPASS) {
    workerBusy_.store(false);
    setLastError("Could not start HTTPS worker task");
    setStatus("Worker start failed");
  }
}

core::Error AgentService::startTestPrompt(const char* promptText) {
  if (!initialized_) return core::Error::NotInitialized;
  if (promptText == nullptr || promptText[0] == '\0') return core::Error::InvalidArg;
  if (workerBusy_.load()) return core::Error::BusBusy;
  if (wifi_ == nullptr || !wifi_->isConnected()) {
    setLastError("Connect to Wi-Fi first to test AI");
    return core::Error::Blocked;
  }
  if (config_.provider != core::agent::AgentProvider::Custom && !hasApiKey()) {
    setLastError("Enter and save your Grok or ChatGPT API key first");
    return core::Error::InvalidArg;
  }
  const char* url = core::agent::resolveEndpointUrl(config_);
  if (!core::agent::isSafeEndpointUrl(url)) {
    setLastError("Invalid endpoint URL (HTTPS required for public hosts)");
    return core::Error::InvalidArg;
  }
  if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < kMinInternalDramForTls) {
    setLastError("Low internal DRAM for TLS (pause BLE first)");
    return core::Error::OutOfMemory;
  }

  job_ = PendingJob{};
  job_.dryRun = true;
  job_.protocol = mesh_ ? mesh_->activeProtocol() : core::MeshProtocol::MeshCore;
  job_.isChannel = false;
  job_.trigger = core::agent::TriggerKind::DirectMessage;
  copyStr(job_.threadLabel, "Dry-Run Test");
  copyStr(job_.senderName, "TestPeer");
  copyStr(job_.incomingText, promptText);
  job_.historyCount = 0;

  if (lock_ != nullptr && xSemaphoreTake(lock_, pdMS_TO_TICKS(50)) == pdTRUE) {
    testStatus_ = AgentTestStatus{};
    testStatus_.running = true;
    copyStr(testStatus_.prompt, promptText);
    xSemaphoreGive(lock_);
  }

  workerBusy_.store(true);
  setLastError("");
  setStatus("Testing AI provider...");

  const BaseType_t rc =
      xTaskCreatePinnedToCore(workerEntry, "agent_test", kWorkerStackBytes, this, 1, &taskHandle_, 0);
  if (rc != pdPASS) {
    workerBusy_.store(false);
    if (lock_ != nullptr && xSemaphoreTake(lock_, pdMS_TO_TICKS(50)) == pdTRUE) {
      testStatus_.running = false;
      copyStr(testStatus_.error, "Worker start failed");
      xSemaphoreGive(lock_);
    }
    return core::Error::OutOfMemory;
  }
  return core::Error::Ok;
}

core::Error AgentService::startKeyTest(core::agent::AgentProvider provider,
                                       const char* model,
                                       const char* customUrl,
                                       const char* overrideApiKey) {
  if (!initialized_) return core::Error::NotInitialized;
  if (workerBusy_.load()) return core::Error::BusBusy;
  if (wifi_ == nullptr || !wifi_->isConnected()) {
    setLastError("Connect to Wi-Fi first to test API key");
    return core::Error::Blocked;
  }

  // Trim optional unsaved API key override
  const char* trimmedKey = overrideApiKey;
  size_t trimmedLen = 0;
  if (trimmedKey != nullptr) {
    while (*trimmedKey == ' ' || *trimmedKey == '\t' || *trimmedKey == '\r' || *trimmedKey == '\n') {
      ++trimmedKey;
    }
    trimmedLen = std::strlen(trimmedKey);
    while (trimmedLen > 0 &&
           (trimmedKey[trimmedLen - 1] == ' ' || trimmedKey[trimmedLen - 1] == '\t' ||
            trimmedKey[trimmedLen - 1] == '\r' || trimmedKey[trimmedLen - 1] == '\n')) {
      --trimmedLen;
    }
  }
  const bool hasOverride = (trimmedLen > 0);
  if (hasOverride && trimmedLen > core::agent::kMaxApiKeyLen) {
    setLastError("API key length invalid");
    return core::Error::InvalidArg;
  }
  if (provider != core::agent::AgentProvider::Custom && !hasOverride && !hasApiKey()) {
    setLastError("Paste or save a Grok or ChatGPT API key first");
    return core::Error::InvalidArg;
  }

  const char* useCustomUrl =
      (customUrl != nullptr && customUrl[0] != '\0') ? customUrl : config_.customUrl;
  const char* url = nullptr;
  if (provider == core::agent::AgentProvider::Grok) {
    url = "https://api.x.ai/v1/chat/completions";
  } else if (provider == core::agent::AgentProvider::OpenAI) {
    url = "https://api.openai.com/v1/chat/completions";
  } else {
    url = useCustomUrl;
  }
  if (!core::agent::isSafeEndpointUrl(url)) {
    setLastError("Invalid endpoint URL (HTTPS required for public hosts)");
    return core::Error::InvalidArg;
  }
  if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < kMinInternalDramForTls) {
    setLastError("Low internal DRAM for TLS (pause BLE first)");
    return core::Error::OutOfMemory;
  }

  const char* useModel = (model != nullptr && model[0] != '\0')
                             ? model
                             : core::agent::defaultModelForProvider(provider);

  job_ = PendingJob{};
  job_.keyTest = true;
  job_.testProvider = provider;
  copyStr(job_.testModel, useModel);
  if (provider == core::agent::AgentProvider::Custom) {
    copyStr(job_.testCustomUrl, useCustomUrl);
  }
  if (hasOverride) {
    job_.hasOverrideKey = true;
    std::memcpy(job_.overrideKey, trimmedKey, trimmedLen);
    job_.overrideKey[trimmedLen] = '\0';
  }

  if (lock_ != nullptr && xSemaphoreTake(lock_, pdMS_TO_TICKS(50)) == pdTRUE) {
    keyTestStatus_ = AgentKeyTestStatus{};
    keyTestStatus_.running = true;
    copyStr(keyTestStatus_.providerName, core::agent::providerName(provider));
    copyStr(keyTestStatus_.model, useModel);
    xSemaphoreGive(lock_);
  }

  workerBusy_.store(true);
  setLastError("");
  setStatus("Verifying API key...");

  const BaseType_t rc =
      xTaskCreatePinnedToCore(workerEntry, "agent_ktest", kWorkerStackBytes, this, 1, &taskHandle_, 0);
  if (rc != pdPASS) {
    core::secnote::secureZero(job_.overrideKey, sizeof(job_.overrideKey));
    job_.hasOverrideKey = false;
    workerBusy_.store(false);
    if (lock_ != nullptr && xSemaphoreTake(lock_, pdMS_TO_TICKS(50)) == pdTRUE) {
      keyTestStatus_.running = false;
      keyTestStatus_.hasResult = true;
      keyTestStatus_.ok = false;
      copyStr(keyTestStatus_.message, "Worker start failed");
      xSemaphoreGive(lock_);
    }
    return core::Error::OutOfMemory;
  }
  return core::Error::Ok;
}

void AgentService::workerEntry(void* arg) {
  auto* self = static_cast<AgentService*>(arg);
  if (self != nullptr) {
    self->runHttpsWorker();
    self->taskHandle_ = nullptr;
    self->workerBusy_.store(false);
    ++self->revision_;
  }
  vTaskDelete(nullptr);
}

void AgentService::runHttpsWorker() {
  const uint32_t t0 = millis();
  const auto cfgSnap = config_;
  const auto activeProv = job_.keyTest ? job_.testProvider : cfgSnap.provider;
  const char* activeModel =
      job_.keyTest ? (job_.testModel[0] ? job_.testModel
                                        : core::agent::defaultModelForProvider(activeProv))
                   : (cfgSnap.model[0] ? cfgSnap.model
                                       : core::agent::defaultModelForProvider(cfgSnap.provider));
  const char* url = nullptr;
  if (job_.keyTest) {
    if (activeProv == core::agent::AgentProvider::Grok) {
      url = "https://api.x.ai/v1/chat/completions";
    } else if (activeProv == core::agent::AgentProvider::OpenAI) {
      url = "https://api.openai.com/v1/chat/completions";
    } else {
      url = job_.testCustomUrl;
    }
  } else {
    url = core::agent::resolveEndpointUrl(cfgSnap);
  }
  const char* nodeName = (bsp_ != nullptr) ? bsp_->settings().nodeName : "OffGrid";

  // Copy API key locally (zeroed right after building auth header!)
  char localKey[core::agent::kMaxApiKeyLen + 1]{};
  if (job_.keyTest && job_.hasOverrideKey) {
    copyStr(localKey, job_.overrideKey);
    core::secnote::secureZero(job_.overrideKey, sizeof(job_.overrideKey));
    job_.hasOverrideKey = false;
  } else if (lock_ != nullptr && xSemaphoreTake(lock_, pdMS_TO_TICKS(100)) == pdTRUE) {
    copyStr(localKey, apiKey_);
    xSemaphoreGive(lock_);
  }

  const size_t reqLen =
      job_.keyTest
          ? core::agent::buildKeyTestRequest(activeModel, reqBuf_, sizeof(reqBuf_))
          : (job_.summarize
                 ? core::agent::buildSummaryRequest(cfgSnap, nodeName, job_.summaryScopeLabel,
                                                    summaryTranscript_, reqBuf_, sizeof(reqBuf_))
                 : core::agent::buildChatCompletionRequest(
                       cfgSnap, nodeName, job_.threadLabel, job_.trigger, job_.history,
                       job_.historyCount, job_.senderName, job_.incomingText, reqBuf_,
                       sizeof(reqBuf_)));

  WorkerOutput& out = workerRunOut_;
  out = WorkerOutput{};
  out.ready = true;
  out.dryRun = job_.dryRun;
  out.keyTest = job_.keyTest;
  out.summarize = job_.summarize;
  out.summaryEntryCount = job_.summaryEntryCount;
  out.protocol = job_.protocol;
  out.isChannel = job_.isChannel;
  out.channelId = job_.channelId;
  out.peerNodeId = job_.peerNodeId;
  out.trigger = job_.trigger;
  out.peerGuardKey = job_.peerGuardKey;
  copyStr(out.providerName, core::agent::providerName(activeProv));
  copyStr(out.summaryScope, job_.summaryScope);
  copyStr(out.summaryTargetDay, job_.summaryTargetDay);
  copyStr(out.summaryScopeLabel, job_.summaryScopeLabel);
  copyStr(out.threadLabel, job_.threadLabel);
  copyStr(out.senderName, job_.senderName);
  copyStr(out.incomingText, job_.incomingText);
  copyStr(out.modelTag, activeModel);
  workerSummaryText_[0] = '\0';

  if (reqLen == 0) {
    copyStr(out.errorText, "Request serialization failed");
    core::secnote::secureZero(localKey, sizeof(localKey));
    if (lock_ != nullptr && xSemaphoreTake(lock_, pdMS_TO_TICKS(100)) == pdTRUE) {
      workerOut_ = out;
      xSemaphoreGive(lock_);
    }
    return;
  }

  respLen_ = 0;
  respBuf_[0] = '\0';
  HttpCaptureCtx cap{respBuf_, sizeof(respBuf_), 0};

  // Detect obvious key-prefix / provider mismatch to aid troubleshooting on 400/401
  const bool keyLooksGrok = (std::strncmp(localKey, "xai-", 4U) == 0);
  const bool keyLooksOpenAi = (std::strncmp(localKey, "sk-", 3U) == 0);

  esp_http_client_config_t hcfg{};
  hcfg.url = url;
  hcfg.method = HTTP_METHOD_POST;
  hcfg.timeout_ms = job_.summarize ? 28000 : 18000;
  hcfg.disable_auto_redirect = true;
  hcfg.max_authorization_retries = -1;
  hcfg.event_handler = onHttpEvent;
  hcfg.user_data = &cap;
  hcfg.buffer_size = 2048;
  hcfg.buffer_size_tx = 2048;
  if (std::strncmp(url, "https://", 8U) == 0) {
    hcfg.crt_bundle_attach = esp_crt_bundle_attach;
  }

  esp_http_client_handle_t client = esp_http_client_init(&hcfg);
  if (client == nullptr) {
    copyStr(out.errorText, "HTTP client init failed");
    core::secnote::secureZero(localKey, sizeof(localKey));
  } else {
    esp_http_client_set_header(client, "Content-Type", "application/json");
    esp_http_client_set_header(client, "Accept", "application/json");
    if (localKey[0] != '\0') {
      char authHdr[core::agent::kMaxApiKeyLen + 16]{};
      snprintf(authHdr, sizeof(authHdr), "Bearer %s", localKey);
      esp_http_client_set_header(client, "Authorization", authHdr);
      core::secnote::secureZero(authHdr, sizeof(authHdr));
    }
    core::secnote::secureZero(localKey, sizeof(localKey));

    esp_http_client_set_post_field(client, reqBuf_, static_cast<int>(reqLen));
    const esp_err_t err = esp_http_client_perform(client);
    const int status = esp_http_client_get_status_code(client);
    esp_http_client_cleanup(client);

    out.latencyMs = millis() - t0;
    out.httpStatus = (status > 0 && status < 1000) ? static_cast<uint16_t>(status) : 0U;
    respLen_ = cap.len;

    if (err != ESP_OK && !(status >= 400 && status < 600 && respLen_ > 0)) {
      snprintf(out.errorText, sizeof(out.errorText), "HTTPS transport error (%s)",
               esp_err_to_name(err));
    } else if (status < 200 || status >= 300) {
      if ((status == 400 || status == 401) && keyLooksGrok &&
          activeProv == core::agent::AgentProvider::OpenAI) {
        snprintf(out.errorText, sizeof(out.errorText),
                 "HTTP %d: Grok (xai-) key sent to ChatGPT — switch provider to Grok (xAI)",
                 status);
      } else if ((status == 400 || status == 401) && keyLooksOpenAi &&
                 activeProv == core::agent::AgentProvider::Grok) {
        snprintf(out.errorText, sizeof(out.errorText),
                 "HTTP %d: OpenAI (sk-) key sent to Grok — switch provider to ChatGPT", status);
      } else {
        char apiErr[96]{};
        if (core::agent::extractApiErrorMessage(respBuf_, respLen_, apiErr, sizeof(apiErr))) {
          snprintf(out.errorText, sizeof(out.errorText), "HTTP %d: %s", status, apiErr);
        } else {
          snprintf(out.errorText, sizeof(out.errorText), "Provider returned HTTP %d", status);
        }
      }
    } else {
      if (out.summarize) {
        if (core::agent::extractAssistantContent(respBuf_, respLen_, workerSummaryText_,
                                                 sizeof(workerSummaryText_), true)) {
          out.ok = true;
        } else {
          copyStr(out.errorText, "Empty or unexpected summary JSON from provider");
        }
      } else if (core::agent::extractAssistantContent(respBuf_, respLen_, out.replyText,
                                                      sizeof(out.replyText))) {
        out.ok = true;
      } else if (out.keyTest && respLen_ > 0 && std::strstr(respBuf_, "\"choices\"") != nullptr) {
        out.ok = true;
        copyStr(out.replyText, "OK");
      } else {
        copyStr(out.errorText, "Empty or unexpected JSON response from provider");
      }
    }
  }

  Serial.printf("[AGENT] %s ok=%d http=%u ms=%lu model=%s %s\n",
                out.summarize ? "SUMMARY"
                              : (out.keyTest ? "KEYTEST" : (out.dryRun ? "TEST" : "REPLY")),
                out.ok ? 1 : 0, static_cast<unsigned>(out.httpStatus),
                static_cast<unsigned long>(out.latencyMs), out.modelTag,
                out.ok ? "" : out.errorText);

  if (lock_ != nullptr && xSemaphoreTake(lock_, pdMS_TO_TICKS(100)) == pdTRUE) {
    workerOut_ = out;
    xSemaphoreGive(lock_);
  }
}

void AgentService::tick(uint32_t nowMs) {
  if (!initialized_) return;

  // 1. Harvest finished Core 0 HTTPS worker result safely on Core 1 (using PSRAM scratch)
  bool hasDone = false;
  if (lock_ != nullptr && xSemaphoreTake(lock_, 0) == pdTRUE) {
    if (workerOut_.ready) {
      workerDoneScratch_ = workerOut_;
      workerOut_.ready = false;
      hasDone = true;
    }
    xSemaphoreGive(lock_);
  }

  if (hasDone) {
    const WorkerOutput& done = workerDoneScratch_;
    if (done.summarize) {
      if (lock_ != nullptr && xSemaphoreTake(lock_, pdMS_TO_TICKS(50)) == pdTRUE) {
        summaryStatus_.running = false;
        summaryStatus_.hasResult = true;
        summaryStatus_.ok = done.ok;
        summaryStatus_.entryCount = done.summaryEntryCount;
        summaryStatus_.latencyMs = done.latencyMs;
        copyStr(summaryStatus_.scope, done.summaryScope);
        copyStr(summaryStatus_.targetDay, done.summaryTargetDay);
        copyStr(summaryStatus_.scopeLabel, done.summaryScopeLabel);
        copyStr(summaryStatus_.model, done.modelTag);
        if (done.ok) {
          copyStr(summaryStatus_.text, workerSummaryText_);
          summaryStatus_.error[0] = '\0';
        } else {
          summaryStatus_.text[0] = '\0';
          copyStr(summaryStatus_.error,
                  done.errorText[0] ? done.errorText : "Summary request failed");
        }
        xSemaphoreGive(lock_);
      }
      if (done.ok) {
        setLastError("");
        setStatus(config_.enabled ? "Armed · Listening" : "Summary ready");
      } else {
        setLastError(done.errorText);
        setStatus(config_.enabled ? "Armed · Summary failed" : "Summary failed");
      }
    } else if (done.keyTest) {
      if (lock_ != nullptr && xSemaphoreTake(lock_, pdMS_TO_TICKS(50)) == pdTRUE) {
        keyTestStatus_.running = false;
        keyTestStatus_.hasResult = true;
        keyTestStatus_.ok = done.ok;
        keyTestStatus_.httpStatus = done.httpStatus;
        keyTestStatus_.latencyMs = done.latencyMs;
        copyStr(keyTestStatus_.providerName, done.providerName);
        copyStr(keyTestStatus_.model, done.modelTag);
        if (done.ok) {
          copyStr(keyTestStatus_.message, "API key & model verified");
        } else {
          copyStr(keyTestStatus_.message,
                  done.errorText[0] ? done.errorText : "Key verification failed");
        }
        xSemaphoreGive(lock_);
      }
      if (done.ok) {
        setLastError("");
        setStatus(config_.enabled ? "Armed · Listening" : "Key verified");
      } else {
        setLastError(done.errorText);
        setStatus(config_.enabled ? "Armed · Key check failed" : "Key check failed");
      }
    } else if (done.dryRun) {
      if (done.ok) {
        core::agent::splitReplyForLoraInto(done.replyText, config_.maxReplyChars,
                                           config_.addAutoTag, splitScratch_);
      } else {
        splitScratch_ = core::agent::ReplySplit{};
      }
      if (lock_ != nullptr && xSemaphoreTake(lock_, pdMS_TO_TICKS(50)) == pdTRUE) {
        testStatus_.running = false;
        testStatus_.hasResult = true;
        testStatus_.ok = done.ok && (splitScratch_.count > 0);
        testStatus_.latencyMs = done.latencyMs;
        testStatus_.chunkCount = splitScratch_.count;
        copyStr(testStatus_.reply, done.replyText);
        copyStr(testStatus_.error, done.errorText);
        xSemaphoreGive(lock_);
      }
      if (done.ok && splitScratch_.count > 0) {
        setLastError("");
        setStatus(config_.enabled ? "Armed · Listening" : "Test OK");
        logScratch_ = AgentLogEntry{};
        logScratch_.epochSec = currentEpochSec();
        logScratch_.latencyMs = done.latencyMs;
        logScratch_.protocol = done.protocol;
        logScratch_.trigger = done.trigger;
        logScratch_.dryRun = true;
        logScratch_.chunksSent = splitScratch_.count;
        copyStr(logScratch_.threadLabel, "Dry-Run Test");
        copyStr(logScratch_.senderName, "You (Test)");
        copyStr(logScratch_.incomingText, done.incomingText);
        copyStr(logScratch_.replyText, done.replyText);
        copyStr(logScratch_.modelTag, done.modelTag);
        appendLog(logScratch_);
      } else {
        setLastError(done.errorText);
        setStatus(config_.enabled ? "Armed · Last call failed" : "Test failed");
      }
    } else if (done.ok) {
      txQueue_ = OutboundQueue{};
      core::agent::splitReplyForLoraInto(done.replyText, config_.maxReplyChars,
                                         config_.addAutoTag, txQueue_.split);
      if (txQueue_.split.count > 0) {
        txQueue_.active = true;
        txQueue_.isChannel = done.isChannel;
        txQueue_.channelId = done.channelId;
        txQueue_.peerNodeId = done.peerNodeId;
        txQueue_.nextIdx = 0;
        txQueue_.nextSendMs = nowMs + 200U;
        commitGuardReply(done.peerGuardKey, done.isChannel, nowMs);
        ++totalReplies_;
        setLastError("");
        setStatus("Sending LoRa reply...");

        logScratch_ = AgentLogEntry{};
        logScratch_.epochSec = currentEpochSec();
        logScratch_.latencyMs = done.latencyMs;
        logScratch_.protocol = done.protocol;
        logScratch_.trigger = done.trigger;
        logScratch_.isChannel = done.isChannel;
        logScratch_.chunksSent = txQueue_.split.count;
        copyStr(logScratch_.threadLabel, done.threadLabel);
        copyStr(logScratch_.senderName, done.senderName);
        copyStr(logScratch_.incomingText, done.incomingText);
        copyStr(logScratch_.replyText, done.replyText);
        copyStr(logScratch_.modelTag, done.modelTag);
        appendLog(logScratch_);
        if (replyCb_ != nullptr) replyCb_(logScratch_, replyCtx_);
      }
    } else {
      setLastError(done.errorText);
      setStatus(config_.enabled ? "Armed · Last API error" : "Off");
    }
    ++revision_;
  }

  // 2. Pace multi-chunk LoRa reply packets cleanly (1.8s apart so repeaters stay happy)
  if (txQueue_.active && static_cast<int32_t>(nowMs - txQueue_.nextSendMs) >= 0) {
    if (txQueue_.nextIdx < txQueue_.split.count && mesh_ != nullptr) {
      const char* chunk = txQueue_.split.chunks[txQueue_.nextIdx];
      if (chunk[0] != '\0') {
        if (txQueue_.isChannel) {
          mesh_->sendChannelMessage(txQueue_.channelId, chunk);
        } else {
          mesh_->sendDirectMessage(txQueue_.peerNodeId, chunk);
        }
      }
      ++txQueue_.nextIdx;
      txQueue_.nextSendMs = nowMs + kChunkPaceMs;
    }
    if (txQueue_.nextIdx >= txQueue_.split.count) {
      txQueue_.active = false;
      setStatus(config_.enabled ? "Armed · Listening" : "Off");
    }
    ++revision_;
  }

  // 3. Periodic retention auto-prune (once on first synced clock + every 6 hours)
  if (logSettings_.retentionDays > 0U && !workerBusy_.load() &&
      (lastAutoPruneMs_ == 0U || (nowMs - lastAutoPruneMs_) >= 21600000U)) {
    if (currentWallUnixSec() >= 1577836800U) {
      lastAutoPruneMs_ = (nowMs == 0U) ? 1U : nowMs;
      pruneOldEntries();
    }
  }
}

}  // namespace lily::conn
