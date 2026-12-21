#pragma once

#include <cstdint>
#include "lily/bsp/bus.hpp"
#include "lily/core/result.hpp"

namespace lily::bsp {

// Lightweight zero-dependency SSD1306 128x64 I2C OLED driver for Heltec WiFi LoRa 32 V3.
// Keeps a 1 KB monochrome framebuffer (128 * 64 / 8) and exposes Display-compatible
// setBrightness() / setSleep() / isSleeping() methods for Web Console integration.
class HeltecOled {
 public:
  static constexpr uint16_t kWidth = 128;
  static constexpr uint16_t kHeight = 64;
  static constexpr size_t kBufSize = (kWidth * kHeight) / 8;

  core::Error init(I2cBus& i2cBus, uint8_t initialBrightnessPct = 70);

  void setBrightness(uint8_t pct);
  uint8_t brightness() const { return brightnessPct_; }

  void setSleep(bool sleeping, bool restoreBacklight = true);
  bool isSleeping() const { return sleeping_; }
  bool isInitialized() const { return initialized_; }

  uint16_t width() const { return kWidth; }
  uint16_t height() const { return kHeight; }

  // Drawing primitives (1-bit framebuffer; call flush() to push over I2C)
  void clear();
  void setPixel(int16_t x, int16_t y, bool on = true);
  void fillRect(int16_t x, int16_t y, int16_t w, int16_t h, bool on = true);
  void drawHLine(int16_t x, int16_t y, int16_t w, bool on = true);
  void drawRect(int16_t x, int16_t y, int16_t w, int16_t h, bool on = true);
  void drawChar(int16_t x, int16_t y, char ch, bool on = true, uint8_t scale = 1);
  void drawText(int16_t x, int16_t y, const char* text, bool on = true, uint8_t scale = 1);
  void drawProgressBar(int16_t x, int16_t y, int16_t w, int16_t h, uint8_t pct);
  core::Error flush();

 private:
  core::Error sendCmd(uint8_t cmd);
  core::Error sendCmdList(const uint8_t* cmds, size_t len);

  I2cBus* i2c_ = nullptr;
  uint8_t fb_[kBufSize]{};
  uint8_t brightnessPct_ = 70;
  bool sleeping_ = false;
  bool initialized_ = false;
};

}  // namespace lily::bsp
