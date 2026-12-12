#include "lily/lua/starter_apps_bundle.hpp"

namespace lily::lua {
namespace {
constexpr char k_signal_meter_manifest[] = R"LILY({
  "id": "signal_meter",
  "name": "Signal Meter",
  "version": "1.0.0",
  "author": "Devsec AI",
  "description": "Live LoRa RSSI/SNR meter, GPS range & Geiger tone",
  "category": "radio",
  "icon": "radio",
  "entry": "main.lua",
  "api": 1,
  "permissions": ["radio", "gps", "audio"]
}
)LILY";
constexpr char k_signal_meter_lua[] = R"LILY(-- Signal Meter: Live LoRa RSSI/SNR instrument, GPS anchor range & Geiger audio

local w = {}
local geiger_on = false
local anchor = nil
local last_geiger_ms = 0
local last_rx_count = -1
local peak_rssi = -140.0

local function rssi_to_pct(rssi)
  local p = math.floor(((rssi + 130.0) / 80.0) * 100.0 + 0.5)
  if p < 0 then p = 0 end
  if p > 100 then p = 100 end
  return p
end

local function rssi_to_hz(rssi)
  local pct = rssi_to_pct(rssi)
  return math.floor(320 + pct * 13)
end

local function fmt_dist(m)
  if m >= 1000.0 then
    return string.format("%.2f km", m / 1000.0)
  end
  return string.format("%.0f m", m)
end

local function refresh_ui()
  local info = lily.radio.info()
  local rx = lily.radio.last_rx()
  local fix = lily.gps.fix()

  local rssi = info.instant_rssi_dbm or -120.0
  local snr = info.snr_db or 0.0
  if rx and rx.valid and (rx.age_ms or 999999) < 15000 then
    rssi = rx.rssi or rssi
    snr = rx.snr or snr
  end
  if rssi > peak_rssi then
    peak_rssi = rssi
  end

  if not info.enabled then
    lily.ui.set_text(w.hero, "Radio Off")
    lily.ui.set_value(w.bar, 0)
  else
    lily.ui.set_text(w.hero, string.format("%.0f dBm", rssi))
    lily.ui.set_value(w.bar, rssi_to_pct(rssi))
  end

  lily.ui.set_text(
    w.rf_meta,
    string.format("%.3f MHz  SF%d  BW%.1fk  SNR %+.1f dB",
      info.freq_mhz or 0, info.sf or 0, info.bw_khz or 0, snr)
  )
  lily.ui.set_text(w.row_rx, string.format("%d rx / %d tx", info.rx_count or 0, info.tx_count or 0))
  lily.ui.set_text(w.row_peak, string.format("%.0f dBm", peak_rssi))

  if rx and rx.valid then
    local age_s = math.floor((rx.age_ms or 0) / 1000)
    lily.ui.set_text(w.row_last, string.format("%dB · %ds ago", rx.len or 0, age_s))
  else
    lily.ui.set_text(w.row_last, "Waiting...")
  end

  if fix and fix.valid then
    if anchor then
      local dist = lily.gps.distance_m(anchor.lat, anchor.lon, fix.lat, fix.lon)
      local brg = lily.gps.bearing_deg(anchor.lat, anchor.lon, fix.lat, fix.lon)
      lily.ui.set_text(w.row_gps, string.format("%s @ %.0f deg", fmt_dist(dist), brg))
    else
      lily.ui.set_text(w.row_gps, string.format("Fix (%d sats)", fix.sats or 0))
    end
  else
    lily.ui.set_text(w.row_gps, "No GPS fix")
  end

  -- Periodic Geiger click when enabled
  local now = lily.sys.millis()
  if geiger_on and info.enabled then
    local interval = math.max(220, 1300 - rssi_to_pct(rssi) * 10)
    if (now - last_geiger_ms) >= interval then
      last_geiger_ms = now
      lily.audio.beep(rssi_to_hz(rssi), 25)
    end
  end

  last_rx_count = info.rx_count or 0
end

