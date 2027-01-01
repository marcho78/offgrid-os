#include "lily/audio/audio_service.hpp"

#include <Arduino.h>
#include <Preferences.h>
#include <SD.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <driver/gpio.h>
#include <esp_heap_caps.h>
#include "lily/bsp/pins.hpp"

namespace lily::audio {

namespace {

constexpr const char* kNvsNs = "lilyos";
constexpr const char* kNvsAudioKey = "audio_v1";
constexpr const char* kNvsSilentKey = "audio_silent_v1";
constexpr size_t kToneChunkSamples = 256;
constexpr size_t kWavMaxFramesPerChunk = 512;
constexpr size_t kRecFlushSamples = 2048;  // 4096 bytes = 128 ms @ 16 kHz

void* allocWorkBuf(size_t bytes) {
  void* p = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (p == nullptr) {
    p = std::malloc(bytes);
  }
  return p;
}

bool hasWavExt(const char* name) {
  if (name == nullptr) return false;
  const size_t n = std::strlen(name);
  if (n < 4) return false;
  return strcasecmp(name + n - 4, ".wav") == 0;
}

}  // namespace

core::Error AudioService::init(bsp::Bsp& bsp) {
  if (initialized_) return core::Error::Ok;
  bsp_ = &bsp;
  volumePct_.store(bsp.settings().volumePct);
  loadConfigFromNvs();

  speakerReady_ = initSpeakerI2s();
  micDetected_ = probeEs7210();
  if (micDetected_) {
    powerDownEs7210();  // Keep ES7210 powered down until recording starts
  }

  cmdQueue_ = xQueueCreate(12, sizeof(AudioCmd));
  if (cmdQueue_ != nullptr) {
    xTaskCreatePinnedToCore(workerEntry, "audio_io", 6144, this, 2, &workerTask_, 0);
  }

  initialized_ = true;
  ++revision_;
  return speakerReady_ ? core::Error::Ok : core::Error::HardwareFault;
}

void AudioService::loadConfigFromNvs() {
  Preferences prefs;
  if (!prefs.begin(kNvsNs, false)) {
    config_ = core::audio::defaultAudioConfig();
    silent_.store(false);
    return;
  }
  core::audio::AudioConfig raw{};
  if (prefs.isKey(kNvsAudioKey) &&
      prefs.getBytes(kNvsAudioKey, &raw, sizeof(raw)) == sizeof(raw)) {
    config_ = core::audio::sanitizeAudioConfig(raw);
  } else {
    config_ = core::audio::defaultAudioConfig();
    prefs.putBytes(kNvsAudioKey, &config_, sizeof(config_));
  }
  silent_.store(prefs.isKey(kNvsSilentKey) ? prefs.getBool(kNvsSilentKey, false) : false);
  prefs.end();
}

void AudioService::saveConfigToNvs() const {
  Preferences prefs;
  if (!prefs.begin(kNvsNs, false)) return;
  prefs.putBytes(kNvsAudioKey, &config_, sizeof(config_));
  prefs.end();
}

void AudioService::saveSilentToNvs(bool silent) const {
  Preferences prefs;
  if (!prefs.begin(kNvsNs, false)) return;
  prefs.putBool(kNvsSilentKey, silent);
  prefs.end();
}

bool AudioService::initSpeakerI2s() {
  i2s_chan_config_t chanCfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  chanCfg.auto_clear = true;
  chanCfg.dma_desc_num = 6;
  chanCfg.dma_frame_num = 256;
  if (i2s_new_channel(&chanCfg, &txChan_, nullptr) != ESP_OK) {
    txChan_ = nullptr;
    return false;
  }

  i2s_std_config_t stdCfg{};
  stdCfg.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(core::audio::kDefaultSampleRate);
  stdCfg.slot_cfg =
      I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
  stdCfg.gpio_cfg.mclk = I2S_GPIO_UNUSED;
  stdCfg.gpio_cfg.bclk = static_cast<gpio_num_t>(bsp::pins::kI2sBck);
  stdCfg.gpio_cfg.ws = static_cast<gpio_num_t>(bsp::pins::kI2sWs);
  stdCfg.gpio_cfg.dout = static_cast<gpio_num_t>(bsp::pins::kI2sDout);
  stdCfg.gpio_cfg.din = I2S_GPIO_UNUSED;

  if (i2s_channel_init_std_mode(txChan_, &stdCfg) != ESP_OK) {
    i2s_del_channel(txChan_);
    txChan_ = nullptr;
    return false;
  }
  if (i2s_channel_enable(txChan_) != ESP_OK) {
    i2s_del_channel(txChan_);
    txChan_ = nullptr;
    return false;
  }
  currentTxRate_ = core::audio::kDefaultSampleRate;
  return true;
}

bool AudioService::reconfigSpeakerRate(uint32_t sampleRate) {
  if (txChan_ == nullptr) return false;
  if (sampleRate == currentTxRate_) return true;
  i2s_channel_disable(txChan_);
  i2s_std_clk_config_t clkCfg = I2S_STD_CLK_DEFAULT_CONFIG(sampleRate);
  const bool ok = (i2s_channel_reconfig_std_clock(txChan_, &clkCfg) == ESP_OK);
  i2s_channel_enable(txChan_);
  if (ok) {
    currentTxRate_ = sampleRate;
  }
  return ok;
}

bool AudioService::probeEs7210() {
  if (bsp_ == nullptr) return false;
  bsp::I2cGuard guard(bsp_->i2c(), 100);
  if (!guard.acquired()) return false;
  return bsp_->i2c().probeUnlocked(bsp::pins::kI2cAddrEs7210);
}

bool AudioService::es7210WriteReg(uint8_t reg, uint8_t val) {
  if (bsp_ == nullptr) return false;
  const uint8_t pkt[2] = {reg, val};
  bsp::I2cGuard guard(bsp_->i2c(), 100);
  if (!guard.acquired()) return false;
  return bsp_->i2c().writeUnlocked(bsp::pins::kI2cAddrEs7210, pkt, sizeof(pkt)) == core::Error::Ok;
}

bool AudioService::powerUpEs7210() {
  if (!micDetected_) return false;
  if (!es7210WriteReg(0x00, 0xFF)) return false;
  vTaskDelay(pdMS_TO_TICKS(10));
  es7210WriteReg(0x00, 0x32);
  es7210WriteReg(0x09, 0x30);
  es7210WriteReg(0x0A, 0x30);
  es7210WriteReg(0x23, 0x2A);
  es7210WriteReg(0x22, 0x0A);
  es7210WriteReg(0x21, 0x2A);
  es7210WriteReg(0x20, 0x0A);
  es7210WriteReg(0x08, 0x10);  // I2S slave mode
  es7210WriteReg(0x11, 0x60);  // 16-bit Philips I2S standard
  es7210WriteReg(0x40, 0x42);  // Analog power
  es7210WriteReg(0x41, 0x70);  // MIC1/2 bias 2.87V
  es7210WriteReg(0x42, 0x70);  // MIC3/4 bias
  es7210WriteReg(0x43, 0x1B);  // MIC1 PGA enabled +27 dB
  es7210WriteReg(0x44, 0x1B);  // MIC2 PGA enabled +27 dB
  es7210WriteReg(0x45, 0x00);
  es7210WriteReg(0x46, 0x00);
  es7210WriteReg(0x47, 0x08);  // MIC1 power
  es7210WriteReg(0x48, 0x08);  // MIC2 power
  es7210WriteReg(0x4B, 0x00);  // ADC1/2 power on
  es7210WriteReg(0x4C, 0x00);
  es7210WriteReg(0x02, 0x01);  // MCLK/LRCK = 256 (4.096 MHz @ 16 kHz)
  es7210WriteReg(0x06, 0x00);  // Enable clocks
  es7210WriteReg(0x01, 0x3F);  // Un-gate ADC1/2 clocks
  es7210WriteReg(0x00, 0x71);
  es7210WriteReg(0x00, 0x41);  // Start CSM
  vTaskDelay(pdMS_TO_TICKS(15));
  return true;
}

void AudioService::powerDownEs7210() {
  if (!micDetected_) return;
  es7210WriteReg(0x00, 0x00);
  es7210WriteReg(0x4B, 0xFF);
  es7210WriteReg(0x4C, 0xFF);
  es7210WriteReg(0x01, 0x7F);
}

bool AudioService::startMicI2s() {
  stopMicI2s();
  i2s_chan_config_t chanCfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_MASTER);
  chanCfg.dma_desc_num = 6;
  chanCfg.dma_frame_num = 256;
  if (i2s_new_channel(&chanCfg, nullptr, &rxChan_) != ESP_OK) {
    rxChan_ = nullptr;
    return false;
  }

