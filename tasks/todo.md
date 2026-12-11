# Task List: `audio-input` (Module 6)

Commit discipline: **Implement → Test → Verify → Commit on `main` → Next task.**

---

## Task 1: Portable Audio Synth, Volume Curve, Quiet Hours & WAV Codec (TDD)

**Description:** Using red-green-refactor TDD, create pure C++17 `audio_synth.hpp` in `lib/core` with `AudioConfig`, perceptual logarithmic volume curve, overnight-safe `isInQuietHours`, multi-note enveloped 16 kHz PCM `ToneSynthesizer`, standard RIFF PCM WAV header parser/writer, and live VU meter helper.

**Acceptance criteria:**
- [x] `test_audio_synth` verifies `AudioConfig` defaults/sanitization, monotonic log volume curve (`0%` = 0, `100%` = 32767), `isInQuietHours` overnight wrap (`22:00–07:00`), enveloped tone generation for all Message/Channel/System tones (non-zero peak, clean zero decay), WAV header roundtrip + corrupt-header rejection, and VU level calculation
- [x] `pio test -e native` passes all tests cleanly with zero warnings (`-Wall -Wextra -Werror`)

**Verification:**
- [x] Tests pass: `pio test -e native` (test_audio_synth 4/4 passed)

**Files likely touched:**
- `lib/core/include/lily/core/audio_synth.hpp`
- `test/test_audio_synth/test_audio_synth.cpp`

---

## Task 2: `AudioService` Runtime (`MAX98357A` I2S0 + On-Demand `ES7210` Mic) & Shell Hooks

**Description:** Create `lib/audio_input` (`library.json`, `audio_service.hpp`, `audio_service.cpp`) with Core 0 FreeRTOS I2S0 playback task, lock-minimal SD WAV streaming, on-demand `ES7210` I²C `0x40` + I2S1 WAV voice memo recorder, NVS `"audio_v1"` persistence; add `ScreenId::VoiceMemos`, `ShellHooks::onSilentChanged`, and `ShellHooks::onKeyPressed`.

**Acceptance criteria:**
- [x] `AudioService` compiles cleanly on ESP32-S3 with ESP-IDF `driver/i2s_std.h` (`I2S0` TX + on-demand `I2S1` RX), never blocks LVGL, and enforces `SpiGuard`/`I2cGuard` discipline
- [x] Quick Controls Silent toggle and physical keystroke hook invoke `ShellHooks` cleanly
- [x] `pio test -e native` and `pio run -e tdeck_plus` pass cleanly with zero warnings in project code

**Verification:**
- [x] Tests pass: `pio test -e native` (69/69 passed)
- [x] Build succeeds: `pio run -e tdeck_plus` (RAM 11.9%, Flash 17.0%, zero project warnings)

**Files likely touched:**
- `platformio.ini`
- `lib/core/include/lily/core/screen_stack.hpp`
- `lib/ui_kit/include/lily/ui/screen.hpp`
- `lib/ui_kit/src/overlays.cpp`
- `lib/ui_kit/src/screen.cpp`
- `lib/audio_input/library.json`
- `lib/audio_input/include/lily/audio/audio_service.hpp`
- `lib/audio_input/src/audio_service.cpp`

---

## Task 3: `Sound`, `Voice Memos` & `Keyboard & trackball` UI Screens + Hardware Verification

**Description:** Implement pixel-accurate `SoundScreen` (`08_sound.html`), `VoiceMemosScreen`, and `KeyboardTrackballScreen` (`11_keyboard_trackball.html`); wire `AudioService` into `src/main.cpp` (incoming mesh alerts, key clicks, Quick Controls Silent, GPS quiet hours); flash and verify live audio & input hardware on T-Deck Plus.

**Acceptance criteria:**
- [x] `Sound` screen matches `08_sound.html` with live `VerticalVolumePill`, live-preview Message/Channel tones, Key clicks, Quiet hours, `Play test tone`, and `Memos` button
- [x] `Voice Memos` probes `ES7210`, shows live VU meter, records/plays/deletes `/memos/*.wav` cleanly
- [x] `Keyboard & trackball` matches `11_keyboard_trackball.html` with live key tester (keycap + hex code), live ESP32-C3 backlight slider & timeout, typing switches, and live trackball speed/accel/hold persisted in NVS
- [x] Boot telemetry on `/dev/ttyACM0` verifies `MAX98357A=OK`, `ES7210` probe status, `LoopStackMinFree >= 7.5 KB`, and zero crashes

**Verification:**
- [x] Tests pass: `pio test -e native` (69/69 passed)
- [x] Flash & run: `pio run -e tdeck_plus -t upload --upload-port /dev/ttyACM0` (zero project warnings)
- [x] Manual check: Live speaker tone, key clicks, mic memo, and keyboard/trackball tuning verified on T-Deck Plus

**Files likely touched:**
- `lib/audio_input/include/lily/audio/audio_screens.hpp`
- `lib/audio_input/src/audio_screens.cpp`
- `lib/ui_kit/include/lily/ui/lvgl_bridge.hpp`
- `lib/ui_kit/src/lvgl_bridge.cpp`
- `lib/ui_kit/src/components.cpp`
- `src/main.cpp`
- `CAPABILITY-MAP.md`
- `tasks/todo.md`

---

## Checkpoint: `audio-input` Complete & Verified on Hardware
- [x] All native unit tests pass (`pio test -e native`)
- [x] Target firmware builds cleanly with zero warnings (`pio run -e tdeck_plus`)
- [x] MAX98357A speaker audio, ES7210 voice memos, `Sound`, and `Keyboard & trackball` verified on T-Deck Plus
- [x] All tasks committed atomically to `main`; ready to spec `connectivity`