function on_init()
  lily.ui.set_title("Signal Meter")
  lily.sys.set_tick_ms(250)

  lily.ui.card()
  w.hero = lily.ui.label("-- dBm", { style = "hero", color = 0x5AD7F0 })
  w.bar = lily.ui.progress(0, 0x5AD7F0)
  w.rf_meta = lily.ui.label("Reading SX1262...", { style = "muted" })
  lily.ui.end_card()

  lily.ui.section("LINK TELEMETRY")
  lily.ui.card()
  w.row_rx = lily.ui.row("Packets", { value = "0 rx / 0 tx", icon = "radio" })
  w.row_last = lily.ui.row("Last RX", { value = "Waiting..." })
  w.row_peak = lily.ui.row("Session Peak", { value = "-- dBm" })
  w.row_gps = lily.ui.row("Anchor Range", { value = "No GPS fix", icon = "gps" })
  lily.ui.end_card()

  lily.ui.section("TOOLS")
  lily.ui.card()
  lily.ui.toggle("Geiger audio tone", false, function(on)
    geiger_on = on
    if on then
      lily.audio.beep(880, 40)
    end
  end)
  lily.ui.row("Set GPS anchor", {
    subtitle = "Lock current position for range test",
    icon = "gps",
    on_click = function()
      local fix = lily.gps.fix()
      if fix and fix.valid then
        anchor = { lat = fix.lat, lon = fix.lon }
        lily.audio.tone("ok")
        lily.ui.toast("GPS anchor locked", "ok")
        refresh_ui()
      else
        lily.ui.toast("Waiting for GPS fix", "warn")
      end
    end,
  })
  lily.ui.row("Reset peak", {
    subtitle = "Clear session peak RSSI",
    on_click = function()
      peak_rssi = -140.0
      refresh_ui()
    end,
  })
  lily.ui.end_card()

  refresh_ui()
end

function on_radio_rx(pkt)
  if pkt and pkt.rssi then
    if pkt.rssi > peak_rssi then
      peak_rssi = pkt.rssi
    end
    if geiger_on then
      lily.audio.beep(rssi_to_hz(pkt.rssi), 45)
    end
  end
  refresh_ui()
end

function on_tick(_dt)
  refresh_ui()
end
)LILY";

constexpr char k_calculator_manifest[] = R"LILY({
  "id": "calculator",
  "name": "Field Calc",
  "version": "1.0.0",
  "author": "Devsec AI",
  "description": "Calculator & RF dBm/mW / antenna wavelength tool",
  "category": "utility",
  "icon": "note",
  "entry": "main.lua",
  "api": 1,
  "permissions": []
}
)LILY";
constexpr char k_calculator_lua[] = R"LILY(-- Field Calc: Safe expression calculator & RF / field unit converter (0 permissions)

local w = {}
local last_val = 915.0

local safe_env = {
  abs = math.abs,
  acos = math.acos,
  asin = math.asin,
  atan = math.atan,
  ceil = math.ceil,
  cos = math.cos,
  deg = math.deg,
  exp = math.exp,
  floor = math.floor,
  log = math.log,
  log10 = function(x) return math.log(x, 10) end,
  max = math.max,
  min = math.min,
  pi = math.pi,
  rad = math.rad,
  sin = math.sin,
  sqrt = math.sqrt,
  tan = math.tan,
}

local function fmt_num(v)
  if v ~= v or v == math.huge or v == -math.huge then
    return "Error"
  end
  if math.abs(v - math.floor(v + 0.5)) < 1e-9 and math.abs(v) < 1e12 then
    return string.format("%.0f", v)
  end
  return string.format("%.6g", v)
end

local function update_conversions(x)
  last_val = x
  -- dBm <-> mW
  local mw = 10 ^ (x / 10.0)
  if x >= -60 and x <= 60 then
    lily.ui.set_text(w.row_dbm, string.format("%.3g mW", mw))
  else
    lily.ui.set_text(w.row_dbm, "--")
  end

  if x > 0 then
    local dbm = 10.0 * math.log(x, 10)
    lily.ui.set_text(w.row_mw, string.format("%.2f dBm", dbm))
    -- 1/4 wave whip length (0.95 velocity factor): 7125 / f_MHz cm
    local q_cm = 7125.0 / x
    local q_in = q_cm / 2.54
    lily.ui.set_text(w.row_ant, string.format("%.2f cm (%.2f in)", q_cm, q_in))
  else
    lily.ui.set_text(w.row_mw, "--")
    lily.ui.set_text(w.row_ant, "--")
  end

  lily.ui.set_text(w.row_dist, string.format("%.2f mi / %.2f km", x * 0.621371, x * 1.60934))
  lily.ui.set_text(w.row_temp, string.format("%.1f F / %.1f C", x * 1.8 + 32.0, (x - 32.0) / 1.8))
