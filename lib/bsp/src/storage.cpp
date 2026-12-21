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

core::Error Storage::mountSd(bool formatIfNoFat) {
  if (pins::kSdCs < 0) {
    sdMounted_ = false;
    return core::Error::NoMedia;
  }
  if (spi_ == nullptr || !spi_->isInitialized()) {
    return core::Error::NotInitialized;
  }
  SpiGuard guard(*spi_, formatIfNoFat ? 30000U : 500U);
  if (!guard.acquired()) {
    return core::Error::BusBusy;
  }

  if (sdMounted_) {
    SD.end();
    sdMounted_ = false;
  }

  spi_->deselectAll();
  if (!SD.begin(pins::kSdCs, SPI, 16000000U, "/sd", 5, formatIfNoFat)) {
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

core::Error Storage::ensureAppsDir() {
  if (!sdMounted_ || spi_ == nullptr) {
    return core::Error::NoMedia;
  }
  SpiGuard guard(*spi_, 500U);
  if (!guard.acquired()) {
    return core::Error::BusBusy;
  }
  if (SD.exists("/apps")) {
    return core::Error::Ok;
  }
  return SD.mkdir("/apps") ? core::Error::Ok : core::Error::HardwareFault;
}

core::Error Storage::verifySdReadWrite() {
  if (!sdMounted_ || spi_ == nullptr) {
    return core::Error::NoMedia;
  }
  SpiGuard guard(*spi_, 500U);
  if (!guard.acquired()) {
    return core::Error::BusBusy;
  }
  static constexpr const char* kProbePath = "/.lilyos_rw_test";
  static constexpr const char* kPayload = "lilyos-ok";

  File wf = SD.open(kProbePath, FILE_WRITE);
  if (!wf) {
    return core::Error::HardwareFault;
  }
  wf.print(kPayload);
  wf.close();

  File rf = SD.open(kProbePath, FILE_READ);
  if (!rf) {
    return core::Error::HardwareFault;
  }
  char readBack[16]{};
  const size_t n = rf.readBytes(readBack, sizeof(readBack) - 1);
  rf.close();
  SD.remove(kProbePath);

  return (n == strlen(kPayload) && strcmp(readBack, kPayload) == 0) ? core::Error::Ok
                                                                    : core::Error::HardwareFault;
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
