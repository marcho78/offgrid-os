#pragma once

#include <RadioLib.h>
#include <SPI.h>
#include "lily/bsp/bus.hpp"

namespace lily::radio {

// RadioLib HAL that serializes every SX1262 SPI burst through bsp::SpiBus
// so ST7789 display flushes and MicroSD transfers never collide on SPI2.
class LilyRadioHal final : public ArduinoHal {
 public:
  explicit LilyRadioHal(bsp::SpiBus& bus);

  void spiBegin() override;
  void spiBeginTransaction() override;
  void spiEndTransaction() override;
  void spiEnd() override;

 private:
  bsp::SpiBus& bus_;
  bool locked_ = false;
};

}  // namespace lily::radio
