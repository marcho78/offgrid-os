#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace lily::core::audio {

inline constexpr uint32_t kDefaultSampleRate = 16000U;
inline constexpr double kTwoPi = 6.28318530717958647692;

enum class MessageTone : uint8_t {
  Chirp = 0,
  Pulse = 1,
  Sonar = 2,
  Triad = 3,
  Off = 4,
};

enum class ChannelTone : uint8_t {
  SoftPing = 0,
  Tick = 1,
  Drop = 2,
  Bell = 3,
  Off = 4,
};

enum class SystemSound : uint8_t {
  KeyClick = 0,
  TxBlip = 1,
  GpsLock = 2,
  TestTone = 3,
};

enum class KeyRepeatPreset : uint8_t {
  Off = 0,
  Fast = 1,    // 300 ms · 25/s
  Normal = 2,  // 400 ms · 25/s
  Slow = 3,    // 600 ms · 15/s
};

struct AudioConfig {
  static constexpr uint16_t kSchemaVersion = 1;

  uint16_t schemaVersion = kSchemaVersion;
  MessageTone msgTone = MessageTone::Chirp;
  ChannelTone channelTone = ChannelTone::SoftPing;
  uint8_t quietStartHour = 22;  // 22:00
  uint8_t quietEndHour = 7;     // 07:00
  KeyRepeatPreset keyRepeat = KeyRepeatPreset::Normal;
  bool symbolLock = true;
};

inline AudioConfig defaultAudioConfig() {
  return AudioConfig{};
}

inline AudioConfig sanitizeAudioConfig(AudioConfig cfg) {
  if (cfg.schemaVersion != AudioConfig::kSchemaVersion) {
    return defaultAudioConfig();
  }
  if (static_cast<uint8_t>(cfg.msgTone) > static_cast<uint8_t>(MessageTone::Off)) {
    cfg.msgTone = MessageTone::Chirp;
  }
  if (static_cast<uint8_t>(cfg.channelTone) > static_cast<uint8_t>(ChannelTone::Off)) {
    cfg.channelTone = ChannelTone::SoftPing;
  }
  if (cfg.quietStartHour > 23U) cfg.quietStartHour = 22U;
  if (cfg.quietEndHour > 23U) cfg.quietEndHour = 7U;
  if (static_cast<uint8_t>(cfg.keyRepeat) > static_cast<uint8_t>(KeyRepeatPreset::Slow)) {
    cfg.keyRepeat = KeyRepeatPreset::Normal;
  }
  return cfg;
}

inline const char* messageToneName(MessageTone t) {
  switch (t) {
    case MessageTone::Chirp:
      return "Chirp";
    case MessageTone::Pulse:
      return "Pulse";
    case MessageTone::Sonar:
      return "Sonar";
    case MessageTone::Triad:
      return "Triad";
    case MessageTone::Off:
      return "Off";
  }
  return "Chirp";
}

inline const char* channelToneName(ChannelTone t) {
  switch (t) {
    case ChannelTone::SoftPing:
      return "Soft ping";
    case ChannelTone::Tick:
      return "Tick";
    case ChannelTone::Drop:
      return "Drop";
    case ChannelTone::Bell:
      return "Bell";
    case ChannelTone::Off:
      return "Off";
  }
  return "Soft ping";
}

inline const char* keyRepeatLabel(KeyRepeatPreset p) {
  switch (p) {
    case KeyRepeatPreset::Off:
      return "Off";
    case KeyRepeatPreset::Fast:
      return "300 ms · 25/s";
    case KeyRepeatPreset::Normal:
      return "400 ms · 25/s";
    case KeyRepeatPreset::Slow:
      return "600 ms · 15/s";
  }
  return "400 ms · 25/s";
}

// Perceptual quadratic/logarithmic volume curve: 0% -> 0, 100% -> 32767 (Q15)
inline uint16_t volumePctToGainQ15(uint8_t pct) {
  if (pct == 0U) return 0U;
  if (pct >= 100U) return 32767U;
  const double norm = static_cast<double>(pct) / 100.0;
  // Blend quadratic + linear so low volumes (10-30%) stay audible yet smooth
  const double curved = norm * norm * 0.85 + norm * 0.15;
  const long q15 = std::lround(curved * 32767.0);
  if (q15 < 1) return 1U;
  if (q15 > 32767) return 32767U;
  return static_cast<uint16_t>(q15);
}

inline int16_t applyGainQ15(int16_t sample, uint16_t gainQ15) {
  const int32_t scaled = (static_cast<int32_t>(sample) * static_cast<int32_t>(gainQ15)) >> 15;
  if (scaled > 32767) return 32767;
  if (scaled < -32768) return -32768;
  return static_cast<int16_t>(scaled);
}

