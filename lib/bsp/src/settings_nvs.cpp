#include "lily/bsp/settings_nvs.hpp"

#include <Preferences.h>

namespace lily::bsp {

namespace {
constexpr const char* kNvsNamespace = "lilyos";
constexpr const char* kCfgKey = "cfg_v1";
constexpr const char* kChatHopsKey = "chat_hops";
}  // namespace

core::Error SettingsNvs::init() {
  initialized_ = true;
  return core::Error::Ok;
}

core::Result<core::SettingsModel> SettingsNvs::load() {
  if (!initialized_) {
    return core::Result<core::SettingsModel>::fail(core::Error::NotInitialized);
  }
  Preferences prefs;
  if (!prefs.begin(kNvsNamespace, /*readOnly=*/false)) {
    return core::Result<core::SettingsModel>::success(core::defaultSettings());
  }

  core::SettingsModel raw{};
  if (prefs.isKey(kCfgKey) && prefs.getBytesLength(kCfgKey) == sizeof(core::SettingsModel)) {
    prefs.getBytes(kCfgKey, &raw, sizeof(core::SettingsModel));
    raw.showChatHops = prefs.getBool(kChatHopsKey, true);
    prefs.end();
    return core::Result<core::SettingsModel>::success(core::sanitizeSettings(raw));
  }
  const core::SettingsModel defaults = core::defaultSettings();
  prefs.putBytes(kCfgKey, &defaults, sizeof(core::SettingsModel));
  prefs.putBool(kChatHopsKey, defaults.showChatHops);
  prefs.end();
  return core::Result<core::SettingsModel>::success(defaults);
}

core::Error SettingsNvs::save(const core::SettingsModel& model) {
  if (!initialized_) {
    return core::Error::NotInitialized;
  }
  const core::SettingsModel clean = core::sanitizeSettings(model);
  Preferences prefs;
  if (!prefs.begin(kNvsNamespace, /*readOnly=*/false)) {
    return core::Error::HardwareFault;
  }
  const size_t written = prefs.putBytes(kCfgKey, &clean, sizeof(core::SettingsModel));
  prefs.putBool(kChatHopsKey, clean.showChatHops);
  prefs.end();
  return written == sizeof(core::SettingsModel) ? core::Error::Ok : core::Error::HardwareFault;
}

core::Error SettingsNvs::reset() {
  if (!initialized_) {
    return core::Error::NotInitialized;
  }
  Preferences prefs;
  if (!prefs.begin(kNvsNamespace, /*readOnly=*/false)) {
    return core::Error::HardwareFault;
  }
  prefs.clear();
  prefs.end();
  return core::Error::Ok;
}

}  // namespace lily::bsp
