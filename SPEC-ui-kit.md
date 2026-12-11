# Spec: `ui-kit` — LilyOS Apple + Material 3 Design System & OS Shell

Module ID: `ui-kit` (see [CAPABILITY-MAP.md](CAPABILITY-MAP.md))  
Depends on: `bsp`

---

## Objective
Build the **LVGL 9** visual design system, component kit, input-navigation engine, persistent status bar, Quick Controls pull-down sheet, Universal Search, Shortcut cheat-sheet (`?`), and Home launcher for **LilyOS**—matching [docs/design-tokens.md](docs/design-tokens.md) and the 320×240 Apple-structure + Material 3-color UI concept pixel-for-pixel.

Every downstream built-in app (`radio-core`, `gps-service`, `mesh-protocols`, `audio-input`, `connectivity`) and every third-party SD-card Lua app (`lua-apps`) will compose its screens from `ui-kit` components so the entire OS feels unified, responsive, and effortless with trackball, keyboard, and touch interchangeably.

### User Stories / Acceptance Outcomes
- As a T-Deck Plus user, booting LilyOS lands cleanly on a single uncluttered **Home** 3×2 tile launcher (`Messages`, `Radio`, `GPS`, `Sound`, `Apps`, `Settings`) with the persistent 20 px status bar and bottom universal search pill—avoiding ambiguous trackball horizontal page flips.
- As a user exploring extra utilities or SD-card apps, opening **`Apps`** shows a clean Apple/Material App Library containing built-in utilities (`Files`, `Notes`, `Wi-Fi`, `Bluetooth`) and all auto-discovered SD-card Lua apps (`/apps/`), while `Keyboard & trackball` lives cleanly inside `Settings` (and is instant via Universal Search).
- As a user navigating without touching the screen, rolling the trackball moves a crisp cyan tonal focus ring (`#17363E` fill + `2 px #5AD7F0` border), clicking opens/toggles, holding 0.5 s opens context actions, rolling up at the top edge opens **Quick Controls**, `Delete` goes back, and `?` opens the **Shortcuts** overlay.
- As a user preferring touch, tapping any tile, row, toggle, or slider works immediately, and tapping/swiping down on the top 20 px status bar opens **Quick Controls** (6 pill toggles + Brightness & Volume sliders that immediately adjust real display backlight brightness and saved volume).
- As a user typing anywhere on Home, pressing any letter immediately opens **Universal Search**, live-filtering apps and settings with Enter/Click to launch.

---

## Assumptions
1. **Graphics Engine:** **LVGL 9 (`lvgl/lvgl@^9.2.2`)** driven over `bsp::Display::flushRect` using double-buffered partial draw buffers in internal DMA-capable SRAM (`320 × 40 px × 2 B × 2 = 51.2 KB` — fast zero-tearing renders while leaving 8 MB PSRAM free for app data, maps, and Lua!).
2. **Typography:** SIL OFL **Inter** (Regular 400, Medium 500, SemiBold 600, Bold 700, Light 300 for 30 px frequency readout) + **JetBrains Mono** (Medium 500) pre-baked via `lv_font_conv` into 4-bit anti-aliased C bitmap fonts with **tabular numerals (`tnum`)** enabled so live readouts never jitter.
3. **Icons:** Crisp custom-drawn LVGL vector/canvas or pre-rendered alpha-mask monochrome icon glyphs matching the exact SVG icons in the UI concept (Messages bubble, Radio waves, GPS crosshair, Speaker, Keyboard, Gear, Signal bars, GPS arrow, Battery, Back/Forward chevrons, Checkmark, Search glass, Edit pencil, Bluetooth, Wi-Fi, Silent bell, Sun, Apps grid, Folder, Note).
4. **Single 3×2 Home + Apps Hub:** Home is a single predictable 3×2 tile grid (`Messages`, `Radio`, `GPS`, `Sound`, `Apps`, `Settings`) so trackball rolling never triggers accidental hidden page flips. **`Apps`** opens the App Library (`Files`, `Notes`, `Wi-Fi`, `Bluetooth` + SD-card Lua apps from `/apps/`), and **`Keyboard & trackball`** lives in `Settings` + Universal Search.
5. **Screen Stack & Placeholders:** `ui-kit` ships the real **Home**, **Quick Controls**, **Universal Search**, **Shortcuts (`?`)**, and **Settings Overview** shell, while app tiles whose backend modules aren't built yet (`Messages`, `Radio`, `GPS`, `Sound`, `Keyboard`, `Apps`, etc.) open clean, navigable LilyOS stub screens demonstrating every `ui-kit` component until Modules 3–8 plug in their real screens via `ScreenRegistry`.

