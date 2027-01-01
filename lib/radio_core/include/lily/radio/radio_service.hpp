#pragma once

#include <RadioLib.h>
#include <cstddef>
#include <cstdint>
#include "lily/bsp/bsp.hpp"
#include "lily/core/link_budget.hpp"
#include "lily/core/lora_fem.hpp"
#include "lily/core/radio_regions.hpp"
#include "lily/core/radio_types.hpp"
#include "lily/core/result.hpp"
#include "lily/radio/radio_hal.hpp"

namespace lily::radio {

struct RadioPacket {
  static constexpr size_t kMaxPayload = 255;

  uint8_t data[kMaxPayload]{};
  uint8_t len = 0;
  float rssiDbm = -120.0f;
  float snrDb = 0.0f;
  uint32_t timestampMs = 0;
  bool isTx = false;
  bool crcError = false;
};

struct RadioMetrics {
  uint32_t rxCount = 0;
  uint32_t crcErrCount = 0;
  uint32_t txCount = 0;
  float lastRssiDbm = -120.0f;
  float lastSnrDb = 0.0f;
  float instantRssiDbm = -120.0f;
  uint32_t lastTxAirtimeMs = 0;
  uint32_t lastActivityMs = 0;
  bool initialized = false;
  bool enabled = false;
  bool listenOnly = false;
  bool transmitting = false;
  bool listening = false;
  bool rxPatchApplied = false;
  uint8_t reg08B5 = 0;
  uint32_t agcResetCount = 0;
  int16_t lastDriverCode = 0;
};

struct RadioHardwareDiag {
  uint8_t statusByte = 0;
  uint8_t chipMode = 0;  // 2=STDBY_RC, 3=STDBY_XOSC, 4=FS, 5=RX, 6=TX
  uint16_t deviceErrors = 0;
  uint32_t irqFlags = 0;
  uint8_t dio1Level = 0;
  uint8_t busyLevel = 0;
  uint8_t reg08B5 = 0;
  float rssiInstDbm = -120.0f;
};

using RxPacketCallback = void (*)(const RadioPacket& pkt, void* ctx);
using TxCompleteCallback = void (*)(uint32_t airtimeMs, bool ok, void* ctx);

class RadioService {
 public:
  static constexpr size_t kRssiHistoryLen = 60;
#if defined(LILYOS_COMPACT_RAM)
  static constexpr size_t kPacketLogCap = 8;
#else
  static constexpr size_t kPacketLogCap = 24;
#endif

  RadioService() = default;
  ~RadioService();

  core::Error init(bsp::Bsp& bsp);
  RadioHardwareDiag readHardwareDiag();
  core::Error applyConfig(const core::RadioConfig& cfg, bool saveToNvs = true);
  core::Error applyRNodeRfConfig(uint32_t freqHz,
                                 uint32_t bwHz,
                                 uint8_t sf,
                                 uint8_t crDenom,
                                 int8_t txPowerDbm,
                                 uint16_t preambleSymbols,
                                 bool radioOn);
  core::Error saveProfileConfig(core::RadioProfile profile, const core::RadioConfig& cfg);
  core::Error switchProfile(core::RadioProfile target);
  const core::RadioConfig& savedProfileConfig(core::RadioProfile profile) const;
  core::Error setEnabled(bool on);
  void setListenOnly(bool listenOnly);
  bool okToMqtt() const { return okToMqtt_; }
  void setOkToMqtt(bool ok);
  bool resetAgcNow();

  core::Error transmit(const uint8_t* data, size_t len);
  core::Error sendTestPing(const char* nodeName);

  void tick(uint32_t nowMs);

  const core::RadioConfig& config() const { return config_; }
  uint32_t exactFreqHz() const {
    return (exactFreqHz_ != 0U) ? exactFreqHz_ : (config_.freqKhz * 1000U);
  }
  const RadioMetrics& metrics() const { return metrics_; }
  core::LoraFemType femType() const { return femType_; }
  const char* femName() const { return core::loraFemName(femType_); }
  int8_t maxTxPowerDbm() const { return core::loraFemMaxOutputDbm(femType_); }

  // Copies up to outLen chronological samples (oldest -> newest) into outDbm.
  size_t copyRssiHistory(int8_t* outDbm, size_t outLen) const;

  // Access recent RX/TX packet log (0 = oldest retained, packetLogCount()-1 = newest).
  size_t packetLogCount() const { return logCount_; }
  const RadioPacket* packetLogAt(size_t chronoIndex) const;
  void clearPacketLog();

  void setRxCallback(RxPacketCallback cb, void* ctx) {
    rxCb_ = cb;
    rxCtx_ = ctx;
  }
  void setTxCallback(TxCompleteCallback cb, void* ctx) {
    txCb_ = cb;
    txCtx_ = ctx;
  }

  // Convert dBm (-130..-60) into 0..4 status-bar signal bars.
  static uint8_t rssiToSignalBars(float rssiDbm, bool enabled);

 private:
  core::Error loadConfigFromNvs();
  core::Error saveConfigToNvs() const;
  static const char* nvsKeyForProfile(core::RadioProfile profile);
  static core::RadioConfig defaultConfigForProfile(core::RadioProfile profile);
  core::Error configureHardware(const core::RadioConfig& cfg);
  core::Error startRxMode();
  void femInit();
  void femSetTxMode();
  void femSetRxMode();
  void femSetSleepMode();
  int8_t effectiveSx1262PowerDbm(int8_t requestedDbm) const;
  void applyRxSensitivityPatch();
  bool tryResetAgc(uint32_t nowMs, bool force);
  void handleDio1Event(uint32_t nowMs);
  void pushRssiSample(float rssiDbm);
  void pushPacketLog(const RadioPacket& pkt);

  static void IRAM_ATTR onDio1Isr();

  bsp::Bsp* bsp_ = nullptr;
  LilyRadioHal* hal_ = nullptr;
  Module* module_ = nullptr;
  SX1262* radio_ = nullptr;

  static constexpr size_t kProfileCount = 4;
  core::RadioConfig config_ = core::defaultRadioConfig();
  core::RadioConfig savedProfiles_[kProfileCount]{};
  uint32_t exactFreqHz_ = 0;
  bool rnodeEphemeralActive_ = false;
  RadioMetrics metrics_{};
  core::LoraFemType femType_ = core::LoraFemType::None;

  uint32_t txStartMs_ = 0;
  uint32_t txTimeoutMs_ = 5000;
  uint32_t lastRssiSampleMs_ = 0;
  uint32_t lastRxWatchdogMs_ = 0;
  uint32_t lastAgcResetMs_ = 0;
  uint32_t pingSeq_ = 0;
  bool okToMqtt_ = true;

  int8_t rssiHistory_[kRssiHistoryLen]{};
  size_t rssiHead_ = 0;
  size_t rssiCount_ = 0;

  RadioPacket packetLog_[kPacketLogCap]{};
  size_t logHead_ = 0;
  size_t logCount_ = 0;

  // Scratch buffers kept off the FreeRTOS loopTask stack
  RadioPacket scratchPkt_{};
  uint8_t txScratch_[RadioPacket::kMaxPayload]{};

  RxPacketCallback rxCb_ = nullptr;
  void* rxCtx_ = nullptr;
  TxCompleteCallback txCb_ = nullptr;
  void* txCtx_ = nullptr;
};

}  // namespace lily::radio
