# Specification: `audio-input` (Module 6)

## 1. Purpose & Scope
Bring the LILYGO T-Deck Plus's full audio and physical input hardware to life:
- **Speaker Output (`MAX98357A` I²S Class-D amp):** Real-time synthesized notification chimes, tactile key clicks, test tones, and non-blocking MicroSD WAV playback (`GPIO 5 WS / GPIO 7 BCK / GPIO 6 DOUT`, I2S0).
- **On-Demand Microphone (`ES7210` I²C `0x40` + I²S1 TDM/STD ADC):** Voice memo recording (`16 kHz` 16-bit mono PCM WAV saved to `/memos/` on MicroSD) with live VU meter and instant speaker playback, powered down cleanly when idle (`GPIO 48 MCLK / GPIO 47 SCK / GPIO 21 LRCK / GPIO 14 DIN` — zero conflict with `GPIO 0` trackball click).
- **UI Screens (1:1 Match to `08_sound.html` & `11_keyboard_trackball.html`):**
  - **`Sound`** (`ScreenId::Sound`): Vertical volume pill, live-previewable Message & Channel tone pickers, Key clicks, Quiet hours (`22:00–07:00`), `Play test tone`, plus a **`Memos`** header button opening **`Voice Memos`** (`ScreenId::VoiceMemos`).
  - **`Keyboard & trackball`** (`ScreenId::KeyboardSettings`): Live key tester card (keycap + hex code readout + real input field), live ESP32-C3 keyboard backlight brightness & timeout, Typing settings (`Key repeat`, `Auto-capitalize`, `Double space for period`, `Symbol lock`), and live Trackball tuning (`Speed 1–5`, `Acceleration`, `Hold for actions`).

## 2. Requirements

### 2.1 Portable DSP, Tone Synth & WAV Codec (`lib/core`)
- **Pure C++17 (`lily/core/audio_synth.hpp`):**
  - `AudioConfig` persisted in NVS (`"audio_v1"`): `msgTone` (`Chirp | Pulse | Sonar | Triad | Off`), `channelTone` (`SoftPing | Tick | Drop | Bell | Off`), `quietStartHour` (`22`), `quietEndHour` (`7`), plus `volumePct`, `keyClicks`, `quietHours` already in `SettingsModel`.
  - Perceptual logarithmic volume scaling (`volumePctToGainQ15(uint8_t pct)`): smooth `0..100%` curve with exact `0` mute.
  - Quiet hours evaluation (`isInQuietHours(uint8_t localHour, uint8_t startHour, uint8_t endHour)`): handles overnight wrap (`22:00–07:00`) cleanly using GPS-synced local time.
  - Multi-segment enveloped sine/triangle tone synthesizer (`ToneSynthesizer`, `16 kHz` 16-bit mono PCM) with smooth attack/release ramps (zero DC pop/click on MAX98357A!) covering all 5 Message tones, 5 Channel tones, tactile 12 ms `KeyClick`, `TxBlip`, `GpsLock`, and harmonic `TestTone`.
  - Standard RIFF PCM **WAV header codec** (`parseWavHeader`, `writeWavHeader`): validates 8/16-bit mono/stereo PCM WAV files (`8000..48000 Hz`) and builds valid 44-byte headers for recorded voice memos.
  - Peak/RMS VU level helper (`computeVuLevelPct(const int16_t* samples, size_t count)`).

### 2.2 Live Audio Runtime (`lib/audio_input`)
- **`AudioService` (`lily/audio/audio_service.hpp`):**
  - Initializes ESP-IDF `i2s_std` TX channel on **I2S0** (`GPIO 5/7/6`, `16 kHz` stereo/mono 16-bit, DMA-buffered) with zero blocking of the LVGL `loopTask`.
  - Runs a lightweight FreeRTOS playback worker task (pinned to Core 0, 4 KB stack) fed by a lock-free command queue (`PlayTone`, `PlayWavFile`, `Stop`).
  - Streams `.wav` files from MicroSD `/memos/` or `/sounds/` in short 4 KB chunks, acquiring `bsp::SpiGuard` ONLY during each SD read (never holding SPI during I2S DMA writes!).
  - **On-demand `ES7210` mic driver:**
    - Probes I²C `0x40` via `bsp::I2cGuard`.
    - When `startRecording()` is invoked: configures ES7210 registers (ADC1/2 PGA gain, 16 kHz 16-bit I2S standard mode), opens I2S1 RX (`GPIO 48/47/21/14`), streams 16 kHz mono PCM WAV chunks to `/memos/memo_NNNN.wav` on SD (up to 60 s max), and updates live VU level (`0..100%`).
    - When `stopRecording()` finishes: writes final WAV byte sizes to the 44-byte header, tears down I2S1 RX, and puts ES7210 into low-power standby immediately!
  - **OS Integrations (`src/main.cpp` & `ui_kit`):**
    - `ShellHooks::onSilentChanged` wired to Quick Controls **Silent** pill → immediately mutes/unmutes `AudioService`.
    - Incoming MeshCore / Meshtastic DM → plays configured `msgTone` (respecting Silent & Quiet Hours).
    - Incoming channel message → plays configured `channelTone` (respecting Silent & Quiet Hours).
    - Physical keyboard keystroke (when `keyClicks == true` and not silent) → plays crisp 12 ms tactile click.

