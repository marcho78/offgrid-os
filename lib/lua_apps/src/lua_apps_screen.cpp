#include "lily/lua/lua_screens.hpp"

#include <Arduino.h>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <esp_heap_caps.h>
#include "lily/ui/components.hpp"
#include "lily/ui/icons.hpp"
#include "lily/ui/theme.hpp"

namespace lily::lua {

namespace {

LuaAppManager* gAppMgr = nullptr;
ui::ScreenManager* gShellMgr = nullptr;

bool containsCaseInsensitive(const char* haystack, const char* needle) {
  if (needle == nullptr || needle[0] == '\0') return true;
  if (haystack == nullptr || haystack[0] == '\0') return false;
  const size_t nlen = std::strlen(needle);
  for (const char* p = haystack; *p != '\0'; ++p) {
    size_t i = 0;
    while (i < nlen && p[i] != '\0' &&
           std::tolower(static_cast<unsigned char>(p[i])) ==
               std::tolower(static_cast<unsigned char>(needle[i]))) {
      ++i;
    }
    if (i == nlen) return true;
  }
  return false;
}

void clearChrome(lv_obj_t* obj) {
  lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(obj, 0, 0);
  lv_obj_set_style_pad_all(obj, 0, 0);
  lv_obj_set_style_radius(obj, 0, 0);
  lv_obj_set_scrollable(obj, false);
}

lv_obj_t* createScrollBody(lv_obj_t* parent) {
  lv_obj_t* body = lv_obj_create(parent);
  clearChrome(body);
  lv_obj_set_width(body, LV_PCT(100));
  lv_obj_set_flex_grow(body, 1);
  lv_obj_set_scrollable(body, true);
  lv_obj_set_scroll_dir(body, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(body, LV_SCROLLBAR_MODE_OFF);
  lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(body, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_left(body, 10, 0);
  lv_obj_set_style_pad_right(body, 10, 0);
  lv_obj_set_style_pad_top(body, 2, 0);
  lv_obj_set_style_pad_bottom(body, 14, 0);
  lv_obj_set_style_pad_row(body, 6, 0);
  return body;
}

class LuaAppsScreen final : public ui::IScreen {
 public:
  core::ScreenId id() const override { return core::ScreenId::Apps; }
  const char* title() const override { return "Apps"; }

  void onCreate(lv_obj_t* root, lv_group_t* group, ui::ScreenManager& mgr) override {
    root_ = root;
    group_ = group;
    mgr_ = &mgr;
    mode_ = Mode::Library;
    inspectSlug_[0] = '\0';
    confirmUninstall_ = false;
    lv_obj_set_flex_flow(root_, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(root_, 0, 0);
    rebuild();
  }

  void onShow(ui::ScreenManager& mgr) override {
    mgr_ = &mgr;
    if (gAppMgr != nullptr && gAppMgr->revision() != lastRev_) {
      rebuild();
    }
  }

  void onDestroy() override {
    freeCodeBuf();
    root_ = nullptr;
    group_ = nullptr;
  }

  bool onShortcutKey(char ch, ui::ScreenManager& mgr) override {
    if (ch == 'r' || ch == 'R') {
      if (mode_ == Mode::Library && gAppMgr != nullptr) {
        const size_t n = gAppMgr->rescan();
        char msg[40];
        snprintf(msg, sizeof(msg), "Found %u SD app%s", static_cast<unsigned>(n),
                 n == 1 ? "" : "s");
        mgr.showToast(msg, ui::ToastTone::Info);
        rebuild();
        return true;
      }
    } else if (ch == 'i' || ch == 'I') {
      if (mode_ == Mode::Library && gAppMgr != nullptr) {
        // Inspect focused SD app row, or first SD app if utilities are focused
        const char* slug = focusedSdAppSlug();
        if (slug == nullptr && gAppMgr->appCount() > 0) {
          slug = gAppMgr->appAt(0)->slug;
        }
        if (slug != nullptr) {
          openInspector(slug);
          return true;
        }
      }
    }
    return false;
  }

  bool onCaptureRawKey(uint8_t ascii, ui::ScreenManager& mgr) override {
    if (ascii == 0x1B) {
      if (mode_ == Mode::CodeView) {
        freeCodeBuf();
        mode_ = Mode::Inspector;
        rebuild();
        return true;
      }
      if (mode_ == Mode::Inspector) {
        mode_ = Mode::Library;
        confirmUninstall_ = false;
        rebuild();
        return true;
      }
    }
    (void)mgr;
    return false;
  }

 private:
  enum class Mode : uint8_t {
    Library = 0,
    Inspector,
    CodeView,
  };

  void freeCodeBuf() {
    if (codeBuf_ != nullptr) {
      heap_caps_free(codeBuf_);
      codeBuf_ = nullptr;
    }
  }

  const char* focusedSdAppSlug() const {
    if (group_ == nullptr || gAppMgr == nullptr) return nullptr;
    lv_obj_t* focused = lv_group_get_focused(group_);
    if (focused == nullptr) return nullptr;
    for (size_t i = 0; i < sdRowCount_; ++i) {
      if (sdRowObjs_[i] == focused) {
        const auto* app = gAppMgr->appAt(i);
        return app != nullptr ? app->slug : nullptr;
      }
    }
    return nullptr;
  }

  void openInspector(const char* slug) {
    if (slug == nullptr) return;
    snprintf(inspectSlug_, sizeof(inspectSlug_), "%s", slug);
    confirmUninstall_ = false;
    mode_ = Mode::Inspector;
    rebuild();
  }

  void openCodeView() {
    if (gAppMgr == nullptr) return;
    const auto* app = gAppMgr->findBySlug(inspectSlug_);
    if (app == nullptr) return;
    freeCodeBuf();
    constexpr size_t kViewCap = 4096;
    codeBuf_ = static_cast<char*>(heap_caps_malloc(kViewCap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (codeBuf_ == nullptr) {
      mgr_->showToast("Out of PSRAM", ui::ToastTone::Alert);
      return;
    }
    size_t len = 0;
    if (!gAppMgr->readAppFile(*app, app->entry, codeBuf_, kViewCap, len)) {
      freeCodeBuf();
      mgr_->showToast("Could not read script", ui::ToastTone::Alert);
      return;
    }
    mode_ = Mode::CodeView;
    rebuild();
  }

  void rebuild() {
    if (root_ == nullptr || group_ == nullptr || mgr_ == nullptr) return;
    lv_group_remove_all_objs(group_);
    lv_obj_clean(root_);
    sdRowCount_ = 0;
    if (gAppMgr != nullptr) {
      lastRev_ = gAppMgr->revision();
    }

    if (mode_ == Mode::Inspector) {
      buildInspector();
    } else if (mode_ == Mode::CodeView) {
      buildCodeView();
    } else {
      buildLibrary();
    }

    if (lv_group_get_obj_count(group_) > 0) {
      lv_group_focus_obj(lv_group_get_obj_by_index(group_, 0));
    }
  }

  void buildLibrary() {
    auto hdr = ui::createAppHeader(
        root_, "Apps", false, [](void* c) { static_cast<ui::ScreenManager*>(c)->pop(); }, mgr_,
        group_);

    ui::createActionPill(
        hdr.rightSlot, nullptr, "Rescan", "R", ui::colors::kTile, ui::colors::kTextPrimary,
        [](void* ctx) {
          auto* self = static_cast<LuaAppsScreen*>(ctx);
          if (self != nullptr && gAppMgr != nullptr) {
            const size_t n = gAppMgr->rescan();
            char msg[40];
            snprintf(msg, sizeof(msg), "Found %u SD app%s", static_cast<unsigned>(n),
                     n == 1 ? "" : "s");
            self->mgr_->showToast(msg, ui::ToastTone::Info);
            self->rebuild();
          }
        },
        this, group_);

    lv_obj_t* body = createScrollBody(root_);

    // 1. SD CARD APPS (/apps) — put right at the top when apps are installed, or below utilities
    ui::createSectionHeader(body, "SD CARD APPS (/apps)");
    lv_obj_t* sdCard = ui::createGroupedList(body);

    const size_t appCount = (gAppMgr != nullptr) ? gAppMgr->appCount() : 0;
    bool firstRow = true;

    if (appCount == 0) {
      ui::ListRowSpec empty{};
      empty.title = mgr_->state().sdMounted ? "No Lua apps installed" : "No SD card mounted";
      empty.subtitle = "Drop /apps/<name>/manifest.json + main.lua";
      empty.icon = &lily_icon_sd;
      empty.hue = ui::colors::kHueApps;
      empty.rightKind = ui::RowRightKind::None;
      empty.showTopDivider = false;
      ui::addListRow(sdCard, empty, group_);
      firstRow = false;
    } else {
      for (size_t i = 0; i < appCount && i < core::lua::kMaxLuaApps; ++i) {
        const auto* app = gAppMgr->appAt(i);
        if (app == nullptr) continue;

        char verBuf[20];
        snprintf(verBuf, sizeof(verBuf), "v%s", app->version);

        ui::ListRowSpec row{};
        row.title = app->name;
        row.subtitle = app->description[0] != '\0' ? app->description : app->slug;
        row.value = verBuf;
        row.monoValue = true;
        row.icon = LuaAppManager::iconForApp(app->icon);
        row.hue = LuaAppManager::hueForApp(app->icon);
        row.rightKind = ui::RowRightKind::ValueChevron;
        row.showTopDivider = !firstRow;
        row.ctx = this;
        auto parts = ui::addListRow(sdCard, row, group_);
        firstRow = false;

        if (parts.row != nullptr && sdRowCount_ < core::lua::kMaxLuaApps) {
          lv_obj_set_user_data(parts.row, reinterpret_cast<void*>(static_cast<uintptr_t>(i)));
          lv_obj_add_event_cb(
              parts.row,
              [](lv_event_t* e) {
                auto* self = static_cast<LuaAppsScreen*>(lv_event_get_user_data(e));
                auto* target = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
                if (self == nullptr || target == nullptr || gAppMgr == nullptr) return;
                const size_t idx =
                    static_cast<size_t>(reinterpret_cast<uintptr_t>(lv_obj_get_user_data(target)));
                const auto* a = gAppMgr->appAt(idx);
                if (a != nullptr) {
                  gAppMgr->selectAppToLaunch(a->slug);
                  self->mgr_->push(core::ScreenId::LuaAppRunner);
                }
              },
              LV_EVENT_CLICKED, this);
          sdRowObjs_[sdRowCount_++] = parts.row;
        }
      }

      // App Inspector shortcut row
      ui::ListRowSpec insp{};
      insp.title = "Inspect & manage apps";
      insp.subtitle = "Permissions, source code & uninstall [I]";
      insp.icon = &lily_icon_info;
      insp.hue = ui::colors::kHueSystem;
      insp.rightKind = ui::RowRightKind::Chevron;
      insp.showTopDivider = true;
      insp.onClick = [](void* c) {
        auto* self = static_cast<LuaAppsScreen*>(c);
        if (self != nullptr && gAppMgr != nullptr && gAppMgr->appCount() > 0) {
          self->openInspector(gAppMgr->appAt(0)->slug);
        }
      };
      insp.ctx = this;
      ui::addListRow(sdCard, insp, group_);
    }

    if (gAppMgr != nullptr && gAppMgr->hasMissingStarterApps()) {
      ui::ListRowSpec inst{};
      inst.title = "Install starter apps";
      inst.subtitle = "Signal Meter, Field Calc, Morse Keyer, Snake";
      inst.icon = &lily_icon_apps;
      inst.hue = ui::colors::kHueGps;
      inst.rightKind = ui::RowRightKind::Chevron;
      inst.showTopDivider = !firstRow;
      inst.onClick = [](void* c) {
        auto* self = static_cast<LuaAppsScreen*>(c);
        if (self == nullptr || gAppMgr == nullptr) return;
        const size_t n = gAppMgr->installStarterApps(false);
        char msg[44];
        snprintf(msg, sizeof(msg), "Installed %u starter app%s", static_cast<unsigned>(n),
                 n == 1 ? "" : "s");
        self->mgr_->showToast(msg, n > 0 ? ui::ToastTone::Success : ui::ToastTone::Warn);
        self->rebuild();
      };
      inst.ctx = this;
      ui::addListRow(sdCard, inst, group_);
    }

    // 2. BUILT-IN UTILITIES
    ui::createSectionHeader(body, "BUILT-IN UTILITIES");
    lv_obj_t* utilCard = ui::createGroupedList(body);

    char sdVal[20];
    if (mgr_->state().sdMounted) {
      snprintf(sdVal, sizeof(sdVal), "%lu.%lu GB",
               static_cast<unsigned long>(mgr_->state().sdFreeMb / 1024),
               static_cast<unsigned long>((mgr_->state().sdFreeMb % 1024) / 103));
    } else {
      snprintf(sdVal, sizeof(sdVal), "LittleFS");
    }

    ui::ListRowSpec filesRow{};
    filesRow.title = "Files";
    filesRow.subtitle = "MicroSD & internal storage";
    filesRow.value = sdVal;
    filesRow.icon = &lily_icon_folder;
    filesRow.hue = ui::colors::kHueDisplay;
    filesRow.rightKind = ui::RowRightKind::ValueChevron;
    filesRow.showTopDivider = false;
    filesRow.onClick = [](void* c) {
      static_cast<ui::ScreenManager*>(c)->push(core::ScreenId::FilesApp);
    };
    filesRow.ctx = mgr_;
    ui::addListRow(utilCard, filesRow, group_);

    ui::ListRowSpec notesRow{};
    notesRow.title = "Notes";
    notesRow.subtitle = "Offline text notes";
    notesRow.icon = &lily_icon_note;
    notesRow.hue = ui::colors::kHueMessages;
    notesRow.rightKind = ui::RowRightKind::Chevron;
    notesRow.onClick = [](void* c) {
      static_cast<ui::ScreenManager*>(c)->push(core::ScreenId::NotesApp);
    };
    notesRow.ctx = mgr_;
    ui::addListRow(utilCard, notesRow, group_);

    ui::ListRowSpec wifiRow{};
    wifiRow.title = "Wi-Fi";
    wifiRow.value = mgr_->state().wifiOn
                        ? ((mgr_->state().wifiConnected && mgr_->state().wifiSsid[0] != '\0')
                               ? mgr_->state().wifiSsid
                               : "On")
                        : "Off";
    wifiRow.icon = &lily_icon_wifi;
    wifiRow.hue = ui::colors::kHueMessages;
    wifiRow.rightKind = ui::RowRightKind::ValueChevron;
    wifiRow.onClick = [](void* c) {
      static_cast<ui::ScreenManager*>(c)->push(core::ScreenId::WifiSettings);
    };
    wifiRow.ctx = mgr_;
    ui::addListRow(utilCard, wifiRow, group_);

    ui::ListRowSpec bleRow{};
    bleRow.title = "Bluetooth";
    bleRow.value = mgr_->state().bluetoothOn
                       ? (mgr_->state().bleConnected
                              ? "Connected"
                              : (mgr_->state().bleLabel[0] != '\0' ? mgr_->state().bleLabel : "On"))
                       : "Off";
    bleRow.icon = &lily_icon_bluetooth;
    bleRow.hue = ui::colors::kHueMessages;
    bleRow.rightKind = ui::RowRightKind::ValueChevron;
    bleRow.onClick = [](void* c) {
      static_cast<ui::ScreenManager*>(c)->push(core::ScreenId::BluetoothSettings);
    };
    bleRow.ctx = mgr_;
    ui::addListRow(utilCard, bleRow, group_);

    ui::ListRowSpec mapDlRow{};
    mapDlRow.title = "Offline Maps";
    mapDlRow.subtitle = "Download map regions over Wi-Fi";
    mapDlRow.icon = &lily_icon_gps;
    mapDlRow.hue = ui::colors::kHueGps;
    mapDlRow.rightKind = ui::RowRightKind::Chevron;
    mapDlRow.onClick = [](void* c) {
      static_cast<ui::ScreenManager*>(c)->push(core::ScreenId::MapDownloader);
    };
    mapDlRow.ctx = mgr_;
    ui::addListRow(utilCard, mapDlRow, group_);
  }

  void buildInspector() {
    const auto* app = (gAppMgr != nullptr) ? gAppMgr->findBySlug(inspectSlug_) : nullptr;
    if (app == nullptr) {
      mode_ = Mode::Library;
      buildLibrary();
      return;
    }

    auto hdr = ui::createAppHeader(
        root_, app->name, false,
        [](void* c) {
          auto* self = static_cast<LuaAppsScreen*>(c);
          self->mode_ = Mode::Library;
          self->confirmUninstall_ = false;
          self->rebuild();
        },
        this, group_);

    // Cycle to next installed app if multiple exist
    if (gAppMgr->appCount() > 1) {
      ui::createActionPill(
          hdr.rightSlot, nullptr, "Next", nullptr, ui::colors::kTile, ui::colors::kTextPrimary,
          [](void* c) {
            auto* self = static_cast<LuaAppsScreen*>(c);
            if (gAppMgr == nullptr || gAppMgr->appCount() == 0) return;
            size_t cur = 0;
            for (size_t i = 0; i < gAppMgr->appCount(); ++i) {
              if (std::strcmp(gAppMgr->appAt(i)->slug, self->inspectSlug_) == 0) {
                cur = i;
                break;
              }
            }
            const size_t next = (cur + 1) % gAppMgr->appCount();
            self->openInspector(gAppMgr->appAt(next)->slug);
          },
          this, group_);
    }

    lv_obj_t* body = createScrollBody(root_);

    // Action row: Launch / View Code / Uninstall
    lv_obj_t* actRow = lv_obj_create(body);
    clearChrome(actRow);
    lv_obj_set_size(actRow, 300, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(actRow, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(actRow, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(actRow, 6, 0);

    ui::createActionPill(
        actRow, nullptr, "Launch", nullptr, ui::colors::kPrimary, ui::colors::kOnPrimary,
        [](void* c) {
          auto* self = static_cast<LuaAppsScreen*>(c);
          if (gAppMgr != nullptr) {
            gAppMgr->selectAppToLaunch(self->inspectSlug_);
            self->mgr_->push(core::ScreenId::LuaAppRunner);
          }
        },
        this, group_);

    ui::createActionPill(
        actRow, nullptr, "View Code", nullptr, ui::colors::kTile, ui::colors::kTextPrimary,
        [](void* c) { static_cast<LuaAppsScreen*>(c)->openCodeView(); }, this, group_);

    ui::createActionPill(
        actRow, nullptr, confirmUninstall_ ? "Confirm Del" : "Uninstall", nullptr,
        confirmUninstall_ ? ui::colors::kAlert : ui::colors::kTile,
        confirmUninstall_ ? 0xFFFFFFU : ui::colors::kAlert,
        [](void* c) {
          auto* self = static_cast<LuaAppsScreen*>(c);
          if (!self->confirmUninstall_) {
            self->confirmUninstall_ = true;
            self->mgr_->showToast("Tap again to uninstall app", ui::ToastTone::Warn);
            self->rebuild();
            return;
          }
          const auto err = gAppMgr->uninstallApp(self->inspectSlug_);
          self->confirmUninstall_ = false;
          self->mode_ = Mode::Library;
          self->mgr_->showToast(err == core::Error::Ok ? "App uninstalled" : "Uninstall failed",
                                err == core::Error::Ok ? ui::ToastTone::Success
                                                       : ui::ToastTone::Alert);
          self->rebuild();
        },
        this, group_);

    // Metadata card
    lv_obj_t* card = ui::createGroupedList(body);

    char verAuth[48];
    snprintf(verAuth, sizeof(verAuth), "v%s · %s", app->version, app->author);
    ui::ListRowSpec r0{};
    r0.title = app->name;
    r0.subtitle = app->description[0] != '\0' ? app->description : "Lua 5.4 app";
    r0.value = verAuth;
    r0.icon = LuaAppManager::iconForApp(app->icon);
    r0.hue = LuaAppManager::hueForApp(app->icon);
    r0.rightKind = ui::RowRightKind::ValueOnly;
    r0.showTopDivider = false;
    ui::addListRow(card, r0, group_);

    char permBuf[64];
    core::lua::formatPermissionsSummary(app->permissions, permBuf, sizeof(permBuf));
    ui::ListRowSpec r1{};
    r1.title = "Permissions";
    r1.value = permBuf;
    r1.rightKind = ui::RowRightKind::ValueOnly;
    ui::addListRow(card, r1, group_);

    char pathBuf[64];
    snprintf(pathBuf, sizeof(pathBuf), "%s:/apps/%s", app->fromLittleFs ? "LFS" : "SD", app->slug);
    ui::ListRowSpec r2{};
    r2.title = "Location";
    r2.value = pathBuf;
    r2.monoValue = true;
    r2.rightKind = ui::RowRightKind::ValueOnly;
    ui::addListRow(card, r2, group_);
  }

  void buildCodeView() {
    const auto* app = (gAppMgr != nullptr) ? gAppMgr->findBySlug(inspectSlug_) : nullptr;
    char hdrTitle[44];
    snprintf(hdrTitle, sizeof(hdrTitle), "%s", app != nullptr ? app->entry : "main.lua");

    ui::createAppHeader(
        root_, hdrTitle, false,
        [](void* c) {
          auto* self = static_cast<LuaAppsScreen*>(c);
          self->freeCodeBuf();
          self->mode_ = Mode::Inspector;
          self->rebuild();
        },
        this, group_);

    lv_obj_t* body = createScrollBody(root_);
    lv_obj_t* card = ui::createGroupedList(body);
    lv_obj_set_style_pad_all(card, 8, 0);

    lv_obj_t* codeLbl = lv_label_create(card);
    lv_label_set_text(codeLbl, codeBuf_ != nullptr ? codeBuf_ : "(empty)");
    lv_label_set_long_mode(codeLbl, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(codeLbl, 284);
    lv_obj_set_style_text_font(codeLbl, ui::Theme::fontMono12(), 0);
    lv_obj_set_style_text_color(codeLbl, lv_color_hex(ui::colors::kTextPrimary), 0);
  }

  lv_obj_t* root_ = nullptr;
  lv_group_t* group_ = nullptr;
  ui::ScreenManager* mgr_ = nullptr;
  Mode mode_ = Mode::Library;
  char inspectSlug_[33] = "";
  bool confirmUninstall_ = false;
  char* codeBuf_ = nullptr;
  uint32_t lastRev_ = 0;

  lv_obj_t* sdRowObjs_[core::lua::kMaxLuaApps]{};
  size_t sdRowCount_ = 0;
};

}  // namespace

size_t queryLuaAppsForSearch(const char* query,
                             char outTitles[][36],
                             char outSlugs[][33],
                             size_t maxOut,
                             void* ctx) {
  auto* appMgr = static_cast<LuaAppManager*>(ctx);
  if (appMgr == nullptr || maxOut == 0) return 0;
  // Don't flood empty-query default view; show Lua apps once user types at least 1 char
  if (query == nullptr || query[0] == '\0') return 0;

  size_t found = 0;
  for (size_t i = 0; i < appMgr->appCount() && found < maxOut; ++i) {
    const auto* a = appMgr->appAt(i);
    if (a == nullptr) continue;
    if (containsCaseInsensitive(a->name, query) || containsCaseInsensitive(a->slug, query) ||
        containsCaseInsensitive(a->description, query) ||
        containsCaseInsensitive(a->category, query)) {
      snprintf(outTitles[found], 36, "%s", a->name);
      snprintf(outSlugs[found], 33, "%s", a->slug);
      ++found;
    }
  }
  return found;
}

void launchLuaAppFromSearch(const char* slug, void* ctx) {
  auto* appMgr = static_cast<LuaAppManager*>(ctx);
  if (appMgr == nullptr || gShellMgr == nullptr || slug == nullptr) return;
  appMgr->selectAppToLaunch(slug);
  gShellMgr->push(core::ScreenId::LuaAppRunner);
}

// Forward declaration implemented in lua_runner_screen.cpp
ui::IScreen* createLuaAppRunnerScreen(LuaAppManager& appMgr, LuaRuntime& runtime);

void registerLuaAppScreens(ui::ScreenManager& mgr, LuaAppManager& appMgr, LuaRuntime& runtime) {
  gAppMgr = &appMgr;
  gShellMgr = &mgr;
  static LuaAppManager* sAppMgr = &appMgr;
  static LuaRuntime* sRuntime = &runtime;
  sAppMgr = &appMgr;
  sRuntime = &runtime;

  mgr.registerScreen(core::ScreenId::Apps, []() -> ui::IScreen* { return new LuaAppsScreen(); });
  mgr.registerScreen(core::ScreenId::LuaAppRunner,
                     []() -> ui::IScreen* { return createLuaAppRunnerScreen(*sAppMgr, *sRuntime); });
}

}  // namespace lily::lua
