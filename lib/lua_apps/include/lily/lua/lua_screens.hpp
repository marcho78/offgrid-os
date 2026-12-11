#pragma once

#include <cstddef>
#include "lily/lua/lua_app_manager.hpp"
#include "lily/lua/lua_runtime.hpp"
#include "lily/ui/screen.hpp"

namespace lily::lua {

void registerLuaAppScreens(ui::ScreenManager& mgr, LuaAppManager& appMgr, LuaRuntime& runtime);

// Hooks wired into ui::ShellHooks for Universal Search integration
size_t queryLuaAppsForSearch(const char* query,
                             char outTitles[][36],
                             char outSlugs[][33],
                             size_t maxOut,
                             void* ctx);

void launchLuaAppFromSearch(const char* slug, void* ctx);

}  // namespace lily::lua
