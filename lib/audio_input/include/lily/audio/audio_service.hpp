#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <driver/i2s_std.h>
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include "lily/bsp/bsp.hpp"
#include "lily/core/audio_synth.hpp"
#include "lily/core/result.hpp"

namespace lily::audio {

using LocalHourProviderFn = bool (*)(uint8_t& outHour, void* ctx);

struct AudioFileEntry {
  char name[32] = "";
  char fullPath[64] = "";
  uint32_t sizeBytes = 0;
  bool isMemo = true;
};

class AudioService {
 public:
  static constexpr uint32_t kMaxRecordSec = 60;

  core::Error init(bsp::Bsp& bsp);
  void setLocalHourProvider(LocalHourProviderFn fn, void* ctx) {
    hourFn_ = fn;
    hourCtx_ = ctx;
  }

  // Config & volume
  core::Error applyConfig(const core::audio::AudioConfig& cfg, bool saveToNvs = true);
  const core::audio::AudioConfig& config() const { return config_; }
  void setVolumePct(uint8_t pct);
  void setSilent(bool silent);
  bool isSilent() const { return silent_.load(); }
  bool isQuietNow() const;

  // Non-blocking playback requests (queued to Core 0 audio task)
  void playMessageAlert(bool isChannel, bool priority = false);
  void previewMessageTone(core::audio::MessageTone tone);
  void previewChannelTone(core::audio::ChannelTone tone);
  void playSystemSound(core::audio::SystemSound snd, bool ignoreMute = false);
  void playBeep(uint16_t freqHz, uint16_t durationMs);
  void playKeyClick();
  core::Error playWavFile(const char* sdPath);
  void stopPlayback();

  // On-demand ES7210 voice memo recording (saved to /memos/memo_NNNN.wav on SD)
  core::Error startRecording();
  void stopRecording();

  // SD audio file helpers (/memos/*.wav and /sounds/*.wav)
  size_t listAudioFiles(AudioFileEntry* out, size_t maxCount) const;
  core::Error deleteAudioFile(const char* sdPath);

  bool speakerReady() const { return speakerReady_; }
  bool micDetected() const { return micDetected_; }
  bool isPlaying() const { return playing_.load(); }
  bool isRecording() const { return recording_.load(); }
  uint8_t liveVuPct() const { return liveVuPct_.load(); }
  uint32_t recordElapsedMs() const { return recordElapsedMs_.load(); }
  const char* activePath() const { return activePath_; }
  uint32_t revision() const { return revision_.load(); }

 private:
  enum class CmdKind : uint8_t {
    Stop = 0,
    MsgTone,
    ChanTone,
    SysSound,
    CustomBeep,
    WavFile,
    StartRec,
    StopRec,
  };

  struct AudioCmd {
    CmdKind kind = CmdKind::Stop;
    uint8_t arg = 0;
    uint16_t freqHz = 0;
    uint16_t durationMs = 0;
    bool ignoreMute = false;
    char path[64]{};
  };

  void loadConfigFromNvs();
  void saveConfigToNvs() const;
  void saveSilentToNvs(bool silent) const;
  bool initSpeakerI2s();
  bool reconfigSpeakerRate(uint32_t sampleRate);
  bool probeEs7210();
  bool es7210WriteReg(uint8_t reg, uint8_t val);
  bool powerUpEs7210();
  void powerDownEs7210();
  bool startMicI2s();
  void stopMicI2s();

  void enqueue(const AudioCmd& cmd);
  static void workerEntry(void* arg);
  void workerLoop();
  void runTone(const AudioCmd& cmd);
  void runWavFile(const char* path);
  void runRecording();
  void writeSilenceFlush();
  bool allocateNextMemoPath(char outPath[64]) const;

  bsp::Bsp* bsp_ = nullptr;
  core::audio::AudioConfig config_{};
  LocalHourProviderFn hourFn_ = nullptr;
  void* hourCtx_ = nullptr;

  i2s_chan_handle_t txChan_ = nullptr;
  i2s_chan_handle_t rxChan_ = nullptr;
  uint32_t currentTxRate_ = core::audio::kDefaultSampleRate;

  QueueHandle_t cmdQueue_ = nullptr;
  TaskHandle_t workerTask_ = nullptr;

  bool initialized_ = false;
  bool speakerReady_ = false;
  bool micDetected_ = false;

  std::atomic<uint8_t> volumePct_{60};
  std::atomic<bool> silent_{false};
  std::atomic<bool> playing_{false};
  std::atomic<bool> recording_{false};
  std::atomic<bool> stopRequested_{false};
  std::atomic<uint8_t> liveVuPct_{0};
  std::atomic<uint32_t> recordElapsedMs_{0};
  std::atomic<uint32_t> revision_{1};
  char activePath_[64]{};
};

}  // namespace lily::audio