  i2s_std_config_t stdCfg{};
  stdCfg.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(core::audio::kDefaultSampleRate);
  stdCfg.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;
  stdCfg.slot_cfg =
      I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
  stdCfg.gpio_cfg.mclk = static_cast<gpio_num_t>(bsp::pins::kMicMclk);
  stdCfg.gpio_cfg.bclk = static_cast<gpio_num_t>(bsp::pins::kMicSck);
  stdCfg.gpio_cfg.ws = static_cast<gpio_num_t>(bsp::pins::kMicLrck);
  stdCfg.gpio_cfg.dout = I2S_GPIO_UNUSED;
  stdCfg.gpio_cfg.din = static_cast<gpio_num_t>(bsp::pins::kMicDin);

  if (i2s_channel_init_std_mode(rxChan_, &stdCfg) != ESP_OK) {
    i2s_del_channel(rxChan_);
    rxChan_ = nullptr;
    return false;
  }
  if (i2s_channel_enable(rxChan_) != ESP_OK) {
    i2s_del_channel(rxChan_);
    rxChan_ = nullptr;
    return false;
  }
  return true;
}

void AudioService::stopMicI2s() {
  if (rxChan_ != nullptr) {
    i2s_channel_disable(rxChan_);
    i2s_del_channel(rxChan_);
    rxChan_ = nullptr;
  }
}

