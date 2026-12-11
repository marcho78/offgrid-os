# Implementation Plan: `ui-kit` (Module 2)

## Overview
Build the **LVGL 9** Apple-structure + Material 3-color design system, Inter + JetBrains Mono bitmap typography, custom icons, reusable component kit, and interactive **LilyOS Shell** (3×2 Home, Quick Controls pull-down, Universal Search, Shortcuts overlay, Apps Library, and Settings Overview) on top of the verified `bsp` layer.

## Architecture Decisions
- **LVGL 9.2+ with partial DMA SRAM draw buffers (`320 × 40 × 2 B × 2 = 51.2 KB`):** Keeps screen updates silky-smooth without fragmenting internal SRAM and reserves the full 8 MB OPI PSRAM for maps, message history, and Lua apps.
- **Exact SIL OFL Inter + JetBrains Mono fonts:** Generated reproducibly from bundled font sources into 4-bit anti-aliased LVGL C bitmaps (`tnum` tabular numerals enabled) so live metrics never jitter.
- **Unified Trackball + Touch + Keyboard Input Model:**
  - GT911 touch registers as `LV_INDEV_TYPE_POINTER` (plus status-bar tap/swipe-down opens Quick Controls).
  - Trackball rolls navigate LVGL's active focus group (`LV_KEY_PREV` / `LV_KEY_NEXT`), click sends `LV_KEY_ENTER`, hold opens context actions, and rolling UP at the top edge opens Quick Controls.
  - Keyboard routes text characters to focused text areas, or globally triggers: `⌫` Back, `?` Shortcuts sheet, Home typing → Universal Search, and screen-local keycap shortcuts (`C`, `T`, `P`).
- **Single 3×2 Home (`Messages`, `Radio`, `GPS`, `Sound`, `Apps`, `Settings`):** No hidden page-flip trap on trackball; `Apps` hosts built-in tools (`Files`, `Notes`, `Wi-Fi`, `Bluetooth`) and `/sd/apps/` Lua apps.
- **Host-Testable Navigation & Search (`lib/core`):** `ScreenStack` (focus restoration per depth) and `SearchIndex` (case-insensitive prefix/substring ranking) live in `lib/core` and are verified via Unity (`pio test -e native`).

## Dependency Graph
```text
Task 1 (lib/core: ScreenStack & SearchIndex + Unity tests)
   │
   ▼
Task 2 (LVGL 9 config + Inter & JetBrains Mono font generation)
   │
   ▼
Task 3 (lib/ui_kit: Theme tokens, Icons & LVGL↔BSP bridge)
   │
   ▼
Task 4 (lib/ui_kit: Apple+Material 3 reusable Component Kit)
   │
   ▼
Task 5 (lib/ui_kit: Shell, Home, Quick Controls, Search, Shortcuts, Apps & Settings shell)
   │
   ▼
Task 6 (Wire main.cpp, flash to /dev/ttyACM0 & verify live on T-Deck Plus)
```

## Risks and Mitigations
| Risk | Impact | Mitigation |
| :--- | :--- | :--- |
| `lv_font_conv` unavailable offline or missing font files | Med | Extract SIL OFL `Inter` + `JetBrains Mono` from concept bundle or system/Google fonts cleanly and verify generated C tables compile with LVGL 9 |
| SPI contention between LVGL display flushes and MicroSD/LoRa | High | Every LVGL `flush_cb` calls `bsp::Display::flushRect()` which acquires `SpiGuard` and finishes SPI write before releasing |
| Dark surface steps (`#0A0E10` vs `#151B1E` vs `#1C2327`) looking subtle on RGB565 IPS | Low | Centralize all tokens in `theme.hpp` so contrast can be tuned in one place after live visual check |
| Trackball vs. touch focus desync | Med | Keep per-screen `lv_group_t` synchronized; touching a widget focuses it cleanly without trapping keyboard/trackball |
