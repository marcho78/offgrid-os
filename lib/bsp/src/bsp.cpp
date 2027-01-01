#include "lily/bsp/bsp.hpp"

#include <Arduino.h>
#include <SPI.h>
#include "lily/bsp/pins.hpp"

namespace lily::bsp {

namespace {

bool waitRadioNotBusy(uint32_t timeoutMs) {
  const uint32_t start = millis();
  while (digitalRead(pins::kRadioBusy) == HIGH) {
    if ((millis() - start) >= timeoutMs) {
      return false;
    }
    delay(1);
  }
  return true;
}

#if defined(LILYOS_HAS_GPS)
GpsProbeResult tryGpsBaud(uint32_t baud, uint32_t listenMs) {
  GpsProbeResult res{};
  Serial1.end();
  Serial1.begin(baud, SERIAL_8N1, pins::kGpsRx, pins::kGpsTx);

  const uint32_t start = millis();
  bool capturing = false;
  size_t pos = 0;

  while ((millis() - start) < listenMs) {
    while (Serial1.available() > 0) {
      const int raw = Serial1.read();
      if (raw < 0) {
        break;
      }
      const char c = static_cast<char>(raw);
      ++res.bytesSeen;

      if (c == '$') {
        capturing = true;
        pos = 0;
        res.sampleSentence[pos++] = c;
      } else if (capturing) {
        if (c == '\r' || c == '\n') {
          res.sampleSentence[pos] = '\0';
          if (pos >= 6 && res.sampleSentence[0] == '$' && res.sampleSentence[1] == 'G') {
            res.detected = true;
            res.baudRate = baud;
            return res;
          }
          capturing = false;
          pos = 0;
        } else if (pos + 1 < sizeof(res.sampleSentence)) {
          res.sampleSentence[pos++] = (c >= 0x20 && c <= 0x7E) ? c : '?';
        }
      }
    }
    delay(5);
  }
  return res;
}
#endif

}  // namespace

Sx1262ProbeResult Bsp::probeSx1262() {
  Sx1262ProbeResult res{};
  if (!spi_.isInitialized()) {
    return res;
  }

  pinMode(pins::kRadioRst, OUTPUT);
  pinMode(pins::kRadioBusy, INPUT);
  pinMode(pins::kRadioDio1, INPUT);

  // Clean hardware reset pulse on SX1262
  digitalWrite(pins::kRadioRst, LOW);
  delay(5);
  digitalWrite(pins::kRadioRst, HIGH);
  delay(10);
  if (!waitRadioNotBusy(60)) {
    return res;
  }

  SpiGuard guard(spi_, 200);
  if (!guard.acquired()) {
    return res;
  }
  spi_.deselectAll();

  const SPISettings radioSpi(2000000U, MSBFIRST, SPI_MODE0);

  // 1. GetStatus (0xC0)
  SPI.beginTransaction(radioSpi);
  digitalWrite(pins::kRadioCs, LOW);
  SPI.transfer(0xC0);
  res.statusByte = SPI.transfer(0x00);
  digitalWrite(pins::kRadioCs, HIGH);
  SPI.endTransaction();

  waitRadioNotBusy(20);

  // 2. ReadRegister 0x0740..0x0741 (LoRa sync word; reset default is 0x1424)
  SPI.beginTransaction(radioSpi);
  digitalWrite(pins::kRadioCs, LOW);
  SPI.transfer(0x1D);
  SPI.transfer(0x07);
  SPI.transfer(0x40);
  SPI.transfer(0x00);  // dummy status byte
  const uint8_t swHi = SPI.transfer(0x00);
  const uint8_t swLo = SPI.transfer(0x00);
  digitalWrite(pins::kRadioCs, HIGH);
  SPI.endTransaction();

  res.syncWordReg = static_cast<uint16_t>((static_cast<uint16_t>(swHi) << 8) | swLo);
  res.responsive = (res.statusByte != 0x00 && res.statusByte != 0xFF && res.syncWordReg != 0x0000 &&
                    res.syncWordReg != 0xFFFF);
  return res;
}

GpsProbeResult Bsp::probeGps() {
#if !defined(LILYOS_HAS_GPS)
  return GpsProbeResult{};
#else
  // On boards with an optional plug-in GNSS socket (Heltec V4 L76K), power on
  // and pulse hardware reset before probing, and power back off if absent.
  if (pins::kGpsEn >= 0) {
    pinMode(pins::kGpsEn, OUTPUT);
    digitalWrite(pins::kGpsEn, pins::kGpsEnActiveLow ? LOW : HIGH);
    if (pins::kGpsStandby >= 0) {
      pinMode(pins::kGpsStandby, OUTPUT);
      digitalWrite(pins::kGpsStandby, HIGH);
    }
    if (pins::kGpsRst >= 0) {
      pinMode(pins::kGpsRst, OUTPUT);
      digitalWrite(pins::kGpsRst, LOW);
      delay(120);
      digitalWrite(pins::kGpsRst, HIGH);
    }
    delay(280);
  }

  // Heltec V4 socket targets Quectel L76K (9600 default); T-Deck Plus targets MIA-M10Q (38400 default)
  const uint32_t firstBaud = (pins::kGpsEn >= 0) ? 9600U : 38400U;
  const uint32_t secondBaud = (pins::kGpsEn >= 0) ? 38400U : 9600U;
  GpsProbeResult res = tryGpsBaud(firstBaud, 750U);
  if (res.detected) {
    return res;
  }
  GpsProbeResult fallback = tryGpsBaud(secondBaud, 750U);
  if (fallback.detected) {
    return fallback;
  }

  if (pins::kGpsEn >= 0) {
    // No external GPS module plugged in -> turn GNSS rail off (0 mA idle draw)
    Serial1.end();
    digitalWrite(pins::kGpsEn, pins::kGpsEnActiveLow ? HIGH : LOW);
    if (pins::kGpsStandby >= 0) {
      digitalWrite(pins::kGpsStandby, LOW);
    }
  }
  // Return whichever baud saw more raw bytes for diagnostics
  return fallback.bytesSeen > res.bytesSeen ? fallback : res;
#endif
}

BspDiagReport Bsp::init() {
  BspDiagReport report{};
  report.psramOk = psramFound();
  report.psramBytes = ESP.getPsramSize();
  report.flashBytes = ESP.getFlashChipSize();

  // 1. Power rail MUST be enabled first on battery (Vext on Heltec, peripheral rail on T-Deck)
  power_.enablePeripherals(true);
  power_.initBatteryAdc();
  for (int i = 0; i < 5; ++i) {
    report.battery = power_.readBattery(/*forceSample=*/true);
    delay(10);
  }

  // 2. Shared SPI & I2C buses
  spi_.init();
  i2c_.init();

  // 3. Persistent NVS settings
  settingsNvs_.init();
  auto cfgRes = settingsNvs_.load();
  settings_ = cfgRes.ok() ? cfgRes.value : core::defaultSettings();

  // 4. Display & input peripherals
#if defined(LILYOS_BOARD_HELTEC)
  report.displayOk = (display_.init(i2c_, settings_.displayBrightnessPct) == core::Error::Ok);
  auto scanRes = i2c_.scan();
  if (scanRes.ok()) {
    report.i2c = scanRes.value;
  }
  report.touchOk = false;
  report.keyboardOk = false;
#else
  auto scanRes = i2c_.scan();
  if (scanRes.ok()) {
    report.i2c = scanRes.value;
  }
  report.displayOk = (display_.init(spi_, settings_.displayBrightnessPct) == core::Error::Ok);
  report.touchOk = (touch_.init(i2c_) == core::Error::Ok);
  report.keyboardOk =
      (keyboard_.init(i2c_, settings_.kbBrightnessPct, settings_.kbTimeoutSec) == core::Error::Ok);
  trackball_.init(settings_.trackballSpeed, settings_.trackballAccel, settings_.trackballHoldMs);
#endif

  // 5. Storage (LittleFS + MicroSD where present)
  storage_.init(spi_);
  report.storage = storage_.stats();

  // 6. Non-destructive SX1262 & GPS probes
  report.sx1262 = probeSx1262();
  report.gps = probeGps();

  return report;
}

}  // namespace lily::bsp
