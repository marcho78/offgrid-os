#include <Arduino.h>
#include <cstdio>
#include <cstring>
#include "lily/bsp/bsp.hpp"
#include "lily/bsp/pins.hpp"

namespace {

// LilyOS Design Tokens (RGB888)
constexpr uint32_t kColGround = 0x0A0E10U;
constexpr uint32_t kColGroup = 0x151B1EU;
constexpr uint32_t kColTile = 0x1C2327U;
constexpr uint32_t kColDivider = 0x263034U;
constexpr uint32_t kColCyan = 0x5AD7F0U;
constexpr uint32_t kColCyanBg = 0x0F4652U;
constexpr uint32_t kColText = 0xECF1F3U;
constexpr uint32_t kColSub = 0x9DAEB4U;
constexpr uint32_t kColGreen = 0x4CD964U;
constexpr uint32_t kColAmber = 0xFFA43AU;
constexpr uint32_t kColRed = 0xD92D20U;

lily::bsp::Bsp gBsp;
lily::bsp::BspDiagReport gDiag{};

uint8_t gLastKey = 0;
char gTypedBuf[26] = "";
size_t gTypedLen = 0;
const char* gLastTbAction = "none";
lily::bsp::TouchPoint gLastTouch{};
bool gHadTouch = false;
int16_t gPrevCrossX = -1;
int16_t gPrevCrossY = -1;
uint8_t gKbBlStep = 2;  // 0%, 50%, 100%
uint32_t gLastBatMs = 0;
uint32_t gLastSerialHeartbeatMs = 0;
uint32_t gBootMs = 0;

const char* actionName(lily::core::TrackballAction a) {
  switch (a) {
    case lily::core::TrackballAction::Up:
      return "UP";
    case lily::core::TrackballAction::Down:
      return "DOWN";
    case lily::core::TrackballAction::Left:
      return "LEFT";
    case lily::core::TrackballAction::Right:
      return "RIGHT";
    case lily::core::TrackballAction::Click:
      return "CLICK";
    case lily::core::TrackballAction::Hold:
      return "HOLD";
  }
  return "?";
}

void logDiagToSerial(const lily::bsp::BspDiagReport& d) {
  Serial.println("========================================");
  Serial.println("LilyOS BSP Bring-Up Diagnostic Report");
  Serial.println("========================================");
  Serial.printf("PSRAM:    %s (%lu bytes)\n", d.psramOk ? "OK" : "FAIL",
                static_cast<unsigned long>(d.psramBytes));
  Serial.printf("Flash:    %lu bytes\n", static_cast<unsigned long>(d.flashBytes));
  Serial.printf("Battery:  %u mV (%u%%) charging=%s\n", d.battery.millivolts, d.battery.percent,
                d.battery.chargingGuess ? "yes" : "no");
  Serial.printf("I2C (%u): ", static_cast<unsigned>(d.i2c.count));
  for (size_t i = 0; i < d.i2c.count; ++i) {
    Serial.printf("0x%02X ", d.i2c.addresses[i]);
  }
  Serial.println();
  Serial.printf("Display:  %s (%ux%u)\n", d.displayOk ? "OK" : "FAIL", gBsp.display().width(),
                gBsp.display().height());
  Serial.printf("Touch:    %s (addr=0x%02X id=%s max=%ux%u)\n", d.touchOk ? "OK" : "FAIL",
                gBsp.touch().address(), gBsp.touch().productId(), gBsp.touch().panelMaxX(),
                gBsp.touch().panelMaxY());
  Serial.printf("Keyboard: %s (addr=0x55 bl=%u%%)\n", d.keyboardOk ? "OK" : "FAIL",
                gBsp.keyboard().configuredBacklightPct());
  Serial.printf("LittleFS: %s (%llu/%llu KB)\n", d.storage.littlefsMounted ? "OK" : "FAIL",
                static_cast<unsigned long long>(d.storage.littlefsUsedBytes / 1024ULL),
                static_cast<unsigned long long>(d.storage.littlefsTotalBytes / 1024ULL));
  Serial.printf("MicroSD:  %s (type=%u total=%llu MB free=%llu MB /apps=%s)\n",
                d.storage.sdMounted ? "OK" : "NO_CARD", d.storage.sdCardType,
                static_cast<unsigned long long>(d.storage.sdTotalBytes / (1024ULL * 1024ULL)),
                static_cast<unsigned long long>(d.storage.sdFreeBytes() / (1024ULL * 1024ULL)),
                d.storage.sdHasAppsDir ? "yes" : "no");
  Serial.printf("SX1262:   %s (status=0x%02X sync=0x%04X)\n",
                d.sx1262.responsive ? "OK" : "FAIL", d.sx1262.statusByte, d.sx1262.syncWordReg);
  Serial.printf("GPS:      %s (baud=%lu bytes=%lu sample=%s)\n",
                d.gps.detected ? "OK" : "NO_NMEA", static_cast<unsigned long>(d.gps.baudRate),
                static_cast<unsigned long>(d.gps.bytesSeen),
                d.gps.sampleSentence[0] ? d.gps.sampleSentence : "-");
  Serial.println("========================================");
}

void drawStatusRow(lily::bsp::TDeckPanelDevice& lcd,
                   int x,
                   int y,
                   const char* label,
                   const char* val,
                   uint32_t dotColor) {
  lcd.fillCircle(x + 4, y + 6, 3, dotColor);
  lcd.setTextColor(kColSub, kColGroup);
  lcd.setCursor(x + 12, y + 2);
  lcd.print(label);
  lcd.setTextColor(kColText, kColGroup);
  lcd.setCursor(x + 68, y + 2);
  lcd.print(val);
}

void drawStaticDashboard() {
  lily::bsp::SpiGuard guard(gBsp.spi(), 300);
  if (!guard.acquired()) {
    return;
  }
  auto& lcd = gBsp.display().raw();
  lcd.startWrite();
  lcd.fillScreen(kColGround);
  lcd.setTextSize(1);

  // Top 20px status bar
  lcd.setTextColor(kColText, kColGround);
  lcd.setCursor(10, 6);
  lcd.print("LilyOS · BSP Bring-Up");

  // Status pill
  lcd.fillRoundRect(156, 2, 76, 16, 8, kColCyanBg);
  lcd.fillCircle(164, 10, 3, kColCyan);
  lcd.setTextColor(kColCyan, kColCyanBg);
  lcd.setCursor(171, 6);
  lcd.print("T-Deck+");

  // Left card: Hardware Probes
  lcd.fillRoundRect(10, 26, 300, 114, 12, kColGroup);
  char buf[48];

  snprintf(buf, sizeof(buf), "%u MB OPI", static_cast<unsigned>(gDiag.psramBytes / (1024U * 1024U)));
  drawStatusRow(lcd, 18, 32, "PSRAM", gDiag.psramOk ? buf : "FAIL",
                gDiag.psramOk ? kColGreen : kColRed);

  buf[0] = '\0';
  size_t off = 0;
  for (size_t i = 0; i < gDiag.i2c.count && off + 6 < sizeof(buf); ++i) {
    off += snprintf(buf + off, sizeof(buf) - off, "0x%02X ", gDiag.i2c.addresses[i]);
  }
  drawStatusRow(lcd, 18, 49, "I2C", gDiag.i2c.count ? buf : "none",
                gDiag.i2c.count >= 2 ? kColGreen : kColAmber);

  snprintf(buf, sizeof(buf), "%s  0x%04X (st 0x%02X)",
           gDiag.sx1262.responsive ? "OK" : "FAIL", gDiag.sx1262.syncWordReg,
           gDiag.sx1262.statusByte);
  drawStatusRow(lcd, 18, 66, "SX1262", buf, gDiag.sx1262.responsive ? kColGreen : kColRed);

  if (gDiag.gps.detected) {
    snprintf(buf, sizeof(buf), "%lu baud  %.22s", static_cast<unsigned long>(gDiag.gps.baudRate),
             gDiag.gps.sampleSentence);
  } else {
    snprintf(buf, sizeof(buf), "no NMEA (%lu B)", static_cast<unsigned long>(gDiag.gps.bytesSeen));
  }
  drawStatusRow(lcd, 18, 83, "GPS", buf, gDiag.gps.detected ? kColGreen : kColAmber);

  if (gDiag.storage.sdMounted) {
    snprintf(buf, sizeof(buf), "FAT OK  %llu MB free",
             static_cast<unsigned long long>(gDiag.storage.sdFreeBytes() / (1024ULL * 1024ULL)));
  } else {
    snprintf(buf, sizeof(buf), "No card");
  }
  drawStatusRow(lcd, 18, 100, "MicroSD", buf, gDiag.storage.sdMounted ? kColGreen : kColAmber);

  snprintf(buf, sizeof(buf), "LFS %s (%llu KB) · Touch 0x%02X",
           gDiag.storage.littlefsMounted ? "OK" : "FAIL",
           static_cast<unsigned long long>(gDiag.storage.littlefsTotalBytes / 1024ULL),
           gBsp.touch().address());
  drawStatusRow(lcd, 18, 117, "Sys", buf,
                (gDiag.storage.littlefsMounted && gDiag.touchOk) ? kColGreen : kColAmber);

  // Bottom card: Interactive Input Verification
  lcd.fillRoundRect(10, 146, 300, 86, 12, kColGroup);
  lcd.drawFastHLine(18, 174, 284, kColDivider);
  lcd.drawFastHLine(18, 202, 284, kColDivider);
  lcd.endWrite();
}

void drawDynamicSection() {
  lily::bsp::SpiGuard guard(gBsp.spi(), 150);
  if (!guard.acquired()) {
    return;
  }
  auto& lcd = gBsp.display().raw();
  char buf[64];

  lcd.startWrite();
  lcd.setTextSize(1);

  // Battery in top-right status bar
  lcd.fillRect(240, 2, 74, 16, kColGround);
  lcd.setTextColor(kColText, kColGround);
  snprintf(buf, sizeof(buf), "%u.%02uV %u%%", gDiag.battery.millivolts / 1000U,
           (gDiag.battery.millivolts % 1000U) / 10U, gDiag.battery.percent);
  lcd.setCursor(242, 6);
  lcd.print(buf);

  // Row 1: Keyboard
  lcd.fillRect(16, 151, 288, 20, kColGroup);
  lcd.setTextColor(kColCyan, kColGroup);
  lcd.setCursor(18, 156);
  lcd.print("KB");
  lcd.setTextColor(kColText, kColGroup);
  if (gLastKey >= 0x20 && gLastKey <= 0x7E) {
    snprintf(buf, sizeof(buf), "'%c' 0x%02X | %s", static_cast<char>(gLastKey), gLastKey, gTypedBuf);
  } else if (gLastKey != 0) {
    snprintf(buf, sizeof(buf), "0x%02X | %s", gLastKey, gTypedBuf);
  } else {
    snprintf(buf, sizeof(buf), "Type keys  (Alt+B or '!' BL)");
  }
  lcd.setCursor(44, 156);
  lcd.print(buf);

  // Row 2: Trackball
  const auto raw = gBsp.trackball().rawCounts();
  lcd.fillRect(16, 179, 288, 20, kColGroup);
  lcd.setTextColor(kColCyan, kColGroup);
  lcd.setCursor(18, 184);
  lcd.print("TB");
  lcd.setTextColor(kColText, kColGroup);
  snprintf(buf, sizeof(buf), "U:%lu D:%lu L:%lu R:%lu  [%s]", static_cast<unsigned long>(raw.up),
           static_cast<unsigned long>(raw.down), static_cast<unsigned long>(raw.left),
           static_cast<unsigned long>(raw.right), gLastTbAction);
  lcd.setCursor(44, 184);
  lcd.print(buf);

  // Row 3: Touch
  lcd.fillRect(16, 207, 288, 20, kColGroup);
  lcd.setTextColor(kColCyan, kColGroup);
  lcd.setCursor(18, 212);
  lcd.print("TCH");
  lcd.setTextColor(kColText, kColGroup);
  if (gHadTouch) {
    snprintf(buf, sizeof(buf), "(%d,%d) raw(%d,%d) %s", gLastTouch.x, gLastTouch.y,
             gLastTouch.rawX, gLastTouch.rawY, gLastTouch.pressed ? "DOWN" : "UP");
  } else {
    snprintf(buf, sizeof(buf), "Tap screen to test crosshair");
  }
  lcd.setCursor(44, 212);
  lcd.print(buf);

  // Draw live touch dot
  if (gLastTouch.pressed) {
    if (gPrevCrossX >= 0) {
      lcd.drawCircle(gPrevCrossX, gPrevCrossY, 6, kColTile);
    }
    lcd.drawCircle(gLastTouch.x, gLastTouch.y, 6, kColCyan);
    gPrevCrossX = gLastTouch.x;
    gPrevCrossY = gLastTouch.y;
  }

  lcd.endWrite();
}

}  // namespace

