#if !defined(LILYOS_TARGET_HELTEC_V3)
#include "lily/bsp/trackball.hpp"

#include <Arduino.h>
#include "lily/bsp/pins.hpp"

namespace lily::bsp {

namespace {

volatile uint32_t gDeltaUp = 0;
volatile uint32_t gDeltaDown = 0;
volatile uint32_t gDeltaLeft = 0;
volatile uint32_t gDeltaRight = 0;

volatile uint32_t gTotalUp = 0;
volatile uint32_t gTotalDown = 0;
volatile uint32_t gTotalLeft = 0;
volatile uint32_t gTotalRight = 0;

void IRAM_ATTR isrTrackballUp() {
  gDeltaUp = gDeltaUp + 1;
  gTotalUp = gTotalUp + 1;
}

void IRAM_ATTR isrTrackballDown() {
  gDeltaDown = gDeltaDown + 1;
  gTotalDown = gTotalDown + 1;
}

void IRAM_ATTR isrTrackballLeft() {
  gDeltaLeft = gDeltaLeft + 1;
  gTotalLeft = gTotalLeft + 1;
}

void IRAM_ATTR isrTrackballRight() {
  gDeltaRight = gDeltaRight + 1;
  gTotalRight = gTotalRight + 1;
}

uint8_t consumeDelta(volatile uint32_t& counter) {
  noInterrupts();
  const uint32_t val = counter;
  counter = 0;
  interrupts();
  return val > 255 ? 255 : static_cast<uint8_t>(val);
}

}  // namespace

void Trackball::init(uint8_t speed, bool accel, uint16_t holdMs) {
  if (initialized_) {
    configure(speed, accel, holdMs);
    return;
  }

  pinMode(pins::kTrackballUp, INPUT_PULLUP);
  pinMode(pins::kTrackballDown, INPUT_PULLUP);
  pinMode(pins::kTrackballLeft, INPUT_PULLUP);
  pinMode(pins::kTrackballRight, INPUT_PULLUP);
  pinMode(pins::kTrackballClick, INPUT_PULLUP);

  attachInterrupt(digitalPinToInterrupt(pins::kTrackballUp), isrTrackballUp, FALLING);
  attachInterrupt(digitalPinToInterrupt(pins::kTrackballDown), isrTrackballDown, FALLING);
  attachInterrupt(digitalPinToInterrupt(pins::kTrackballLeft), isrTrackballLeft, FALLING);
  attachInterrupt(digitalPinToInterrupt(pins::kTrackballRight), isrTrackballRight, FALLING);

  processor_.configure(speed, accel, holdMs);
  initialized_ = true;
}

void Trackball::configure(uint8_t speed, bool accel, uint16_t holdMs) {
  processor_.configure(speed, accel, holdMs);
}

core::TrackballOutput Trackball::poll(uint32_t nowMs) {
  if (!initialized_) {
    return {};
  }

  const bool pressed = (digitalRead(pins::kTrackballClick) == LOW);
  const auto btnOut = processor_.updateButton(pressed, nowMs);
  if (btnOut.hasEvent) {
    return btnOut;
  }

  const uint8_t up = consumeDelta(gDeltaUp);
  if (up > 0) {
    return processor_.feedDirection(core::TrackballAction::Up, up, nowMs);
  }
  const uint8_t down = consumeDelta(gDeltaDown);
  if (down > 0) {
    return processor_.feedDirection(core::TrackballAction::Down, down, nowMs);
  }
  const uint8_t left = consumeDelta(gDeltaLeft);
  if (left > 0) {
    return processor_.feedDirection(core::TrackballAction::Left, left, nowMs);
  }
  const uint8_t right = consumeDelta(gDeltaRight);
  if (right > 0) {
    return processor_.feedDirection(core::TrackballAction::Right, right, nowMs);
  }
  return {};
}

TrackballRawCounts Trackball::rawCounts() const {
  noInterrupts();
  TrackballRawCounts c{};
  c.up = gTotalUp;
  c.down = gTotalDown;
  c.left = gTotalLeft;
  c.right = gTotalRight;
  interrupts();
  c.clickHeld = (digitalRead(pins::kTrackballClick) == LOW);
  return c;
}

}  // namespace lily::bsp
#endif
