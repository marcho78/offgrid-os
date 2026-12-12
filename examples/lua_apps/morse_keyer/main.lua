-- Morse Keyer: Non-blocking ITU Morse code audio player & manual CW keyer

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
