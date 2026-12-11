#include "lily/radio/radio_hal.hpp"

namespace lily::radio {

LilyRadioHal::LilyRadioHal(bsp::SpiBus& bus)
    : ArduinoHal(SPI, SPISettings(2000000U, MSBFIRST, SPI_MODE0)), bus_(bus) {}

void LilyRadioHal::spiBegin() {
  // Shared SPI2 bus is already initialized by bsp::SpiBus::init().
  // Never re-call SPI.begin() here to avoid resetting ST7789 / MicroSD pins.
}

void LilyRadioHal::spiBeginTransaction() {
  locked_ = bus_.lock(250);
  if (locked_) {
    bus_.deselectAll();
    ArduinoHal::spiBeginTransaction();
  }
}

void LilyRadioHal::spiEndTransaction() {
  if (locked_) {
    ArduinoHal::spiEndTransaction();
    bus_.deselectAll();
    locked_ = false;
    bus_.unlock();
  }
}

void LilyRadioHal::spiEnd() {
  // Never shut down shared SPI2 bus.
}

}  // namespace lily::radio
