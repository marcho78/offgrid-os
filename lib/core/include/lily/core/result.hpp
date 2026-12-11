#pragma once

#include <cstdint>

namespace lily::core {

enum class Error : uint8_t {
  Ok = 0,
  InvalidArg,
  NotInitialized,
  Timeout,
  BusBusy,
  HardwareFault,
  NotFound,
  NoMedia,
  OutOfMemory,
  Unsupported,
  Blocked,
};

template <typename T>
struct Result {
  T value{};
  Error error = Error::Ok;

  constexpr bool ok() const { return error == Error::Ok; }

  static constexpr Result<T> success(const T& v) { return Result<T>{v, Error::Ok}; }
  static constexpr Result<T> fail(Error err) { return Result<T>{T{}, err}; }
};

inline const char* errorToString(Error err) {
  switch (err) {
    case Error::Ok:
      return "ok";
    case Error::InvalidArg:
      return "invalid_arg";
    case Error::NotInitialized:
      return "not_initialized";
    case Error::Timeout:
      return "timeout";
    case Error::BusBusy:
      return "bus_busy";
    case Error::HardwareFault:
      return "hardware_fault";
    case Error::NotFound:
      return "not_found";
    case Error::NoMedia:
      return "no_media";
    case Error::OutOfMemory:
      return "out_of_memory";
    case Error::Unsupported:
      return "unsupported";
    case Error::Blocked:
      return "blocked";
  }
  return "unknown";
}

}  // namespace lily::core