core::Error AudioService::applyConfig(const core::audio::AudioConfig& cfg, bool saveToNvs) {
  config_ = core::audio::sanitizeAudioConfig(cfg);
  if (saveToNvs) {
    saveConfigToNvs();
  }
  ++revision_;
  return core::Error::Ok;
}

void AudioService::setVolumePct(uint8_t pct) {
  volumePct_.store(pct > 100U ? 100U : pct);
}

void AudioService::setSilent(bool silent) {
  const bool prev = silent_.exchange(silent);
  if (silent) {
    if (cmdQueue_ != nullptr) {
      xQueueReset(cmdQueue_);
    }
    stopPlayback();
  }
  if (prev != silent) {
    saveSilentToNvs(silent);
  }
  ++revision_;
}

bool AudioService::isQuietNow() const {
  if (bsp_ == nullptr || !bsp_->settings().quietHours) return false;
  if (hourFn_ == nullptr) return false;
  uint8_t localHour = 0;
  if (!hourFn_(localHour, hourCtx_)) return false;
  return core::audio::isInQuietHours(localHour, config_.quietStartHour, config_.quietEndHour);
}

void AudioService::enqueue(const AudioCmd& cmd) {
  if (!initialized_ || cmdQueue_ == nullptr) return;
  xQueueSend(cmdQueue_, &cmd, 0);
}

