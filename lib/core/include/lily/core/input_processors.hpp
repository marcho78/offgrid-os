#pragma once

#include <cstdint>
#include "lily/core/event_bus.hpp"

namespace lily::core {

struct TrackballOutput {
  bool hasEvent = false;
  TrackballAction action = TrackballAction::Click;
  uint8_t steps = 0;
};

class TrackballProcessor {
 public:
  void configure(uint8_t speed, bool accel, uint16_t holdMs) {
    speed_ = speed < 1 ? 1 : (speed > 5 ? 5 : speed);
    accel_ = accel;
    holdMs_ = holdMs < 250 ? 250 : (holdMs > 1500 ? 1500 : holdMs);
  }

  TrackballOutput feedDirection(TrackballAction dir, uint8_t pulses, uint32_t nowMs) {
    TrackballOutput out{};
    if (pulses == 0) {
      return out;
    }
    if (dir != lastDir_ || (nowMs - lastPulseMs_) > 250) {
      accumPulses_ = 0;
      rapidStreak_ = 0;
    }
    const uint32_t dt = nowMs - lastPulseMs_;
    lastPulseMs_ = nowMs;
    lastDir_ = dir;

    const uint8_t threshold = pulsesPerStep(speed_);
    accumPulses_ = static_cast<uint16_t>(accumPulses_ + pulses);
    if (accumPulses_ < threshold) {
      return out;
    }

    uint8_t baseSteps = static_cast<uint8_t>(accumPulses_ / threshold);
    accumPulses_ = static_cast<uint16_t>(accumPulses_ % threshold);

    if (accel_ && dt > 0 && dt <= 80) {
      if (rapidStreak_ < 10) {
        ++rapidStreak_;
      }
      if (rapidStreak_ >= 3) {
        baseSteps = static_cast<uint8_t>(baseSteps * 2);
      }
    } else {
      rapidStreak_ = 0;
    }

    out.hasEvent = true;
    out.action = dir;
    out.steps = baseSteps;
    return out;
  }

  TrackballOutput updateButton(bool pressed, uint32_t nowMs) {
    TrackballOutput out{};
    if (pressed && !btnPressed_) {
      btnPressed_ = true;
      holdFired_ = false;
      pressStartMs_ = nowMs;
      return out;
    }
    if (pressed && btnPressed_) {
      if (!holdFired_ && (nowMs - pressStartMs_) >= holdMs_) {
        holdFired_ = true;
        out.hasEvent = true;
        out.action = TrackballAction::Hold;
        out.steps = 1;
      }
      return out;
    }
    if (!pressed && btnPressed_) {
      btnPressed_ = false;
      if (!holdFired_) {
        out.hasEvent = true;
        out.action = TrackballAction::Click;
        out.steps = 1;
      }
      holdFired_ = false;
    }
    return out;
  }

 private:
  static constexpr uint8_t pulsesPerStep(uint8_t speed) {
    // Speed 1 -> 3 pulses/step, 2..3 -> 2 pulses/step, 4..5 -> 1 pulse/step
    switch (speed) {
      case 1:
        return 3;
      case 2:
      case 3:
        return 2;
      default:
        return 1;
    }
  }

  uint8_t speed_ = 3;
  bool accel_ = true;
  uint16_t holdMs_ = 500;

  TrackballAction lastDir_ = TrackballAction::Up;
  uint16_t accumPulses_ = 0;
  uint32_t lastPulseMs_ = 0;
  uint8_t rapidStreak_ = 0;

  bool btnPressed_ = false;
  bool holdFired_ = false;
  uint32_t pressStartMs_ = 0;
};

struct TextAction {
  uint8_t backspaces = 0;
  char chars[3]{};
  uint8_t count = 0;
};

class TextInputProcessor {
 public:
  void configure(bool autoCap, bool doubleSpacePeriod) {
    autoCap_ = autoCap;
    doubleSpacePeriod_ = doubleSpacePeriod;
  }

  void resetContext() {
    pendingCap_ = true;
    prevWasWordChar_ = false;
    prevWasSingleSpace_ = false;
    lastSpaceMs_ = 0;
  }

  TextAction processChar(char ch, uint32_t nowMs, bool atStartOfText) {
    TextAction out{};
    if (atStartOfText) {
      pendingCap_ = true;
      prevWasWordChar_ = false;
      prevWasSingleSpace_ = false;
    }

    if (ch == ' ') {
      if (doubleSpacePeriod_ && prevWasSingleSpace_ && prevWasWordChar_ &&
          (nowMs - lastSpaceMs_) <= 600) {
        out.backspaces = 1;
        out.chars[0] = '.';
        out.chars[1] = ' ';
        out.count = 2;
        pendingCap_ = true;
        prevWasSingleSpace_ = false;
        prevWasWordChar_ = false;
        return out;
      }
      out.chars[0] = ' ';
      out.count = 1;
      prevWasSingleSpace_ = prevWasWordChar_;
      lastSpaceMs_ = nowMs;
      return out;
    }

    prevWasSingleSpace_ = false;

    if (ch == '\b' || ch == 0x7F) {
      out.backspaces = 1;
      prevWasWordChar_ = false;
      return out;
    }

    char emitted = ch;
    if (autoCap_ && pendingCap_ && ch >= 'a' && ch <= 'z') {
      emitted = static_cast<char>(ch - ('a' - 'A'));
      pendingCap_ = false;
    } else if ((ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9')) {
      pendingCap_ = false;
    }

    if (ch == '.' || ch == '!' || ch == '?' || ch == '\n') {
      pendingCap_ = true;
      prevWasWordChar_ = false;
    } else {
      prevWasWordChar_ = (ch >= 0x21 && ch <= 0x7E);
    }

    out.chars[0] = emitted;
    out.count = 1;
    return out;
  }

 private:
  bool autoCap_ = true;
  bool doubleSpacePeriod_ = true;
  bool pendingCap_ = true;
  bool prevWasWordChar_ = false;
  bool prevWasSingleSpace_ = false;
  uint32_t lastSpaceMs_ = 0;
};

class BacklightTimer {
 public:
  void setTimeoutSec(uint16_t timeoutSec) { timeoutSec_ = timeoutSec; }

  void onActivity(uint32_t nowMs) {
    lastActivityMs_ = nowMs;
    hasActivity_ = true;
  }

  bool isActive(uint32_t nowMs) const {
    if (timeoutSec_ == 0) {
      return true;
    }
    if (!hasActivity_) {
      return false;
    }
    const int32_t elapsed = static_cast<int32_t>(nowMs - lastActivityMs_);
    if (elapsed < 0) {
      return true;
    }
    const uint32_t timeoutMs = static_cast<uint32_t>(timeoutSec_) * 1000U;
    return static_cast<uint32_t>(elapsed) < timeoutMs;
  }

 private:
  uint16_t timeoutSec_ = 15;
  uint32_t lastActivityMs_ = 0;
  bool hasActivity_ = false;
};

}  // namespace lily::core