// Handles both overnight quiet ranges (e.g. 22..07) and daytime ranges (e.g. 09..17)
inline bool isInQuietHours(uint8_t localHour, uint8_t startHour, uint8_t endHour) {
  if (localHour > 23U || startHour > 23U || endHour > 23U) return false;
  if (startHour == endHour) return false;
  if (startHour > endHour) {
    return (localHour >= startHour) || (localHour < endHour);
  }
  return (localHour >= startHour) && (localHour < endHour);
}

// ---------- Multi-Segment Enveloped Tone Synthesizer (Zero DC Pop) ----------

struct ToneNote {
  float startHz = 0.0f;    // 0 = silence gap
  float endHz = 0.0f;      // linear pitch sweep from startHz -> endHz
  uint16_t durationMs = 0;
  float amplitude = 0.7f;  // 0.0 .. 1.0
  float decayRate = 8.0f;  // exponential decay constant (1/sec)
  float harmonic2 = 0.16f; // subtle 2nd harmonic warmth
};

class ToneSynthesizer {
 public:
  static constexpr size_t kMaxNotes = 6;

  void reset() {
    noteCount_ = 0;
    noteIdx_ = 0;
    sampleInNote_ = 0;
    phase_ = 0.0;
    active_ = false;
  }

  void loadMessageTone(MessageTone tone, uint32_t sampleRate = kDefaultSampleRate) {
    reset();
    sampleRate_ = sampleRate > 0 ? sampleRate : kDefaultSampleRate;
    switch (tone) {
      case MessageTone::Chirp:
        addNote(784.0f, 784.0f, 85, 0.72f, 9.0f, 0.16f);
        addNote(1046.5f, 1046.5f, 165, 0.80f, 7.5f, 0.18f);
        break;
      case MessageTone::Pulse:
        addNote(659.25f, 659.25f, 75, 0.72f, 11.0f, 0.12f);
        addNote(0.0f, 0.0f, 25, 0.0f, 0.0f, 0.0f);
        addNote(987.77f, 987.77f, 145, 0.78f, 8.5f, 0.16f);
        break;
      case MessageTone::Sonar:
        addNote(880.0f, 880.0f, 120, 0.78f, 9.0f, 0.10f);
        addNote(0.0f, 0.0f, 70, 0.0f, 0.0f, 0.0f);
        addNote(880.0f, 880.0f, 150, 0.36f, 8.0f, 0.08f);
        break;
      case MessageTone::Triad:
        addNote(523.25f, 523.25f, 75, 0.65f, 8.0f, 0.15f);
        addNote(659.25f, 659.25f, 75, 0.72f, 8.0f, 0.15f);
        addNote(783.99f, 783.99f, 155, 0.80f, 7.0f, 0.18f);
        break;
      case MessageTone::Off:
        return;
    }
    active_ = (noteCount_ > 0);
  }

  void loadChannelTone(ChannelTone tone, uint32_t sampleRate = kDefaultSampleRate) {
    reset();
    sampleRate_ = sampleRate > 0 ? sampleRate : kDefaultSampleRate;
    switch (tone) {
      case ChannelTone::SoftPing:
        addNote(698.46f, 698.46f, 130, 0.58f, 10.0f, 0.10f);
        break;
      case ChannelTone::Tick:
        addNote(1250.0f, 1150.0f, 22, 0.55f, 45.0f, 0.08f);
        addNote(0.0f, 0.0f, 28, 0.0f, 0.0f, 0.0f);
        addNote(1550.0f, 1450.0f, 24, 0.45f, 45.0f, 0.08f);
        break;
      case ChannelTone::Drop:
        addNote(520.0f, 980.0f, 115, 0.64f, 11.0f, 0.12f);
        break;
      case ChannelTone::Bell:
        addNote(1046.5f, 1046.5f, 190, 0.68f, 7.5f, 0.25f);
        break;
      case ChannelTone::Off:
        return;
    }
    active_ = (noteCount_ > 0);
  }

  void loadSystemSound(SystemSound snd, uint32_t sampleRate = kDefaultSampleRate) {
    reset();
    sampleRate_ = sampleRate > 0 ? sampleRate : kDefaultSampleRate;
    switch (snd) {
      case SystemSound::KeyClick:
        addNote(1750.0f, 1200.0f, 11, 0.34f, 140.0f, 0.05f);
        break;
      case SystemSound::TxBlip:
        addNote(880.0f, 1320.0f, 65, 0.55f, 14.0f, 0.12f);
        break;
      case SystemSound::GpsLock:
        addNote(587.33f, 587.33f, 90, 0.68f, 9.0f, 0.16f);
        addNote(880.0f, 880.0f, 175, 0.78f, 7.0f, 0.18f);
        break;
      case SystemSound::TestTone:
        addNote(523.25f, 523.25f, 95, 0.65f, 7.0f, 0.18f);
        addNote(659.25f, 659.25f, 95, 0.72f, 7.0f, 0.18f);
        addNote(783.99f, 783.99f, 95, 0.76f, 7.0f, 0.18f);
        addNote(1046.5f, 1046.5f, 195, 0.82f, 6.0f, 0.20f);
        break;
    }
    active_ = (noteCount_ > 0);
  }