void AudioService::playMessageAlert(bool isChannel, bool priority) {
  if (!speakerReady_ || recording_.load()) return;
  if (silent_.load()) return;
  if (!priority && isQuietNow()) return;

  AudioCmd cmd{};
  if (isChannel) {
    if (config_.channelTone == core::audio::ChannelTone::Off) return;
    cmd.kind = CmdKind::ChanTone;
    cmd.arg = static_cast<uint8_t>(config_.channelTone);
  } else {
    if (config_.msgTone == core::audio::MessageTone::Off) return;
    cmd.kind = CmdKind::MsgTone;
    cmd.arg = static_cast<uint8_t>(config_.msgTone);
  }
  enqueue(cmd);
}

void AudioService::previewMessageTone(core::audio::MessageTone tone) {
  if (!speakerReady_ || recording_.load() || tone == core::audio::MessageTone::Off) return;
  stopRequested_.store(true);
  AudioCmd cmd{};
  cmd.kind = CmdKind::MsgTone;
  cmd.arg = static_cast<uint8_t>(tone);
  cmd.ignoreMute = true;
  enqueue(cmd);
}

void AudioService::previewChannelTone(core::audio::ChannelTone tone) {
  if (!speakerReady_ || recording_.load() || tone == core::audio::ChannelTone::Off) return;
  stopRequested_.store(true);
  AudioCmd cmd{};
  cmd.kind = CmdKind::ChanTone;
  cmd.arg = static_cast<uint8_t>(tone);
  cmd.ignoreMute = true;
  enqueue(cmd);
}

void AudioService::playSystemSound(core::audio::SystemSound snd, bool ignoreMute) {
  if (!speakerReady_ || recording_.load()) return;
  if (!ignoreMute && (silent_.load() || isQuietNow())) return;
  if (snd != core::audio::SystemSound::KeyClick) {
    stopRequested_.store(true);
  }
  AudioCmd cmd{};
  cmd.kind = CmdKind::SysSound;
  cmd.arg = static_cast<uint8_t>(snd);
  cmd.ignoreMute = ignoreMute;
  enqueue(cmd);
}

void AudioService::playBeep(uint16_t freqHz, uint16_t durationMs) {
  if (!speakerReady_ || recording_.load()) return;
  if (silent_.load() || isQuietNow()) return;
  AudioCmd cmd{};
  cmd.kind = CmdKind::CustomBeep;
  cmd.freqHz = freqHz < 100U ? 100U : (freqHz > 6000U ? 6000U : freqHz);
  cmd.durationMs = durationMs < 10U ? 10U : (durationMs > 2000U ? 2000U : durationMs);
  enqueue(cmd);
}

void AudioService::playKeyClick() {
  if (!speakerReady_ || bsp_ == nullptr || !bsp_->settings().keyClicks) return;
  if (silent_.load() || isQuietNow() || playing_.load() || recording_.load()) return;
  AudioCmd cmd{};
  cmd.kind = CmdKind::SysSound;
  cmd.arg = static_cast<uint8_t>(core::audio::SystemSound::KeyClick);
  enqueue(cmd);
}

core::Error AudioService::playWavFile(const char* sdPath) {
  if (!speakerReady_) return core::Error::HardwareFault;
  if (sdPath == nullptr || sdPath[0] != '/') return core::Error::InvalidArg;
  if (recording_.load()) return core::Error::BusBusy;
  stopRequested_.store(true);
  AudioCmd cmd{};
  cmd.kind = CmdKind::WavFile;
  cmd.ignoreMute = true;
  snprintf(cmd.path, sizeof(cmd.path), "%s", sdPath);
  enqueue(cmd);
  return core::Error::Ok;
}

void AudioService::stopPlayback() {
  stopRequested_.store(true);
}

core::Error AudioService::startRecording() {
  if (!initialized_) return core::Error::NotInitialized;
  if (!micDetected_) return core::Error::Unsupported;
  if (bsp_ == nullptr || !bsp_->storage().sdMounted()) return core::Error::NoMedia;
  if (recording_.load()) return core::Error::BusBusy;
  stopRequested_.store(true);
  AudioCmd cmd{};
  cmd.kind = CmdKind::StartRec;
  enqueue(cmd);
  return core::Error::Ok;
}

