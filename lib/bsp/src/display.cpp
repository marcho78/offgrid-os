#if !defined(LILYOS_TARGET_HELTEC_V3)
#include "lily/bsp/display.hpp"

#include <Arduino.h>
#include "lily/bsp/pins.hpp"

namespace lily::bsp {

TDeckPanelDevice::TDeckPanelDevice() {
  {
    auto cfg = bus_.config();
    cfg.spi_host = SPI2_HOST;
    cfg.spi_mode = 0;
    cfg.freq_write = 40000000;
    cfg.freq_read = 16000000;
    cfg.spi_3wire = false;  // Keep MISO active for shared SD & SX1262 bus
    cfg.use_lock = true;
    cfg.dma_channel = SPI_DMA_CH_AUTO;
    cfg.pin_sclk = pins::kSpiSck;
    cfg.pin_mosi = pins::kSpiMosi;
    cfg.pin_miso = pins::kSpiMiso;
    cfg.pin_dc = pins::kTftDc;
    bus_.config(cfg);
    panel_.setBus(&bus_);
  }

  {
    auto cfg = panel_.config();
    cfg.pin_cs = pins::kTftCs;
    cfg.pin_rst = -1;
    cfg.pin_busy = -1;
    cfg.panel_width = 240;
    cfg.panel_height = 320;
    cfg.offset_x = 0;
    cfg.offset_y = 0;
    cfg.offset_rotation = 0;
    cfg.dummy_read_pixel = 8;
    cfg.dummy_read_bits = 1;
    cfg.readable = false;
    cfg.invert = true;
    cfg.rgb_order = false;
    cfg.dlen_16bit = false;
    cfg.bus_shared = true;
    panel_.config(cfg);
  }

  {
    auto cfg = light_.config();
    cfg.pin_bl = pins::kTftBl;
    cfg.invert = false;
    cfg.freq = 12000;
    cfg.pwm_channel = 0;
    light_.config(cfg);
    panel_.setLight(&light_);
  }

  setPanel(&panel_);
}

namespace {

uint8_t perceptualPwm(uint8_t pct) {
  if (pct == 0) {
    return 0;
  }
  if (pct >= 100) {
    return 255;
  }
  // Gentle quadratic gamma curve so low brightness steps feel smooth to the eye
  const uint32_t scaled = (static_cast<uint32_t>(pct) * static_cast<uint32_t>(pct) * 245U) / 10000U;
  return static_cast<uint8_t>(10U + scaled);
}

}  // namespace

core::Error Display::init(SpiBus& spiBus, uint8_t initialBrightnessPct) {
  if (initialized_) {
    return core::Error::Ok;
  }
  if (!spiBus.isInitialized()) {
    return core::Error::NotInitialized;
  }
  spi_ = &spiBus;

  SpiGuard guard(*spi_, 200);
  if (!guard.acquired()) {
    return core::Error::BusBusy;
  }

  if (!lcd_.init()) {
    return core::Error::HardwareFault;
  }
  lcd_.setRotation(1);  // Landscape 320x240 upright above keyboard
  lcd_.setColorDepth(16);
  lcd_.fillScreen(0x0A0E10U);  // LilyOS ground surface
  initialized_ = true;
  setBrightness(initialBrightnessPct);
  return core::Error::Ok;
}

void Display::setBrightness(uint8_t pct) {
  brightnessPct_ = pct > 100 ? 100 : pct;
  if (!initialized_ || sleeping_) {
    return;
  }
  lcd_.setBrightness(perceptualPwm(brightnessPct_));
}

void Display::setSleep(bool sleeping, bool restoreBacklight) {
  if (!initialized_ || spi_ == nullptr || sleeping == sleeping_) {
    return;
  }
  if (sleeping) {
    lcd_.setBrightness(0);
    {
      SpiGuard guard(*spi_, 200);
      if (guard.acquired()) {
        lcd_.sleep();
      }
    }
    sleeping_ = true;
  } else {
    {
      SpiGuard guard(*spi_, 200);
      if (guard.acquired()) {
        lcd_.wakeup();
      }
    }
    sleeping_ = false;
    if (restoreBacklight) {
      lcd_.setBrightness(perceptualPwm(brightnessPct_));
    }
  }
}

void Display::setRotation(uint8_t rot) {
  if (!initialized_ || spi_ == nullptr) {
    return;
  }
  SpiGuard guard(*spi_, 100);
  if (guard.acquired()) {
    lcd_.setRotation(rot & 0x03);
  }
}

core::Error Display::fillScreen(uint32_t rgb888) {
  if (!initialized_ || spi_ == nullptr) {
    return core::Error::NotInitialized;
  }
  if (sleeping_) {
    return core::Error::Ok;
  }
  SpiGuard guard(*spi_, 200);
  if (!guard.acquired()) {
    return core::Error::BusBusy;
  }
  lcd_.startWrite();
  lcd_.fillScreen(rgb888);
  lcd_.endWrite();
  return core::Error::Ok;
}

core::Error Display::flushRect(int32_t x,
                               int32_t y,
                               int32_t w,
                               int32_t h,
                               const uint16_t* rgb565Pixels,
                               bool swapBytes) {
  if (!initialized_ || spi_ == nullptr) {
    return core::Error::NotInitialized;
  }
  if (sleeping_) {
    return core::Error::Ok;
  }
  if (rgb565Pixels == nullptr || w <= 0 || h <= 0) {
    return core::Error::InvalidArg;
  }
  SpiGuard guard(*spi_, 100);
  if (!guard.acquired()) {
    return core::Error::BusBusy;
  }
  lcd_.startWrite();
  lcd_.setSwapBytes(swapBytes);
  lcd_.pushImage(x, y, w, h, rgb565Pixels);
  lcd_.endWrite();
  return core::Error::Ok;
}

}  // namespace lily::bsp
#endif
