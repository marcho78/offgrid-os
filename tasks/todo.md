# Task List: `ui-kit` (Module 2)

Commit discipline: **Implement → Test → Verify → Commit on `main` → Next task.**

---

## Task 1: `lib/core` ScreenStack & SearchIndex (TDD)

**Description:** Using red-green-refactor TDD, implement portable navigation stack state (`screen_stack.hpp` with per-level focus index save/restore, duplicate-top guard, home reset) and universal search matcher (`search_index.hpp` with case-insensitive prefix > substring ranking across apps, settings, and actions).

**Acceptance criteria:**
- [x] `ScreenStack` tracks push/pop depth up to capacity, restores saved focus indices on pop, guards against duplicate consecutive screens, and supports `goHome()`
- [x] `SearchIndex` matches case-insensitively across title & keywords, ranks prefix matches ahead of substring matches, and handles empty/no-match queries cleanly
- [x] `pio test -e native` passes all existing + new test suites with zero warnings

**Verification:**
- [x] Tests pass: `pio test -e native`

**Dependencies:** None

**Files likely touched:**
- `lib/core/include/lily/core/screen_stack.hpp`
- `lib/core/include/lily/core/search_index.hpp`
- `test/test_screen_stack/test_screen_stack.cpp`
- `test/test_search_index/test_search_index.cpp`

**Estimated scope:** Small (4 files)

---

## Task 2: LVGL 9 configuration & Inter / JetBrains Mono bitmap fonts

**Description:** Add `lvgl/lvgl@^9.2.2` to `platformio.ini` (ignored in `native`), configure `include/lv_conf.h` for ESP32-S3 320×240 RGB565, and generate crisp 4-bit anti-aliased SIL OFL **Inter** + **JetBrains Mono** bitmap fonts (`tnum` tabular numerals + UI glyphs `·`, `−`, `°`, `±`, `⌫`, `↵`) via `scripts/gen_fonts.sh`.

**Acceptance criteria:**
- [x] `include/lv_conf.h` enables RGB565, custom tick, flex/grid layouts, and disables unused LVGL demos/extra widgets to keep Flash lean
- [x] `lib/ui_kit/src/fonts/` contains compiled Inter (`10, 11, 12, 13, 15, 20, 22, 30 px`) and JetBrains Mono (`11–12 px`) fonts with tabular numerals
- [x] `pio test -e native` and `pio run -e tdeck_plus` both succeed cleanly

**Verification:**
- [x] Tests pass: `pio test -e native`
- [x] Build succeeds: `pio run -e tdeck_plus`

**Dependencies:** Task 1

**Files likely touched:**
- `platformio.ini`
- `include/lv_conf.h`
- `scripts/gen_fonts.sh`
- `lib/ui_kit/library.json`
- `lib/ui_kit/src/fonts/*.c`

**Estimated scope:** Medium (5+ generated font C files)

---

## Task 3: Theme tokens, crisp UI icons & LVGL↔BSP Bridge

