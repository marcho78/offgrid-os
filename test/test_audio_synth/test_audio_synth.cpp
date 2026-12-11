#include <unity.h>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include "lily/core/audio_synth.hpp"

using namespace lily::core::audio;

void test_audio_config_defaults_and_sanitize() {
  AudioConfig cfg = defaultAudioConfig();
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(MessageTone::Chirp),
                          static_cast<uint8_t>(cfg.msgTone));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(ChannelTone::SoftPing),
                          static_cast<uint8_t>(cfg.channelTone));
  TEST_ASSERT_EQUAL_UINT8(22, cfg.quietStartHour);
  TEST_ASSERT_EQUAL_UINT8(7, cfg.quietEndHour);

  cfg.msgTone = static_cast<MessageTone>(99);
  cfg.channelTone = static_cast<ChannelTone>(99);
  cfg.quietStartHour = 40;
  cfg.quietEndHour = 25;
  AudioConfig clean = sanitizeAudioConfig(cfg);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(MessageTone::Chirp),
                          static_cast<uint8_t>(clean.msgTone));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(ChannelTone::SoftPing),
                          static_cast<uint8_t>(clean.channelTone));
  TEST_ASSERT_EQUAL_UINT8(22, clean.quietStartHour);
  TEST_ASSERT_EQUAL_UINT8(7, clean.quietEndHour);

  // Bad schema resets to defaults
  cfg.schemaVersion = 999;
  cfg.symbolLock = false;
  AudioConfig reset = sanitizeAudioConfig(cfg);
  TEST_ASSERT_TRUE(reset.symbolLock);
}

void test_volume_curve_and_quiet_hours() {
  TEST_ASSERT_EQUAL_UINT16(0, volumePctToGainQ15(0));
  TEST_ASSERT_EQUAL_UINT16(32767, volumePctToGainQ15(100));
  uint16_t prev = 0;
  for (uint8_t p = 5; p <= 100; p += 5) {
    const uint16_t g = volumePctToGainQ15(p);
    TEST_ASSERT_TRUE(g > prev);
    prev = g;
  }
  // Perceptual curve: 50% volume should be quieter than linear 16384
  TEST_ASSERT_TRUE(volumePctToGainQ15(50) < 12000);

  // Overnight wraparound 22:00 -> 07:00
  TEST_ASSERT_TRUE(isInQuietHours(22, 22, 7));
  TEST_ASSERT_TRUE(isInQuietHours(23, 22, 7));
  TEST_ASSERT_TRUE(isInQuietHours(0, 22, 7));
  TEST_ASSERT_TRUE(isInQuietHours(6, 22, 7));
  TEST_ASSERT_FALSE(isInQuietHours(7, 22, 7));
  TEST_ASSERT_FALSE(isInQuietHours(14, 22, 7));
  TEST_ASSERT_FALSE(isInQuietHours(21, 22, 7));

  // Daytime window 09:00 -> 17:00
  TEST_ASSERT_TRUE(isInQuietHours(12, 9, 17));
  TEST_ASSERT_FALSE(isInQuietHours(18, 9, 17));
}

void test_tone_synthesizer_generates_clean_enveloped_pcm() {
  ToneSynthesizer synth;
  const uint16_t gain = volumePctToGainQ15(80);

  // Message tone Chirp renders non-zero audio and decays smoothly to ~0 at end
  synth.loadMessageTone(MessageTone::Chirp, 16000);
  TEST_ASSERT_TRUE(synth.isActive());
  int16_t buf[512];
  size_t total = 0;
  int32_t peak = 0;
  int16_t lastSample = 0;
  while (synth.isActive()) {
    const size_t n = synth.render(buf, 512, gain);
    if (n == 0) break;
    total += n;
    for (size_t i = 0; i < n; ++i) {
      const int32_t a = std::abs(static_cast<int32_t>(buf[i]));
      if (a > peak) peak = a;
    }
    lastSample = buf[n - 1];
  }
  TEST_ASSERT_TRUE(total >= 3500 && total <= 4500);  // ~250 ms at 16 kHz
  TEST_ASSERT_TRUE(peak > 3000);
  TEST_ASSERT_TRUE(std::abs(static_cast<int32_t>(lastSample)) < 300);  // Zero-pop tail

  // Off produces zero samples
  synth.loadMessageTone(MessageTone::Off, 16000);
  TEST_ASSERT_FALSE(synth.isActive());

  // KeyClick is ultra-short (~11 ms = ~176 samples)
  synth.loadSystemSound(SystemSound::KeyClick, 16000);
  size_t clickLen = synth.render(buf, 512, gain);
  TEST_ASSERT_TRUE(clickLen >= 140 && clickLen <= 200);
  TEST_ASSERT_FALSE(synth.isActive());

  // TestTone renders full 4-note arpeggio (~480 ms)
  synth.loadSystemSound(SystemSound::TestTone, 16000);
  size_t testTotal = 0;
  while (synth.isActive()) {
    testTotal += synth.render(buf, 512, gain);
  }
  TEST_ASSERT_TRUE(testTotal >= 7000 && testTotal <= 8200);
}

void test_wav_header_roundtrip_and_vu_meter() {
  uint8_t hdr[44]{};
  writeWavHeader(hdr, 16000, 1, 16, 32000);

  WavInfo info{};
  TEST_ASSERT_TRUE(parseWavHeader(hdr, sizeof(hdr), info));
  TEST_ASSERT_EQUAL_UINT32(16000, info.sampleRate);
  TEST_ASSERT_EQUAL_UINT16(1, info.channels);
  TEST_ASSERT_EQUAL_UINT16(16, info.bitsPerSample);
  TEST_ASSERT_EQUAL_UINT32(44, info.dataOffset);
  TEST_ASSERT_EQUAL_UINT32(32000, info.dataSize);
  TEST_ASSERT_EQUAL_UINT32(1000, info.durationMs());

  // Reject non-WAV / bad audio format
  hdr[0] = 'X';
  TEST_ASSERT_FALSE(parseWavHeader(hdr, sizeof(hdr), info));

  // VU meter: silence -> 0, loud sine -> > 80
  int16_t silence[64]{};
  TEST_ASSERT_EQUAL_UINT8(0, computeVuLevelPct(silence, 64));

  int16_t loud[64]{};
  for (size_t i = 0; i < 64; ++i) {
    loud[i] = static_cast<int16_t>(26000.0 * std::sin(kTwoPi * static_cast<double>(i) / 16.0));
  }
  TEST_ASSERT_TRUE(computeVuLevelPct(loud, 64) >= 85);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_audio_config_defaults_and_sanitize);
  RUN_TEST(test_volume_curve_and_quiet_hours);
  RUN_TEST(test_tone_synthesizer_generates_clean_enveloped_pcm);
  RUN_TEST(test_wav_header_roundtrip_and_vu_meter);
  return UNITY_END();
}