void setup() {
  Serial.begin(115200);
  gBootMs = millis();

  gDiag = gBsp.init();
  if (!gDiag.storage.sdMounted) {
    // Only formats if card responded with FR_NO_FILESYSTEM (no valid FAT volume)
    if (gBsp.storage().mountSd(/*formatIfNoFat=*/true) == lily::core::Error::Ok) {
      gBsp.storage().ensureAppsDir();
      gDiag.storage = gBsp.storage().stats();
    }
  } else if (!gDiag.storage.sdHasAppsDir) {
    gBsp.storage().ensureAppsDir();
    gDiag.storage = gBsp.storage().stats();
  }
  if (gDiag.storage.sdMounted) {
    const auto rwErr = gBsp.storage().verifySdReadWrite();
    Serial.printf("MicroSD R/W test: %s\n", lily::core::errorToString(rwErr));
  }

  drawStaticDashboard();
  drawDynamicSection();
  logDiagToSerial(gDiag);
}

void loop() {
  const uint32_t now = millis();
  bool dirty = false;

  // Re-print boot report once after USB CDC attaches (~2.5s post-boot)
  if (gLastSerialHeartbeatMs == 0 && (now - gBootMs) > 2500U) {
    gLastSerialHeartbeatMs = now;
    logDiagToSerial(gDiag);
  }

  // Poll Keyboard
  const auto keyRes = gBsp.keyboard().pollChar(now);
  if (keyRes.ok() && keyRes.value != 0) {
    gLastKey = keyRes.value;
    Serial.printf("[KB] char=0x%02X ('%c')\n", gLastKey,
                  (gLastKey >= 0x20 && gLastKey <= 0x7E) ? static_cast<char>(gLastKey) : '.');
    if (gLastKey == '!') {
      static constexpr uint8_t kLevels[3] = {0, 50, 100};
      gKbBlStep = static_cast<uint8_t>((gKbBlStep + 1) % 3);
      gBsp.keyboard().setBacklight(kLevels[gKbBlStep]);
      Serial.printf("[KB] backlight -> %u%%\n", kLevels[gKbBlStep]);
    } else if (gLastKey == '\b' || gLastKey == 0x7F) {
      if (gTypedLen > 0) {
        gTypedBuf[--gTypedLen] = '\0';
      }
    } else if (gLastKey >= 0x20 && gLastKey <= 0x7E) {
      if (gTypedLen + 1 >= sizeof(gTypedBuf)) {
        gTypedLen = 0;
      }
      gTypedBuf[gTypedLen++] = static_cast<char>(gLastKey);
      gTypedBuf[gTypedLen] = '\0';
    }
    dirty = true;
  }
  gBsp.keyboard().updateBacklightTimer(now);

  // Poll Trackball
  const auto tb = gBsp.trackball().poll(now);
  if (tb.hasEvent) {
    gLastTbAction = actionName(tb.action);
    const auto raw = gBsp.trackball().rawCounts();
    Serial.printf("[TB] action=%s steps=%u (U=%lu D=%lu L=%lu R=%lu)\n", gLastTbAction, tb.steps,
                  static_cast<unsigned long>(raw.up), static_cast<unsigned long>(raw.down),
                  static_cast<unsigned long>(raw.left), static_cast<unsigned long>(raw.right));
    dirty = true;
  }

  // Poll Touch
  const auto touchRes = gBsp.touch().poll();
  if (touchRes.ok()) {
    const auto& pt = touchRes.value;
    if (pt.pressed != gLastTouch.pressed ||
        (pt.pressed && (pt.x != gLastTouch.x || pt.y != gLastTouch.y))) {
      gLastTouch = pt;
      gHadTouch = true;
      Serial.printf("[TOUCH] pressed=%d xy=(%d,%d) raw=(%d,%d)\n", pt.pressed ? 1 : 0, pt.x, pt.y,
                    pt.rawX, pt.rawY);
      dirty = true;
    }
  }

  // Refresh battery every 2 seconds
  if ((now - gLastBatMs) >= 2000U) {
    gLastBatMs = now;
    gDiag.battery = gBsp.power().readBattery();
    dirty = true;
  }

  if (dirty) {
    drawDynamicSection();
  }
  delay(15);
}