---

## Tech Stack
- **GUI Framework:** `lvgl/lvgl@^9.2.2` configured via `include/lv_conf.h` (`-DLV_CONF_INCLUDE_SIMPLE`)
- **Fonts:** SIL OFL `Inter` + `JetBrains Mono` compiled with `lv_font_conv` (reproducible build script in `scripts/gen_fonts.sh`)
- **Host Testing:** Pure C++17 UI navigation/routing/search logic in `lib/core` (`ScreenStack`, `UniversalSearchIndex`, `QuickControlsState`, `FocusRouter`) tested via `pio test -e native` (Unity)

---

## Public Interface Contracts (`lib/ui_kit/include/lily/ui/`)

### 1. Theme & Tokens (`theme.hpp`)
- All exact RGB888/LVGL color tokens from [docs/design-tokens.md](docs/design-tokens.md) (`kGround #0A0E10`, `kGroup #151B1E`, `kTile #1C2327`, `kTrack #283136`, `kDivider #263034`, `kPrimary #5AD7F0`, `kOnPrimary #00313B`, `kContainer #0F4652`, `kOnContainer #BDEFFF`, `kFocusBg #17363E`, signal colors `kRx`, `kTx`, `kGpsFix`, `kAlert`, and all 7 App Category hue pairs).
- Central `Theme::init()` registering reusable `lv_style_t` presets (screen, group card, tile, focused ring, pressed state, disabled state, primary/secondary/muted typography, keycap badge).
- Font accessors: `fontReadout30()`, `fontLargeTitle22()`, `fontHeader20()`, `fontTitle15()`, `fontBody13()`, `fontBody12()`, `fontSecondary11()`, `fontLabel10()`, `fontKeycap9()`, `fontMono12()`.

### 2. Core Reusable Components (`components.hpp`)
- **`StatusBar`:** 20 px persistent top bar (time left · dynamic center live pill supporting `Hidden / RX / TX / Message` modes · signal bars + GPS icon + battery % & icon right; tap or top-edge swipe triggers Quick Controls).
- **`AppHeader`:** 34 px header with 24 px round back button, 20 px title, and optional right slot (segmented control, GPS fix pill, or settings gear).
- **`GroupedList` + `ListRow`:** iOS inset grouped card (`12 px` radius, `#151B1E`, `1 px #263034` inset dividers) supporting single-line (`36 px`) & two-line (`44 px`) rows, optional `22×22` tinted category icon well, value label, chevron, focusable state, and right-side inline controls.
- **`M3Switch`:** Material 3 `36×20` pill toggle with off outline (`#4A585E`, `12 px` thumb) → on fill (`#5AD7F0`, `16 px` white thumb with `#00313B` checkmark).
- **`ExpressiveSlider`:** Horizontal thick `10 px` track + `3 px` white gapped vertical handle + cyan end-stop dot (touch drag + trackball left/right step when focused/editing); plus **`VerticalVolumePill`** (`62×156`, `22 px` radius, percentage top, white bar, cyan fill + speaker icon bottom).
- **`SegmentedControl`:** Pill track (`#232B2F` or `#1C2327`) with active `#0F4652`/`#BDEFFF` segment + optional checkmark.
- **`FilterChip`:** Selected (`#1E3F47` + checkmark) vs. outlined (`#3A464B`).
- **`KeycapBadge`:** Tactile 3D-edged mini keycap (`C`, `T`, `P`, `?`, `⌫`, `↵`) attachable to FABs and action pills.
- **`FabButton` & `ActionPill`:** 40×40 rounded-13 FAB with corner keycap, and tonal pill action buttons (`Send test [T]`, `Send position [P]`).
- **`StagedChangesBar`:** Floating bottom bar (`#1F282C`, `46 px`, `16 px` radius) with change counter, `Revert`, and filled cyan `Apply`.
- **`ToastBanner`:** Non-blocking status toast / pill notification auto-dismissing after 2.5 s.