  void loadCustomBeep(uint16_t freqHz, uint16_t durationMs,
                      uint32_t sampleRate = kDefaultSampleRate) {
    reset();
    sampleRate_ = sampleRate > 0 ? sampleRate : kDefaultSampleRate;
    const float hz = static_cast<float>(freqHz < 100U ? 100U : (freqHz > 6000U ? 6000U : freqHz));
    const uint16_t ms = durationMs < 10U ? 10U : (durationMs > 2000U ? 2000U : durationMs);
    addNote(hz, hz, ms, 0.72f, 0.3f, 0.05f);
    active_ = (noteCount_ > 0);
  }

  bool isActive() const { return active_; }

  // Renders up to `maxSamples` mono 16-bit samples scaled by `gainQ15`. Returns samples written.
  size_t render(int16_t* out, size_t maxSamples, uint16_t gainQ15) {
    if (!active_ || out == nullptr || maxSamples == 0) return 0;

    size_t written = 0;
    const double invSr = 1.0 / static_cast<double>(sampleRate_);
    const uint32_t attackSamples = (sampleRate_ * 4U) / 1000U;  // 4 ms anti-pop ramp
    const uint32_t releaseSamples = (sampleRate_ * 6U) / 1000U; // 6 ms clean tail fade

    while (written < maxSamples && noteIdx_ < noteCount_) {
      const ToneNote& n = notes_[noteIdx_];
      const uint32_t totalSamples =
          static_cast<uint32_t>((static_cast<uint64_t>(n.durationMs) * sampleRate_) / 1000ULL);

      if (totalSamples == 0 || sampleInNote_ >= totalSamples) {
        ++noteIdx_;
        sampleInNote_ = 0;
        phase_ = 0.0;
        continue;
      }

      const double t = static_cast<double>(sampleInNote_) * invSr;
      const double frac = static_cast<double>(sampleInNote_) / static_cast<double>(totalSamples);

      int16_t s = 0;
      if (n.startHz > 1.0f && n.amplitude > 0.0f) {
        const double hz = static_cast<double>(n.startHz) +
                          (static_cast<double>(n.endHz) - static_cast<double>(n.startHz)) * frac;
        phase_ += kTwoPi * hz * invSr;
        if (phase_ >= kTwoPi) phase_ -= kTwoPi;

        double env = std::exp(-static_cast<double>(n.decayRate) * t);
        if (attackSamples > 0 && sampleInNote_ < attackSamples) {
          env *= static_cast<double>(sampleInNote_) / static_cast<double>(attackSamples);
        }
        const uint32_t rem = totalSamples - 1U - sampleInNote_;
        if (releaseSamples > 0 && rem < releaseSamples) {
          env *= static_cast<double>(rem) / static_cast<double>(releaseSamples);
        }

        const double wave = std::sin(phase_) + static_cast<double>(n.harmonic2) * std::sin(2.0 * phase_);
        const double norm = 1.0 + static_cast<double>(n.harmonic2);
        const double raw = (wave / norm) * static_cast<double>(n.amplitude) * env * 28000.0;
        long clamped = std::lround(raw);
        if (clamped > 32767) clamped = 32767;
        if (clamped < -32768) clamped = -32768;
        s = applyGainQ15(static_cast<int16_t>(clamped), gainQ15);
      }

      out[written++] = s;
      ++sampleInNote_;
    }

    if (noteIdx_ >= noteCount_) {
      active_ = false;
    }
    return written;
  }

 private:
  void addNote(float startHz,
               float endHz,
               uint16_t durationMs,
               float amp,
               float decayRate,
               float harm2) {
    if (noteCount_ < kMaxNotes) {
      notes_[noteCount_++] = ToneNote{startHz, endHz, durationMs, amp, decayRate, harm2};
    }
  }

  ToneNote notes_[kMaxNotes]{};
  size_t noteCount_ = 0;
  size_t noteIdx_ = 0;
  uint32_t sampleInNote_ = 0;
  uint32_t sampleRate_ = kDefaultSampleRate;
  double phase_ = 0.0;
  bool active_ = false;
};

// ---------- Standard RIFF PCM WAV Header Parser & Writer ----------

struct WavInfo {
  uint32_t sampleRate = 16000;
  uint16_t channels = 1;
  uint16_t bitsPerSample = 16;
  uint32_t dataOffset = 44;
  uint32_t dataSize = 0;

