#include "lily/lua/lua_app_manager.hpp"

#include <Arduino.h>
#include <LittleFS.h>
#include <SD.h>
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <esp_heap_caps.h>
#include "lily/lua/starter_apps_bundle.hpp"

namespace lily::lua {

namespace {

int strCaseCmp(const char* a, const char* b) {
  while (*a != '\0' && *b != '\0') {
    const int ca = std::tolower(static_cast<unsigned char>(*a++));
    const int cb = std::tolower(static_cast<unsigned char>(*b++));
    if (ca != cb) return ca - cb;
  }
  return std::tolower(static_cast<unsigned char>(*a)) -
         std::tolower(static_cast<unsigned char>(*b));
}

// Extracts final path component (handles both "slug" and "/apps/slug" from ESP32 SD/LittleFS).
const char* basenameOf(const char* path) {
  if (path == nullptr) return "";
  const char* slash = std::strrchr(path, '/');
  return (slash != nullptr) ? (slash + 1) : path;
}

// FATFS-safe batched recursive directory removal (never deletes while dir handle is open).
bool removeDirTreeSd(const char* dirPath, int depth = 0) {
  if (depth > 4) return false;
  if (!SD.exists(dirPath)) return true;

  for (int pass = 0; pass < 32; ++pass) {
    char files[12][96]{};
    char subdirs[6][96]{};
    size_t fileCount = 0;
    size_t subCount = 0;

    {
      File dir = SD.open(dirPath);
      if (!dir || !dir.isDirectory()) {
        if (dir) dir.close();
        return SD.remove(dirPath);
      }
      File entry = dir.openNextFile();
      while (entry && fileCount < 12 && subCount < 6) {
        const char* base = basenameOf(entry.name());
        const bool isDir = entry.isDirectory();
        entry.close();
        if (base[0] != '\0' && std::strcmp(base, ".") != 0 && std::strcmp(base, "..") != 0) {
          if (isDir) {
            snprintf(subdirs[subCount++], 96, "%s/%s", dirPath, base);
          } else {
            snprintf(files[fileCount++], 96, "%s/%s", dirPath, base);
          }
        }
        entry = dir.openNextFile();
      }
      dir.close();
    }

    if (fileCount == 0 && subCount == 0) {
      break;
    }
    for (size_t i = 0; i < fileCount; ++i) {
      SD.remove(files[i]);
    }
    for (size_t i = 0; i < subCount; ++i) {
      removeDirTreeSd(subdirs[i], depth + 1);
    }
  }
  return SD.rmdir(dirPath);
}

bool removeDirTreeLfs(const char* dirPath, int depth = 0) {
  if (depth > 4) return false;
  if (!LittleFS.exists(dirPath)) return true;

  for (int pass = 0; pass < 16; ++pass) {
    char files[12][96]{};
    char subdirs[6][96]{};
    size_t fileCount = 0;
    size_t subCount = 0;

    {
      File dir = LittleFS.open(dirPath);
      if (!dir || !dir.isDirectory()) {
        if (dir) dir.close();
        return LittleFS.remove(dirPath);
      }
      File entry = dir.openNextFile();
      while (entry && fileCount < 12 && subCount < 6) {
        const char* base = basenameOf(entry.name());
        const bool isDir = entry.isDirectory();
        entry.close();
        if (base[0] != '\0' && std::strcmp(base, ".") != 0 && std::strcmp(base, "..") != 0) {
          if (isDir) {
            snprintf(subdirs[subCount++], 96, "%s/%s", dirPath, base);
          } else {
            snprintf(files[fileCount++], 96, "%s/%s", dirPath, base);
          }
        }
        entry = dir.openNextFile();
      }
      dir.close();
    }

    if (fileCount == 0 && subCount == 0) {
      break;
    }
    for (size_t i = 0; i < fileCount; ++i) {
      LittleFS.remove(files[i]);
    }
    for (size_t i = 0; i < subCount; ++i) {
      removeDirTreeLfs(subdirs[i], depth + 1);
    }
  }
  return LittleFS.rmdir(dirPath);
}

bool writeTextFileSd(const char* path, const char* content) {
  File f = SD.open(path, FILE_WRITE);
  if (!f) return false;
  const size_t len = std::strlen(content);
  const size_t written = f.write(reinterpret_cast<const uint8_t*>(content), len);
  f.close();
  return written == len;
}

bool writeTextFileLfs(const char* path, const char* content) {
  File f = LittleFS.open(path, FILE_WRITE);
  if (!f) return false;
  const size_t len = std::strlen(content);
  const size_t written = f.write(reinterpret_cast<const uint8_t*>(content), len);
  f.close();
  return written == len;
}

}  // namespace

void LuaAppManager::init(bsp::Bsp& bsp) {
  bsp_ = &bsp;
  rescan();
}

size_t LuaAppManager::rescan() {
  count_ = 0;
  if (bsp_ == nullptr) return 0;

  if (bsp_->storage().sdMounted()) {
    scanDirSd();
  }
  // If SD has no apps or isn't mounted, also check LittleFS /apps fallback
  if (count_ == 0 && bsp_->storage().littlefsMounted()) {
    scanDirLittleFs();
  }
  sortApps();
  ++revision_;
  return count_;
}

void LuaAppManager::scanDirSd() {
  char slugs[core::lua::kMaxLuaApps][33]{};
  size_t slugCount = 0;

  {
    bsp::SpiGuard guard(bsp_->spi(), 400);
    if (!guard.acquired()) return;
    if (!SD.exists("/apps")) {
      SD.mkdir("/apps");
      return;
    }
    File dir = SD.open("/apps");
    if (!dir || !dir.isDirectory()) {
      if (dir) dir.close();
      return;
    }
    File entry = dir.openNextFile();
    while (entry && slugCount < core::lua::kMaxLuaApps) {
      const bool isDir = entry.isDirectory();
      const char* base = basenameOf(entry.name());
      if (isDir && core::lua::isValidAppSlug(base)) {
        snprintf(slugs[slugCount++], 33, "%s", base);
      }
      entry.close();
      entry = dir.openNextFile();
    }
    dir.close();
  }

  auto* jsonBuf = static_cast<char*>(heap_caps_malloc(2048, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (jsonBuf == nullptr) {
    jsonBuf = static_cast<char*>(std::malloc(2048));
  }
  if (jsonBuf == nullptr) return;

  for (size_t i = 0; i < slugCount && count_ < core::lua::kMaxLuaApps; ++i) {
    char manifestPath[96];
    snprintf(manifestPath, sizeof(manifestPath), "/apps/%s/manifest.json", slugs[i]);

    size_t len = 0;
    {
      bsp::SpiGuard guard(bsp_->spi(), 300);
      if (!guard.acquired()) continue;
      File f = SD.open(manifestPath, FILE_READ);
      if (!f || f.isDirectory()) {
        if (f) f.close();
        continue;
      }
      len = f.read(reinterpret_cast<uint8_t*>(jsonBuf), 2047);
      f.close();
    }
    jsonBuf[len] = '\0';

    core::lua::LuaAppManifest m{};
    if (!core::lua::parseLuaManifestJson(jsonBuf, slugs[i], m)) {
      continue;
    }
    // Verify entry .lua file actually exists
    char entryPath[128];
    if (!core::lua::resolveAppReadPath(m.slug, m.entry, entryPath, sizeof(entryPath))) {
      continue;
    }
    bool entryOk = false;
    {
      bsp::SpiGuard guard(bsp_->spi(), 250);
      if (guard.acquired()) {
        entryOk = SD.exists(entryPath);
      }
    }
    if (!entryOk) continue;

    m.fromLittleFs = false;
    apps_[count_++] = m;
  }

  std::free(jsonBuf);
}

void LuaAppManager::scanDirLittleFs() {
  if (!LittleFS.exists("/apps")) return;

  char slugs[core::lua::kMaxLuaApps][33]{};
  size_t slugCount = 0;

  {
    File dir = LittleFS.open("/apps");
    if (!dir || !dir.isDirectory()) {
      if (dir) dir.close();
      return;
    }
    File entry = dir.openNextFile();
    while (entry && slugCount < core::lua::kMaxLuaApps) {
      const bool isDir = entry.isDirectory();
      const char* base = basenameOf(entry.name());
      if (isDir && core::lua::isValidAppSlug(base)) {
        snprintf(slugs[slugCount++], 33, "%s", base);
      }
      entry.close();
      entry = dir.openNextFile();
    }
    dir.close();
  }

  auto* jsonBuf = static_cast<char*>(heap_caps_malloc(2048, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (jsonBuf == nullptr) {
    jsonBuf = static_cast<char*>(std::malloc(2048));
  }
  if (jsonBuf == nullptr) return;

  for (size_t i = 0; i < slugCount && count_ < core::lua::kMaxLuaApps; ++i) {
    char manifestPath[96];
    snprintf(manifestPath, sizeof(manifestPath), "/apps/%s/manifest.json", slugs[i]);

    File f = LittleFS.open(manifestPath, FILE_READ);
    if (!f || f.isDirectory()) {
      if (f) f.close();
      continue;
    }
    const size_t len = f.read(reinterpret_cast<uint8_t*>(jsonBuf), 2047);
    f.close();
    jsonBuf[len] = '\0';

    core::lua::LuaAppManifest m{};
    if (!core::lua::parseLuaManifestJson(jsonBuf, slugs[i], m)) {
      continue;
    }
    char entryPath[128];
    if (!core::lua::resolveAppReadPath(m.slug, m.entry, entryPath, sizeof(entryPath))) {
      continue;
    }
    if (!LittleFS.exists(entryPath)) continue;

    m.fromLittleFs = true;
    apps_[count_++] = m;
  }

  std::free(jsonBuf);
}

void LuaAppManager::sortApps() {
  std::sort(apps_, apps_ + count_,
            [](const core::lua::LuaAppManifest& a, const core::lua::LuaAppManifest& b) {
              return strCaseCmp(a.name, b.name) < 0;
            });
}

const core::lua::LuaAppManifest* LuaAppManager::findBySlug(const char* slug) const {
  if (slug == nullptr || slug[0] == '\0') return nullptr;
  for (size_t i = 0; i < count_; ++i) {
    if (std::strcmp(apps_[i].slug, slug) == 0) {
      return &apps_[i];
    }
  }
  return nullptr;
}

bool LuaAppManager::readAppFile(const core::lua::LuaAppManifest& app,
                                const char* relPath,
                                char* outBuf,
                                size_t maxBytes,
                                size_t& outLen) const {
  outLen = 0;
  if (bsp_ == nullptr || outBuf == nullptr || maxBytes < 2) return false;

  char fullPath[144];
  if (!core::lua::resolveAppReadPath(app.slug, relPath, fullPath, sizeof(fullPath))) {
    return false;
  }

  if (app.fromLittleFs) {
    if (!bsp_->storage().littlefsMounted()) return false;
    File f = LittleFS.open(fullPath, FILE_READ);
    if (!f || f.isDirectory()) {
      if (f) f.close();
      return false;
    }
    outLen = f.read(reinterpret_cast<uint8_t*>(outBuf), maxBytes - 1);
    f.close();
    outBuf[outLen] = '\0';
    return true;
  }

  if (!bsp_->storage().sdMounted()) return false;
  bsp::SpiGuard guard(bsp_->spi(), 400);
  if (!guard.acquired()) return false;
  File f = SD.open(fullPath, FILE_READ);
  if (!f || f.isDirectory()) {
    if (f) f.close();
    return false;
  }
  outLen = f.read(reinterpret_cast<uint8_t*>(outBuf), maxBytes - 1);
  f.close();
  outBuf[outLen] = '\0';
  return true;
}

bool LuaAppManager::hasMissingStarterApps() const {
  const size_t total = starterAppCount();
  for (size_t i = 0; i < total; ++i) {
    const StarterAppAsset* a = starterAppAt(i);
    if (a != nullptr && findBySlug(a->slug) == nullptr) {
      return true;
    }
  }
  return false;
}

size_t LuaAppManager::installStarterApps(bool overwrite) {
  if (bsp_ == nullptr) return 0;
  const size_t total = starterAppCount();
  if (total == 0) return 0;

  const bool useSd = bsp_->storage().sdMounted();
  const bool useLfs = !useSd && bsp_->storage().littlefsMounted();
  if (!useSd && !useLfs) return 0;

  size_t installed = 0;
  for (size_t i = 0; i < total; ++i) {
    const StarterAppAsset* a = starterAppAt(i);
    if (a == nullptr || !core::lua::isValidAppSlug(a->slug)) continue;

    char dirPath[64];
    char manPath[96];
    char luaPath[96];
    snprintf(dirPath, sizeof(dirPath), "/apps/%s", a->slug);
    snprintf(manPath, sizeof(manPath), "/apps/%s/manifest.json", a->slug);
    snprintf(luaPath, sizeof(luaPath), "/apps/%s/main.lua", a->slug);

    if (useSd) {
      bsp::SpiGuard guard(bsp_->spi(), 500);
      if (!guard.acquired()) continue;
      if (!SD.exists("/apps")) SD.mkdir("/apps");
      if (!overwrite && SD.exists(manPath) && SD.exists(luaPath)) continue;
      if (!SD.exists(dirPath)) SD.mkdir(dirPath);
      if (writeTextFileSd(manPath, a->manifestJson) && writeTextFileSd(luaPath, a->mainLua)) {
        ++installed;
      }
    } else {
      if (!LittleFS.exists("/apps")) LittleFS.mkdir("/apps");
      if (!overwrite && LittleFS.exists(manPath) && LittleFS.exists(luaPath)) continue;
      if (!LittleFS.exists(dirPath)) LittleFS.mkdir(dirPath);
      if (writeTextFileLfs(manPath, a->manifestJson) && writeTextFileLfs(luaPath, a->mainLua)) {
        ++installed;
      }
    }
  }

  rescan();
  return installed;
}

core::Error LuaAppManager::uninstallApp(const char* slug) {
  if (bsp_ == nullptr || !core::lua::isValidAppSlug(slug)) {
    return core::Error::InvalidArg;
  }
  const core::lua::LuaAppManifest* app = findBySlug(slug);
  if (app == nullptr) {
    return core::Error::NotFound;
  }
  const bool fromLfs = app->fromLittleFs;

  char dirPath[64];
  snprintf(dirPath, sizeof(dirPath), "/apps/%s", slug);

  bool ok = false;
  if (fromLfs) {
    ok = removeDirTreeLfs(dirPath);
  } else {
    if (!bsp_->storage().sdMounted()) return core::Error::NoMedia;
    bsp::SpiGuard guard(bsp_->spi(), 600);
    if (!guard.acquired()) return core::Error::BusBusy;
    ok = removeDirTreeSd(dirPath);
  }

  rescan();
  return ok ? core::Error::Ok : core::Error::HardwareFault;
}

void LuaAppManager::selectAppToLaunch(const char* slug) {
  if (slug == nullptr) {
    launchSlug_[0] = '\0';
    return;
  }
  snprintf(launchSlug_, sizeof(launchSlug_), "%s", slug);
}

const lv_image_dsc_t* LuaAppManager::iconForApp(core::lua::LuaAppIcon icon) {
  switch (icon) {
    case core::lua::LuaAppIcon::Radio:
      return &lily_icon_radio;
    case core::lua::LuaAppIcon::Messages:
      return &lily_icon_messages;
    case core::lua::LuaAppIcon::Gps:
      return &lily_icon_gps;
    case core::lua::LuaAppIcon::Sound:
      return &lily_icon_sound;
    case core::lua::LuaAppIcon::Note:
      return &lily_icon_note;
    case core::lua::LuaAppIcon::Folder:
      return &lily_icon_folder;
    case core::lua::LuaAppIcon::Wifi:
      return &lily_icon_wifi;
    case core::lua::LuaAppIcon::Bluetooth:
      return &lily_icon_bluetooth;
    case core::lua::LuaAppIcon::Battery:
      return &lily_icon_battery;
    case core::lua::LuaAppIcon::Keyboard:
      return &lily_icon_keyboard;
    case core::lua::LuaAppIcon::Settings:
      return &lily_icon_settings;
    case core::lua::LuaAppIcon::Apps:
    default:
      return &lily_icon_apps;
  }
}

ui::colors::IconHue LuaAppManager::hueForApp(core::lua::LuaAppIcon icon) {
  switch (icon) {
    case core::lua::LuaAppIcon::Radio:
      return ui::colors::kHueRadio;
    case core::lua::LuaAppIcon::Messages:
    case core::lua::LuaAppIcon::Wifi:
    case core::lua::LuaAppIcon::Bluetooth:
      return ui::colors::kHueMessages;
    case core::lua::LuaAppIcon::Gps:
    case core::lua::LuaAppIcon::Battery:
      return ui::colors::kHueGps;
    case core::lua::LuaAppIcon::Sound:
      return ui::colors::kHueSound;
    case core::lua::LuaAppIcon::Note:
    case core::lua::LuaAppIcon::Folder:
      return ui::colors::kHueDisplay;
    case core::lua::LuaAppIcon::Keyboard:
      return ui::colors::kHueKeyboard;
    case core::lua::LuaAppIcon::Settings:
      return ui::colors::kHueSystem;
    case core::lua::LuaAppIcon::Apps:
    default:
      return ui::colors::kHueApps;
  }
}

}  // namespace lily::lua
