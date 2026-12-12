-- Field Calc: Safe expression calculator & RF / field unit converter (0 permissions)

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