  uint32_t durationMs() const {
    const uint32_t bps = sampleRate * channels * (bitsPerSample / 8U);
    if (bps == 0) return 0;
    return static_cast<uint32_t>((static_cast<uint64_t>(dataSize) * 1000ULL) / bps);
  }
};

namespace detail {

inline uint16_t readLe16(const uint8_t* p) {
  return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

inline uint32_t readLe32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
         (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

inline void writeLe16(uint8_t* p, uint16_t v) {
  p[0] = static_cast<uint8_t>(v & 0xFFU);
  p[1] = static_cast<uint8_t>((v >> 8) & 0xFFU);
}

inline void writeLe32(uint8_t* p, uint32_t v) {
  p[0] = static_cast<uint8_t>(v & 0xFFU);
  p[1] = static_cast<uint8_t>((v >> 8) & 0xFFU);
  p[2] = static_cast<uint8_t>((v >> 16) & 0xFFU);
  p[3] = static_cast<uint8_t>((v >> 24) & 0xFFU);
}

}  // namespace detail

// Parses standard PCM WAV header (handles extra metadata chunks before 'data')
inline bool parseWavHeader(const uint8_t* hdr, size_t len, WavInfo& out) {
  if (hdr == nullptr || len < 44) return false;
  if (std::memcmp(hdr, "RIFF", 4) != 0 || std::memcmp(hdr + 8, "WAVE", 4) != 0) {
    return false;
  }

  bool gotFmt = false;
  bool gotData = false;
  size_t off = 12;

  while (off + 8 <= len) {
    const uint32_t chunkSize = detail::readLe32(hdr + off + 4);
    if (std::memcmp(hdr + off, "fmt ", 4) == 0) {
      if (chunkSize < 16 || off + 8 + 16 > len) return false;
      const uint16_t audioFmt = detail::readLe16(hdr + off + 8);
      const uint16_t ch = detail::readLe16(hdr + off + 10);
      const uint32_t sr = detail::readLe32(hdr + off + 12);
      const uint16_t bits = detail::readLe16(hdr + off + 22);
      if (audioFmt != 1U) return false;  // PCM only
      if (ch < 1U || ch > 2U) return false;
      if (sr < 8000U || sr > 48000U) return false;
      if (bits != 8U && bits != 16U) return false;
      out.channels = ch;
      out.sampleRate = sr;
      out.bitsPerSample = bits;
      gotFmt = true;
    } else if (std::memcmp(hdr + off, "data", 4) == 0) {
      out.dataOffset = static_cast<uint32_t>(off + 8);
      out.dataSize = chunkSize;
      gotData = true;
      break;
    }
    const size_t step = 8U + static_cast<size_t>(chunkSize) + (chunkSize & 1U);
    if (step < 8U || off + step > len) break;
    off += step;
  }

  return gotFmt && gotData;
}

inline void writeWavHeader(uint8_t out44[44],
                           uint32_t sampleRate,
                           uint16_t channels,
                           uint16_t bitsPerSample,
                           uint32_t dataBytes) {
  std::memcpy(out44 + 0, "RIFF", 4);
  detail::writeLe32(out44 + 4, 36U + dataBytes);
  std::memcpy(out44 + 8, "WAVE", 4);
  std::memcpy(out44 + 12, "fmt ", 4);
  detail::writeLe32(out44 + 16, 16U);
  detail::writeLe16(out44 + 20, 1U);  // PCM
  detail::writeLe16(out44 + 22, channels);
  detail::writeLe32(out44 + 24, sampleRate);
  const uint16_t blockAlign = static_cast<uint16_t>(channels * (bitsPerSample / 8U));
  detail::writeLe32(out44 + 28, sampleRate * blockAlign);
  detail::writeLe16(out44 + 32, blockAlign);
  detail::writeLe16(out44 + 34, bitsPerSample);
  std::memcpy(out44 + 36, "data", 4);
  detail::writeLe32(out44 + 40, dataBytes);
}

// Computes perceptual VU meter percentage (0..100) from 16-bit PCM block
inline uint8_t computeVuLevelPct(const int16_t* samples, size_t count) {
  if (samples == nullptr || count == 0) return 0U;
  double sumSq = 0.0;
  for (size_t i = 0; i < count; ++i) {
    const double s = static_cast<double>(samples[i]) / 32768.0;
    sumSq += s * s;
  }
  const double rms = std::sqrt(sumSq / static_cast<double>(count));
  if (rms <= 0.001) return 0U;
  // Map -54 dBFS .. -3 dBFS cleanly to 0..100%
  const double db = 20.0 * std::log10(rms);
  const double pct = (db + 54.0) * (100.0 / 51.0);
  if (pct <= 0.0) return 0U;
  if (pct >= 100.0) return 100U;
  return static_cast<uint8_t>(std::lround(pct));
}

}  // namespace lily::core::audio