**Description:** Implement `theme.hpp/.cpp` (exact Apple+Material color palette, reusable LVGL styles, font accessors), `icons.hpp/.cpp` (crisp monochrome icons matching the concept's SVG glyphs), and `lvgl_bridge.hpp/.cpp` (connecting `bsp::Display`, `Touch`, `Trackball`, and `Keyboard` to LVGL 9 display + pointer + keypad input devices).

**Acceptance criteria:**
- [x] All design tokens from `docs/design-tokens.md` are exposed centrally via `lily::ui::colors` and `lily::ui::Theme`
- [x] `LvglBridge` drives LVGL 9 flush via `bsp::Display::flushRect()` with double-buffered partial SRAM buffers and routes touch, trackball, and keyboard cleanly
- [x] `pio run -e tdeck_plus` compiles cleanly with zero warnings

**Verification:**
- [x] Tests pass: `pio test -e native`
- [x] Build succeeds: `pio run -e tdeck_plus`

**Dependencies:** Task 2

**Files likely touched:**
- `lib/ui_kit/include/lily/ui/theme.hpp` & `lib/ui_kit/src/theme.cpp`
- `lib/ui_kit/include/lily/ui/icons.hpp` & `lib/ui_kit/src/icons.cpp`
- `lib/ui_kit/include/lily/ui/lvgl_bridge.hpp` & `lib/ui_kit/src/lvgl_bridge.cpp`

**Estimated scope:** Medium (6 small files)

---

## Task 4: Apple + Material 3 Reusable Component Kit

**Description:** Implement the full reusable LilyOS component kit in `lib/ui_kit`: `StatusBar` (with dynamic live RX/TX/Msg pill), `AppHeader`, `GroupedList` & `ListRow`, `M3Switch` (expanding knob + check), `ExpressiveSlider` (horizontal gapped handle + end stop & vertical volume pill), `SegmentedControl`, `FilterChip`, `KeycapBadge`, `FabButton`, `ActionPill`, `StagedChangesBar`, and `ToastBanner`.

**Acceptance criteria:**
- [x] Every core component matches the geometry, radii, spacing, and tonal/focus states from `docs/design-tokens.md`
- [x] Focusable components participate cleanly in LVGL focus groups for trackball navigation and respond identically to touch taps
- [x] `pio run -e tdeck_plus` compiles cleanly with zero warnings

**Verification:**
- [x] Tests pass: `pio test -e native`
- [x] Build succeeds: `pio run -e tdeck_plus`

**Dependencies:** Task 3

**Files likely touched:**
- `lib/ui_kit/include/lily/ui/components.hpp`
- `lib/ui_kit/src/components.cpp`

**Estimated scope:** Medium (2 files)

---

## Task 5: OS Shell, Home, Quick Controls, Universal Search & Shortcuts

**Description:** Implement `ScreenManager`, the 3×2 **Home** screen (`Messages`, `Radio`, `GPS`, `Sound`, `Apps`, `Settings` + bottom search pill), pull-down **Quick Controls** sheet (6 pill toggles + live hardware Brightness & Volume sliders), **Universal Search** overlay, **Shortcuts (`?`)** cheat sheet, **Apps Library** screen, **Settings Overview** screen, and placeholder detail screens for downstream modules.

**Acceptance criteria:**
- [ ] Home renders the 3×2 tile grid with category icon wells, badges, live status bar, and bottom search pill
- [ ] Quick Controls toggles and Brightness slider immediately adjust hardware display brightness and persist to `SettingsNvs`
- [ ] Typing on Home launches Universal Search; `?` opens Shortcuts; `⌫` navigates back; trackball roll-up-at-top or status-bar tap/swipe opens Quick Controls

**Verification:**
- [ ] Tests pass: `pio test -e native`
- [ ] Build succeeds: `pio run -e tdeck_plus`

**Dependencies:** Task 4

**Files likely touched:**
- `lib/ui_kit/include/lily/ui/screen.hpp` & `lib/ui_kit/src/screen.cpp`
- `lib/ui_kit/include/lily/ui/overlays.hpp` & `lib/ui_kit/src/overlays.cpp`
- `lib/ui_kit/include/lily/ui/home_screen.hpp` & `lib/ui_kit/src/home_screen.cpp`

**Estimated scope:** Medium (6 files)

---

## Task 6: Flash & Verify Live LilyOS Shell on T-Deck Plus

**Description:** Wire `src/main.cpp` to boot directly into the live **LilyOS Shell** on top of `Bsp`, flash to `/dev/ttyACM0`, capture serial boot/memory telemetry, and verify visuals and multi-modal input (trackball, touch, keyboard) interactively on the physical T-Deck Plus.

**Acceptance criteria:**
- [ ] Firmware flashes cleanly to `/dev/ttyACM0` and boots into the crisp 320×240 Apple+Material Home screen with live battery & GPS/radio indicators
- [ ] Trackball focus ring, click, `⌫` back, `?` shortcuts, Home typing search, touch taps, and Quick Controls live brightness slider all verified smooth on real hardware
- [ ] Zero SPI/I²C contention or crashes; memory usage logged cleanly

**Verification:**
- [ ] Tests pass: `pio test -e native`
- [ ] Flash & run: `pio run -e tdeck_plus -t upload --upload-port /dev/ttyACM0`
- [ ] Manual check: Visual & physical input verification with user on T-Deck Plus

**Dependencies:** Task 5

**Files likely touched:**
- `src/main.cpp`

**Estimated scope:** Small (1 file)

---

## Checkpoint: `ui-kit` Complete & Verified on Hardware
- [ ] All native unit tests pass (`pio test -e native`)
- [ ] Target firmware builds cleanly (`pio run -e tdeck_plus`)
- [ ] Live Apple+Material 3 UI/UX verified on T-Deck Plus
- [ ] All tasks committed atomically to `main`; ready to spec `radio-core`