void AudioService::stopRecording() {
  stopRequested_.store(true);
}

size_t AudioService::listAudioFiles(AudioFileEntry* out, size_t maxCount) const {
  if (out == nullptr || maxCount == 0 || bsp_ == nullptr || !bsp_->storage().sdMounted()) {
    return 0;
  }
  size_t count = 0;
  bsp::SpiGuard guard(bsp_->spi(), 300);
  if (!guard.acquired()) return 0;

  static constexpr const char* kDirs[2] = {"/memos", "/sounds"};
  for (int d = 0; d < 2 && count < maxCount; ++d) {
    if (!SD.exists(kDirs[d])) continue;
    File dir = SD.open(kDirs[d]);
    if (!dir || !dir.isDirectory()) {
      if (dir) dir.close();
      continue;
    }
    File f = dir.openNextFile();
    while (f && count < maxCount) {
      if (!f.isDirectory()) {
        const char* raw = f.name();
        const char* base = std::strrchr(raw, '/');
        base = (base != nullptr) ? (base + 1) : raw;
        if (base[0] != '.' && hasWavExt(base)) {
          auto& e = out[count++];
          snprintf(e.name, sizeof(e.name), "%s", base);
          snprintf(e.fullPath, sizeof(e.fullPath), "%s/%s", kDirs[d], base);
          e.sizeBytes = static_cast<uint32_t>(f.size());
          e.isMemo = (d == 0);
        }
      }
      f.close();
      f = dir.openNextFile();
    }
    dir.close();
  }
  return count;
}

core::Error AudioService::deleteAudioFile(const char* sdPath) {
  if (sdPath == nullptr || sdPath[0] != '/' || std::strstr(sdPath, "..") != nullptr) {
    return core::Error::InvalidArg;
  }
  if (bsp_ == nullptr || !bsp_->storage().sdMounted()) return core::Error::NoMedia;
  if (playing_.load() && std::strcmp(activePath_, sdPath) == 0) {
    stopPlayback();
    delay(40);
  }
  bsp::SpiGuard guard(bsp_->spi(), 300);
  if (!guard.acquired()) return core::Error::BusBusy;
  const bool ok = SD.remove(sdPath);
  ++revision_;
  return ok ? core::Error::Ok : core::Error::NotFound;
}

bool AudioService::allocateNextMemoPath(char outPath[64]) const {
  if (bsp_ == nullptr || !bsp_->storage().sdMounted()) return false;
  bsp::SpiGuard guard(bsp_->spi(), 300);
  if (!guard.acquired()) return false;
  if (!SD.exists("/memos")) {
    SD.mkdir("/memos");
  }
  for (uint32_t i = 1; i <= 9999; ++i) {
    snprintf(outPath, 64, "/memos/memo_%04lu.wav", static_cast<unsigned long>(i));
    if (!SD.exists(outPath)) {
      return true;
    }
  }
  return false;
}

void AudioService::writeSilenceFlush() {
  if (txChan_ == nullptr) return;
  int16_t zeros[128]{};
  size_t written = 0;
  i2s_channel_write(txChan_, zeros, sizeof(zeros), &written, pdMS_TO_TICKS(40));
}