end

local function evaluate_expr(expr)
  if not expr or expr == "" then
    lily.ui.set_text(w.result, "= 0")
    update_conversions(0)
    return
  end
  local fn, err = load("return " .. expr, "calc", "t", safe_env)
  if not fn then
    lily.ui.set_text(w.result, "Syntax err")
    lily.ui.toast("Invalid expression", "warn")
    return
  end
  local ok, res = pcall(fn)
  if not ok or type(res) ~= "number" then
    lily.ui.set_text(w.result, "Math err")
    return
  end
  lily.ui.set_text(w.result, "= " .. fmt_num(res))
  update_conversions(res)
end

function on_init()
  lily.ui.set_title("Field Calc")
  lily.sys.set_tick_ms(1000)

  lily.ui.card()
  w.result = lily.ui.label("= 915", { style = "hero", color = 0x5AD7F0 })
  w.input = lily.ui.input("Expression (e.g. 915, 20, sqrt(2))", "915", function(txt)
    evaluate_expr(txt)
  end)
  lily.ui.button("Calculate", function()
    evaluate_expr(lily.ui.get_text(w.input))
  end)
  lily.ui.end_card()

  lily.ui.section("RF & FIELD CONVERTERS")
  lily.ui.card()
  w.row_ant = lily.ui.row("MHz -> 1/4 Wave", { value = "--", icon = "radio" })
  w.row_dbm = lily.ui.row("dBm -> mW", { value = "--" })
  w.row_mw = lily.ui.row("mW -> dBm", { value = "--" })
  w.row_dist = lily.ui.row("km <-> mi", { value = "--", icon = "gps" })
  w.row_temp = lily.ui.row("C <-> F", { value = "--" })
  lily.ui.end_card()

  lily.ui.section("PRESETS")
  lily.ui.card()
  lily.ui.row("915 MHz (US LoRa)", {
    value = "Ant len",
    on_click = function()
      lily.ui.set_text(w.input, "915")
      evaluate_expr("915")
    end,
  })
  lily.ui.row("22 dBm (SX1262 Max)", {
    value = "Power",
    on_click = function()
      lily.ui.set_text(w.input, "22")
      evaluate_expr("22")
    end,
  })
  lily.ui.end_card()

  evaluate_expr("915")
end
)LILY";

constexpr char k_morse_keyer_manifest[] = R"LILY({
  "id": "morse_keyer",
  "name": "Morse Keyer",
  "version": "1.0.0",
  "author": "Devsec AI",
  "description": "Text-to-Morse speaker keyer, WPM control & SOS/CQ",
  "category": "radio",
  "icon": "sound",
  "entry": "main.lua",
  "api": 1,
  "permissions": ["audio"]
}
)LILY";
constexpr char k_morse_keyer_lua[] = R"LILY(-- Morse Keyer: Non-blocking ITU Morse code audio player & manual CW keyer

local MORSE = {
  A = ".-",    B = "-...",  C = "-.-.",  D = "-..",   E = ".",
  F = "..-.",  G = "--.",   H = "....",  I = "..",    J = ".---",
  K = "-.-",   L = ".-..",  M = "--",    N = "-.",    O = "---",
  P = ".--.",  Q = "--.-",  R = ".-.",   S = "...",   T = "-",
  U = "..-",   V = "...-",  W = ".--",   X = "-..-",  Y = "-.--",
  Z = "--..",
  ["0"] = "-----", ["1"] = ".----", ["2"] = "..---", ["3"] = "...--",
  ["4"] = "....-", ["5"] = ".....", ["6"] = "-....", ["7"] = "--...",
  ["8"] = "---..", ["9"] = "----.",
  ["/"] = "-..-.", ["?"] = "..--..", ["."] = ".-.-.-", [","] = "--..--",
  ["-"] = "-....-",
}

local w = {}
local wpm = 16
local pitch_hz = 700
local queue = {}
local q_idx = 1
local next_step_ms = 0
local playing = false

