# LilyOS — Design Tokens & Input Contract

Derived 1:1 from `T-Deck Plus firmware UI concept.html` (320×240 native device pixels).
Philosophy: **Apple structure (iOS inset grouped lists, large titles, segmented pills, sheets, live status pill) + Material 3 color & shape (single cyan seed, tonal elevation without heavy shadows, chips, FAB, expressive thick sliders, switches with checkmarks).**

## Color Palette

### Tonal Surfaces (Lowest → Highest)
| Token | Hex | RGB565 Note / Usage |
| :--- | :--- | :--- |
| `surface.ground` | `#0A0E10` | Root screen canvas |
| `surface.group` | `#151B1E` | Inset grouped list & telemetry cards |
| `surface.tile` | `#1C2327` | Home app tiles, search bar, circular back buttons, inactive pills |
| `surface.track` | `#283136` | Slider inactive track, bar meters, pill icon wells |
| `surface.divider` | `#263034` | Hairline separators inside list groups (`#1E272B` on message rows) |
| `surface.sheet` | `#10161A` | Quick Controls pull-down sheet (`#1F282C` staged-changes floating bar) |
| `surface.control_off` | `#232B2F` | Switch off track, segmented control track, keycap fill |
| `surface.control_border` | `#4A585E` | Switch off border, keycap edge, inactive signal bar |

### Accent (Single Cyan Seed)
| Token | Hex | Usage |
| :--- | :--- | :--- |
| `accent.primary` | `#5AD7F0` | Active switch track, slider fill, primary CTA, focus ring border, sent bubble |
| `accent.on_primary` | `#00313B` | High-contrast text/icons on `accent.primary` |
| `accent.container` | `#0F4652` | Active segment pill, FAB fill, live RX pill bg |
| `accent.on_container` | `#BDEFFF` | Text/icons on `accent.container` |
| `accent.chip_bg` | `#1E3F47` | Selected filter chip / modem badge fill (`#CFF3FC` text) |
| `accent.focus_bg` | `#17363E` | Trackball focused row/tile fill (paired with `2 px` `#5AD7F0` ring) |

### Typography Colors
| Token | Hex | Usage |
| :--- | :--- | :--- |
| `text.primary` | `#ECF1F3` | Primary titles, body, active values |
| `text.secondary` | `#9DAEB4` | Subtitles, section headers, timestamps, inactive segments |
| `text.muted` | `#7D8E94` | Chevrons, disabled text, placeholders |

### Signal & Status States *(always paired with a label)*
| State | Solid | Container BG | On-Container Text |
| :--- | :--- | :--- | :--- |
| **RX / Listening** | `#5AD7F0` | `#0F4652` | `#BDEFFF` |
| **TX / On Air** | `#FFA43A` | `#46290C` | `#FFB870` |
| **GPS 3D Fix** | `#4CD964` | `#0F3D1F` | `#7FE3A0` |
| **Badge / Alert** | `#D92D20` | `#D92D20` | `#FFFFFF` |

### App Category Hues *(icon well BG / foreground)*
- **Messages:** `#12335A` / `#8CC2FF`
- **Radio:** `#46290C` / `#FFB870`
- **GPS:** `#0F3D1F` / `#7FE3A0`
- **Sound:** `#4A1A2D` / `#FF9EC0`
- **Keyboard / Input:** `#2C2858` / `#B9B2FF`
- **Display:** `#3F3409` / `#FFD866`
- **System / Files / Apps:** `#2A3236` / `#C9D4D8` (or accent `#0F4652` / `#BDEFFF` for SD Apps)

## Typography (`Inter` + `JetBrains Mono`, SIL OFL)
All numeric styles enable **tabular numerals (`tnum`)** so live RSSI/freq/clock/coordinates never jitter.
- **Readout:** Inter Light 30 px (frequency display `915.000`)
- **Large Title:** Inter Bold 22 px (Settings) / 20 px (App Headers)
- **Stat Value:** Inter SemiBold 24 px (RSSI) / 16 px (Link Estimate)
- **Title:** Inter SemiBold 15 px (Date header, section titles)
- **Body:** Inter Medium 13 px (List row labels) / 12 px (Chat bubbles, inputs, values)
- **Secondary:** Inter Regular 11–12 px (Subtitles, preview text)
- **Label / Status:** Inter SemiBold 10–11 px (Status bar, pills, badges, keycaps 9 px Bold)
- **Code / IDs:** JetBrains Mono Medium 11–12 px (`0x12`, `7F3A`, hex keycodes)

## Layout & Shape Rhythm (4 px Base Grid)
- **Screen:** `320 × 240 px`, horizontal screen margin `10 px`
- **Status bar:** `20 px` height (clock left · live RX/TX/msg pill center · signal/GPS/battery right)
- **App header:** `34 px` height (24 px round back button + 20 px title + optional segmented control/badge)
- **Home grid:** 3 columns × 2 rows per page, `6 px` gap, `74 px` tile height, `16 px` radius; bottom `24 px` search pill (`6 px` bottom margin)
- **List rows:** `36 px` single-line, `44 px` two-line, inset group radius `12 px`, focused row inset `2 px` with `10 px` radius & `2 px` cyan border
- **Corner radii:** `6 px` small icon well · `10 px` focus/fields · `12 px` list groups · `16 px` tiles/cards · full pill (`height/2`) buttons & switches

## Input Contract (Trackball-First, Touch Always, Keyboard Shortcuts)
| Input | Action |
| :--- | :--- |
| **Roll trackball** | Move tonal focus ring across focusable items / scroll |
| **Click trackball** | Open, toggle, confirm |
| **Hold trackball (0.5 s)** | Open context actions sheet |
| **Roll up at top edge / Swipe status bar** | Pull down Quick Controls sheet |
| **Delete (`⌫`)** | Back (when not inside a text input) |
| **Enter (`↵`)** | Open focused item, or send message |
| **Space** | Page down in long lists |
| **Type on Home** | Instant universal search (apps, contacts, channels, settings) |
| **Contextual single-key shortcuts** | `C` Compose · `T` Test TX · `P` Send Position · `?` Shortcut sheet |
| **Touch** | Tap = click; whole rows are touch targets; swipe top bar = Quick Controls |