### 3. Shell & Navigation (`shell.hpp`, `screen.hpp`)
- **`IScreen` interface:** `id()`, `title()`, `onCreate(lv_obj_t* root, lv_group_t* focusGroup)`, `onShow()`, `onHide()`, `onDestroy()`, `onShortcutKey(char ch)` (returns `bool handled`), `onTick(uint32_t nowMs)`.
- **`ScreenManager`:** Stack navigation (`push(id)`, `pop()`, `goHome()`, `registerScreen(factory)`), per-screen `lv_group_t` restoration, Back hotkey (`⌫` outside text inputs), `?` global shortcut sheet trigger, and roll-up-at-top Quick Controls hook.
- **`HomeScreen`:** Exact 320×240 Home grid (Page 1: 6 core tiles with live subtitles & unread/3D/signal badges; Page 2: Apps/Files/Notes/Wi-Fi/BLE; bottom `"Type anywhere to search · [?] Shortcuts"` pill).
- **`QuickControlsOverlay`:** 236 px rounded-bottom drop-down sheet (`#10161A`) with 6 toggle pills (`LoRa`, `Listen only`, `GPS`, `Bluetooth`, `Wi-Fi`, `Silent`), live **Brightness** slider (immediately drives `bsp::Display::setBrightness` + saves to NVS), **Volume** slider, Settings shortcut, and drag handle.
- **`UniversalSearchOverlay`:** Instant search triggered by typing on Home or clicking the search bar; fuzzy/substring matches across apps, settings, and quick actions.
- **`ShortcutSheetOverlay`:** Full trackball + keyboard + touch cheat sheet toggled by `?`.

### 4. LVGL Driver Bridge (`lvgl_bridge.hpp`)
- Connects `bsp::Display`, `bsp::Touch`, `bsp::Trackball`, and `bsp::Keyboard` to LVGL 9 tick + display flush + 3 input devices (`LV_INDEV_TYPE_POINTER` for GT911 touch, `LV_INDEV_TYPE_KEYPAD` for trackball focus/click/hold + keyboard navigation/typing) cleanly on a single UI loop with zero SPI/I²C contention.

---

## Commands
```bash
# Regenerate Inter + JetBrains Mono LVGL bitmap fonts (only when font specs change)
bash scripts/gen_fonts.sh

# Run host-side unit tests (includes new ScreenStack + SearchIndex + QuickControls tests)
pio test -e native

# Build LilyOS firmware for T-Deck Plus
pio run -e tdeck_plus

# Flash to connected T-Deck Plus
pio run -e tdeck_plus -t upload --upload-port /dev/ttyACM0
```

---

## Project Structure
```text
lilyos/
├── include/
│   └── lv_conf.h                     # LVGL 9.2 configuration tuned for ESP32-S3 320x240
├── scripts/
│   └── gen_fonts.sh                  # Reproducible Inter + JetBrains Mono -> LVGL C font generator
├── lib/
│   ├── core/
│   │   └── include/lily/core/
│   │       ├── screen_stack.hpp      # Pure host-testable navigation stack & history
│   │       └── search_index.hpp      # Pure host-testable universal search matcher
│   └── ui_kit/
│       ├── library.json
│       ├── include/lily/ui/
│       │   ├── theme.hpp             # Exact color tokens, styles, font & icon accessors
│       │   ├── icons.hpp             # Crisp monochrome glyphs matching the UI concept
│       │   ├── components.hpp        # StatusBar, AppHeader, GroupedList, M3Switch, Sliders, etc.
│       │   ├── screen.hpp            # IScreen interface + ScreenManager
│       │   ├── overlays.hpp          # QuickControls, UniversalSearch, ShortcutSheet
│       │   ├── home_screen.hpp       # 3x2 paginated Home launcher
│       │   └── lvgl_bridge.hpp       # BSP <-> LVGL 9 display + touch/trackball/kb bridge
│       └── src/
│           ├── fonts/                # Generated Inter & JetBrains Mono LVGL C font files
│           └── *.cpp
└── test/
    ├── test_screen_stack/            # Native Unity tests for navigation stack & focus restore
    └── test_search_index/            # Native Unity tests for universal search ranking/filtering
```