local function dot_ms()
  return math.floor(1200 / wpm)
end

local function encode_preview(text)
  local parts = {}
  local up = string.upper(text or "")
  for i = 1, #up do
    local ch = string.sub(up, i, i)
    if ch == " " then
      parts[#parts + 1] = "/"
    elseif MORSE[ch] then
      parts[#parts + 1] = MORSE[ch]
    end
  end
  local out = table.concat(parts, " ")
  if out == "" then return "(enter text)" end
  if #out > 60 then return string.sub(out, 1, 57) .. "..." end
  return out
end

local function build_queue(text)
  queue = {}
  local up = string.upper(text or "")
  local u = dot_ms()
  for i = 1, #up do
    local ch = string.sub(up, i, i)
    if ch == " " then
      queue[#queue + 1] = { tone = false, ms = u * 4, label = "space" }
    elseif MORSE[ch] then
      local pat = MORSE[ch]
      for j = 1, #pat do
        local sym = string.sub(pat, j, j)
        local dur = (sym == "-") and (u * 3) or u
        queue[#queue + 1] = { tone = true, ms = dur, label = ch .. " " .. pat }
        queue[#queue + 1] = { tone = false, ms = u, label = ch .. " " .. pat }
      end
      queue[#queue + 1] = { tone = false, ms = u * 2, label = ch }
    end
  end
end

local function stop_tx()
  playing = false
  queue = {}
  q_idx = 1
  lily.audio.stop()
  lily.ui.set_text(w.status, "Ready")
end

local function start_tx(text)
  if lily.audio.is_silent() then
    lily.ui.toast("Silent mode is ON", "warn")
  end
  lily.ui.set_text(w.pattern, encode_preview(text))
  build_queue(text)
  if #queue == 0 then
    lily.ui.toast("Nothing to key", "warn")
    return
  end
  q_idx = 1
  playing = true
  next_step_ms = lily.sys.millis()
  lily.ui.set_text(w.status, "Transmitting...")
end

function on_init()
  lily.ui.set_title("Morse Keyer")
  lily.sys.set_tick_ms(33)

  lily.ui.card()
  w.status = lily.ui.label("Ready", { style = "title", color = 0x5AD7F0 })
  w.pattern = lily.ui.label(encode_preview("CQ OFFGRID"), { style = "mono" })
  w.input = lily.ui.input("Type message to key...", "CQ OFFGRID", function(txt)
    start_tx(txt)
  end)
  lily.ui.button("Play Message", function()
    if playing then
      stop_tx()
    else
      start_tx(lily.ui.get_text(w.input))
    end
  end)
  lily.ui.end_card()

  lily.ui.section("QUICK SIGNALS & MANUAL KEY")
  lily.ui.card()
  lily.ui.row("Send SOS (... --- ...)", {
    icon = "sound",
    on_click = function()
      lily.ui.set_text(w.input, "SOS")
      start_tx("SOS")
    end,
  })
  lily.ui.row("Send CQ CQ", {
    icon = "radio",
    on_click = function()
      lily.ui.set_text(w.input, "CQ CQ")
      start_tx("CQ CQ")
    end,
  })
  lily.ui.row("Manual Dot / Dash", {
    subtitle = "Tap or press [Space] for dot, [.] for dash",
    on_click = function()
      lily.audio.beep(pitch_hz, dot_ms())
    end,
  })
  lily.ui.end_card()

  lily.ui.section("KEYER TUNING")
  lily.ui.card()
  lily.ui.slider("Speed (WPM)", 10, 28, wpm, function(val)
    wpm = val
  end)
  lily.ui.toggle("High pitch (880 Hz)", false, function(on)
    pitch_hz = on and 880 or 700
    lily.audio.beep(pitch_hz, 60)
  end)
  lily.ui.end_card()
end

function on_key(key)
  if key == " " then
    lily.audio.beep(pitch_hz, dot_ms())
  elseif key == "." or key == "-" then
    lily.audio.beep(pitch_hz, dot_ms() * 3)
  end
end

function on_tick(_dt)
  if not playing then return end
  local now = lily.sys.millis()
  if now < next_step_ms then return end

  if q_idx > #queue then
    stop_tx()
    lily.ui.toast("Morse finished", "ok")
    return
  end

  local item = queue[q_idx]
  q_idx = q_idx + 1
  if item.tone then
    lily.audio.beep(pitch_hz, item.ms)
    lily.ui.set_text(w.status, "TX: " .. item.label)
  end
  next_step_ms = now + item.ms
end

function on_exit()
  lily.audio.stop()
end
)LILY";

constexpr char k_snake_manifest[] = R"LILY({
  "id": "snake",
  "name": "Snake",
  "version": "1.0.0",
  "author": "Devsec AI",
  "description": "2D Canvas arcade Snake with trackball & high score",
  "category": "game",
  "icon": "apps",
  "entry": "main.lua",
  "api": 1,
  "permissions": ["audio", "fs"]
}
)LILY";
constexpr char k_snake_lua[] = R"LILY(-- Snake: 20 FPS 2D Canvas arcade game with Trackball/WASD/Touch & persistent high score

local COLS = 30
local ROWS = 17
local CELL = 10
local OX = 10
local OY = 26

local COL_BG     = 0x0A0E10
local COL_BOARD  = 0x12191D
local COL_GRID   = 0x192328
local COL_BORDER = 0x28373E
local COL_HEAD   = 0x5AD7F0
local COL_BODY   = 0x2692A8
local COL_TAIL   = 0x175E6E
local COL_FOOD   = 0xFFA43A
local COL_TEXT   = 0xECF1F3
local COL_MUTED  = 0x7D8E94
local COL_ALERT  = 0xFF6B6B

local snake = {}
local dir_x, dir_y = 1, 0
local next_dx, next_dy = 1, 0
local food_x, food_y = 20, 8
local score = 0
local best = 0
local dead = false
local paused = false
local accum_ms = 0
local pulse = 0

local function load_best()
  local raw = lily.fs.read("highscore.txt")
  local n = tonumber(raw)
  if n and n > 0 then
    best = math.floor(n)
  end
end

local function save_best()
  lily.fs.write("highscore.txt", tostring(best))
end

local function spawn_food()
  for _ = 1, 80 do
    local fx = math.random(0, COLS - 1)
    local fy = math.random(0, ROWS - 1)
    local hit = false
    for i = 1, #snake do
      if snake[i].x == fx and snake[i].y == fy then
        hit = true
        break
      end
    end
    if not hit then
      food_x, food_y = fx, fy
      return
    end
  end
end

local function reset_game()
  snake = {
    { x = 10, y = 8 },
    { x = 9,  y = 8 },
    { x = 8,  y = 8 },
    { x = 7,  y = 8 },
  }
  dir_x, dir_y = 1, 0
  next_dx, next_dy = 1, 0
  score = 0
  dead = false
  paused = false
  accum_ms = 0
  spawn_food()
end

local function set_dir(dx, dy)
  if dead then
    reset_game()
    return
  end
  if paused then
    paused = false
  end
  if dx == -dir_x and dy == -dir_y then return end
  next_dx, next_dy = dx, dy
end

local function step_ms()
  local ms = 145 - score * 4
  if ms < 65 then ms = 65 end
  return ms
end

function on_init()
  math.randomseed(lily.sys.millis())
  load_best()
  lily.gfx.open()
  lily.sys.set_tick_ms(45)
  reset_game()
end

function on_trackball(dir)
  if dir == "up" then set_dir(0, -1)
  elseif dir == "down" then set_dir(0, 1)
  elseif dir == "left" then set_dir(-1, 0)
  elseif dir == "right" then set_dir(1, 0)
  elseif dir == "click" then
    if dead then reset_game() else paused = not paused end
  end
end

function on_key(key)
  local k = string.lower(key or "")
  if k == "w" then set_dir(0, -1)
  elseif k == "s" then set_dir(0, 1)
  elseif k == "a" then set_dir(-1, 0)
  elseif k == "d" then set_dir(1, 0)
  elseif k == " " or k == "enter" then
    if dead then reset_game() else paused = not paused end
  end
end

function on_touch(x, y, kind)
  if kind ~= "down" then return end
  if dead then
    reset_game()
    return
  end
  local dx = x - 160
  local dy = y - 110
  if math.abs(dx) > math.abs(dy) then
    set_dir(dx > 0 and 1 or -1, 0)
  else
    set_dir(0, dy > 0 and 1 or -1)
  end
end

function on_tick(dt)
  pulse = (pulse + 1) % 20
  if dead or paused then return end
  accum_ms = accum_ms + dt
  local step = step_ms()
  if accum_ms < step then return end
  accum_ms = accum_ms - step

  dir_x, dir_y = next_dx, next_dy
  local nx = snake[1].x + dir_x
  local ny = snake[1].y + dir_y

  if nx < 0 or nx >= COLS or ny < 0 or ny >= ROWS then
    dead = true
    lily.audio.beep(220, 160)
    return
  end
  for i = 1, #snake do
    if snake[i].x == nx and snake[i].y == ny then
      dead = true
      lily.audio.beep(220, 160)
      return
    end
  end

  table.insert(snake, 1, { x = nx, y = ny })
  if nx == food_x and ny == food_y then
    score = score + 1
    if score > best then
      best = score
      save_best()
    end
    lily.audio.beep(980, 45)
    spawn_food()
  else
    table.remove(snake)
  end
end

function on_draw()
  local g = lily.gfx
  g.clear(COL_BG)

  -- Top HUD
  g.text(10, 8, string.format("SNAKE  SCORE %d", score), COL_HEAD, 1)
  g.text(185, 8, string.format("BEST %d", best), COL_FOOD, 1)

  -- Arena frame
  g.round_rect(OX - 2, OY - 2, COLS * CELL + 4, ROWS * CELL + 4, 4, COL_BORDER, false)
  g.rect(OX, OY, COLS * CELL, ROWS * CELL, COL_BOARD, true)

  -- Subtle grid dots
  for gx = 1, COLS - 1 do
    for gy = 1, ROWS - 1 do
      if (gx % 3 == 0) and (gy % 3 == 0) then
        g.pixel(OX + gx * CELL, OY + gy * CELL, COL_GRID)
      end
    end
  end

  -- Pulsing food
  local fx = OX + food_x * CELL + 5
  local fy = OY + food_y * CELL + 5
  local fr = (pulse < 10) and 4 or 3
  g.circle(fx, fy, fr, COL_FOOD, true)

  -- Snake body
  for i = #snake, 1, -1 do
    local seg = snake[i]
    local px = OX + seg.x * CELL + 1
    local py = OY + seg.y * CELL + 1
    local col = (i == 1) and COL_HEAD or ((i == #snake) and COL_TAIL or COL_BODY)
    g.round_rect(px, py, CELL - 2, CELL - 2, 2, col, true)
  end

  -- Bottom hint
  g.text(10, 206, "Ball/WASD: Move  Click: Pause  Hold: Exit", COL_MUTED, 1)

  if paused and not dead then
    g.round_rect(96, 86, 128, 42, 8, 0x151B1E, true)
    g.round_rect(96, 86, 128, 42, 8, COL_HEAD, false)
    g.text(124, 96, "PAUSED", COL_HEAD, 2)
    g.text(114, 116, "Click to resume", COL_TEXT, 1)
  elseif dead then
    g.round_rect(76, 76, 168, 62, 8, 0x151B1E, true)
    g.round_rect(76, 76, 168, 62, 8, COL_ALERT, false)
    g.text(106, 86, "GAME OVER", COL_ALERT, 2)
    g.text(102, 108, string.format("Score %d  Best %d", score, best), COL_TEXT, 1)
    g.text(104, 122, "Click / Space retry", COL_MUTED, 1)
  end

  g.present()
end
)LILY";

constexpr StarterAppAsset kStarterApps[] = {
    {"signal_meter", k_signal_meter_manifest, k_signal_meter_lua},
    {"calculator", k_calculator_manifest, k_calculator_lua},
    {"morse_keyer", k_morse_keyer_manifest, k_morse_keyer_lua},
    {"snake", k_snake_manifest, k_snake_lua},
};

}  // namespace

size_t starterAppCount() { return sizeof(kStarterApps) / sizeof(kStarterApps[0]); }

const StarterAppAsset* starterAppAt(size_t index) {
  return (index < starterAppCount()) ? &kStarterApps[index] : nullptr;
}

}  // namespace lily::lua
