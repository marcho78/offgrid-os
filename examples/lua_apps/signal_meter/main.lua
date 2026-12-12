-- Signal Meter: Live LoRa RSSI/SNR instrument, GPS anchor range & Geiger audio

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
