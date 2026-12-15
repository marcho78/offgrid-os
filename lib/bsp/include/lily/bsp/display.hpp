#pragma once

#include <cstdint>
#define LGFX_USE_V1
#include <LovyanGFX.hpp>
#include "lily/bsp/bus.hpp"
#include "lily/core/result.hpp"

namespace lily::bsp {

class TDeckPanelDevice : public lgfx::LGFX_Device {
 public:
  TDeckPanelDevice();

 private:
  lgfx::Bus_SPI bus_;
  lgfx::Panel_ST7789 panel_;
  lgfx::Light_PWM light_;
};

class Display {
 public:
  core::Error init(SpiBus& spiBus, uint8_t initialBrightnessPct = 70);

  void setBrightness(uint8_t pct);
  uint8_t brightness() const { return brightnessPct_; }

  // Put ST7789 LCD + PWM backlight into low-power sleep while keeping OS & radios live.
  void setSleep(bool sleeping, bool restoreBacklight = true);
  bool isSleeping() const { return sleeping_; }

  void setRotation(uint8_t rot);

  core::Error fillScreen(uint32_t rgb888);
  core::Error flushRect(int32_t x,
                        int32_t y,
                        int32_t w,
                        int32_t h,
                        const uint16_t* rgb565Pixels,
                        bool swapBytes = true);

  // Access raw LovyanGFX device for bring-up / diagnostics (caller holds SpiGuard)
  TDeckPanelDevice& raw() { return lcd_; }
  SpiBus* spiBus() { return spi_; }

  uint16_t width() const { return static_cast<uint16_t>(lcd_.width()); }
  uint16_t height() const { return static_cast<uint16_t>(lcd_.height()); }
  bool isInitialized() const { return initialized_; }

 private:
  TDeckPanelDevice lcd_{};
  SpiBus* spi_ = nullptr;
  uint8_t brightnessPct_ = 70;
  bool sleeping_ = false;
  bool initialized_ = false;
};

}  // namespace lily::bsp