void AudioService::runTone(const AudioCmd& cmd) {
  if (txChan_ == nullptr) return;
  if (!cmd.ignoreMute && silent_.load()) return;
  const uint8_t pct = volumePct_.load();
  const uint8_t effPct = (cmd.ignoreMute && pct == 0U) ? 45U : pct;
  const uint16_t gain = core::audio::volumePctToGainQ15(effPct);
  if (gain == 0U) return;

  reconfigSpeakerRate(core::audio::kDefaultSampleRate);

  core::audio::ToneSynthesizer synth;
  if (cmd.kind == CmdKind::MsgTone) {
    synth.loadMessageTone(static_cast<core::audio::MessageTone>(cmd.arg),
                          core::audio::kDefaultSampleRate);
  } else if (cmd.kind == CmdKind::ChanTone) {
    synth.loadChannelTone(static_cast<core::audio::ChannelTone>(cmd.arg),
                          core::audio::kDefaultSampleRate);
  } else if (cmd.kind == CmdKind::CustomBeep) {
    synth.loadCustomBeep(cmd.freqHz, cmd.durationMs, core::audio::kDefaultSampleRate);
  } else {
    synth.loadSystemSound(static_cast<core::audio::SystemSound>(cmd.arg),
                          core::audio::kDefaultSampleRate);
  }

  int16_t mono[kToneChunkSamples];
  int16_t stereo[kToneChunkSamples * 2];

  playing_.store(true);
  stopRequested_.store(false);

  while (synth.isActive() && !stopRequested_.load()) {
    const size_t n = synth.render(mono, kToneChunkSamples, gain);
    if (n == 0) break;
    for (size_t i = 0; i < n; ++i) {
      stereo[i * 2] = mono[i];
      stereo[i * 2 + 1] = mono[i];
    }
    size_t written = 0;
    i2s_channel_write(txChan_, stereo, n * 2 * sizeof(int16_t), &written, pdMS_TO_TICKS(100));
  }

  writeSilenceFlush();
  playing_.store(false);
}

void AudioService::runWavFile(const char* path) {
  if (txChan_ == nullptr || bsp_ == nullptr || !bsp_->storage().sdMounted()) return;

  uint8_t hdr[128]{};
  size_t hdrRead = 0;
  {
    bsp::SpiGuard guard(bsp_->spi(), 300);
    if (!guard.acquired()) return;
    File f = SD.open(path, FILE_READ);
    if (!f || f.isDirectory()) {
      if (f) f.close();
      return;
    }
    hdrRead = f.read(hdr, sizeof(hdr));
    f.close();
  }

  core::audio::WavInfo info{};
  if (!core::audio::parseWavHeader(hdr, hdrRead, info) || info.dataSize == 0) {
    return;
  }

  if (!reconfigSpeakerRate(info.sampleRate)) {
    return;
  }

  const uint32_t blockAlign =
      static_cast<uint32_t>(info.channels) * static_cast<uint32_t>(info.bitsPerSample / 8U);
  if (blockAlign == 0 || blockAlign > 4U) {
    return;
  }
  const size_t maxRawBytes = kWavMaxFramesPerChunk * blockAlign;
  auto* raw = static_cast<uint8_t*>(allocWorkBuf(maxRawBytes));
  auto* stereo = static_cast<int16_t*>(allocWorkBuf(kWavMaxFramesPerChunk * 2U * sizeof(int16_t)));
  if (raw == nullptr || stereo == nullptr) {
    std::free(raw);
    std::free(stereo);
    return;
  }

  snprintf(activePath_, sizeof(activePath_), "%s", path);
  playing_.store(true);
  stopRequested_.store(false);
  ++revision_;

  uint32_t offset = info.dataOffset;
  uint32_t remaining = info.dataSize;

  while (remaining >= blockAlign && !stopRequested_.load()) {
    size_t want = remaining < maxRawBytes ? static_cast<size_t>(remaining) : maxRawBytes;
    want = (want / blockAlign) * blockAlign;
    size_t got = 0;
    {
      bsp::SpiGuard guard(bsp_->spi(), 200);
      if (guard.acquired()) {
        File f = SD.open(path, FILE_READ);
        if (f) {
          if (f.seek(offset)) {
            got = f.read(raw, want);
          }
          f.close();
        }
      }
    }
    if (got < blockAlign) break;
    got = (got / blockAlign) * blockAlign;
    offset += static_cast<uint32_t>(got);
    remaining -= static_cast<uint32_t>(got);

    const uint16_t gain = core::audio::volumePctToGainQ15(volumePct_.load());
    size_t outFrames = 0;

    if (info.bitsPerSample == 16 && info.channels == 1) {
      const size_t frames = got / 2U;
      const int16_t* src = reinterpret_cast<const int16_t*>(raw);
      for (size_t i = 0; i < frames; ++i) {
        const int16_t s = core::audio::applyGainQ15(src[i], gain);
        stereo[i * 2] = s;
        stereo[i * 2 + 1] = s;
      }
      outFrames = frames;
    } else if (info.bitsPerSample == 16 && info.channels == 2) {
      const size_t frames = got / 4U;
      const int16_t* src = reinterpret_cast<const int16_t*>(raw);
      for (size_t i = 0; i < frames * 2U; ++i) {
        stereo[i] = core::audio::applyGainQ15(src[i], gain);
      }
      outFrames = frames;
    } else if (info.bitsPerSample == 8 && info.channels == 1) {
      for (size_t i = 0; i < got; ++i) {
        const int16_t s16 = static_cast<int16_t>((static_cast<int>(raw[i]) - 128) << 8);
        const int16_t s = core::audio::applyGainQ15(s16, gain);
        stereo[i * 2] = s;
        stereo[i * 2 + 1] = s;
      }
      outFrames = got;
    } else if (info.bitsPerSample == 8 && info.channels == 2) {
      const size_t frames = got / 2U;
      for (size_t i = 0; i < frames * 2U; ++i) {
        const int16_t s16 = static_cast<int16_t>((static_cast<int>(raw[i]) - 128) << 8);
        stereo[i] = core::audio::applyGainQ15(s16, gain);
      }
      outFrames = frames;
    }

    if (outFrames > 0) {
      size_t written = 0;
      i2s_channel_write(txChan_, stereo, outFrames * 2U * sizeof(int16_t), &written,
                        pdMS_TO_TICKS(200));
    }
  }

  std::free(raw);
  std::free(stereo);
  writeSilenceFlush();
  reconfigSpeakerRate(core::audio::kDefaultSampleRate);
  activePath_[0] = '\0';
  playing_.store(false);
  ++revision_;
}

