#pragma once

#include <cstddef>
#include <cstdint>
#include "lily/core/result.hpp"

namespace lily::core {

enum class ScreenId : uint8_t {
  Home = 0,
  Messages,
  Conversation,
  JoinChannel,
  Radio,
  RadioConfig,
  RadioConsole,
  Gps,
  GpsMap,
  MapDownloader,
  GpsSettings,
  Sound,
  VoiceMemos,
  Apps,
  Settings,
  KeyboardSettings,
  AppearanceSettings,
  DisplaySettings,
  BatterySettings,
  StorageSettings,
  WifiSettings,
  BluetoothSettings,
  FilesApp,
  NotesApp,
  NodeIdentity,
  AboutSettings,
  LuaAppRunner,
  WebConsole,
};

struct ScreenFrame {
  ScreenId id = ScreenId::Home;
  uint16_t focusIndex = 0;
};

template <size_t MaxDepth = 8>
class ScreenStack {
 public:
  static_assert(MaxDepth >= 2, "ScreenStack requires at least 2 slots");

  ScreenStack() {
    frames_[0] = ScreenFrame{ScreenId::Home, 0};
    depth_ = 1;
  }

  Error push(ScreenId next) {
    if (frames_[depth_ - 1].id == next) {
      return Error::Ok;
    }
    if (depth_ >= MaxDepth) {
      return Error::OutOfMemory;
    }
    frames_[depth_] = ScreenFrame{next, 0};
    ++depth_;
    return Error::Ok;
  }

  Result<ScreenId> pop() {
    if (depth_ <= 1) {
      return Result<ScreenId>::fail(Error::NotFound);
    }
    --depth_;
    return Result<ScreenId>::success(frames_[depth_ - 1].id);
  }

  void goHome() {
    depth_ = 1;
    frames_[0].id = ScreenId::Home;
  }

  ScreenId current() const { return frames_[depth_ - 1].id; }
  bool isHome() const { return depth_ == 1 && frames_[0].id == ScreenId::Home; }
  size_t depth() const { return depth_; }

  uint16_t currentFocusIndex() const { return frames_[depth_ - 1].focusIndex; }
  void setCurrentFocusIndex(uint16_t idx) { frames_[depth_ - 1].focusIndex = idx; }

 private:
  ScreenFrame frames_[MaxDepth]{};
  size_t depth_ = 1;
};

}  // namespace lily::core
