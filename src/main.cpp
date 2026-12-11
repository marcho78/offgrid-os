#include <Arduino.h>
#include "lily/bsp/bus.hpp"
#include "lily/bsp/display.hpp"
#include "lily/bsp/power.hpp"

static lily::bsp::BoardPower gPower;
static lily::bsp::SpiBus gSpi;
static lily::bsp::I2cBus gI2c;
static lily::bsp::Display gDisplay;

void setup() {
  Serial.begin(115200);
  gPower.enablePeripherals(true);
  gPower.initBatteryAdc();
  gSpi.init();
  gI2c.init();
  gDisplay.init(gSpi, 70);
}

void loop() {
  delay(1000);
}