void AudioService::runRecording() {
  if (!micDetected_ || bsp_ == nullptr || !bsp_->storage().sdMounted()) return;

  char path[64]{};
  if (!allocateNextMemoPath(path)) return;

  if (!startMicI2s() || !powerUpEs7210()) {
    stopMicI2s();
    powerDownEs7210();
    return;
  }

  // Write placeholder 44-byte WAV header
  uint8_t hdr[44]{};
  core::audio::writeWavHeader(hdr, core::audio::kDefaultSampleRate, 1, 16, 0);
  bool created = false;
  {
    bsp::SpiGuard guard(bsp_->spi(), 300);
    if (guard.acquired()) {
      File f = SD.open(path, FILE_WRITE);
      if (f) {
        created = (f.write(hdr, sizeof(hdr)) == sizeof(hdr));
        f.close();
      }
    }
  }
  if (!created) {
    stopMicI2s();
    powerDownEs7210();
    return;
  }

  auto* stereoIn = static_cast<int16_t*>(allocWorkBuf(512U * sizeof(int16_t)));
  auto* recBuf = static_cast<int16_t*>(allocWorkBuf(kRecFlushSamples * sizeof(int16_t)));
  if (stereoIn == nullptr || recBuf == nullptr) {
    std::free(stereoIn);
    std::free(recBuf);
    stopMicI2s();
    powerDownEs7210();
    return;
  }

  snprintf(activePath_, sizeof(activePath_), "%s", path);
  recording_.store(true);
  stopRequested_.store(false);
  recordElapsedMs_.store(0);
  liveVuPct_.store(0);
  ++revision_;

  size_t recQueued = 0;
  uint32_t dataBytes = 0;
  float dcPrevX = 0.0f;
  float dcPrevY = 0.0f;
  const uint32_t startMs = millis();

  auto flushRecBuf = [&]() {
    if (recQueued == 0) return;
    bsp::SpiGuard guard(bsp_->spi(), 300);
    if (guard.acquired()) {
      File f = SD.open(path, FILE_APPEND);
      if (f) {
        const size_t n =
            f.write(reinterpret_cast<const uint8_t*>(recBuf), recQueued * sizeof(int16_t));
        dataBytes += static_cast<uint32_t>(n);
        f.close();
      }
    }
    recQueued = 0;
  };

  while (!stopRequested_.load()) {
    const uint32_t elapsed = millis() - startMs;
    recordElapsedMs_.store(elapsed);
    if (elapsed >= kMaxRecordSec * 1000U) break;

    size_t bytesRead = 0;
    if (i2s_channel_read(rxChan_, stereoIn, 512U * sizeof(int16_t), &bytesRead,
                         pdMS_TO_TICKS(100)) != ESP_OK ||
        bytesRead < 4) {
      continue;
    }

    const size_t frames = bytesRead / 4U;
    size_t vuStart = recQueued;
    for (size_t i = 0; i < frames; ++i) {
      // T-Deck Plus onboard mic is wired to ES7210 MIC1 (I2S left slot)
      const float x = static_cast<float>(stereoIn[i * 2]);
      const float y = x - dcPrevX + 0.992f * dcPrevY;
      dcPrevX = x;
      dcPrevY = y;
      int32_t s = static_cast<int32_t>(y);
      if (s > 32767) s = 32767;
      if (s < -32768) s = -32768;
      recBuf[recQueued++] = static_cast<int16_t>(s);
      if (recQueued >= kRecFlushSamples) {
        if (recQueued > vuStart) {
          liveVuPct_.store(core::audio::computeVuLevelPct(recBuf + vuStart, recQueued - vuStart));
        }
        flushRecBuf();
        vuStart = 0;
      }
    }
    if (recQueued > vuStart) {
      liveVuPct_.store(core::audio::computeVuLevelPct(recBuf + vuStart, recQueued - vuStart));
    }
  }

  flushRecBuf();
  std::free(stereoIn);
  std::free(recBuf);

  // Finalize WAV header with real dataBytes
  core::audio::writeWavHeader(hdr, core::audio::kDefaultSampleRate, 1, 16, dataBytes);
  {
    bsp::SpiGuard guard(bsp_->spi(), 300);
    if (guard.acquired()) {
      File f = SD.open(path, "r+");
      if (f) {
        f.seek(0);
        f.write(hdr, sizeof(hdr));
        f.close();
      }
    }
  }

  stopMicI2s();
  powerDownEs7210();
  liveVuPct_.store(0);
  activePath_[0] = '\0';
  recording_.store(false);
  ++revision_;
}

void AudioService::workerEntry(void* arg) {
  auto* self = static_cast<AudioService*>(arg);
  if (self != nullptr) {
    self->workerLoop();
  }
  vTaskDelete(nullptr);
}

void AudioService::workerLoop() {
  AudioCmd cmd{};
  while (true) {
    if (xQueueReceive(cmdQueue_, &cmd, portMAX_DELAY) != pdTRUE) {
      continue;
    }
    switch (cmd.kind) {
      case CmdKind::MsgTone:
      case CmdKind::ChanTone:
      case CmdKind::SysSound:
      case CmdKind::CustomBeep:
        runTone(cmd);
        break;
      case CmdKind::WavFile:
        runWavFile(cmd.path);
        break;
      case CmdKind::StartRec:
        runRecording();
        break;
      case CmdKind::Stop:
      case CmdKind::StopRec:
        stopRequested_.store(true);
        break;
    }
  }
}

}  // namespace lily::audio
