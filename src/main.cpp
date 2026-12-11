#include <Arduino.h>
#include "lily/bsp/bsp.hpp"

static lily::bsp::Bsp gBsp;

void setup() {
  Serial.begin(115200);
  delay(200);
  const auto diag = gBsp.init();
  Serial.printf("LilyOS BSP init: psram=%u display=%d touch=%d kb=%d sd=%d sx1262=%d gps=%lu\n",
                diag.psramBytes,
                diag.displayOk,
                diag.touchOk,
                diag.keyboardOk,
                diag.storage.sdMounted,
                diag.sx1262.responsive,
                static_cast<unsigned long>(diag.gps.baudRate));
}

void loop() {
  const uint32_t now = millis();
  gBsp.keyboard().pollChar(now);
  gBsp.keyboard().updateBacklightTimer(now);
  gBsp.touch().poll();
  gBsp.trackball().poll(now);
  delay(20);
}
