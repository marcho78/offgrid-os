#include <Arduino.h>
#include "lily/bsp/bus.hpp"
#include "lily/bsp/display.hpp"
#include "lily/bsp/keyboard.hpp"
#include "lily/bsp/power.hpp"
#include "lily/bsp/touch.hpp"
#include "lily/bsp/trackball.hpp"

static lily::bsp::BoardPower gPower;
static lily::bsp::SpiBus gSpi;
static lily::bsp::I2cBus gI2c;
static lily::bsp::Display gDisplay;
static lily::bsp::Touch gTouch;
static lily::bsp::Keyboard gKeyboard;
static lily::bsp::Trackball gTrackball;

void setup() {
  Serial.begin(115200);
  gPower.enablePeripherals(true);
  gPower.initBatteryAdc();
  gSpi.init();
  gI2c.init();
  gDisplay.init(gSpi, 70);
  gTouch.init(gI2c);
  gKeyboard.init(gI2c, 60, 15);
  gTrackball.init(3, true, 500);
}

void loop() {
  const uint32_t now = millis();
  gKeyboard.pollChar(now);
  gKeyboard.updateBacklightTimer(now);
  gTouch.poll();
  gTrackball.poll(now);
  delay(20);
}