### 2.3 UI Screens
- **`SoundScreen` (`ScreenId::Sound`, matches `08_sound.html` 1:1):**
  - Header (`34px`): Back + `"Sound"` + compact **`Memos`** pill button (`ScreenId::VoiceMemos`, shortcut `M`).
  - Left column (`62×156`): Live **`VerticalVolumePill`** adjusting `volumePct` + persisting to NVS.
  - Right column: Inset grouped card (`Message tone`, `Channel tone`, `Key clicks`, `Quiet hours`) + pink **`Play test tone`** pill (`#4A1A2D` / `#FF9EC0`, shortcut `T`). Changing `Message tone` or `Channel tone` immediately plays a live preview!
- **`VoiceMemosScreen` (`ScreenId::VoiceMemos`):**
  - Live ES7210 status badge (`ES7210 Ready` / `Mic Not Found`), animated VU level meter bar, **`Record [R]`** / **`Stop`** pill, and scrollable list of `/memos/*.wav` & `/sounds/*.wav` files with tap-to-play/stop and delete.
- **`KeyboardTrackballScreen` (`ScreenId::KeyboardSettings`, matches `11_keyboard_trackball.html` 1:1):**
  - **Test area card:** Live `"Last key"` keycap + `0xXX` mono hex readout + real `lv_textarea` (`"Type here to test keys"`).
  - **Backlight section:** Live `Brightness` slider (`0..100%`) + `Turn off after` segmented pill (`5 s | 15 s | 30 s | Never`).
  - **Typing section:** `Key repeat` cycle row, `Auto-capitalize` switch, `Double space for period` switch, `Symbol lock` switch (`Double-tap alt to stay on symbols`).
  - **Trackball section:** Live `Speed` slider (`1..5`, `"Slow"`..`"Normal"`..`"Fast"`), `Acceleration` switch, `Hold for actions` cycle row (`0.3 s / 0.5 s / 0.8 s / 1.0 s`). All changes apply live to `bsp.keyboard()`, `bsp.trackball()`, and `SettingsModel` in NVS!

## 3. Constraints & Safety
- Never block `loopTask` during tone synthesis, WAV playback, or voice recording.
- Acquire `bsp::SpiGuard` / `bsp::I2cGuard` only for the minimal SD/I2C transfer window; never hold SPI while waiting on I2S DMA.
- Leave `GPIO 0` strictly dedicated to Trackball Click; keep ES7210 powered down and I2S1 uninstalled when not actively recording.
- Keep `LoopStackMinFree >= 7.5 KB` and heap clean (`AudioService` heap-allocated; PCM buffers in PSRAM or small 4 KB DMA chunks).

## 4. Verification Plan
- **Native unit tests (`test_audio_synth`):** Logarithmic volume curve, quiet hours wraparound (`22:00–07:00`), tone synthesizer non-zero enveloped PCM output & clean zero-end decay, WAV header encode/decode roundtrip & invalid header rejection, and VU peak meter math under `-Wall -Wextra -Werror`.
- **Hardware verification on T-Deck Plus (`/dev/ttyACM0`):** Verify audible MAX98357A test tone, live Message/Channel tone previews, volume pill scaling, tactile key clicks, Quick Controls Silent mute, ES7210 I²C `0x40` probe + voice memo record/playback on SD, live Keyboard Tester + backlight + Trackball tuning persistence across reboot, and zero crashes / ≥ 7.5 KB stack headroom.
