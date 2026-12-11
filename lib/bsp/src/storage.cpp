#include "lily/bsp/storage.hpp"

#include <Arduino.h>
#include <LittleFS.h>
#include <SD.h>
#include <SPI.h>
#include "lily/bsp/pins.hpp"

namespace lily::bsp {

core::Error Storage::init(SpiBus& spiBus) {
  spi_ = &spiBus;

  if (!littlefsMounted_) {
    // Partition label "spiffs" matches partitions/lilyos_16mb.csv
    littlefsMounted_ = LittleFS.begin(/*formatOnFail=*/true, "/littlefs", 10, "spiffs");
  }

  // Attempt MicroSD mount (gracefully returns NoMedia if card absent)
  const core::Error sdErr = mountSd();
  if (!littlefsMounted_ && sdErr != core::Error::Ok) {
    return core::Error::HardwareFault;
  }
  return core::Error::Ok;
}

core::Error Storage::mountSd() {
  if (spi_ == nullptr || !spi_->isInitialized()) {
    return core::Error::NotInitialized;
  }
  SpiGuard guard(*spi_, 500);
  if (!guard.acquired()) {
    return core::Error::BusBusy;
  }

  if (sdMounted_) {
    SD.end();
    sdMounted_ = false;
  }

  spi_->deselectAll();
  if (!SD.begin(pins::kSdCs, SPI, 16000000U)) {
    sdMounted_ = false;
    return core::Error::NoMedia;
  }

  const uint8_t cardType = SD.cardType();
  if (cardType == CARD_NONE) {
    SD.end();
    sdMounted_ = false;
    return core::Error::NoMedia;
  }

  sdMounted_ = true;
  return core::Error::Ok;
}

void Storage::unmountSd() {
  if (!sdMounted_ || spi_ == nullptr) {
    return;
  }
  SpiGuard guard(*spi_, 500);
  if (guard.acquired()) {
    SD.end();
    sdMounted_ = false;
  }
}

StorageStats Storage::stats() {
  StorageStats st{};
  st.littlefsMounted = littlefsMounted_;
  if (littlefsMounted_) {
    st.littlefsTotalBytes = LittleFS.totalBytes();
    st.littlefsUsedBytes = LittleFS.usedBytes();
  }

  st.sdMounted = sdMounted_;
  if (sdMounted_ && spi_ != nullptr) {
    SpiGuard guard(*spi_, 300);
    if (guard.acquired()) {
      st.sdCardType = SD.cardType();
      st.sdTotalBytes = SD.totalBytes();
      st.sdUsedBytes = SD.usedBytes();
      st.sdHasAppsDir = SD.exists("/apps");
    }
  }
  return st;
}

}  // namespace lily::bsp
