#pragma once

#include <cstddef>
#include <cstdint>
#include "lily/core/result.hpp"

namespace lily::core {

enum class EventType : uint8_t {
  Key = 0,
  Trackball,
  Touch,
  Battery,
  RadioState,
  GpsFix,
  SendPositionRequest,
  Toast,
};

enum class TrackballAction : uint8_t {
  Up = 0,
  Down,
  Left,
  Right,
  Click,
  Hold,
};

struct KeyEventData {
  uint8_t ascii;
  uint8_t raw;
};

struct TrackballEventData {
  TrackballAction action;
  uint8_t steps;
};

struct TouchEventData {
  int16_t x;
  int16_t y;
  bool pressed;
};

struct BatteryEventData {
  uint16_t millivolts;
  uint8_t percent;
  bool chargingGuess;
};

struct RadioStateEventData {
  bool txActive;
  int16_t rssiDbm;
  int16_t snrTenthsDb;
  uint16_t airtimeMs;
};

struct GpsFixEventData {
  bool has3dFix;
  uint8_t satsUsed;
  uint8_t satsVisible;
};

struct ToastEventData {
  char message[48];
};

struct OsEvent {
  EventType type = EventType::Toast;
  uint32_t timestampMs = 0;
  union Payload {
    KeyEventData key;
    TrackballEventData trackball;
    TouchEventData touch;
    BatteryEventData battery;
    RadioStateEventData radio;
    GpsFixEventData gps;
    ToastEventData toast;
    Payload() : key{0, 0} {}
  } data;
};

using EventCallback = void (*)(const OsEvent& ev, void* ctx);

template <size_t Capacity = 32, size_t MaxSubscribers = 16>
class EventBus {
 public:
  static_assert(Capacity > 0, "EventBus capacity must be > 0");
  static_assert(MaxSubscribers > 0, "EventBus subscriber slots must be > 0");

  Result<uint16_t> subscribe(EventCallback cb, void* ctx = nullptr) {
    return subscribeInternal(false, EventType::Key, cb, ctx);
  }

  Result<uint16_t> subscribe(EventType filter, EventCallback cb, void* ctx = nullptr) {
    return subscribeInternal(true, filter, cb, ctx);
  }

  Error unsubscribe(uint16_t handle) {
    if (handle == 0) {
      return Error::InvalidArg;
    }
    for (size_t i = 0; i < MaxSubscribers; ++i) {
      if (subs_[i].active && subs_[i].handle == handle) {
        subs_[i].active = false;
        subs_[i].cb = nullptr;
        subs_[i].ctx = nullptr;
        return Error::Ok;
      }
    }
    return Error::NotFound;
  }

  Error publish(const OsEvent& ev) {
    if (count_ >= Capacity) {
      ++dropped_;
      return Error::OutOfMemory;
    }
    queue_[tail_] = ev;
    tail_ = (tail_ + 1) % Capacity;
    ++count_;
    return Error::Ok;
  }

  size_t dispatchAll() {
    size_t dispatched = 0;
    const size_t initial = count_;
    for (size_t n = 0; n < initial && count_ > 0; ++n) {
      const OsEvent ev = queue_[head_];
      head_ = (head_ + 1) % Capacity;
      --count_;
      for (size_t i = 0; i < MaxSubscribers; ++i) {
        if (!subs_[i].active || subs_[i].cb == nullptr) {
          continue;
        }
        if (subs_[i].filtered && subs_[i].filter != ev.type) {
          continue;
        }
        subs_[i].cb(ev, subs_[i].ctx);
      }
      ++dispatched;
    }
    return dispatched;
  }

  size_t pending() const { return count_; }
  uint32_t droppedCount() const { return dropped_; }

 private:
  struct Subscriber {
    bool active = false;
    bool filtered = false;
    EventType filter = EventType::Key;
    uint16_t handle = 0;
    EventCallback cb = nullptr;
    void* ctx = nullptr;
  };

  Result<uint16_t> subscribeInternal(bool filtered, EventType filter, EventCallback cb, void* ctx) {
    if (cb == nullptr) {
      return Result<uint16_t>::fail(Error::InvalidArg);
    }
    for (size_t i = 0; i < MaxSubscribers; ++i) {
      if (!subs_[i].active) {
        ++nextHandle_;
        if (nextHandle_ == 0) {
          nextHandle_ = 1;
        }
        subs_[i].active = true;
        subs_[i].filtered = filtered;
        subs_[i].filter = filter;
        subs_[i].handle = nextHandle_;
        subs_[i].cb = cb;
        subs_[i].ctx = ctx;
        return Result<uint16_t>::success(nextHandle_);
      }
    }
    return Result<uint16_t>::fail(Error::OutOfMemory);
  }

  OsEvent queue_[Capacity]{};
  size_t head_ = 0;
  size_t tail_ = 0;
  size_t count_ = 0;
  uint32_t dropped_ = 0;
  Subscriber subs_[MaxSubscribers]{};
  uint16_t nextHandle_ = 0;
};

}  // namespace lily::core
