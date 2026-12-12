# LilyOS Lua 5.4 App Developer Guide (`api: 1`)

Build custom apps for the **LILYGO T-Deck Plus** that load straight from the MicroSD card — no firmware reflash required.

---

## 1. Folder Structure & Deployment

Create a folder with a lowercase slug (`[a-z0-9_-]`) inside `/apps/` on your MicroSD card:

```text
/apps/my_app/
  manifest.json   -- Required metadata & declared permissions
  main.lua        -- Entry script
  data/           -- Auto-created writable sandbox for lily.fs.write()
```

### Push Directly Over USB (No SD Card Removal Needed)
```bash
python3 tools/push_sd.py --port /dev/ttyACM0 ./my_app /apps/my_app
```
Then open **Apps → Rescan `[R]`** on the T-Deck Plus (or type the app's name from Home to launch via Universal Search).

---

## 2. `manifest.json` Schema

```json
{
  "id": "my_app",
  "name": "My App",
  "version": "1.0.0",
  "author": "Your Name",
  "description": "One-line summary shown in Apps",
  "category": "utility",
  "icon": "apps",
  "entry": "main.lua",
  "api": 1,
  "permissions": ["audio", "fs"]
}
```

- **`icon` tokens:** `apps`, `radio`, `messages`, `gps`, `sound`, `note`, `folder`, `wifi`, `bluetooth`, `battery`, `keyboard`, `settings`
- **`permissions` tokens:**
  - `"radio"` — `lily.radio.*` + `on_radio_rx(pkt)`
  - `"mesh"` — `lily.mesh.*` + `on_mesh_msg(msg)`
  - `"gps"` — `lily.gps.*`
  - `"audio"` — `lily.audio.*`
  - `"fs"` — jailed `lily.fs.*` under `/apps/<slug>/data/`

Calling an API whose permission is not declared returns `(nil, "permission denied: <perm>")`.

---

## 3. Lifecycle Callbacks

Define any subset of these global functions in `main.lua`:

```lua
function on_init() end                 -- Runs once when the app opens
function on_tick(dt_ms) end            -- Runs every tick interval (default 200ms UI / 50ms Canvas)
function on_draw() end                 -- Runs after on_tick when lily.gfx.open() is active
function on_key(key, code) end         -- Printable char or "enter", "backspace", "tab", "esc"
function on_trackball(dir, steps) end  -- "up", "down", "left", "right", "click", "hold"
function on_touch(x, y, kind) end      -- x=0..319, y=0..219, kind="down"|"move"|"up"
function on_radio_rx(pkt) end          -- {rssi, snr, len, crc_error, data} (requires "radio")
function on_mesh_msg(msg) end          -- {sender, text, channel, rssi, snr, is_channel} ("mesh")
function on_exit() end                 -- Runs right before the VM closes
```

### OS-Reserved Escape Hatch
- **Native UI mode:** Tap `<` Back or press **`Esc`**.
- **2D Canvas mode:** **Hold Trackball** or press **`Esc` twice** within 600 ms — intercepted by LilyOS so no app can trap the user.

---

## 4. Sandbox & Resource Limits
- **Lua Version:** Lua 5.4.7 (`int64_t` integers + IEEE-754 `double` floats).
- **Memory Cap:** `256 KB` dedicated PSRAM heap per app (`0 B` used when closed).
- **Watchdog:** `50,000` VM instructions per callback slice and `150 ms` frame / `500 ms` init deadline. Infinite loops abort cleanly into the Crash Dialog.
- **Allowed stdlib:** `string`, `table`, `math`, `utf8`, `coroutine`, safe `os` (`clock`, `time`, `difftime`), safe `base` (`print`, `pcall`, `xpcall`, `pairs`, `ipairs`, `load`, etc.).
- **Blocked:** `io`, `debug`, `package`, `dofile`, `loadfile`, `os.execute`, raw GPIO/SPI/NVS.

---

## 5. `lily.*` API Reference

### `lily.ui` — Native Apple + Material 3 Widgets
| Function | Returns / Notes |
| :--- | :--- |
| `lily.ui.set_title(title)` | Sets app header title |
| `lily.ui.clear()` | Clears all widgets and callbacks |
| `lily.ui.section(title)` | Uppercase section header |
| `lily.ui.card()` / `lily.ui.end_card()` | Begins / ends an inset grouped card |
| `lily.ui.label(text, opts?)` | `opts = { style = "body"\|"mono"\|"hero"\|"title"\|"muted", color = 0xRRGGBB }` → `id` |
| `lily.ui.row(title, opts?)` | `opts = { subtitle, value, icon, on_click = fn }` → `id` |
| `lily.ui.button(label, opts_or_fn?)` | `opts = { style = "primary"\|"tonal"\|"danger", on_click = fn }` → `id` |
| `lily.ui.toggle(title, initial, fn?)` | M3 switch row; `fn(on, id)` → `id` |
| `lily.ui.slider(title, min, max, val, fn?)` | Expressive slider; `fn(val, id)` → `id` |
| `lily.ui.input(placeholder, init?, fn?)` | Single-line QWERTY input; `fn(text, id)` on Enter → `id` |
| `lily.ui.progress(pct, color?)` | Progress bar `0..100` → `id` |
| `lily.ui.set_text(id, str)` | Updates label, row value, or input text |
| `lily.ui.set_value(id, num)` | Updates progress bar, slider, or toggle (`0`/`1`) |
| `lily.ui.get_text(id)` | Returns current input or label text |
| `lily.ui.toast(msg, tone?)` | `tone = "info"\|"ok"\|"warn"\|"error"` |

### `lily.gfx` — 320 × 220 PSRAM RGB565 2D Canvas
| Function | Notes |
| :--- | :--- |
| `lily.gfx.open()` | Switches app viewport to 320×220 canvas (`140.8 KB` PSRAM, auto-freed on exit) |
| `lily.gfx.width()` / `lily.gfx.height()` | Returns `320` / `220` |
| `lily.gfx.rgb(r, g, b)` | Packs 8-bit RGB into `0xRRGGBB` |
| `lily.gfx.clear(rgb)` | Fills entire canvas |
| `lily.gfx.pixel(x, y, rgb)` | Clipped pixel |
| `lily.gfx.line(x1, y1, x2, y2, rgb)` | Clipped Bresenham line |
| `lily.gfx.rect(x, y, w, h, rgb, filled?)` | Rectangle outline or filled |
| `lily.gfx.round_rect(x, y, w, h, r, rgb, filled?)` | Rounded rectangle |
| `lily.gfx.circle(cx, cy, r, rgb, filled?)` | Circle outline or filled |
| `lily.gfx.text(x, y, str, rgb, scale?)` | Built-in crisp 5×7 font (`scale = 1..4`) |
| `lily.gfx.present()` | Flushes canvas frame to display |

### `lily.sys` — System Telemetry & Control
- `lily.sys.millis()`, `lily.sys.uptime_s()`
- `lily.sys.set_tick_ms(ms)` (clamped `33..5000 ms`, max 30 Hz)
- `lily.sys.battery()` → `{ pct, mv, charging }`
- `lily.sys.clock()` → `{ str, valid }`
- `lily.sys.node()` → `{ name, short_name, id }`
- `lily.sys.mem()` → `{ lua_kb, lua_max_kb, psram_free_kb }`
- `lily.sys.log(msg)`, `lily.sys.exit()`

### `lily.audio` *(requires `"audio"`)*
- `lily.audio.beep(freq_hz, duration_ms)` (`100..6000 Hz`, `10..2000 ms`, respects Silent mode)
- `lily.audio.tone(name)` (`"tap" | "ok" | "alert" | "error"`)
- `lily.audio.play_wav(rel_path)` (app folder or `/memos/<name>.wav`)
- `lily.audio.stop()`, `lily.audio.is_silent()`

### `lily.gps` *(requires `"gps"`)*
- `lily.gps.fix()` → `{ valid, lat, lon, alt_m, speed_kmh, heading_deg, sats, hdop }`
- `lily.gps.distance_m(lat1, lon1, lat2, lon2)` → meters
- `lily.gps.bearing_deg(lat1, lon1, lat2, lon2)` → `0..360` degrees

### `lily.radio` *(requires `"radio"`)*
- `lily.radio.info()` → `{ enabled, listen_only, freq_mhz, bw_khz, sf, cr, tx_dbm, rssi_dbm, snr_db, instant_rssi_dbm, rx_count, tx_count }`
- `lily.radio.last_rx()` → `{ valid, rssi, snr, len, age_ms, hex }`
- `lily.radio.send_raw(bytes)` → max `200 B`, `2 s` rate limit, obeys Listen-Only mode

### `lily.mesh` *(requires `"mesh"`)*
- `lily.mesh.info()` → `{ protocol, node_count, channel_count, unread }`
- `lily.mesh.nodes()` → array of `{ id, name, short_name, rssi, snr, age_s, has_pos, lat, lon }`
- `lily.mesh.channels()` → array of `{ index, id, name }`
- `lily.mesh.send_text(channel_id, text)` → max `160` chars, `2 s` rate limit, obeys Listen-Only mode

### `lily.fs` *(requires `"fs"`, strictly jailed)*
Reads check `/apps/<slug>/data/<rel>` first, then `/apps/<slug>/<rel>` (max `32 KB`). Writes, appends, lists, and deletes are strictly confined to `/apps/<slug>/data/` (max `64 KB`).
- `lily.fs.read(rel)` → string or `(nil, err)`
- `lily.fs.write(rel, str)` / `lily.fs.append(rel, str)` → `true` or `(nil, err)`
- `lily.fs.exists(rel)` → boolean
- `lily.fs.list(rel_dir?)` → array of filenames
- `lily.fs.remove(rel)` → boolean

---

## 6. Included Starter Examples
Browse [`examples/lua_apps/`](../examples/lua_apps/):
- **`signal_meter`** — Native UI + LoRa RSSI/SNR + GPS anchor distance + Geiger audio
- **`calculator`** — Safe expression evaluator + RF `dBm ↔ mW` & `1/4-wave` antenna length tool
- **`morse_keyer`** — Non-blocking ITU Morse code audio keyer + WPM slider + SOS/CQ
- **`snake`** — 20 FPS 2D Canvas arcade game + Trackball/WASD/Touch + persistent `lily.fs` high score
