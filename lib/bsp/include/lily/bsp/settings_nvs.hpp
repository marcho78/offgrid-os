#pragma once

#include "lily/core/result.hpp"
#include "lily/core/settings_model.hpp"

namespace lily::bsp {

class SettingsNvs {
 public:
  core::Error init();
  core::Result<core::SettingsModel> load();
  core::Error save(const core::SettingsModel& model);
  core::Error reset();

  bool isInitialized() const { return initialized_; }

 private:
  bool initialized_ = false;
};

}  // namespace lily::bsp