---

## Code Style
- Same `lily::core` / `lily::ui` C++17 conventions, zero exceptions, zero RTTI.
- Never hardcode raw hex colors or font pointers inside screen files—always reference `lily::ui::colors::*` and `lily::ui::Theme::*`:

```cpp
lv_obj_t* group = lily::ui::createGroupedList(parent);
lily::ui::ListRowSpec row{};
row.title = "CRC check";
row.rightKind = lily::ui::RowRightKind::Switch;
row.switchState = true;
row.onToggle = [](bool on, void* ctx) { /* update staged state */ };
lily::ui::addListRow(group, row, focusGroup);
```

---

## Testing Strategy
1. **Host Native Unit Tests (`pio test -e native`):**
   - `test_screen_stack`: Push/pop depth limits, home reset, duplicate-top guard, per-screen focus index persistence on pop.
   - `test_search_index`: Case-insensitive prefix & substring matching, prefix-beats-substring ranking, empty query handling, category tags.
   - All existing `lib/core` suites stay green (22+ tests).
2. **On-Device Visual & Interaction Verification (`tdeck_plus` on `/dev/ttyACM0`):**
   - Verify 1:1 visual appearance of Home, Status Bar + Live Pill, Quick Controls pull-down, Universal Search, Shortcut Sheet (`?`), and a Component Showcase screen (inset grouped list, M3 switch with check, horizontal & vertical expressive sliders, segmented control, chips, FAB with keycap, staged apply bar).
   - Verify smooth trackball focus ring movement, click/hold, touch tap & status-bar pull-down, live screen brightness slider adjusting hardware backlight immediately, keyboard `Delete` = Back, `?` = Shortcuts, and typing on Home = Universal Search with zero flicker, tearing, or SPI contention.

---

## Boundaries
- **Always:**
  - Use `bsp::Display::flushRect` (which holds `SpiGuard`) for all LVGL display flushes; never bypass `bsp`.
  - Keep `lib/core` free of LVGL/Arduino headers so host tests run in milliseconds.
  - Run `pio test -e native` and `pio run -e tdeck_plus` before every commit.
- **Ask first:**
  - Changing the visual color tokens away from [docs/design-tokens.md](docs/design-tokens.md) (except minor contrast adjustments requested after viewing on physical LCD).
  - Adding third-party UI libraries beyond `lvgl`.
- **Never:**
  - Perform blocking radio/SD/GPS I/O directly inside an LVGL draw/event callback.
  - Allocate full-screen redundant bitmaps in internal SRAM when PSRAM or partial DMA buffers suffice.

---

## Success Criteria
- [ ] `pio test -e native` passes all existing + new `ui-kit` core logic test suites with zero warnings.
- [ ] `pio run -e tdeck_plus` builds cleanly with LVGL 9 + Inter/JetBrains Mono fonts and stays well under 30% of `app0`.
- [ ] On the physical T-Deck Plus:
  - Home screen matches the 320×240 Apple+Material design (status bar, date + radio status line, 3×2 tonal cards with cyan focus ring & badges, bottom search pill) and paginates smoothly to Page 2 (`Apps`, `Files`, `Notes`, `Wi-Fi`, `Bluetooth`).
  - Pulling down / rolling up at top opens **Quick Controls**; Brightness slider dims/brightens the real LCD smoothly in real time and persists via NVS.
  - Typing any letter on Home opens **Universal Search** and launches matched items.
  - Pressing `?` opens the **Shortcuts** cheat sheet; `Delete` navigates Back reliably.
  - Zero crashes, zero touch/trackball/keyboard conflicts, smooth responsive frame rate.

---

## Resolved Decisions
1. **Home Layout:** Single uncluttered 3×2 Home grid (`Messages`, `Radio`, `GPS`, `Sound`, `Apps`, `Settings`). Built-in utilities (`Files`, `Notes`, `Wi-Fi`, `Bluetooth`) and SD-card Lua apps live inside **`Apps`**; `Keyboard & trackball` lives inside **`Settings`** and Universal Search.
