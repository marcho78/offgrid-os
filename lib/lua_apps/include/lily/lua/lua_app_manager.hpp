#pragma once

#include <cstddef>
#include <cstdint>
#include "lily/bsp/bsp.hpp"
#include "lily/core/lua_app_types.hpp"
#include "lily/core/result.hpp"
#include "lily/ui/icons.hpp"
#include "lily/ui/theme.hpp"

namespace lily::lua {

class LuaAppManager {
 public:
  void init(bsp::Bsp& bsp);

  // Scans MicroSD /apps/<slug>/manifest.json (with LittleFS /apps/ fallback).
  // Returns number of valid discovered apps.
  size_t rescan();

  size_t appCount() const { return count_; }
  const core::lua::LuaAppManifest* appAt(size_t idx) const {
    return (idx < count_) ? &apps_[idx] : nullptr;
  }
  const core::lua::LuaAppManifest* findBySlug(const char* slug) const;

  // Reads a relative file inside /apps/<slug>/ (e.g. "main.lua") into caller buffer.
  bool readAppFile(const core::lua::LuaAppManifest& app,
                   const char* relPath,
                   char* outBuf,
                   size_t maxBytes,
                   size_t& outLen) const;

  // Installs any missing built-in starter apps into /apps/<slug>/ on SD (or LittleFS fallback).
  // Returns number of apps installed.
  size_t installStarterApps(bool overwrite = false);
  bool hasMissingStarterApps() const;

  // Safely deletes /apps/<slug>/ (including data/) and rescans catalog.
  core::Error uninstallApp(const char* slug);

  // Launch handoff between AppsLibraryScreen / Universal Search and LuaAppRunnerScreen.
  void selectAppToLaunch(const char* slug);
  const char* pendingLaunchSlug() const { return launchSlug_; }

  uint32_t revision() const { return revision_; }

  static const lv_image_dsc_t* iconForApp(core::lua::LuaAppIcon icon);
  static ui::colors::IconHue hueForApp(core::lua::LuaAppIcon icon);

 private:
  void scanDirSd();
  void scanDirLittleFs();
  void sortApps();

  bsp::Bsp* bsp_ = nullptr;
  core::lua::LuaAppManifest apps_[core::lua::kMaxLuaApps]{};
  size_t count_ = 0;
  uint32_t revision_ = 1;
  char launchSlug_[33] = "";
};

}  // namespace lily::lua
