# Implementation Plan: `audio-input` (Module 6)

## Architecture Summary
Module 6 activates the LILYGO T-Deck Plus's speaker (`MAX98357A` I2S0), on-demand microphone (`ES7210` I2C `0x40` + I2S1), and full physical keyboard & trackball tuning UI while keeping `loopTask` non-blocking and `GPIO 0` untouched:

1. **Portable DSP & WAV Layer (`lib/core/include/lily/core/audio_synth.hpp`):**
   - Pure C++17 `AudioConfig` (`msgTone`, `channelTone`, `quietStartHour`, `quietEndHour`, `keyRepeatPreset`, `symbolLock`).
   - Logarithmic volume Q15 gain curve (`volumePctToGainQ15`), overnight-safe `isInQuietHours`, enveloped multi-note `ToneSynthesizer` (16 kHz 16-bit PCM with smooth attack/release ramps — zero DC pop), RIFF PCM WAV header parser/writer (`parseWavHeader`, `writeWavHeader`), and peak/RMS VU level meter (`computeVuLevelPct`).
2. **Real-Time Audio Runtime (`lib/audio_input`):**
   - `AudioService` drives `MAX98357A` (`GPIO 5 WS / GPIO 7 BCK / GPIO 6 DOUT`) over ESP-IDF `driver/i2s_std.h` on **I2S0** via a dedicated Core 0 FreeRTOS playback task (`4 KB` stack) fed by a command queue — never blocking LVGL!
   - Streams SD `.wav` files (`/memos/`, `/sounds/`) in 2 KB chunks, holding `bsp::SpiGuard` strictly during each SD read.
   - On-demand `ES7210` ADC driver (`I2C 0x40` + **I2S1** `GPIO 48/47/21/14`): powers on and installs I2S1 RX only while actively recording a voice memo to `/memos/memo_NNNN.wav`, then finalizes the 44-byte WAV header and puts `ES7210` back to low-power standby.
3. **Apple + Material 3 Screens (`lib/audio_input/src/audio_screens.cpp`):**
   - `SoundScreen` (`08_sound.html` 1:1): `VerticalVolumePill`, live-previewable `Message tone` & `Channel tone` pickers, `Key clicks`, `Quiet hours`, pink `Play test tone` pill, and `Memos` header button.
   - `VoiceMemosScreen` (`ScreenId::VoiceMemos`): live VU meter, `Record [R]` / `Stop`, scrollable `/memos/*.wav` & `/sounds/*.wav` player/manager.
   - `KeyboardTrackballScreen` (`11_keyboard_trackball.html` 1:1): live `Test area` (`Last key` keycap + `0xXX` mono hex readout + real `lv_textarea`), live ESP32-C3 backlight slider & timeout, typing switches, and live trackball speed/accel/hold tuning.

## Task Breakdown
1. **Task 1 (TDD):** Portable `audio_synth.hpp` + `test_audio_synth` unit tests (`pio test -e native`, `-Wall -Wextra -Werror`).
2. **Task 2:** `AudioService` runtime (`MAX98357A` I2S0 worker task, SD WAV streaming, on-demand `ES7210` I2S1 recorder, NVS `"audio_v1"`) + `ShellHooks::onSilentChanged` / `onKeyPressed` + `ScreenId::VoiceMemos`.
3. **Task 3:** `SoundScreen`, `VoiceMemosScreen`, `KeyboardTrackballScreen`, full OS wiring in `src/main.cpp` (incoming mesh alerts, key clicks, Quick Controls Silent, GPS quiet-hours clock), flash & live hardware verification on `/dev/ttyACM0`.
